// dispout_regs.h：显示输出的寄存器偏移与端口描述表——VOP2 主窗、图层 MST、CFG_DONE、VP 中断、每口硬件参数。
// 文档：DSP-HDMI-VP、DSP-HDMI-CTRL、DSP-MPO-POOL、DSP-SCAN-CURS、DSP-CLR-LUT
// SPDX-License-Identifier: MIT AND BSD-2-Clause-Patent
// Copyright (c) 2026 Meari
// Copyright (c) 2022 Rockchip Electronics Co. Ltd.
// Copyright (c) 2017, ARM Ltd. All rights reserved.
// Copyright (c) 2022, Linaro, Ltd. All rights reserved.
// Copyright (c) 2024-2025, Mario Bălănică <mariobalanica02@gmail.com>
// 取自 EDK2-rockchip 的部分按 BSD-2-Clause-Patent 发布，上面的 EDK2 权利人行照原文件保留；
//   本项目写的其余部分按 MIT 发布。两份许可正文见仓库根目录的 LICENSES/。
//
// 寄存器偏移取自 archive/display/vop2.h（CFG_DONE、ESMART0 的 CTRL/YRGB_MST/VIR、ESMART2 的 WinOffset 与两个
//   CFG_DONE 值）。VP 中断偏移与位取自 Linux rockchip_drm_vop2.h，本地 EDK 的 Vop2Regs.h 与它一致。
//   物理基址：HDMI0 0xFDE80000（archive/display/hdmiqp.c、EDK2 DwHdmiQpLib.c）、HDMI1 0xFDEA0000、
//   PHY1 0xFED70000（旧显示节点的 _CRS；EDK2 DwHdmiQpLib.h）、PHY0 0xFED60000（EDK2 DwHdmiQpLib.h）；
//   VO1_GRF 0xFD5A8000（archive/display/hdmiqp.c）；HDPTX1 GRF 0xFD5E4000、PMU1CRU 0xFD7F0000
//   （archive/display/hdptx.c）。端口 0 的 HDMI、PHY、GRF 与复位项按 EDK2 点亮第一个口的代码填（见下面端口表
//   那一节），两个口的表项都完整。
//
// 本头只有常量与表，不包含 ntddk.h/rk3588gpu.h，可进主机单测。
//
// 换基址的写清单与 MMIO 钩子类型：唯一写点要能在主机单测里数写入笔数（照 archive/display/test/hdptx_test.c 的
// 写钩子），所以寄存器访问做成钩子，驱动侧接 WRITE/READ_REGISTER_ULONG。
// 扫描行估算的输入与 DSP_VTOTAL_VS_END 偏移；正在扫的那一行的寄存器是 SYS_CTRL_STATUS<n> 的 dsp_vcnt。
#pragma once

#include "rk3588gpu_wddm.h"   // uint32_t/uint64_t：内核态内建 typedef，用户态 <stdint.h>

// ---- VOP2 主窗与通用偏移（archive/display/vop2.h:68-89、archive/display/start.c:65-69） ---------------------------------------------
#define RKG_DISP_VOP2_PHYS                0xFDD90000ull
#define RKG_DISP_VOP2_LEN                 0x4200u          // 自映射的长度
#define RKG_DISP_VOP2_CFG_DONE            0x000u           // RK3568_REG_CFG_DONE
// CFG_DONE 的 bit15 sw_global_regdone_en（"Global regdone enable"），[31:16] 是 [15:0] 的写掩码
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4281-4300]。它不是提交位：只有它为 1 时各口的提交位才把影子寄存器
// 装进生效寄存器。AXI 复位把它清成 0（开发板实测：复位前读回 0x00008006，复位后 0x00000000），瑞芯微内核在复位之后的
// 下一次启用里由 vop2_initial 重新置 1 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5572]。bit15 受不受写掩码
// 约束，TRM 与参考不一致：TRM 写 [31:16] 管 [15:0]；参考对 RK3588 按不带掩码的写法置它（rockchip_vop2_reg.c:6867 的
// VOP_REG），对 RK3528 带掩码（同文件 :6405 的 VOP_REG_MASK）。下面的提交值与参考相同，带 bit15 而不带它的写掩码位
// （RK3568_VOP2_GLB_CFG_DONE_EN | BIT(vp) | BIT(vp) << 16，rockchip_drm_vop2.c:2264），按 TRM 的规则这样写不改 bit15。
// 所以复位后的恢复单独写一笔"bit15 加写掩码位"（RKG_DISP_VOP2_CFG_DONE_GLB_EN_SET），按两种规则都能置上，并读回核对。
#define RKG_DISP_VOP2_CFG_DONE_GLB_EN     0x00008000u      // bit15 sw_global_regdone_en
#define RKG_DISP_VOP2_CFG_DONE_GLB_EN_SET 0x80008000u      // bit15 与它的写掩码位 bit31；不带任何提交位
#define RKG_DISP_VOP2_ESMART0_CTRL        0x1810u          // RK3568_ESMART0_REGION0_CTRL
#define RKG_DISP_VOP2_ESMART0_YRGB_MST    0x1814u          // RK3568_ESMART0_REGION0_YRGB_MST
#define RKG_DISP_VOP2_ESMART0_VIR         0x181Cu          // RK3568_ESMART0_REGION0_VIR
#define RKG_DISP_VOP2_ESMART2_WIN_OFFSET  0x400u           // Vop2Dxe.c:329 Esmart2 .RegOffset

// 两个口的图层基址偏移：端口 0 = ESMART2（0x1814 + 0x400），端口 1 = ESMART0。
#define RKG_DISP_MST_OFF_PORT0            (RKG_DISP_VOP2_ESMART0_YRGB_MST + RKG_DISP_VOP2_ESMART2_WIN_OFFSET)
#define RKG_DISP_MST_OFF_PORT1            RKG_DISP_VOP2_ESMART0_YRGB_MST

// CFG_DONE 提交值 = CFG_DONE_EN | BIT(CrtcID) | (BIT(CrtcID) << 16)。
// 端口 0（VP2）CrtcID = 2；端口 1（VP1）CrtcID = 1（archive/display/vop2.h:79-88）。
// 目标 2（DP）用 VP0，CrtcID = 0：bit15 使能与 bit0 | bit16 的提交位。
#define RKG_DISP_CFG_DONE_VP2             0x00048004u
#define RKG_DISP_CFG_DONE_VP1             0x00028002u
#define RKG_DISP_CFG_DONE_VP0             0x00018001u
#define RKG_DISP_VOP2_CFG_DONE_VP0_BIT    0x00000001u      // CFG_DONE 里 VP0 的提交位，等它自清

// 视频端口号：RKG_DISP_PORT_HW.Vp。两个口的寄存器偏移都按它推导。
#define RKG_DISP_VP0                      0u
#define RKG_DISP_VP1                      1u
#define RKG_DISP_VP2                      2u
#define RKG_DISP_VP3                      3u

// VP 块基址：VP0 0xC00，每级 +0x100（archive/display/vop2.c:388、archive/display/start.c:68）。
#define RKG_DISP_VOP2_VP_BASE(Vp)         (0x0C00u + ((Vp) * 0x100u))
#define RKG_DISP_VOP2_VP_DSP_CTRL(Vp)     (RKG_DISP_VOP2_VP_BASE(Vp) + 0x00u)
#define RKG_DISP_VOP2_VP_STANDBY           0x80000000u      // DSP_CTRL bit31（archive/display/start.c:69）
// DSP_CTRL bit15：输出转 YUV（POST_DSP_OUT_R2Y）。合成好的 RGB 由本 VP 转成 YUV 后送给接口。
#define RKG_DISP_VOP2_VP_DSP_CTRL_R2Y      0x00008000u
// DSP_CTRL bit9 / bit10：RB 交换与 RG 交换。RK3588 的 YCbCr 4:4:4 输出要把这两位都置上
// （主线 rockchip_drm_vop2.c 的 vop2_output_uv_swap / vop2_output_rg_swap，EDK2 Vop2Dxe 相同）。
#define RKG_DISP_VOP2_VP_DSP_CTRL_RB_SWAP  0x00000200u
#define RKG_DISP_VOP2_VP_DSP_CTRL_RG_SWAP  0x00000400u
// DSP_CTRL [3:0] OUT_MODE：0xF = AAAA（RGB 与 YCbCr 4:4:4 的 30 位输出）、9 = YUV422（每拍两个像素的 16 位输出）、
// 0xE = YUV420（每拍两个像素、每两个像素共用一组色度）。0xE 与 EDK2 的 ROCKCHIP_OUT_MODE_YUV420 = 14 同值。
#define RKG_DISP_VOP2_VP_DSP_CTRL_OUT_MASK 0x0000000Fu
#define RKG_DISP_VOP2_VP_DSP_CTRL_OUT_AAAA 0x0000000Fu
#define RKG_DISP_VOP2_VP_DSP_CTRL_OUT_422  0x00000009u
#define RKG_DISP_VOP2_VP_DSP_CTRL_OUT_420  0x0000000Eu
// DP 的 4:2:2 走 S888_DUMMY（12、0xC），不是 HDMI 的 YUV422（9）：dw_dp-rockchip.c 把 YUYV8_1X16/
// YUYV10_1X20 映到 ROCKCHIP_OUT_MODE_S888_DUMMY [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/
// dw_dp-rockchip.c:32-68；ext-src/linux-dp-helper-sdp/drivers/gpu/drm/rockchip/rockchip_drm_drv.h]。
#define RKG_DISP_VOP2_VP_DSP_CTRL_OUT_DP422 0x0000000Cu
#define RKG_DISP_VOP2_VP_DSP_BG(Vp)       (RKG_DISP_VOP2_VP_BASE(Vp) + 0x2Cu)   // 背景色
// 背景色。TRM 的 VOP2_POST0_DSP_BG 字段是 bit31 bg_display_en、[29:20] 红、[19:10] 蓝、[9:0] 绿
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13219-13240]；下面的 YUV 黑因此是红 0x200、蓝 0x040、绿 0x200、
// bg_display_en 0，即 EDK2 Vop2Dxe 在 YUV 输出时写的背景值（两个 HDMI 口一直用它，目标 2 同值，值不改）
// [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:2810-2816]。
#define RKG_DISP_VOP2_VP_DSP_BG_YUV_BLACK  0x20010200u

// OVL_CTRL（0x600）：bit(VP 号) 表示该 VP 的合成在 YUV 下进行。读改写本 VP 那一位。
#define RKG_DISP_VOP2_OVL_CTRL             0x600u
#define RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(Vp) (1u << (Vp))
// OVL_CTRL [31:30] LAYERSEL_REGDONE_SEL：OVL_LAYER_SEL 与 OVL_PORT_SEL 由所有 VP 共用，随这里选定的那个 VP 的帧同步
// 生效；bit28 LAYERSEL_REGDONE_IMD 置 1 时立即生效。改层序或 port mux 时清 bit28、[31:30] 写本 VP
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2152-2154、2295-2309]
// [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6874-6875]。
#define RKG_DISP_VOP2_OVL_CTRL_REGDONE_SEL_SHIFT 30u
#define RKG_DISP_VOP2_OVL_CTRL_REGDONE_SEL_MASK  0xC0000000u
#define RKG_DISP_VOP2_OVL_CTRL_REGDONE_IMD       0x10000000u

// VP 时序：DSP_VTOTAL_VS_END 在 VP 基址 + 0x50（archive/display/vop2.c:399 的 VP1 0xD50 = 0xD00 + 0x50）。
// 高 16 位是一帧的总行数，低 16 位是场同步结束行（archive/display/vop2.c:413 的 0x04650005 = 1125|5 是 1080p60）。
// 写点有两个，都在写整字：模式设置的时序写组（dispout_calc.c 的 RkgDispCalcVpTiming 排表，不写 bit15，下一帧起点
// 生效）与扫描期间唯一的一笔 RkgDispVrrWriteVtotal（dispout_vrr.c，在中断同步里调，写值带 bit15 立即生效）。
// 扫描行估算只读高 16 位取总行数：第一个口扫的是固件设的时序，提交模式只记了有效高。
// VP2 的这个偏移是 0xE50，与 archive/display/test/hdptx_test.c 的假寄存器一致；同组另四个偏移见文末"VP 块内的
// 时序寄存器偏移"一节。
#define RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp)  (RKG_DISP_VOP2_VP_BASE(Vp) + 0x50u)
#define RKG_DISP_VOP2_VP_VTOTAL_SHIFT       16u
#define RKG_DISP_VOP2_VP_VS_END_MASK        0x00001FFFu
// bit15 sw_dsp_vtotal_imd：1 = 写下去的 dsp_vtotal 立即生效（0 = 下一帧起点生效）。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13310-13330；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1286]
#define RKG_DISP_VOP2_VP_VTOTAL_IMD         0x00008000u

// SYS_CTRL_STATUS0～3 在 SYS_CTRL 块的 0x060 起、每口隔 4 字节；[28:16] 是 dsp_vcnt<n>，正在扫的那一行的计数
// （0～VTOTAL - 1）。开发板实测可读：VP1 连读 20 次的 [28:16] 在 0x0031～0x0449 之间变化。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6063-6182]
#define RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)   (0x060u + (4u * (Vp)))
#define RKG_DISP_VOP2_VCNT_SHIFT            16u
#define RKG_DISP_VOP2_VCNT_MASK             0x1FFFu

// ---- 写回通道（SYS_CTRL 块） -----------------------------------------------------------------------------------------
// 写回把一个视频端口混合后的画面经 AXI 写进内存。寄存器都在 SYS_CTRL 块：
//   `WB_CTRL0` 0x040、`WB_XSPD_FACTOR` 0x044、`WB_YRGB_MST` 0x048、`WB_CBR_MST` 0x04C；
//   写回选哪个端口是 `LUT_PORT_SEL`（0x058）的 [9:8]（`wb_port_sel`）。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5791-5924（SYS_CTRL_WB_CTRL0 至 SYS_CTRL_WB_CBR_MST）、
//  :5959-6014（SYS_CTRL_LUT_PORT_SEL）；ext-src/rockchip-kernel-vop2/rockchip_vop_reg.h（偏移宏）]
#define RKG_DISP_VOP2_WB_CTRL0             0x040u
#define RKG_DISP_VOP2_WB_XSPD_FACTOR       0x044u
#define RKG_DISP_VOP2_WB_YRGB_MST          0x048u
#define RKG_DISP_VOP2_WB_CBR_MST           0x04Cu
// WB_CTRL0 的复位值只有两个 AXI id：wb_yrgb_id = 0xD（bit22:19）、wb_uv_id = 0xE（bit30:27），其余位为 0。
// 厂商内核开机准备时也写这两个 id（`rockchip_drm_vop2.c:5512-5516`），所以本驱动的写值以复位值为底。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5798-5858、2183-2197]
#define RKG_DISP_VOP2_WB_CTRL0_AXI_IDS     0x70680000u
#define RKG_DISP_VOP2_WB_CTRL0_EN          0x00000001u      // bit0 wb_en
#define RKG_DISP_VOP2_WB_CTRL0_FMT_MASK    0x0000000Eu      // bit3:1 wb_fmt
#define RKG_DISP_VOP2_WB_CTRL0_FMT_ARGB888 0x00000000u      // 3'b000：ARGB888
#define RKG_DISP_VOP2_WB_CTRL0_DITHER      0x00000010u      // bit4 wb_dither_en（只在 RGB565 时有效）
#define RKG_DISP_VOP2_WB_CTRL0_R2Y         0x00000020u      // bit5 wb_rgb2yuv_en
#define RKG_DISP_VOP2_WB_CTRL0_XSCALE      0x00000080u      // bit7 wb_xpsd_bil_en，极性见 dispout_wb.h
#define RKG_DISP_VOP2_WB_CTRL0_YTHROW_EN   0x00000100u      // bit8 wb_ythrow_en
#define RKG_DISP_VOP2_WB_CTRL0_YTHROW_MODE 0x00000200u      // bit9 wb_ythrow_mode：0 丢奇数行、1 丢偶数行
// WB_XSPD_FACTOR：bit29:16 是 x 方向双线性缩小的因子（TRM 原文 Factor = (src_width/dst_width) * 2^12），
// bit9:0 是写回 FIFO 的门槛（wb_width * fmt_byte / 16，ARGB888 一像素 4 字节）。厂商内核的 fifo_depth 是
// 1920 * 4 / 16 = 480，阈值超过它时按 480 写。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5860-5900；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1158-1180]
#define RKG_DISP_VOP2_WB_FACTOR_SHIFT      16u
#define RKG_DISP_VOP2_WB_FACTOR_MASK       0x3FFF0000u
#define RKG_DISP_VOP2_WB_FIFO_MASK         0x000003FFu
#define RKG_DISP_VOP2_WB_FIFO_MAX          480u

// LUT_PORT_SEL 的 [9:8] 选写回取哪个视频端口（2'b00 VP0、2'b01 VP1、2'b10 VP2、2'b11 VP3）。同一寄存器的
// bit31 是第一个口 VP2 的像素时钟源、[13:12] 是 Gamma 选口，写回只改 [9:8]，其余位读改写保留。
#define RKG_DISP_VOP2_LUT_PORT_SEL_WB_SHIFT 8u
#define RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK  0x00000300u

// 写回寄存器在影子里，读回的是生效值。CFG_DONE 的 bit14 `reg_load_wb_en`（bit30 是它的写掩码）按 TRM 把写回的影子装进
// 生效寄存器，下一个帧开始生效。下面的 0x4000C000 是 bit15 | bit14 | bit30，不含任何视频端口的提交位，与厂商
// vop2_wb_cfg_done 同值；厂商只在两处用它：开机写两个 AXI id 之后，以及帧开始里关写回（vop2_wb_disable）。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4281-4304；ext-src/rockchip-kernel-vop2/rockchip_vop_reg.h（两个位值）；
//  ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:2272-2290、5512-5516、17248-17256]
#define RKG_DISP_VOP2_CFG_DONE_WB          0x4000C000u
// 只写 0x4000C000 时，开发板上只有 WB_CTRL0 的 bit0 生效：逐步回读里 WB_CTRL0 在使能生效的那一帧由
// 0x68600000 变 0x68600001、关闭那一帧变回，其余位（AXI id、bit7）与 WB_YRGB_MST、WB_CBR_MST 每一步都停在上电值
// （0x68600000/0/0）。读回的是生效值：iova 0 的写缺页 STATUS 0x0000032b 解出 bus_id 0x0c，正是读回值的 wb_yrgb_id 字段
// （[22:19] = 0xC），而驱动写的是 0xD。
// 厂商在 RK3588 上打开写回不靠 bit14：vop2_crtc_atomic_flush 里 vop2_wb_commit 写完写回寄存器（含 enable = 1），紧接着
// vop2_cfg_done 写的是写回所选视频端口自己的提交值 GLB_CFG_DONE_EN | BIT(vp) | BIT(vp) << 16（rk3588_vop2_cfg_done 的
// 常规分支）；保留面模式不写端口位，改写 bit14 加该口的 sys 提交位 BIT(4 + vp)（同函数的保留面分支）。所以写回的地址、格式与
// 因子随"本口提交"装载；本驱动的预装填与打开改用 bit14 加本口提交位（RkgDispCalcWbCommit），关闭照厂商只写 0x4000C000。
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16629-16631（wb_commit 之后 cfg_done）、2241-2270
//  （rk3588_vop2_cfg_done 两个分支）、4793-4851（vop2_wb_commit 的写序）；rockchip_vop2_reg.c:2909-2911（VP2 的
//  cfg_done bit2、sys_cfg_done bit6）；TRM part2-ch07-vop.txt:4313-4404（bit7:4 reg_load_sys3..0_en、bit3:0 各口）]
#define RKG_DISP_VOP2_CFG_DONE_PORT(Vp)    ((1u << (Vp)) | (1u << ((Vp) + 16u)))         // 本口提交位与写掩码位
#define RKG_DISP_VOP2_CFG_DONE_SYS(Vp)     ((1u << ((Vp) + 4u)) | (1u << ((Vp) + 20u)))  // 本口 sys 提交位与写掩码位
// 写回空闲时它的 aclk 可能被自动门控：SYS_CTRL_AUTO_GATING_CTRL_IMD（0x008，立即生效）复位值 0x9FFF7DFF，bit31 auto_gating_en
// 与 bit11 wb_aclk_gating_en 都是 1；EDK2 的 Vop2Dxe 只定义这个寄存器、不写它，本驱动此前也不写。厂商内核在 vop2_initial
// 里把 bit31 清 0；RK3576 的单帧写回还另清 bit11。本驱动在一次取帧期间把这两位清 0，取帧结束（写回关闭生效）之后把两位
// 写回原值，其余位不动。开发板实测：0x008 读回 0xffffffff、清两位后 0x7ffff7ff，只写 0x4000C000 时两个地址
// 一个帧开始之后仍读 0——门控不是装不上的原因，这两位照厂商保留。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4421-4530（位表）、2145（复位值）；
//  ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5574-5577、4826-4843；
//  ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6870（RK3588 的 auto_gating_en）、1243（RK3576 写回的 bit11）]
#define RKG_DISP_VOP2_AUTO_GATING_CTRL     0x008u
#define RKG_DISP_VOP2_AUTO_GATING_EN       0x80000000u      // bit31 auto_gating_en（总开关）
#define RKG_DISP_VOP2_AUTO_GATING_WB_ACLK  0x00000800u      // bit11 wb_aclk_gating_en

// 写回 DMA 完成的使能位：`VAR_FREQ_CTRL`（0x038）bit3 `wb_dma_finish_and_en`。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5730-5760；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6873]
#define RKG_DISP_VOP2_VAR_FREQ_CTRL        0x038u
#define RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH 0x00000008u

// 写回装不上时的诊断读数（只读）：SYS_CTRL_POWER_CTRL（0x034，窗口子电源域）与 PMU 的子模块存储器电源。写回 FIFO 的存储器
//   单独一条电源链（MID_VOPWB），由 PMU_SUBMEM_PWR_GATE_SFTCON2 的 bit6 vopwb_mem_dwn_sftena 关、PMU_SUBMEM_PWR_GATE_STS
//   的 bit26 vopwb_mem_dwn_stat 报状态（1 = 已断电）。TRM 的 PMU 偏移 0x81B8/0x81BC 落在驱动的 PMU1 窗口（0xFD8D8000 起，
//   rk3588gpu.h 的 Dev->Pmu）里的 0x1B8/0x1BC。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:732-756、5354-5581；part1-ch07-pmu.txt:521-525、11742-11860]
#define RKG_DISP_VOP2_POWER_CTRL           0x034u
#define RKG_DISP_PMU1_SUBMEM_SFTCON2       0x1B8u
#define RKG_DISP_PMU1_SUBMEM_STS           0x1BCu
#define RKG_DISP_PMU1_SUBMEM_SFTCON2_VOPWB 0x00000040u      // bit6 vopwb_mem_dwn_sftena
#define RKG_DISP_PMU1_SUBMEM_STS_VOPWB     0x04000000u      // bit26 vopwb_mem_dwn_stat

// 系统中断 0 的写回三位：bit5 写回 DMA 完成、bit4 写回 YRGB FIFO 满、bit3 写回 UV FIFO 满。CLR（0x084）与
// RAW_STATUS（0x08C）同一位号，高 16 位是写掩码。
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6342-6370、6403-6430]
#define RKG_DISP_VOP2_INTR_CLR0            0x084u
#define RKG_DISP_VOP2_INTR_RAW_STATUS0     0x08Cu
#define RKG_DISP_VOP2_WB_INTR_DMA_FINISH   0x00000020u      // bit5
#define RKG_DISP_VOP2_WB_INTR_YRGB_FIFO_FULL 0x00000010u    // bit4
#define RKG_DISP_VOP2_WB_INTR_UV_FIFO_FULL 0x00000008u      // bit3

// 帧长引擎的端口号就是目标号：0 = 第一个 HDMI 口 = VP2、1 = 第二个 HDMI 口 = VP1、2 = DP 目标 = VP0。
// 引擎的状态按目标号索引（dispout.h 的 RKG_DISP.Vrr），寄存器一律经本式取 VP 号；越界的号在引擎入口拒掉。
#define RKG_DISP_VRR_TARGET_VP(Target) \
  (((Target) == 0u) ? RKG_DISP_VP2 : (((Target) == 1u) ? RKG_DISP_VP1 : RKG_DISP_VP0))

// ---- VP 中断：每个 VP 一组，步长 0x10 -----------------------------------------------------------------------------
#define RKG_DISP_VOP2_VP_INT_EN(Vp)        (0x0A0u + ((Vp) * 0x10u))
#define RKG_DISP_VOP2_VP_INT_CLR(Vp)       (RKG_DISP_VOP2_VP_INT_EN(Vp) + 0x04u)
#define RKG_DISP_VOP2_VP_INT_STATUS(Vp)    (RKG_DISP_VOP2_VP_INT_EN(Vp) + 0x08u)
#define RKG_DISP_VOP2_VP_INT_RAW(Vp)       (RKG_DISP_VOP2_VP_INT_EN(Vp) + 0x0Cu)

#define RKG_DISP_VOP2_INT_FS               0x00000001u      // 帧开始
#define RKG_DISP_VOP2_INT_LINE_FLAG0       0x00000004u      // 行标志 0
#define RKG_DISP_VOP2_INT_LINE_FLAG1       0x00000008u      // 行标志 1
#define RKG_DISP_VOP2_INT_POST_BUF_EMPTY   0x00000010u      // 后处理缓冲空
#define RKG_DISP_VOP2_INT_FS_FIELD         0x00000020u      // 帧开始（场）——Linux 用它报 vblank
#define RKG_DISP_VOP2_INT_DSP_HOLD_VALID   0x00000040u      // 待机完成

// 中断寄存器的写编码：高 16 位是写使能，低 16 位是数据。清源和使能都写 (bits << 16) | bits；
// 屏蔽只写 bits << 16。主机单测按这两条核对编码。
#define RKG_DISP_VOP2_INT_ENABLE(Bits)     ((((uint32_t)(Bits)) << 16) | ((uint32_t)(Bits) & 0xFFFFu))
#define RKG_DISP_VOP2_INT_CLEAR(Bits)      ((((uint32_t)(Bits)) << 16) | ((uint32_t)(Bits) & 0xFFFFu))
#define RKG_DISP_VOP2_INT_MASK(Bits)       (((uint32_t)(Bits)) << 16)

// ---- 系统中断（SYS0、SYS1）：总线错误等全局中断，每组 EN/CLR/STATUS，步长 0x10 -----------------------------------
// 偏移 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop_reg.h]。与 VP 中断共用一根中断线，写编码与 VP 中断
// 相同（高半字写使能）。初始化与恢复重设时整组屏蔽、读清，再照参考只开总线错误位；ISR 读清两组状态并计数
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:927-934、2429-2439]。
#define RKG_DISP_VOP2_SYS_INT_EN(n)        (0x080u + ((n) * 0x10u))
#define RKG_DISP_VOP2_SYS_INT_CLR(n)       (RKG_DISP_VOP2_SYS_INT_EN(n) + 0x04u)
#define RKG_DISP_VOP2_SYS_INT_STATUS(n)    (RKG_DISP_VOP2_SYS_INT_EN(n) + 0x08u)
#define RKG_DISP_VOP2_SYS_INT_COUNT        2u                // SYS0、SYS1
#define RKG_DISP_VOP2_SYS_INT_ALL          0x0000FFFFu      // 屏蔽时覆盖的数据位：低半字全部
// BUS_ERRPR：AXI 总线错误。位号取厂商表 rk3568_vop_axi_intrs 的第 1 项，RK3588 的 rk3588_vop 用的就是这张表
// [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:736-743、7495、7509]。
#define RKG_DISP_VOP2_SYS_INT_BUS_ERR      0x00000002u

// IrqEnable 镜像的附加位：第二个口按自己的时序在跑，VP1 的 FS_FIELD 该开。镜像里与 FS_FIELD
// 同值的那一位是 CRTC_VSYNC 的全局开关；本位只在镜像里用，不写进 INT_EN。放在这里是因为初始化的纯函数要用。
#define RKG_DISP_IRQ_PORT1                 0x00000040u

// 镜像的值变化时一个口的 INT_EN 怎么写（RkgDispCalcIrqPortAct）。
#define RKG_DISP_IRQ_ACT_MASK              0u               // 新值不开：写屏蔽值
#define RKG_DISP_IRQ_ACT_KEEP              1u               // 前后都开：不写
#define RKG_DISP_IRQ_ACT_OPEN              2u               // 由关变开：先清 FS_FIELD 的 pending，再写使能值

// 写不写 VP 中断寄存器的判定结果（RkgDispCalcIrqSetup）。设备启动时的初始化与恢复接管时的重设用同一个判定。
#define RKG_DISP_IRQ_SETUP_NONE            0u               // 没有显示上下文：不访问寄存器，不记日志
#define RKG_DISP_IRQ_SETUP_NOT_MAPPED      1u               // 有上下文但 VOP2 没有映射：不访问寄存器，记一行原因
#define RKG_DISP_IRQ_SETUP_WRITE           2u               // 屏蔽、清 pending，再按各自的规则使能

// ---- 端口的物理窗口 ------------------------------------------------------------------------------------------------
#define RKG_DISP_HDMI_WIN_LEN             0x20000u         // HDMI0/HDMI1 各 128 KiB
#define RKG_DISP_PHY_WIN_LEN              0x10000u         // PHY1 64 KiB
#define RKG_DISP_GRF_WIN_LEN              0x1000u          // VO0_GRF/VO1_GRF/HDPTX GRF 各一页
#define RKG_DISP_PMU1CRU_PHYS             0xFD7F0000ull    // PHY 复位所在（archive/display/hdptx.c:57）
#define RKG_DISP_PMU1CRU_LEN              0x2000u

// ---- Gamma 查找表窗口 -------------------------------------------------------------------------------------
// 每个视频端口一张 1024 项的查找表，32 位一项：R 在 [9:0]、G 在 [19:10]、B 在 [29:20]。表在独立的 AHB 窗口
// 0xFDD95000/0x1000；写哪个 VP 的表由 VOP2 主窗的 LUT_PORT_SEL（0x058）[13:12] 选，同一寄存器的其它位读改写保留。
// 开表是 DSP_CTRL（VP 基址 + 0x00）的 bit28，bit22 是 RK3588 不关表换表的更新位。
// [网页: 主线 rockchip_vop2_reg.c（gamma_lut_len = 1024）、rockchip_drm_vop2.c（vop2_crtc_write_gamma_lut、
//  vop2_crtc_atomic_set_gamma_seamless）、rockchip_drm_vop2.h（GAMMA_AHB_WRITE_SEL、DSP_LUT_EN、GAMMA_UPDATE_EN）]
// [参考: ref/linux/dts/rk3588-base.dtsi:1633-1634]
#define RKG_DISP_GAMMA_LUT_PHYS            0xFDD95000ull
#define RKG_DISP_GAMMA_LUT_LEN             0x1000u          // 1024 项 × 4 字节
#define RKG_DISP_GAMMA_LUT_ENTRIES         1024u
#define RKG_DISP_GAMMA_LUT_R_SHIFT         0u
#define RKG_DISP_GAMMA_LUT_R_MASK          0x000003FFu
#define RKG_DISP_GAMMA_LUT_G_SHIFT         10u
#define RKG_DISP_GAMMA_LUT_G_MASK          0x000FFC00u
#define RKG_DISP_GAMMA_LUT_B_SHIFT         20u
#define RKG_DISP_GAMMA_LUT_B_MASK          0x3FF00000u
#define RKG_DISP_VOP2_LUT_PORT_SEL         0x058u
#define RKG_DISP_VOP2_LUT_PORT_SEL_SHIFT   12u
#define RKG_DISP_VOP2_LUT_PORT_SEL_MASK    0x00003000u
#define RKG_DISP_VOP2_VP_DSP_LUT_EN        0x10000000u      // DSP_CTRL bit28：开表
#define RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE  0x00400000u      // DSP_CTRL bit22：不关表换表

// 装表计划（纯函数 RkgDispCalcGammaPlan 的输出）。选端口只改 LUT_PORT_SEL 的 [13:12]，
// 其它位读改写保留；DSP_CTRL 只动 bit28 与 bit22，所以计划把两位分开给出。
typedef struct _RKG_DISP_GAMMA_PLAN {
  uint32_t Vp;              // 目标视频端口号（第二个口 = VP1，第一个口 = VP2）
  uint32_t LutPortSel;      // LUT_PORT_SEL [13:12] 要写的值（VP 号，未移位）
  uint32_t LutPortSelMask;  // LUT_PORT_SEL 的 [13:12] 掩码；读改写时只清这一位段
  uint32_t DspCtrlEn;       // DSP_CTRL 的开表位（bit28）
  uint32_t DspCtrlUpdate;   // DSP_CTRL 的换表位（bit22）
} RKG_DISP_GAMMA_PLAN, *PRKG_DISP_GAMMA_PLAN;

// CFG_DONE 后同时核对颜色位和其它位。bit22 可以自清，bit28 必须留下；执行层和主机测试共用这份判定。
#define RKG_DISP_GAMMA_DSP_CHECK_OK              0u
#define RKG_DISP_GAMMA_DSP_CHECK_OTHER_CHANGED   0x01u
#define RKG_DISP_GAMMA_DSP_CHECK_ENABLE_MISSING  0x02u
static __inline uint32_t
RkgDispCalcGammaDspCheck (uint32_t Before, uint32_t Readback)
{
  uint32_t Check = RKG_DISP_GAMMA_DSP_CHECK_OK;
  uint32_t Keep = ~(RKG_DISP_VOP2_VP_DSP_LUT_EN | RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE);

  if ((Before & Keep) != (Readback & Keep)) {
    Check |= RKG_DISP_GAMMA_DSP_CHECK_OTHER_CHANGED;
  }
  if ((Readback & RKG_DISP_VOP2_VP_DSP_LUT_EN) == 0) {
    Check |= RKG_DISP_GAMMA_DSP_CHECK_ENABLE_MISSING;
  }
  return Check;
}

// 装表提交之后的处置（执行层与主机测试共用）。Committed = 本口 CFG_DONE 在预算内自清；Before = 装表第一笔之前
// DSP_CTRL 的读数，也是两笔影子写入的底；Readback = 提交之后的读回。判序固定：先看提交。
// - 没自清（TIMEOUT）：影子里的两笔还挂着，读回是旧生效值，不能拿来核对，也不能整字写回。
// - 已提交但读回不合格（READBACK，RkgDispCalcGammaDspCheck 不回 OK）。
// - 其余 OK。
// 超时按 *Restore = 写前值清 bit22、bit28 按写前值：表本来开着就继续开，换表没有生效，正在用的旧表不受影响。
// 读回不合格按 *Restore = 写前值清 bit28 与 bit22：硬件已按新表生效而状态不明，关表。两者都再写本口 CFG_DONE。
#define RKG_DISP_GAMMA_COMMIT_OK        0u
#define RKG_DISP_GAMMA_COMMIT_TIMEOUT   1u
#define RKG_DISP_GAMMA_COMMIT_READBACK  2u
static __inline uint32_t
RkgDispCalcGammaCommit (uint32_t Committed, uint32_t Before, uint32_t Readback, uint32_t *Restore)
{
  if (Restore != 0) {
    *Restore = (Committed == 0u)
                   ? (Before & ~RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE)
                   : (Before & ~(RKG_DISP_VOP2_VP_DSP_LUT_EN | RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE));
  }
  if (Committed == 0u) {
    return RKG_DISP_GAMMA_COMMIT_TIMEOUT;
  }
  if (RkgDispCalcGammaDspCheck(Before, Readback) != RKG_DISP_GAMMA_DSP_CHECK_OK) {
    return RKG_DISP_GAMMA_COMMIT_READBACK;
  }
  return RKG_DISP_GAMMA_COMMIT_OK;
}

// 执行层与主机测试共用失败日志格式，三个 DSP_CTRL 值依次是写前、实际第二笔写入、提交后读回。
#define RKG_DISP_GAMMA_ENABLE_FAIL_LOG                                                        \
  "gamma enable readback failed on port %lu (vp%lu): dsp_ctrl before 0x%08x, wrote 0x%08x, " \
  "readback 0x%08x; bit28 is 0, install failed"

// 计划结果。0 = 可以装；其余是拒绝原因，执行层按它写日志、不写寄存器。
#define RKG_DISP_GAMMA_OK                  0u   // 有装表计划
#define RKG_DISP_GAMMA_BAD_PORT            1u   // 端口号越界（>= RKG_DISP_PORT_COUNT）
#define RKG_DISP_GAMMA_PORT_OFF            2u   // 端口不可用（PortMask 不含它）
#define RKG_DISP_GAMMA_STANDBY             3u   // 口不在出帧（VP 待机或没有像素时钟），写不进表
#define RKG_DISP_GAMMA_BAD_ARG             4u   // 输出指针为空

// 执行层的结果码（装表、关表都记最后一次结果）。0 只用于"装表成功"；关表成功记 RKG_DISP_GAMMA_OFF_OK。
#define RKG_DISP_GAMMA_OFF_OK              5u   // 关表完成（或本来就没开）
#define RKG_DISP_GAMMA_SWITCH_OFF          6u   // Parameters\GammaLut = 0：不装表
#define RKG_DISP_GAMMA_NO_WINDOW           7u   // Gamma 窗口没映射（映射失败或没建显示上下文）
#define RKG_DISP_GAMMA_BAD_ENTRIES         8u   // 项数不是 1024 或表指针为空
#define RKG_DISP_GAMMA_CFG_TIMEOUT         9u   // 写完表后 CFG_DONE 没在预算内自清
#define RKG_DISP_GAMMA_DSP_READBACK       10u   // CFG_DONE 后 DSP_CTRL 不符：其它位变化或 bit28 没留下
#define RKG_DISP_GAMMA_BAD_EVENT          11u   // 事件号越界（时机判定）
#define RKG_DISP_GAMMA_ENABLE_FAIL        12u   // 内部失败原因：bit28 没留下；GammaPortLast 仍记 DSP_READBACK
#define RKG_DISP_GAMMA_REASONS            13u

// 装表与关表的时机。纯函数 RkgDispCalcGammaEvent 收（事件，端口，端口状态），给出四种处置之一：
// 重装、关表、不动、延后。延后 = 这一刻写不进去（目标口待机），记下一次重装请求，等这个口点亮时再装。
// 依据：docs/display/color/gamma-lut/design.md（VP2 的表要重装、关表只清 bit28）、docs/display/scanout/cursor/README.md
// （整组写回之后的那一步）、docs/display/hdmi/port0-mode-switch/design.md（快照与写回、停止设备的先后）。
#define RKG_DISP_GAMMA_EV_PORT1_LIT       0u   // 第二个口点亮
#define RKG_DISP_GAMMA_EV_MODESET_OK      1u   // 换模式成功（两个口都发）
#define RKG_DISP_GAMMA_EV_MODESET_FAIL    2u   // 换模式失败，按快照写回之后（只写第一个口）
#define RKG_DISP_GAMMA_EV_RESTORE_RETRY   3u   // 10 秒重写回之后（只写第一个口）
#define RKG_DISP_GAMMA_EV_POWER_ON        4u   // 显示器电源恢复之后
#define RKG_DISP_GAMMA_EV_STOP            5u   // 停止设备：交回固件之前关两个口的表
#define RKG_DISP_GAMMA_EV_PORT1_OFF       6u   // 第二个口关输出（VP1 进待机之前）
#define RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED 7u // 10 秒重写回那一笔 CFG_DONE 没自清（只写第一个口）
#define RKG_DISP_GAMMA_EV_COUNT           8u

#define RKG_DISP_GAMMA_ACT_NONE           0u   // 不动
#define RKG_DISP_GAMMA_ACT_INSTALL        1u   // 重装（用这个口上一次装上的表）
#define RKG_DISP_GAMMA_ACT_OFF            2u   // 关表
#define RKG_DISP_GAMMA_ACT_DEFER          3u   // 延后（记一次重装请求，点亮时再做）

// Gamma 表的期望状态（纯函数 RkgDispCalcGammaWant）：每个口只由两项决定——系统给这个口的斜坡是否不是恒等表，
// 与这个口是否按有限范围输出。执行层只在一处（RkgDispColorApply）按它装表或关表。
#define RKG_DISP_GAMMA_WANT_OFF           0u   // 关表
#define RKG_DISP_GAMMA_WANT_USER          1u   // 装系统给的斜坡
#define RKG_DISP_GAMMA_WANT_IDENTITY      2u   // 装恒等表（有限范围输出时压到 64～940）

// 处置的原因：写日志用，同一原因只写第一次。行动类的原因说明这一次为什么装或关，不动作类的原因说明为什么不写。
#define RKG_DISP_GAMMA_WHY_NONE           0u   // 未定义
#define RKG_DISP_GAMMA_WHY_OTHER_PORT     1u   // 这个事件只写另一个口
#define RKG_DISP_GAMMA_WHY_NOT_USABLE     2u   // 端口不在 PortMask 里或 Gamma 窗口没映射
#define RKG_DISP_GAMMA_WHY_NO_TABLE       3u   // 这个口没有要装的表（没装过，也没有延后的请求）
#define RKG_DISP_GAMMA_WHY_ALREADY_OFF    4u   // 表本来就没开
#define RKG_DISP_GAMMA_WHY_STANDBY        5u   // 目标 VP 在待机，写不进去，延后
#define RKG_DISP_GAMMA_WHY_RESTORE        6u   // 整组写回按快照重写了 DSP_CTRL，bit28 已清，要装回去
#define RKG_DISP_GAMMA_WHY_LIT            7u   // 这个口点亮或刚换了模式，把在用的表装回去
#define RKG_DISP_GAMMA_WHY_PORT_OFF       8u   // 第二个口关输出：VP1 进待机之前关表，下次点亮再装
#define RKG_DISP_GAMMA_WHY_STOP           9u   // 停止设备：交回固件之前关表
#define RKG_DISP_GAMMA_WHY_UNCOMMITTED   10u   // 第一个口的写回没提交（CFG_DONE 没自清）：不写表，延后到下一次点亮或换模式
#define RKG_DISP_GAMMA_WHY_COUNT         11u

// 端口状态：On = 这个口的表开着（斜坡要求表参与输出），Installed = 装过表、缓存里有内容，Standby = 目标 VP
// 在待机（DSP_CTRL bit31），Usable = 端口在 PortMask 里且 Gamma 窗口已映射，
// Pending = 上一次延后留下的重装请求。
typedef struct _RKG_DISP_GAMMA_STATE {
  uint32_t On;
  uint32_t Installed;
  uint32_t Standby;
  uint32_t Usable;
  uint32_t Pending;
} RKG_DISP_GAMMA_STATE;

// 纯函数的输出。KeepWant = 1 表示关表之后仍然记着重装请求（复制模式进入、第二个口关输出：口还会点亮）；
// 0 表示关掉就完了（停止设备）。
typedef struct _RKG_DISP_GAMMA_DECISION {
  uint32_t Action;
  uint32_t Why;
  uint32_t KeepWant;
} RKG_DISP_GAMMA_DECISION;

// ---- _CRS 的内存资源 → 显示窗口 -------------------------------------------------------------------------------------
// 新表的 GPU0 _CRS 在 GPU 寄存器窗口（0xFB000000）之后依次给六块显示窗口：VOP2、HDMI0、HDMI1、PHY0、PHY1，
// 最后一块是 VOP2 Gamma 查找表。这里只做纯判定：device.c 把翻译后资源表里的每个描述符按原样传入
// （Type 用 CM_RESOURCE_TYPE 的值），判定六块显示窗口能否取自资源；6 块内存的表没有 Gamma 窗口，Gamma 按固定
// 地址自映射；旧表只有 1 块内存资源时返回 0，显示侧照旧按本文件的固定地址自映射。
#define RKG_DISP_RES_WIN_VOP2                 0u               // 顺序即 _CRS 里内存资源的顺序
#define RKG_DISP_RES_WIN_HDMI0                1u
#define RKG_DISP_RES_WIN_HDMI1                2u
#define RKG_DISP_RES_WIN_PHY0                 3u
#define RKG_DISP_RES_WIN_PHY1                 4u
#define RKG_DISP_RES_WIN_COUNT                5u               // 五块显示控制器窗口
#define RKG_DISP_RES_WIN_GAMMA                5u               // 第 6 块显示窗 = 第 7 块内存
#define RKG_DISP_RES_WIN_TOTAL                6u               // 含 Gamma 的显示窗口总数
#define RKG_DISP_RES_MEMORY               3u               // CmResourceTypeMemory [SDK: wdm.h（CM_RESOURCE_TYPE）]

typedef struct _RKG_DISP_RES {
  uint32_t Type;          // CM_RESOURCE_TYPE；只认 3 = 内存
  uint64_t Pa;            // Type = 3 时是该资源的基址
  uint32_t Len;           // Type = 3 时是该资源的长度
} RKG_DISP_RES, *PRKG_DISP_RES;

typedef struct _RKG_DISP_WIN_RES {
  uint32_t UseResource;   // 1 = 五块显示控制器窗口取自资源；0 = 用本文件的固定地址；Gamma 另看 GammaFromRes
  uint32_t GammaFromRes;  // 1 = 第 7 块内存给了 Gamma 窗口；0 = Gamma 按固定地址 0xFDD95000 自映射
  uint32_t MemCount;      // 第 1 块（GPU 寄存器）之后的内存资源个数
  uint32_t BadIndex;      // 第一个不合格的资源序号（1 起；多余的内存、非内存描述符都算）；0 = 没有
  uint32_t BadType;       // 该资源的类型（CM_RESOURCE_TYPE）
  uint32_t BadLen;        // 该资源的长度（不是内存时为 0）
  uint64_t Pa[RKG_DISP_RES_WIN_TOTAL];
  uint32_t Len[RKG_DISP_RES_WIN_TOTAL];
} RKG_DISP_WIN_RES, *PRKG_DISP_WIN_RES;

// 判定 _CRS 的资源表。返回 1 = 五块显示控制器窗口取自资源、已填进 Win；表带第 7 块时 Gamma 也取自资源
// （GammaFromRes = 1）；6 块内存时 GammaFromRes = 0，Gamma 走固定地址。返回 0 = 用固定地址，Win 里写出资源个数与
// 第一个不合格的资源，供调用者记一行日志。要求：第 1 个描述符是 GPU 内存；6 块或 7 块以上内存；前 6/7 个描述符
// 都是内存（新表的写法，中断排在内存之后）；内存多于 7 块时前 7 块仍然判定，第 8 块起不再判为不合格——那一段
// 是视频窗口的识别区，按基址查表（video_calc.h 的 RkgVidCalcWinFromRes）；每块窗口长度不小于驱动实际
// 映射的长度；第 7 块（Gamma）不小于 0x1000。个数或类型不符时不越界读。
static __inline uint32_t
RkgDispCalcWinFromRes (uint32_t Count, const RKG_DISP_RES *Res, RKG_DISP_WIN_RES *Win)
{
  static const uint32_t Need[RKG_DISP_RES_WIN_COUNT] = {
    RKG_DISP_VOP2_LEN, RKG_DISP_HDMI_WIN_LEN, RKG_DISP_HDMI_WIN_LEN, RKG_DISP_PHY_WIN_LEN, RKG_DISP_PHY_WIN_LEN
  };
  uint32_t I;
  uint32_t Mem = 0;

  Win->UseResource = 0;
  Win->GammaFromRes = 0;
  Win->MemCount = 0;
  Win->BadIndex = 0;
  Win->BadType = 0;
  Win->BadLen = 0;
  for (I = 0; I < RKG_DISP_RES_WIN_TOTAL; I++) {
    Win->Pa[I] = 0;
    Win->Len[I] = 0;
  }
  if (Res == 0 || Count == 0) {
    Win->BadIndex = 1;
    return 0;
  }
  if (Res[0].Type != RKG_DISP_RES_MEMORY) {
    Win->BadIndex = 1;
    Win->BadType = Res[0].Type;
    Win->BadLen = Res[0].Len;
    return 0;
  }
  for (I = 0; I < Count; I++) {
    if (Res[I].Type == RKG_DISP_RES_MEMORY) {
      Mem++;
    }
  }
  Win->MemCount = (Mem > 0) ? Mem - 1 : 0;
  if (Mem == 1) {
    return 0;                                  // 旧表：只有 GPU 寄存器窗口
  }
  if (Mem > 1 + RKG_DISP_RES_WIN_TOTAL) {
    // 内存块多于 7：第 8 块起是视频窗口的识别区（video_calc.h 的 RkgVidCalcWinFromRes），不判为不合格。
    // 把块数按 7 块的表处理，前 7 块照旧走下面的类型与长度判定；新旧表的中断都排在内存之后，不参与块数。
    Mem = 1 + RKG_DISP_RES_WIN_TOTAL;
  }
  if (Mem != 1 + RKG_DISP_RES_WIN_COUNT && Mem != 1 + RKG_DISP_RES_WIN_TOTAL) {
    // 个数不符：报第一个不是内存的描述符（新旧表的中断都排在内存之后）。
    for (I = 1; I < Count; I++) {
      if (Res[I].Type != RKG_DISP_RES_MEMORY) {
        Win->BadIndex = I + 1;
        Win->BadType = Res[I].Type;
        Win->BadLen = Res[I].Len;
        return 0;
      }
    }
    Win->BadIndex = Count + 1;                 // 内存块不够、后面也没有别的描述符
    Win->BadType = RKG_DISP_RES_MEMORY;
    return 0;
  }
  for (I = 0; I < RKG_DISP_RES_WIN_COUNT; I++) {
    const RKG_DISP_RES *R = &Res[I + 1];

    if (R->Type != RKG_DISP_RES_MEMORY) {      // 6 块内存但中间夹了别的类型
      Win->BadIndex = I + 2;
      Win->BadType = R->Type;
      Win->BadLen = R->Len;
      return 0;
    }
  }
  if (Mem == 1 + RKG_DISP_RES_WIN_TOTAL) {
    const RKG_DISP_RES *G = &Res[1 + RKG_DISP_RES_WIN_COUNT];

    if (G->Type != RKG_DISP_RES_MEMORY) {      // 7 块内存但 Gamma 不在 PHY1 之后
      Win->BadIndex = 2 + RKG_DISP_RES_WIN_COUNT;
      Win->BadType = G->Type;
      Win->BadLen = G->Len;
      return 0;
    }
  }
  for (I = 0; I < RKG_DISP_RES_WIN_COUNT; I++) {
    if (Res[I + 1].Len < Need[I]) {            // 长度不够：不按资源映射，免得访问越界
      Win->BadIndex = I + 2;
      Win->BadType = RKG_DISP_RES_MEMORY;
      Win->BadLen = Res[I + 1].Len;
      return 0;
    }
  }
  if (Mem == 1 + RKG_DISP_RES_WIN_TOTAL && Res[1 + RKG_DISP_RES_WIN_COUNT].Len < RKG_DISP_GAMMA_LUT_LEN) {
    Win->BadIndex = 2 + RKG_DISP_RES_WIN_COUNT;   // 第 7 块 Gamma 不到 0x1000：整表不按资源映射
    Win->BadType = RKG_DISP_RES_MEMORY;
    Win->BadLen = Res[1 + RKG_DISP_RES_WIN_COUNT].Len;
    return 0;
  }
  for (I = 0; I < RKG_DISP_RES_WIN_COUNT; I++) {
    Win->Pa[I] = Res[I + 1].Pa;
    Win->Len[I] = Res[I + 1].Len;
  }
  if (Mem == 1 + RKG_DISP_RES_WIN_TOTAL) {
    Win->Pa[RKG_DISP_RES_WIN_GAMMA] = Res[1 + RKG_DISP_RES_WIN_COUNT].Pa;
    Win->Len[RKG_DISP_RES_WIN_GAMMA] = Res[1 + RKG_DISP_RES_WIN_COUNT].Len;
    Win->GammaFromRes = 1;
  }
  Win->UseResource = 1;
  return 1;
}

// ---- DP0 的寄存器窗口（目标 2） ------------------------------------------------------------------------------------
// DP0 控制器（DesignWare DP）的寄存器窗口。测试 ACPI 表在 GPU0 的 _CRS 里追加这一块：排在第 17 块内存之后、
// 第一个中断之前，基址 0xFDE50000、长 0x4000。与视频单元的窗口一样按基址认，不看顺序：块数、别的窗口的判定都
// 不受它影响。长度小于 0x4000 的块不认（DP 控制器访问到的最后一个寄存器在 0x0D0C，见 dispout_dp.h 的
// RKG_DP_REG_WINDOW_NEEDED；0x4000 是这一块资源的大小）。
// 依据：docs/usbc-dp/output/controller/platform.md 的"资源"一节
// [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1840]
#define RKG_DISP_DP_WIN_PHYS   0xFDE50000ull
#define RKG_DISP_DP_WIN_LEN    0x00004000u
#define RKG_DISP_DP_WIN_NONE   0xFFFFFFFFu     // Index/ShortIndex 的"没有这一块"

typedef struct _RKG_DISP_DP_WIN {
  uint32_t Have;          // 1 = 认出一块基址与长度都满足的窗口，Index/Pa/Len 有效
  uint32_t Index;         // 认出的那一块在资源描述符数组里的下标（0 起）；没有时 RKG_DISP_DP_WIN_NONE
  uint64_t Pa;            // 认出的基址
  uint32_t Len;           // 认出的长度
  // ShortIndex 是资源描述符数组的下标（0 起）；日志按资源序号（1 起）打印，即 ShortIndex + 1。
  uint32_t ShortIndex;    // 基址对上而长度不足的第一块的下标（0 起）；没有时 RKG_DISP_DP_WIN_NONE
  uint32_t ShortLen;      // 那一块的长度
} RKG_DISP_DP_WIN, *PRKG_DISP_DP_WIN;

// 在全部资源描述符里按基址找 DP0 的窗口。返回 1 = 认出，Win 里写出下标、基址与长度；返回 0 = 没有认出，其余窗口的
// 判定不因此改变。基址对上而长度不足 0x4000 的块只在没有认出时记进 ShortIndex/ShortLen（第一个），调用者据此写
// 一行日志；同一基址出现多块时取第一块长度足够的，重复的忽略。Res 为空或个数为 0 时返回 0，不越界读。
static __inline uint32_t
RkgDispCalcDpWinFromRes (uint32_t Count, const RKG_DISP_RES *Res, RKG_DISP_DP_WIN *Win)
{
  uint32_t I;

  Win->Have = 0;
  Win->Index = RKG_DISP_DP_WIN_NONE;
  Win->Pa = 0;
  Win->Len = 0;
  Win->ShortIndex = RKG_DISP_DP_WIN_NONE;
  Win->ShortLen = 0;
  if (Res == 0 || Count == 0) {
    return 0;
  }
  for (I = 0; I < Count; I++) {
    if (Res[I].Type != RKG_DISP_RES_MEMORY || Res[I].Pa != RKG_DISP_DP_WIN_PHYS) {
      continue;
    }
    if (Win->Have != 0) {
      continue;                              // 已认出长度足够的一块：重复的忽略
    }
    if (Res[I].Len < RKG_DISP_DP_WIN_LEN) {
      if (Win->ShortIndex == RKG_DISP_DP_WIN_NONE) {
        Win->ShortIndex = I;                 // 基址对上但长度不足：不认，写出位置与长度
        Win->ShortLen = Res[I].Len;
      }
      continue;
    }
    Win->Have = 1;
    Win->Index = I;
    Win->Pa = Res[I].Pa;
    Win->Len = Res[I].Len;
  }
  return Win->Have;
}

// PHY 软复位：SOFTRST_CON03 bit15 = init，SOFTRST_CON04 bit0 = cmn、bit1 = lane
// （archive/display/hdptx.c:71-76，hiword 写，1 = 复位中）。
#define RKG_DISP_PMU1CRU_SRST_CON03_OFF   0x0A0Cu
#define RKG_DISP_PMU1CRU_SRST_CON04_OFF   0x0A10u
#define RKG_DISP_PHY_RESET_INIT           0x00008000u
#define RKG_DISP_PHY_RESET_CMN            0x00000001u
#define RKG_DISP_PHY_RESET_LANE           0x00000002u
// PHY 的 APB 复位（设备树 reset-names 的 "apb"，即 SRST_P_HDPTX0 / SRST_P_HDPTX1）在 CRU 主块（RKG_DISP_CRU_PHYS，
// 0xFD7C0000）的 SOFTRST_CON72：HDPTX0 = bit5、HDPTX1 = bit6，hiword 写，1 = 复位中。偏移 = 0xA00 + 72 × 4 = 0xB20
// [参考: ref/linux/soc/rst-rk3588.c:13-14（CRU 的复位从 0xFD7C0000 + 0x0A00 起、每个寄存器 16 位）、:695-696
// （SRST_P_HDPTX0 = (72, 5)、SRST_P_HDPTX1 = (72, 6)）；ref/linux/soc/clk.h（RK3588_SOFTRST_CON(x) = x × 4 + 0xa00）；
// ref/linux/soc/rk3588-base.dtsi:3388-3392（hdptxphy0 的第二个复位 SRST_P_HDPTX0 名为 "apb"）]。
// 同一寄存器的其余位是 USBDP 等别的模块的复位，hiword 写只改本口这一位。
#define RKG_DISP_CRU_SRST_CON72_OFF       0x0B20u
#define RKG_DISP_PORT0_RST_APB            0x00000020u      // SOFTRST_CON72 bit5 = SRST_P_HDPTX0
#define RKG_DISP_PORT1_RST_APB            0x00000040u      // SOFTRST_CON72 bit6 = SRST_P_HDPTX1
// HDMI1 控制器（第二个口）的 APB 复位 SRST_P_HDMITX1 在同一个 CRU 主块的 SOFTRST_CON61：偏移 = 0xA00 + 61 × 4 = 0xAF4，
// 位 2（复位号 61 × 16 + 2 = 978）[参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/rst-rk3588.c:600
// （SRST_P_HDMITX1 = (61, 2)）；同文件 :13-14（CRU 的复位从 0xFD7C0000 + 0x0A00 起）]。
#define RKG_DISP_CRU_SRST_CON61_OFF       0x0AF4u
#define RKG_DISP_PORT1_RST_TX             0x00000004u      // SOFTRST_CON61 bit2 = SRST_P_HDMITX1

// ---- 端口描述表 ----------------------------------------------------------------------------------------------------
#define RKG_DISP_PORT_COUNT               2u
#define RKG_DISP_PORT0                    0u               // 第一个口 = 丝印 HDMI 1 = VP2 / ESMART2
#define RKG_DISP_PORT1                    1u               // 第二个口 = 丝印 HDMI 2 = VP1 / ESMART0
#define RKG_DISP_PORT_BIT(Port)           (1u << (Port))
// 目标没有源提供画面时的“源号”。源号只有 0/1，0xFF 不与任何源冲突。
#define RKG_DISP_FEED_NONE                0xFFu
// 一个口在一次提交里换模式之后硬件停在哪个模式（两个换模式入口的出参，RkgDispCalcCommitResult 的输入）。
#define RKG_DISP_MODESET_SAME             0u               // 没有换模式、没写硬件：模式没变、只记录，或不归这次提交管
#define RKG_DISP_MODESET_OK               1u               // 换到了请求的模式
#define RKG_DISP_MODESET_REFUSED          2u               // 没写硬件就拒绝：校验、前提核对、快照时钟为 0、第 0 步、重写回线程没退出
#define RKG_DISP_MODESET_BACK             3u               // 请求的模式失败，硬件已回到提交前的模式
#define RKG_DISP_MODESET_LOST             4u               // 请求的模式失败，硬件没回到提交前的模式（第一个口停在快照的固件模式，
                                                           // 第二个口停在 1080p60 或已关输出）
// 第二个口换模式的几次尝试（RkgDispCalcPort1NextTry 的取值）。
#define RKG_DISP_P1TRY_NONE               0u               // 不再尝试
#define RKG_DISP_P1TRY_REQUEST            1u               // 请求的模式
#define RKG_DISP_P1TRY_BACK               2u               // 提交前的模式
#define RKG_DISP_P1TRY_FALLBACK           3u               // 1080p60（VIC 16）
// 第一个口请求的模式失败之后怎样回到提交前的模式（RkgDispCalcPort0Back 的返回值）。
#define RKG_DISP_P0BACK_DONE              0u               // 不用再换：提交前没有生效模式，写回快照之后的固件模式就是提交前的样子
#define RKG_DISP_P0BACK_RECORD            1u               // 提交前的模式就是写回快照之后的固件时序：只把它记回生效模式
#define RKG_DISP_P0BACK_SETMODE           2u               // 按换模式的同一条路径换回提交前的模式
#define RKG_DISP_P0BACK_NONE              3u               // 换不回：提交前没有生效模式，而硬件已在本次换过的模式上
// 测试开关 DispTestCommitFail 的位：
//   * bit0..bit3 作用于 Commit 换模式：置位时该口请求的模式按失败处理，换回提交前模式的那一次不受影响；
//     bit2、bit3 与 bit0、bit1 一起用，令恢复接回之后系统重新套用配置的那一次仍按失败处理。
//   * bit4、bit5 作用于第一个口上电（显示器唤醒）路径，不影响 Commit 换模式。
#define RKG_DISP_TEST_COMMIT_FAIL_PORT0           0x1u        // Commit：第一个口在第 4 步（PHY0 lane）按失败处理
#define RKG_DISP_TEST_COMMIT_FAIL_PORT1           0x2u        // Commit：第二个口在第 5 步（PHY1 lane）按失败处理
#define RKG_DISP_TEST_COMMIT_FAIL_PORT0_KEEP      0x4u        // Commit：与 bit0 一起用，恢复接回后第一个口仍失败
#define RKG_DISP_TEST_COMMIT_FAIL_PORT1_KEEP      0x8u        // Commit：与 bit1 一起用，恢复接回后第二个口仍失败
#define RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_REQ 0x10u       // 上电：第一个口请求的模式在第 4 步（PHY0 lane）按失败处理，1080p60 回落不受影响
#define RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_ALL 0x20u       // 上电：第一个口每一次尝试（请求的模式与 1080p60 回落）都按第 4 步失败处理
// 绑第二个口的图层之前的核对结果（RkgDispCalcPort1BindCheckScale 的返回值）。
#define RKG_DISP_BIND_OK                  0u
#define RKG_DISP_BIND_NO_MODE             1u               // 记下的生效模式宽或高为 0
#define RKG_DISP_BIND_SIZE                2u               // 路径缩放对提交的源模式与生效模式不可行
#define RKG_DISP_BIND_SPAN                3u               // 提交模式的整面装不下生效模式的图层，或几何算不出
// 提交里一个源按什么处理（RkgDispCalcCommitSource 的返回值）。
#define RKG_DISP_COMMIT_SRC_PATHS         0u               // 有路径：按路径记模式、可见与目标位图
#define RKG_DISP_COMMIT_SRC_OFF           1u               // 新拓扑里没有这个源：按关源处理，不可见、目标位图 0
#define RKG_DISP_COMMIT_SRC_FAIL          2u               // 取路径数失败：整次提交失败，记录不动
// STATUS_GRAPHICS_SOURCE_NOT_IN_TOPOLOGY 的原值（ntstatus.h）。纯函数不含内核头，dispout_vidpn.c 用 C_ASSERT 核对。
#define RKG_DISP_STATUS_SOURCE_NOT_IN_TOPOLOGY 0xC01E0339u

// ---- 端口 0 的窗口基址与复位位 ---------------------------------------------------------------------------------------
// 取值以 EDK2 点亮第一个口的那条路为准（VP2 + ESMART2 + PHY0 驱动的就是丝印 HDMI 1）。
// 每个地址另有 Linux 设备树同值，两处对得上：
//   * HDMI0 控制器 0xFDE80000 [参考: EDK2 DwHdmiQpLib.c；ref/linux/dts/rk3588-base.dtsi]。
//   * PHY0 本体 0xFED60000 [参考: EDK2 DwHdmiQpLib.h；ref/linux/dts/rk3588-base.dtsi]。
//   * HDPTXPHY0 GRF 0xFD5E0000 [参考: EDK2 DwHdmiQpLib.h；ref/linux/dts/rk3588-base.dtsi]。
//   * VO GRF：两个口的 HDMI 字段都在 VO1_GRF 一页里，hdmi0 的复用与颜色格式在 CON3（0x0C）、hdmi1 在同页 CON6
//     （0x18）[参考: EDK2 DwHdmiQpLib.c、Vop2Regs.h；ref/linux/dts/rk3588-base.dtsi]。
//   * 三个复位都在 PMU1CRU 的 SOFTRST_CON03：init = bit11、cmn = bit12、lane = bit13；三个一起置位时一次写低半字
//     0x3800。第二个口用的是 CON03 bit15 加 CON04 bit0/1，两个口的复位位不在同一处
//     [参考: EDK2 PhyRockchipSamsungHdptxHdmi.c；Linux rk3588-base.dtsi 把 init/cmn/lane 记作三个独立的复位信号]。
#define RKG_DISP_HDMI0_PHYS                0xFDE80000ull
#define RKG_DISP_PHY0_PHYS                 0xFED60000ull
#define RKG_DISP_PHY0_GRF_PHYS             0xFD5E0000ull
#define RKG_DISP_VO1_GRF_PHYS              0xFD5A8000ull    // 两个口共用这一页，字段不同
#define RKG_DISP_PORT0_RST_INIT            0x00000800u      // SOFTRST_CON03 bit11
#define RKG_DISP_PORT0_RST_CMN             0x00001000u      // SOFTRST_CON03 bit12
#define RKG_DISP_PORT0_RST_LANE            0x00002000u      // SOFTRST_CON03 bit13

typedef struct _RKG_DISP_PORT_HW {
  uint32_t Vp;             // 视频端口号（VP0..VP3）；中断与 DSP 寄存器按它推导
  // 图层 REGION0_YRGB_MST 在 VOP2 窗内的偏移。翻页的写点与中断读回按每口"当前桌面窗口"的记录取偏移
  // （dispout_calc.c 的 RkgDispCalcDeskMstOff）；本字段是缺省桌面（Esmart）的偏移，作记录的回退值，
  // 也是换模式第 6 步等尚未按记录走的路径的写点。
  uint32_t MstOff;
  uint32_t CfgDone;        // 本口的 CFG_DONE 提交值
  uint32_t ResetInitOff;   // PMU1CRU 内 init 复位寄存器偏移；0 = 未填
  uint32_t ResetInitBit;   // init 复位位
  uint32_t ResetModeOff;   // PMU1CRU 内 cmn/lane 复位寄存器偏移；0 = 未填
  uint32_t ResetCmnBit;    // cmn 复位位
  uint32_t ResetLaneBit;   // lane 复位位
  uint32_t ResetApbOff;    // CRU 主块（RKG_DISP_CRU_PHYS）内 APB 复位寄存器偏移；0 = 未填
  uint32_t ResetApbBit;    // APB 复位位
  uint64_t HdmiPa;        // HDMI 控制器物理基址；0 = 未提供
  uint64_t PhyPa;          // PHY 物理基址；0 = 未提供（查表一律拒绝该口）
  uint64_t GrfPa;          // 本口 VO GRF 页物理基址；0 = 未提供
  uint64_t HdptxGrfPa;     // HDPTX GRF 页物理基址；0 = 本口不用
} RKG_DISP_PORT_HW, *PRKG_DISP_PORT_HW;

// ---- 子设备表条目 -------------------------------------------------------------------------------------------------
// UID 与端口同号：0 = 第一个口（恒报），1 = 第二个口（PortMask 含 bit1 才报），2 = DP 目标（PortMask 含 bit2 才
// 报）。UID 0 与 1 是 HDMI 口（hdmi0 与 hdmi1），报 D3DKMDT_VOT_HDMI；UID 2 报 D3DKMDT_VOT_DISPLAYPORT_EXTERNAL，
// 接口类型由 dispout_child.c 按 UID 选，表里不另记。
typedef struct _RKG_DISP_CHILD_DESC {
  uint32_t Uid;
} RKG_DISP_CHILD_DESC, *PRKG_DISP_CHILD_DESC;

// ---- 拓扑路径 -----------------------------------------------------------------------------------------------------
// 一项 = 一条 VidPn 显示路径（源 → 目标）。纯函数只按这两个 id 判定，不认识 D3DKMDT 类型。
// 源与目标任意配对。目标 t 由本口（VPt）扫描接到它的那个源的缓冲；一个源接两个目标是复制，
// 一个源接一个目标是单路（目标 1 用自己的 EDID 模式表，不再当复制）。
typedef struct _RKG_DISP_PATH_PAIR {
  uint32_t Source;
  uint32_t Target;
} RKG_DISP_PATH_PAIR, *PRKG_DISP_PATH_PAIR;

// ---- 模式表条目 ---------------------------------------------------------------------------------------------------
// 一项 = 一个可枚举的显示模式，是 Tgt[].Mode（dispout.h 的 RKG_DISP_MODE）的纯函数副本。
// 纯函数文件不包含 dispout.h，所以这里另立只含四个字段的结构；字段含义与 RKG_DISP_MODE 同名。
typedef struct _RKG_DISP_MODE_DESC {
  uint32_t Width;          // 有效宽
  uint32_t Height;         // 有效高
  uint32_t Pitch;          // 行距（字节）
  uint32_t Format;         // D3DDDIFMT_*
} RKG_DISP_MODE_DESC, *PRKG_DISP_MODE_DESC;

// 一条目标模式报告给系统的时序（D3DKMDT_VIDEO_SIGNAL_INFO 里驱动填的几项 [SDK: d3dkmdt.h]）：有效区、总尺寸、
// 像素时钟与有理数刷新率（VSyncNum / VSyncDen），行频只用于报告。系统 pin 的目标模式带回的就是这几项，提交与
// IsSupportedVidPn 按它们在报告过的模式里精确找那一条（RkgDispCalcModeMatch）。
typedef struct _RKG_DISP_SIGNAL_KEY {
  uint32_t Width;          // ActiveSize.cx
  uint32_t Height;         // ActiveSize.cy
  uint32_t HTotal;         // TotalSize.cx
  uint32_t VTotal;         // TotalSize.cy
  uint32_t PixelRateHz;    // PixelRate
  uint32_t VSyncNum;       // VSyncFreq.Numerator
  uint32_t VSyncDen;       // VSyncFreq.Denominator
  uint32_t HSyncHz;        // HSyncFreq（分母 1），不参与比较
} RKG_DISP_SIGNAL_KEY, *PRKG_DISP_SIGNAL_KEY;

// RkgDispCalcModeMatch 找不到时的返回值。
#define RKG_DISP_MODE_NO_MATCH  0xFFFFFFFFu

#define RKG_DISP_FMT_A8R8G8B8   21u     // D3DDDIFMT_A8R8G8B8 [SDK: d3dukmdt.h]
#define RKG_DISP_FMT_X8R8G8B8   22u     // D3DDDIFMT_X8R8G8B8（直接翻转接受的另一档 32 位 RGB）

// 每口一项，下标 = RKG_DISP_PORT0/PORT1。表定义在 dispout_calc.c（新表时 HDMI/PHY 的基址取
// _CRS 给的资源地址，五个窗口的映射都读同一份表；旧表或解析不到资源时保持下面的固定地址）。
// 端口 0 = VP2 / ESMART2，HDMI0、PHY0、HDPTXPHY0 GRF、VO1_GRF 与三个复位位照 EDK2 的端口 0 分支填（取值与
// 来源见上一节）。复位项：init 与 cmn/lane 都落在 SOFTRST_CON03，所以 ResetInitOff 与 ResetModeOff 是同一个
// 偏移 0xA0C，靠三个位区分。端口 1 = VP1 / ESMART0，HDMI1、PHY1、VO1_GRF、HDPTX1 GRF 与 PHY1 的三个复位位已核实。
// 两个口的 APB 复位都在 CRU 主块的 SOFTRST_CON72（0xB20），端口 0 是 bit5、端口 1 是 bit6（来源见 PHY 软复位一节）。
// 主机单测链接同一份定义（test/hosttest_disp.c 与 dispout_calc.c 一起编译），初值只有一处。
#define RKG_DISP_PORT_HW_INIT { \
    { 2u, RKG_DISP_MST_OFF_PORT0, RKG_DISP_CFG_DONE_VP2, \
      RKG_DISP_PMU1CRU_SRST_CON03_OFF, RKG_DISP_PORT0_RST_INIT, \
      RKG_DISP_PMU1CRU_SRST_CON03_OFF, RKG_DISP_PORT0_RST_CMN, RKG_DISP_PORT0_RST_LANE, \
      RKG_DISP_CRU_SRST_CON72_OFF, RKG_DISP_PORT0_RST_APB, \
      RKG_DISP_HDMI0_PHYS, RKG_DISP_PHY0_PHYS, RKG_DISP_VO1_GRF_PHYS, RKG_DISP_PHY0_GRF_PHYS }, \
    { 1u, RKG_DISP_MST_OFF_PORT1, RKG_DISP_CFG_DONE_VP1, \
      RKG_DISP_PMU1CRU_SRST_CON03_OFF, RKG_DISP_PHY_RESET_INIT, \
      RKG_DISP_PMU1CRU_SRST_CON04_OFF, RKG_DISP_PHY_RESET_CMN, RKG_DISP_PHY_RESET_LANE, \
      RKG_DISP_CRU_SRST_CON72_OFF, RKG_DISP_PORT1_RST_APB, \
      0xFDEA0000ull, 0xFED70000ull, 0xFD5A8000ull, 0xFD5E4000ull }, \
  }

extern RKG_DISP_PORT_HW RkgDispPortHw[RKG_DISP_PORT_COUNT];

// ---- 换基址的写清单与 MMIO 钩子 -------------------------------------------------------------------------------------
// 写白名单只有两笔：本口图层的 MST，再是提交寄存器 CFG_DONE（顺序不能反：MST 先落地才提交）。
#define RKG_DISP_BASE_WRITE_COUNT         2u

// VOP2 只认 32 位地址：MST 必须 0 < Pa < 4 GiB 且页对齐（archive/display/vop2.h:69 的同一约束）。
// 整面是否落在第 2 段的块内由调用方核对——本层只见到一个 MST 字，不知道整面长度。
#define RKG_DISP_PA_MAX                   0x100000000ull
#define RKG_DISP_PA_PAGE_MASK             0xFFFull

typedef struct _RKG_DISP_BASE_WRITE {
  uint32_t Off;            // VOP2 窗内偏移：本口的 MST 或 CFG_DONE
  uint32_t Val;            // 整字写值
} RKG_DISP_BASE_WRITE, *PRKG_DISP_BASE_WRITE;

// 寄存器访问钩子：驱动侧接 WRITE/READ_REGISTER_ULONG（dispout_vop2.c），主机单测接假寄存器数组。
// Off 是 VOP2 窗内偏移，Ctx 由调用者给（驱动里是 RKG_DISP）。
typedef struct _RKG_DISP_MMIO {
  void     (*Write)(void *Ctx, uint32_t Off, uint32_t Val);
  uint32_t (*Read)(void *Ctx, uint32_t Off);
} RKG_DISP_MMIO, *PRKG_DISP_MMIO;

// ---- VOP2 软件寄存器缓存 -------------------------------------------------------------------------------------------
// 视频端口块（VP0～VP3，0x0C00～0x0FFF）与窗口块（0x1000～0x23FF）的寄存器写进影子寄存器，本口 CFG_DONE 生效之前
// 读回的仍是生效的旧值。读改写因此以软件记下的值为底：每次写入更新这一格，第一次读某一格时从硬件取值填入（接管
// 固件状态时必需）。区间之外的寄存器（CFG_DONE、中断、OVL_*、SYS_STATUS 等）照旧读硬件。区间与 Linux 主线
// vop2_nonvolatile_range 相同 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2755-2779]。
// 每格 64 位：bit32 = 已记下，低 32 位 = 值；0 = 没有记下。
#define RKG_DISP_VOP2_CACHE_FIRST     0x0C00u
#define RKG_DISP_VOP2_CACHE_END       0x2400u          // 不含
#define RKG_DISP_VOP2_CACHE_SLOTS     ((RKG_DISP_VOP2_CACHE_END - RKG_DISP_VOP2_CACHE_FIRST) / 4u)
#define RKG_DISP_VOP2_CACHE_NONE      0xFFFFFFFFu      // 偏移不在缓存区间（或未对齐）
#define RKG_DISP_VOP2_CACHE_VALID     0x100000000ull

// ---- 显示开关的换算 -----------------------------------------------------------------------------------------------
// 显示开关（Parameters\<名字>）读出的原值按种类换算成取值。FromRegistry = 0（没写或读失败）时取 Default 的换算值：
//   ONOFF：非 0 记 1（RkgDispCalcDisplaySwitch）；RAW：原样取（RkgDispCalcRawSwitch）；
//   PIXEL_KHZ：0 取缺省，其余夹到 [25000, 600000]（RkgDispCalcMaxPixelKhz）。
// 不认识的 Kind 按 ONOFF 换算。
#define RKG_DISP_SW_KIND_ONOFF       0u
#define RKG_DISP_SW_KIND_RAW         1u
#define RKG_DISP_SW_KIND_PIXEL_KHZ   2u

// ---- 翻页面的核对 ---------------------------------------------------------------------------------------------------
// 一次翻页交给纯函数的全部输入：换算后的块内绝对 PA、第 2 段的块、提交模式的宽高与行距。纯函数只做算术，
// 不认识 RKG_DISP 与段上下文。"行距与提交的模式一致"落在这里：整面的字节长度按提交模式的行距算，
// 行距装不下一行（< 宽 × 4）或几何为 0 时长度为 0，调用方直接拒绝。
typedef struct _RKG_DISP_FLIP_DESC {
  uint64_t Pa;          // 换算后的光圈段内绝对物理地址（未就绪口径）
  uint64_t BlockPa;     // 光圈段基址（预留字段）
  uint64_t BlockSize;   // 光圈段长度（预留字段）
  uint32_t Width;       // 提交模式的宽
  uint32_t Height;      // 提交模式的高
  uint32_t Pitch;       // 提交模式的行距（字节）
} RKG_DISP_FLIP_DESC, *PRKG_DISP_FLIP_DESC;

// 返回值：0 = 可以写；非 0 = 拒绝原因，调用方据此计数与记日志。
#define RKG_DISP_FLIP_OK          0u
#define RKG_DISP_FLIP_REJ_MODE    1u    // 提交模式不可用：几何为 0，或行距 < 宽 × 4，或整面 ≥ 4 GiB
#define RKG_DISP_FLIP_REJ_ADDR    2u    // PA 为 0、≥ 4 GiB、非页对齐，或整面跨 4 GiB
#define RKG_DISP_FLIP_REJ_RANGE   3u    // 整面越出光圈段；段簿记不可用时也算
#define RKG_DISP_FLIP_REJ_FORMAT  4u    // 提交模式不能直接扫，见 RkgDispCalcDirectFlipMode

// ---- vop_mmu 就绪时的地址核对（扫描缓冲在光圈段） ------------------------------------------------------------------
// 就绪之后扫描缓冲在光圈的 IOVA 空间里：段号是 1，段地址就是 IOVA，没有物理地址可换算。
// 核对只看段号、地址在光圈内与整面不越过光圈尾三样。地址小于光圈基址时按段内偏移口径（RKG_SEG_FORM_OFFSET，2）
// 归因：光圈基址不小于光圈长度，两种口径的数值区间不重叠。表项是不是哑页不在这一份里核。翻页、叠加层与 DP
// 目标的地址核对都走这一份，主机单测直接传入这里的结构。
typedef struct _RKG_DISP_AP_CHK {
  uint32_t Segment;     // DDI 给的段号（就绪时必须是 1）
  uint64_t Base;        // 光圈 IOVA 基址 B
  uint32_t Size;        // 光圈长度（1 GiB）
  uint64_t Addr;        // 系统给的段地址（PrimaryAddress / SegmentAddress）
  uint64_t Len;         // 整面字节数（线性按行距 × 高、AFBC 按总长）
} RKG_DISP_AP_CHK, *PRKG_DISP_AP_CHK;

#define RKG_DISP_AP_OK       0u    // 可以写扫描地址
#define RKG_DISP_AP_SEG      1u    // 段号不是 1
#define RKG_DISP_AP_FORM     2u    // 段内偏移口径：地址小于光圈基址
#define RKG_DISP_AP_RANGE    3u    // 长度为 0、起点在光圈尾之后，或整面越过光圈尾

// ---- 被拒翻转的完成记账（在纯头里：纯函数与主机单测都要这些类型） -------------------------------------
#define RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS 0u   // 返回给系统的值（0 = STATUS_SUCCESS；纯函数不含内核头）
#define RKG_DISP_FLIP_REFUSE_NOW    0u           // 下一次已在出帧的口的垂直同步就报
#define RKG_DISP_FLIP_REFUSE_WAIT   1u           // 目标口点亮之后的第一张垂直同步报
#define RKG_DISP_FLIP_REFUSE_NONE   2u           // 没有目标要报（与 flip ignored 相同）

// 拒绝这一笔时已经写进硬件的部分（拒绝行的行尾按它如实写，不一律说"一笔没写"）。位可叠加。
#define RKG_DISP_FLIP_WROTE_NONE    0u           // 一笔寄存器都没写（预核之前的各支）
#define RKG_DISP_FLIP_WROTE_ADDR    1u           // 本口的扫描地址已经写过（慢路径超时；旧地址是否已回写见原因）
#define RKG_DISP_FLIP_WROTE_SHADOW  2u           // 这次调用的叠加窗口笔已进影子寄存器（没有 CFG_DONE）
#define RKG_DISP_FLIP_WROTE_PRIOR   4u           // 同一次调用的前一个口已经写了地址并发过 CFG_DONE

typedef struct _RKG_DISP_FLIP_REFUSE_IN {
  uint64_t Addr;        // 系统给的段地址（PrimaryAddress / SegmentAddress 的原值）
  uint64_t Pa;          // 换算出来的物理地址；没有换算（段号不对、块不存在、模式不可用、口没就绪）时为 0
  uint64_t PresentId;   // 图层 0 的 PresentId；普通翻转与第 1 版为 0
  uint32_t Targets;     // 本源提供画面的目标位图（Src[].TargetMask，CommitVidPn 记下的）
  uint32_t ReadyMask;   // 现在就会来垂直同步的口：bit0 第一个口，bit1 第二个口（点亮之后）
} RKG_DISP_FLIP_REFUSE_IN, *PRKG_DISP_FLIP_REFUSE_IN;

typedef struct _RKG_DISP_FLIP_REFUSE {
  uint32_t Status;         // 回给系统的值（RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS）
  uint32_t Report;         // RKG_DISP_FLIP_REFUSE_NOW / _WAIT / _NONE
  uint32_t ForceReport;    // 1 = 地址不可用也要报（DPC 跳过"地址不可用不报"的闸门）
  uint32_t Targets;        // 报给哪些目标（= 输入的 Targets）
  uint64_t ScanPa;         // 记成已扫的地址
  uint64_t ScanPresentId;  // 记成已扫的编号
} RKG_DISP_FLIP_REFUSE, *PRKG_DISP_FLIP_REFUSE;

// 源记录里与翻页完成有关的那几个量（RKG_DISP_SOURCE 的副本：纯函数与主机单测都不认识内核结构）。
// 被拒翻转的记账在 RkgDispCalcFlipRefuseApply 里做，写回 RKG_DISP_SOURCE 由调用方逐项做。
typedef struct _RKG_DISP_FLIP_RECORD {
  uint64_t PendingPa;          // 等 ISR 确认的地址
  uint64_t PendingPresentId;   // 那一笔的编号
  int32_t  PendingSeq;         // 那一笔的提交号
  uint64_t ScanPa;             // 已扫（DPC 上报）的地址
  uint64_t ScanPresentId;      // 已扫的编号
  int32_t  ScanSeq;            // 已扫那一笔的提交号
  uint32_t ScanRefused;        // 1 = 这一份已扫记录来自被拒的翻转、地址不可用，DPC 照报
} RKG_DISP_FLIP_RECORD, *PRKG_DISP_FLIP_RECORD;

// 判断表选哪一支（RkgDispCalcFlipBranch）。支号与 docs/display/scanout/flip/design.md 的"前置核对"表一致；
// 0 = 不接受也不拒绝（正常的写入路径），14 是表外的慢路径超时。被拒的各支一律返回 RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS，
// 由 RkgDispCalcFlipBranchName 给拒绝行那条目的原因文字（驱动另有更细的两种慢路径措辞时在调用处覆盖）。
#define RKG_DISP_FLIP_BRANCH_OK        0u
#define RKG_DISP_FLIP_BRANCH_ROW5      5u    // 要写的口没就绪
#define RKG_DISP_FLIP_BRANCH_ROW6      6u    // 分配所在段不是要求的段
#define RKG_DISP_FLIP_BRANCH_ROW7      7u    // vop_mmu 未就绪，光圈段不可用
#define RKG_DISP_FLIP_BRANCH_ROW8      8u    // 整面长度 0
#define RKG_DISP_FLIP_BRANCH_ROW9      9u    // 提交模式不能直接扫
#define RKG_DISP_FLIP_BRANCH_ROW10    10u    // 段地址换算失败
#define RKG_DISP_FLIP_BRANCH_ROW11    11u    // 纯函数核对失败
#define RKG_DISP_FLIP_BRANCH_ROW12    12u    // 写点拒绝
#define RKG_DISP_FLIP_BRANCH_ROW13    13u    // 开关 FlipRejectOnce 强制拒绝
#define RKG_DISP_FLIP_BRANCH_SLOW     14u    // 慢路径超时（表外）

// 选支的输入。每一项对应判断表的一条判据；驱动的各拒绝点只把它那一支已经确定的事实写进来，其余保持基准值
// （RkgDispFlipBranchBase）。Wrote 只在第 12 支与慢路径超时用：那两支可能已经写过东西。
typedef struct _RKG_DISP_FLIP_BRANCH_IN {
  uint32_t PortReady;         // 要写的口就绪（端口 0 已接管 / 端口 1 已点亮）
  uint32_t SegmentIsScanout;  // 分配段号核对：基值按通过置 1，段号不是要求的段时拒绝点清 0
  uint32_t SegPresent;        // 光圈可用性核对：基值按通过置 1，vop_mmu 未就绪时拒绝点清 0
  uint64_t Span;              // 整面字节数（RkgDispCalcFlipSpan；0 = 模式不可用）
  uint32_t ModeOk;            // 提交模式能直接扫（RkgDispCalcDirectFlipMode 非 0）
  uint32_t ConvertOk;         // 光圈核对：基值按通过置 1，表未建、面在光圈外或扫描核对失败时拒绝点清 0
  uint32_t Check;             // 专用段核对：基值按通过置 OK，核对不通过时拒绝点改非 OK
  uint32_t WriteOk;           // 写点预核/写点通过（1 = 通过；写点拒绝传 0）
  uint32_t SlowTimeout;       // 慢路径超时（1）
  uint32_t Forced;            // 开关强制拒绝（1）
  uint32_t Wrote;             // 第 12 支与慢路径：已经写进硬件的部分（RKG_DISP_FLIP_WROTE_*）
  uint64_t Addr;              // 系统给的段地址
  uint64_t Pa;                // 换算出的物理地址（0 = 没换算）
  uint64_t PresentId;         // 图层 0 的编号（0 = 普通翻页）
  uint32_t Targets;           // 源提供画面的目标位图
  uint32_t ReadyMask;         // 现在就会来垂直同步的口
} RKG_DISP_FLIP_BRANCH_IN, *PRKG_DISP_FLIP_BRANCH_IN;

typedef struct _RKG_DISP_FLIP_BRANCH {
  uint32_t             Branch;   // RKG_DISP_FLIP_BRANCH_*
  uint32_t             Status;   // 回给系统的值（被拒的各支都是 RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS）
  uint32_t             Wrote;    // 已经写进硬件的部分（RKG_DISP_FLIP_WROTE_*）
  RKG_DISP_FLIP_REFUSE Refuse;   // 记账（地址、编号、由谁报、地址不可用时的强制上报）
} RKG_DISP_FLIP_BRANCH, *PRKG_DISP_FLIP_BRANCH;

// ---- 光圈段的段标志位 -------------------------------------------------------------------------------------
// 位值照 DXGK_SEGMENTFLAGS 的字段次序：Aperture 0、Agp 1、CpuVisible 2、UseBanking 3、CacheCoherent 4、
// PitchAlignment 5、PopulatedFromSystemMemory 6、PreservedDuringStandby 7、PreservedDuringHibernate 8、
// PartiallyPreservedDuringHibernate 9、DirectFlip 10
// [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_segmentflags]。
// 字段本身就是光圈段的段描述符标志位。
#define RKG_DISP_SEGDESC_F_DIRECTFLIP 0x00000400u

// ---- 扫描行估算 -----------------------------------------------------------------------------------------------------
// 一次查询交给纯函数的全部输入。VOP2 的当前行寄存器未查到，所以按时间估算：
// 时间从本口最近一次垂直同步起算，一帧的长度取本口实测的相邻两次垂直同步间隔（刷新率的倒数），总行数取本口
// 正在扫的那组时序的 VTOTAL（RKG_DISP_VOP2_VP_VTOTAL_VS_END），有效行数取同一组时序的场有效区
// （RKG_DISP_VOP2_VP_VACT_ST_END，RkgDispCalcScanActive）。两个行数都是目标时序的，与为本口提供画面的源的大小无关。
typedef struct _RKG_DISP_SCAN_DESC {
  uint64_t Now100ns;     // 查询时刻（KeQueryInterruptTimePrecise，100 ns 单位）
  uint64_t Vsync100ns;   // 本口最近一次垂直同步的同一口径时刻；0 = 还没有
  uint64_t Period100ns;  // 一帧的长度（同上，100 ns 单位）；0 = 还没测到
  uint32_t TotalLines;   // 一帧的总行数（含消隐）
  uint32_t ActiveLines;  // 一帧的有效行数（目标时序的，不是源的高）
} RKG_DISP_SCAN_DESC, *PRKG_DISP_SCAN_DESC;

// 一帧长度的合理范围（100 ns 单位）：1 ms（1 kHz）到 100 ms（10 Hz）。超出就当成不可用：显示没在跑，
// 或两次同步之间停了很久，按它换出来的行没有意义。
#define RKG_DISP_SCAN_PERIOD_MIN_100NS   10000ull
#define RKG_DISP_SCAN_PERIOD_MAX_100NS   1000000ull

// 位块呈现读 pAllocationInfo 的哪几项（RkgDispCalcBltItems）：两位的位图。读哪几项只按标志定，不按项数
// NumSrcAllocations/NumDstAllocations 定（项数是上下文分配的个数，系统对应用的位块呈现填 0）。
#define RKG_DISP_BLT_ITEMS_DST         0x1u   // 读目的（DXGK_PRESENT_DESTINATION_INDEX）
#define RKG_DISP_BLT_ITEMS_SRC         0x2u   // 读源（DXGK_PRESENT_SOURCE_INDEX），只有 Blt

// 系统内存一侧一页能不能填进那个手工 MDL（RkgDispCalcBltSysMapPage 的结论码，由 RkgDispBltMapSys 逐页取用）：
// 页属于 VidMm、不是本驱动锁住的，判据只有三项可查。0 是可以填，其余四种按原因写日志里的拒绝串。
#define RKG_DISP_BLT_SYSMAP_OK         0u     // 页首对齐、在 GPU 可寻址范围之内、整页在 Windows 管理的物理内存里
#define RKG_DISP_BLT_SYSMAP_UNALIGNED  1u     // 物理地址不是页首
#define RKG_DISP_BLT_SYSMAP_ABOVE_OA   2u     // 超出 GPU 可寻址的物理地址上限（mcupt.h 的 MCUPT_OA_LIMIT）
#define RKG_DISP_BLT_SYSMAP_NOT_RAM    3u     // 不在物理内存表里（MMIO 或保留区，按它读会外部中止）

// 扫描行查询的目标判定结果（RkgDispCalcScanTarget）。
#define RKG_DISP_SCAN_TGT_OK           0u     // 可以估算：目标 0、1 读同号口的 VP，目标 2 读 VP0
#define RKG_DISP_SCAN_TGT_BAD          1u     // 目标号不小于 3，或不是已向系统报告的目标
#define RKG_DISP_SCAN_TGT_NOT_READY    2u     // 出像素的 VP 不在扫本驱动的时序（第一个口没接管、第二个口或目标 2 没点亮）

// ---- VP 块内的时序寄存器偏移 ---------------------------------------------------------------------------------------
// 五个偏移在本头定义。dispout_calc.c 的 RkgDispCalcVpTiming 与 dispout_vop2.c 都从这里取，这两个文件不再
// 各写一份。
// 0x50 是上面的 RKG_DISP_VOP2_VP_VTOTAL_VS_END，语义与只读约束见那里。
// dispout_core.c 另有 HTOTAL_HS_END、HACT_ST_END、VACT_ST_END 三笔同名同值的本地定义。
// 出处：archive/display/vop2.c（PRE_SCAN_HTIMING 与四个时序寄存器）。
#define RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(Vp) (RKG_DISP_VOP2_VP_BASE(Vp) + 0x30u)
#define RKG_DISP_VOP2_VP_HTOTAL_HS_END(Vp)  (RKG_DISP_VOP2_VP_BASE(Vp) + 0x48u)
#define RKG_DISP_VOP2_VP_HACT_ST_END(Vp)    (RKG_DISP_VOP2_VP_BASE(Vp) + 0x4Cu)
#define RKG_DISP_VOP2_VP_VACT_ST_END(Vp)    (RKG_DISP_VOP2_VP_BASE(Vp) + 0x54u)

// ---- 点亮与撤回序列的常量 -------------------------------------------------------------------------------------------
// 出处 archive/display/vop2.c（CRU、VOP_GRF、VO1_GRF、DSP_IF_EN/CTRL、固定写入值与 OVL_PORT_SEL）。
// CRU 与两个 GRF 页都是单页，只在这条序列里按需映射、用完即解；只有 VOP2/HDMI/PHY 按资源映射，
// GRF 与 CRU 仍自映射。

// CRU：dclk_vop1 的时钟源。CLKSEL_CON112 的 [10:9] = 2 选 clk_hdmiphy_pixel1（PHY1 的像素时钟）。
// 前提是 PHY1 的锁相环已锁，调用者在点亮 PHY 之后才调本模块。
#define RKG_DISP_CRU_PHYS                 0xFD7C0000ull
// CRU 页长一页 0x1000，与 GRF 页同长：映射与解映射都取 RKG_DISP_GRF_WIN_LEN，不另设页长常量。
#define RKG_DISP_CRU_CLKSEL112_OFF        0x4C0u           // CLKSEL_CON112
#define RKG_DISP_CRU_CLKSEL112_MUX_MASK   0x0600u          // DCLK_VOP1 的 mux [10:9]
#define RKG_DISP_CRU_CLKSEL112_MUX_SHIFT  9u
#define RKG_DISP_CRU_CLKSEL112_MUX_PHY1   0x0400u          // = 2，clk_hdmiphy_pixel1

// CRU：dclk_vop2 的时钟源。同一寄存器的 [12:11] = 1 选 clk_hdmiphy_pixel0（PHY0 的像素时钟），0 是
// dclk_vop2_src（gpll/cpll/v0pll/aupll 分频）、2 是 clk_hdmiphy_pixel1。hiword 写只动这两位，同一寄存器里
// VOP0、VOP1 的 mux 与 dclk_vop2_src 的分频不受影响。Linux 在 4K60 以内把接 HDMI0 的 VP 的 dclk 切到
// pll_hdmiphy0 [参考: ref/linux/soc/clk-rk3588.c:507、:2116-2119；
// ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1897-1935]。
#define RKG_DISP_CRU_CLKSEL112_MUX2_MASK  0x1800u          // DCLK_VOP2 的 mux [12:11]
#define RKG_DISP_CRU_CLKSEL112_MUX2_SHIFT 11u
#define RKG_DISP_CRU_CLKSEL112_MUX2_PHY0  0x0800u          // = 1，clk_hdmiphy_pixel0

// ---- CRU：目标 2 的像素时钟（V0PLL 与 dclk_vop0） ------------------------------------------------------------------
// V0PLL 的寄存器从 PLL_CON(88) 起：CON0 = m，CON1 = p、s 与断电位 bit13，CON2 = k，CON6 = 锁定位 bit15。模式在
// MODE_CON0 的 bit5:4：0 = 慢速（旁路 24 MHz）、1 = 正常。dclk_vop0 选 dclk_vop0_src，后者选 GPLL、CPLL、V0PLL、
// AUPLL 之一（CLKSEL_CON111 的 bit8:7）再整数分频（bit6:0 = 分频减一，1～128）；两个门在 GATE_CON52 的 bit10 与
// bit13，0 = 门开。偏移按 PLL_CON(x) = x × 4、CLKSEL_CON(x) = x × 4 + 0x300、CLKGATE_CON(x) = x × 4 + 0x800 算。
// 依据：docs/usbc-dp/output/target/platform.md 的"像素时钟"与"CRU 与 V0PLL"两节
// [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk.h；
// ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:440-445、:505-507、:660-662；
// ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-pll.c:857-867（字段与位）、:904-911（Fvco 与 Fout 的算式与
// 范围）、:938-994（写参的次序）]。
#define RKG_DISP_CRU_MODE_CON0_OFF         0x280u           // MODE_CON0
#define RKG_DISP_CRU_MODE_V0PLL_MASK       0x0030u          // bit5:4：V0PLL 的模式（PLL_MODE_MASK 两位）
#define RKG_DISP_CRU_MODE_V0PLL_SLOW       0x0000u          // 0，慢速：旁路 24 MHz
#define RKG_DISP_CRU_MODE_V0PLL_NORM       0x0010u          // 1，正常：锁相环输出
#define RKG_DISP_CRU_V0PLL_CON_OFF         0x160u           // PLL_CON(88)
#define RKG_DISP_CRU_V0PLL_CON(n)          (RKG_DISP_CRU_V0PLL_CON_OFF + 4u * (n))
#define RKG_DISP_CRU_V0PLL_M_OFF           RKG_DISP_CRU_V0PLL_CON(0)   // PLL_CON(88)：m
#define RKG_DISP_CRU_V0PLL_P_OFF           RKG_DISP_CRU_V0PLL_CON(1)   // PLL_CON(89)：p、s、断电位
#define RKG_DISP_CRU_V0PLL_K_OFF           RKG_DISP_CRU_V0PLL_CON(2)   // PLL_CON(90)：k
#define RKG_DISP_CRU_V0PLL_LOCK_OFF        RKG_DISP_CRU_V0PLL_CON(6)   // PLL_CON(94)：锁定位
#define RKG_DISP_CRU_V0PLL_M_MASK          0x03FFu          // CON0 的倍频
#define RKG_DISP_CRU_V0PLL_P_MASK          0x003Fu          // CON1 的前分频
#define RKG_DISP_CRU_V0PLL_S_MASK          0x01C0u          // CON1 的后分频 2^s（bit8:6）
#define RKG_DISP_CRU_V0PLL_K_MASK          0xFFFFu          // CON2 的小数部分（1/65536）
#define RKG_DISP_CRU_V0PLL_PWRDOWN         0x2000u          // CON1 的 bit13：1 = 断电
#define RKG_DISP_CRU_V0PLL_LOCK            0x8000u          // CON6 的 bit15：1 = 已锁定
// 参数的范围：p、m、k 是寄存器字段的宽度，s 是 2^s 的指数，k 是有符号的 16 位。
#define RKG_DISP_CRU_V0PLL_P_MAX           0x3Fu
#define RKG_DISP_CRU_V0PLL_M_MAX           0x3FFu
#define RKG_DISP_CRU_V0PLL_S_MAX           7u
#define RKG_DISP_CRU_V0PLL_K_MAX           32767
#define RKG_DISP_CRU_V0PLL_K_MIN           (-32768)
// 锁定典型 250、最长 500 个输入时钟（24 MHz），最长等 1 ms
// [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-pll.c:874-881]。
#define RKG_DISP_CRU_V0PLL_LOCK_POLL_US    1000u
// CLKSEL_CON111：bit8:7 选 V0PLL，bit6:0 是 dclk_vop0_src 的分频减一（7 位，分频 1～128）。
#define RKG_DISP_CRU_CLKSEL111_OFF         0x4BCu           // CLKSEL_CON111
#define RKG_DISP_CRU_CLKSEL111_MUX_MASK    0x0180u          // DCLK_VOP0_SRC 的 mux [8:7]
#define RKG_DISP_CRU_CLKSEL111_MUX_V0PLL   0x0100u          // = 2，v0pll
#define RKG_DISP_CRU_CLKSEL111_DIV_MASK    0x007Fu          // 分频减一
#define RKG_DISP_CRU_V0PLL_DIV_MAX         128u             // 7 位的上限，与 dispout_calc.h 的 RKG_DISP_V0PLL_DIV_MAX 同值
// CLKSEL_CON112 的 bit8:7 是 dclk_vop0 的源（同一寄存器的 [10:9]、[12:11] 是两个 HDMI 口的，见上面两段）。
#define RKG_DISP_CRU_CLKSEL112_VOP0_MASK   0x0180u          // DCLK_VOP0 的 mux [8:7]
#define RKG_DISP_CRU_CLKSEL112_VOP0_SRC    0x0000u          // = 0，dclk_vop0_src
// CLKGATE_CON52：bit10 是 dclk_vop0_src、bit13 是 dclk_vop0，门位 0 = 门开。
#define RKG_DISP_CRU_GATE52_OFF            0x8D0u           // CLKGATE_CON52
#define RKG_DISP_CRU_GATE52_DCLK0_BITS     0x2400u
// CLKGATE_CON53：bit0 是 dclk_vop1（第二个口的点时钟）的门，偏移 = 53 × 4 + 0x800 = 0x8D4
// [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2116-2119
// （COMPOSITE_NODIV(DCLK_VOP1, …)：源 RK3588_CLKSEL_CON(112) 的 [10:9]、门 RK3588_CLKGATE_CON(53) 的 bit0）]。
#define RKG_DISP_CRU_GATE53_OFF            0x8D4u           // CLKGATE_CON53
#define RKG_DISP_CRU_GATE53_DCLK1_BIT      0x00000001u

// 一次设频的写入：CRU 的偏移与高 16 位写使能的写入值（高半字是掩码，低半字是值，与别的模块对同一个寄存器的
// 写法相同）。十笔的次序照 clk-pll.c 的 rockchip_rk3588_pll_set_params：先切慢速、断电、写 m、写 p 与 s、写 k、
// 上电、等锁定、切回正常，再选源、设分频、开两个门。第 6 笔（上电）之后要等锁定，等锁定不在这个序列里。
#define RKG_DISP_DPCLK_STEP_MODE_SLOW      0u
#define RKG_DISP_DPCLK_STEP_PWR_DOWN       1u
#define RKG_DISP_DPCLK_STEP_M             2u
#define RKG_DISP_DPCLK_STEP_P_S           3u
#define RKG_DISP_DPCLK_STEP_K             4u
#define RKG_DISP_DPCLK_STEP_PWR_UP        5u
#define RKG_DISP_DPCLK_STEP_MODE_NORM     6u
#define RKG_DISP_DPCLK_STEP_SEL111        7u
#define RKG_DISP_DPCLK_STEP_SEL112        8u
#define RKG_DISP_DPCLK_STEP_GATE52        9u
#define RKG_DISP_DPCLK_WRITE_COUNT        10u

typedef struct _RKG_DISP_DPCLK_WRITE {
  uint32_t Off;   // CRU 内偏移
  uint32_t Val;   // (掩码 << 16) | 值
} RKG_DISP_DPCLK_WRITE, *PRKG_DISP_DPCLK_WRITE;

// 写之前这七个寄存器的读回，加锁定寄存器（只有 bit15 有用）。判"与当前相同时不重写"只看硬件，不看软件缓存。
typedef struct _RKG_DISP_DPCLK_CUR {
  uint32_t ModeCon0;    // MODE_CON0
  uint32_t PllConM;     // PLL_CON(88)
  uint32_t PllConP;     // PLL_CON(89)
  uint32_t PllConK;     // PLL_CON(90)
  uint32_t ClkSel111;   // CLKSEL_CON111
  uint32_t ClkSel112;   // CLKSEL_CON112
  uint32_t GateCon52;   // CLKGATE_CON52
  uint32_t PllLock;     // PLL_CON(94)
} RKG_DISP_DPCLK_CUR, *PRKG_DISP_DPCLK_CUR;

#define RKG_DISP_DPCLK_REG_COUNT          7u

// 偏移在这七个寄存器里的序号（RKG_DISP_DPCLK_CUR 的字段次序）；不认识的偏移返回 RKG_DISP_DPCLK_REG_COUNT。
static __inline uint32_t
RkgDispCalcDpClkIndex (uint32_t Off)
{
  switch (Off) {
    case RKG_DISP_CRU_MODE_CON0_OFF:   return 0;
    case RKG_DISP_CRU_V0PLL_M_OFF:     return 1;
    case RKG_DISP_CRU_V0PLL_P_OFF:     return 2;
    case RKG_DISP_CRU_V0PLL_K_OFF:     return 3;
    case RKG_DISP_CRU_CLKSEL111_OFF:   return 4;
    case RKG_DISP_CRU_CLKSEL112_OFF:   return 5;
    case RKG_DISP_CRU_GATE52_OFF:      return 6;
    default:                           return RKG_DISP_DPCLK_REG_COUNT;
  }
}

// 序号对应的读回值；序号越界返回 0。
static __inline uint32_t
RkgDispCalcDpClkCurOf (const RKG_DISP_DPCLK_CUR *Cur, uint32_t Index)
{
  switch (Index) {
    case 0:  return Cur->ModeCon0;
    case 1:  return Cur->PllConM;
    case 2:  return Cur->PllConP;
    case 3:  return Cur->PllConK;
    case 4:  return Cur->ClkSel111;
    case 5:  return Cur->ClkSel112;
    case 6:  return Cur->GateCon52;
    default: return 0;
  }
}

// 按 V0PLL 的四个参数与 dclk_vop0_src 的分频生成十笔写入（全部高 16 位写使能）。回写入的笔数 = 10；参数不合格时
// 返回 0，一笔都不写：p 为 0、p 超过 6 位、m 为 0、m 超过 10 位、s 超过 7、k 超出 -32768～32767、分频为 0 或超过 128、
// 输出指针为空、Max 小于 10。调用方在此之前已经按 RkgDispCalcV0pllPick 取到频点，这里的范围只防越界写。
static __inline uint32_t
RkgDispCalcDpClkWrites (uint32_t P, uint32_t M, uint32_t S, int32_t K, uint32_t Div, RKG_DISP_DPCLK_WRITE *Out,
                        uint32_t Max)
{
  if (Out == 0 || Max < RKG_DISP_DPCLK_WRITE_COUNT) {
    return 0;
  }
  if (P == 0 || P > RKG_DISP_CRU_V0PLL_P_MAX || M == 0 || M > RKG_DISP_CRU_V0PLL_M_MAX ||
      S > RKG_DISP_CRU_V0PLL_S_MAX || K > RKG_DISP_CRU_V0PLL_K_MAX || K < RKG_DISP_CRU_V0PLL_K_MIN ||
      Div == 0 || Div > RKG_DISP_CRU_V0PLL_DIV_MAX) {
    return 0;
  }
  Out[RKG_DISP_DPCLK_STEP_MODE_SLOW].Off = RKG_DISP_CRU_MODE_CON0_OFF;
  Out[RKG_DISP_DPCLK_STEP_MODE_SLOW].Val = (RKG_DISP_CRU_MODE_V0PLL_MASK << 16) | RKG_DISP_CRU_MODE_V0PLL_SLOW;
  Out[RKG_DISP_DPCLK_STEP_PWR_DOWN].Off = RKG_DISP_CRU_V0PLL_P_OFF;
  Out[RKG_DISP_DPCLK_STEP_PWR_DOWN].Val = (RKG_DISP_CRU_V0PLL_PWRDOWN << 16) | RKG_DISP_CRU_V0PLL_PWRDOWN;
  Out[RKG_DISP_DPCLK_STEP_M].Off = RKG_DISP_CRU_V0PLL_M_OFF;
  Out[RKG_DISP_DPCLK_STEP_M].Val = (RKG_DISP_CRU_V0PLL_M_MASK << 16) | (M & RKG_DISP_CRU_V0PLL_M_MASK);
  Out[RKG_DISP_DPCLK_STEP_P_S].Off = RKG_DISP_CRU_V0PLL_P_OFF;
  Out[RKG_DISP_DPCLK_STEP_P_S].Val = ((RKG_DISP_CRU_V0PLL_P_MASK | RKG_DISP_CRU_V0PLL_S_MASK) << 16) |
                                     (P & RKG_DISP_CRU_V0PLL_P_MASK) | ((S << 6) & RKG_DISP_CRU_V0PLL_S_MASK);
  Out[RKG_DISP_DPCLK_STEP_K].Off = RKG_DISP_CRU_V0PLL_K_OFF;
  Out[RKG_DISP_DPCLK_STEP_K].Val = (RKG_DISP_CRU_V0PLL_K_MASK << 16) | ((uint32_t)K & RKG_DISP_CRU_V0PLL_K_MASK);
  Out[RKG_DISP_DPCLK_STEP_PWR_UP].Off = RKG_DISP_CRU_V0PLL_P_OFF;
  Out[RKG_DISP_DPCLK_STEP_PWR_UP].Val = (RKG_DISP_CRU_V0PLL_PWRDOWN << 16);
  Out[RKG_DISP_DPCLK_STEP_MODE_NORM].Off = RKG_DISP_CRU_MODE_CON0_OFF;
  Out[RKG_DISP_DPCLK_STEP_MODE_NORM].Val = (RKG_DISP_CRU_MODE_V0PLL_MASK << 16) | RKG_DISP_CRU_MODE_V0PLL_NORM;
  Out[RKG_DISP_DPCLK_STEP_SEL111].Off = RKG_DISP_CRU_CLKSEL111_OFF;
  Out[RKG_DISP_DPCLK_STEP_SEL111].Val = ((RKG_DISP_CRU_CLKSEL111_MUX_MASK | RKG_DISP_CRU_CLKSEL111_DIV_MASK) << 16) |
                                        RKG_DISP_CRU_CLKSEL111_MUX_V0PLL |
                                        ((Div - 1u) & RKG_DISP_CRU_CLKSEL111_DIV_MASK);
  Out[RKG_DISP_DPCLK_STEP_SEL112].Off = RKG_DISP_CRU_CLKSEL112_OFF;
  Out[RKG_DISP_DPCLK_STEP_SEL112].Val = (RKG_DISP_CRU_CLKSEL112_VOP0_MASK << 16) | RKG_DISP_CRU_CLKSEL112_VOP0_SRC;
  Out[RKG_DISP_DPCLK_STEP_GATE52].Off = RKG_DISP_CRU_GATE52_OFF;
  Out[RKG_DISP_DPCLK_STEP_GATE52].Val = (RKG_DISP_CRU_GATE52_DCLK0_BITS << 16);
  return RKG_DISP_DPCLK_WRITE_COUNT;
}

// 这串写完之后硬件是否已经是目标状态：锁定位置位，且七个寄存器里序列覆盖到的字段都等于序列的最终值（同一寄存器
// 写多笔时按最后一笔赢合并）。返回 1 = 一笔都不用写；返回 0 = 要写，或判不出（空指针、锁定位为 0、序列里有不认识的偏移）。
static __inline uint32_t
RkgDispCalcDpClkSame (const RKG_DISP_DPCLK_CUR *Cur, const RKG_DISP_DPCLK_WRITE *W, uint32_t Count)
{
  uint32_t Mask[RKG_DISP_DPCLK_REG_COUNT];
  uint32_t Val[RKG_DISP_DPCLK_REG_COUNT];
  uint32_t I;
  uint32_t R;
  uint32_t M;

  if (Cur == 0 || W == 0 || Count == 0) {
    return 0;
  }
  if ((Cur->PllLock & RKG_DISP_CRU_V0PLL_LOCK) == 0) {
    return 0;                                  // 没锁定：按没有配置过处理
  }
  for (I = 0; I < RKG_DISP_DPCLK_REG_COUNT; I++) {
    Mask[I] = 0;
    Val[I] = 0;
  }
  for (I = 0; I < Count; I++) {
    R = RkgDispCalcDpClkIndex(W[I].Off);
    if (R >= RKG_DISP_DPCLK_REG_COUNT) {
      return 0;                                // 不认识的偏移：判不出，按要写处理
    }
    M = W[I].Val >> 16;
    Mask[R] |= M;
    Val[R] = (Val[R] & ~M) | (W[I].Val & M);
  }
  for (I = 0; I < RKG_DISP_DPCLK_REG_COUNT; I++) {
    if ((RkgDispCalcDpClkCurOf(Cur, I) & Mask[I]) != Val[I]) {
      return 0;
    }
  }
  return 1;
}

// VOP_GRF：VOP_CON2 的 bit1 = HDMITX0_ENABLE、bit4 = HDMITX1_ENABLE。整机共享寄存器，hiword 写
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1717、1730]。
#define RKG_DISP_VOP_GRF_PHYS             0xFD5A4000ull
#define RKG_DISP_VOP_GRF_VOP_CON2_OFF     0x08u
#define RKG_DISP_VOP_GRF_HDMITX0_EN       0x00000002u
#define RKG_DISP_VOP_GRF_HDMITX1_EN       0x00000010u

// VO1_GRF 的 CON0：两个口的同步极性都在这一页，hdmi0 在 [6:5]、hdmi1 在 [8:7]；低位是行同步、高位是场同步，
// 负极性置位。hiword 写只动本口的两位 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1678-1686、1716-1732；
// ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6862-6863]。值由 RkgDispCalcVpTiming 的 Polarity 出参按端口给。
#define RKG_DISP_VO_GRF_CON0_OFF          0x00u
#define RKG_DISP_VO_GRF_CON0_POL0_MASK    0x0060u
#define RKG_DISP_VO_GRF_CON0_POL0_SHIFT   5u
#define RKG_DISP_VO_GRF_CON0_POL1_MASK    0x0180u
#define RKG_DISP_VO_GRF_CON0_POL1_SHIFT   7u
// VO1_GRF 的 CON3：hdmi0 的颜色格式 [3:0] 与位深 [7:4]（hiword 写）。值与 dispout_hdmiqp.h 端口 0 表项的
// VoConOff 0x0C、VoColorMask 0xFF 相同；第一个口的快照项表记它，写回按快照值还原编码与位深。
#define RKG_DISP_VO_GRF_CON3_OFF          0x0Cu
#define RKG_DISP_VO_GRF_CON3_COLOR0_MASK  0x00FFu

// VOP2 的共享接口寄存器。hdmi0 占 DSP_IF_EN 的 bit3 与 [17:16]、DSP_IF_CTRL 的 [19:16]；hdmi1 占 DSP_IF_EN 的 bit5
// 与 [19:18]、DSP_IF_CTRL 的 [23:20]；其余位属别的接口，写时一律读改写、一位不动
// [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h:685-704]。
#define RKG_DISP_VOP2_DSP_IF_EN           0x028u
#define RKG_DISP_VOP2_DSP_IF_EN0_MASK     0x00030008u      // bit3 hdmi0_en + [17:16] 的 VP mux
#define RKG_DISP_VOP2_DSP_IF_EN0_VAL      0x00020008u      // en = 1、mux = 2（VP2）
#define RKG_DISP_VOP2_DSP_IF_EN_MASK      0x000C0020u      // bit5 hdmi1_en + [19:18] 的 VP mux
#define RKG_DISP_VOP2_DSP_IF_EN_VAL       0x00040020u      // en = 1、mux = 1（VP1）
#define RKG_DISP_VOP2_DSP_IF_CTRL         0x02Cu
#define RKG_DISP_VOP2_DSP_IF_CTRL0_MASK   0x000F0000u      // [19:16] = hdmi0 的 dclk/pixclk 分频
#define RKG_DISP_VOP2_DSP_IF_CTRL0_VAL    0x00060000u      // dclk_div = 2、pixclk_div = 1（与 hdmi1 同值）
#define RKG_DISP_VOP2_DSP_IF_CTRL_MASK    0x00F00000u      // [23:20] = hdmi1 的 dclk/pixclk 分频
#define RKG_DISP_VOP2_DSP_IF_CTRL_VAL     0x00600000u      // dclk_div = 2、pixclk_div = 1

// 目标 2（DP0）在 DSP_IF_EN 与 DSP_IF_POL 里的字段 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/
// rockchip_drm_vop2.h:688、:712；rockchip_vop2_reg.c:1770-1776]：
//   DSP_IF_EN：bit0 使能、bit13:12 选视频端口（目标 2 用 VP0，写 0）；
//   DSP_IF_POL：bit10:8 是 DP0 的同步极性，bit8 行同步正、bit9 场同步正（正极性置 1，与两个 HDMI 口的 VO1_GRF
//   字段相反 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop.h]）。bit28 是 CFG_DONE_IMD（立即生效）：
//   本接口的读改写不动它；关 DP0 使能那一笔另按掩码把它写成 1，与固件留下的值相同（dispout_vop2.c 的
//   RkgDispDpIfOff），使已进待机的 VP0 也取走接口位。
// 写入用整字读改写：两个字段与两个 HDMI 口的字段不重叠。
#define RKG_DISP_VOP2_DSP_IF_EN_DP0_MASK  0x00003001u      // bit0 dp0_en + [13:12] 的 VP mux
#define RKG_DISP_VOP2_DSP_IF_EN_DP0_EN    0x00000001u      // bit0：dp0 使能
#define RKG_DISP_VOP2_DSP_IF_EN_DP0_ON    0x00000001u      // en = 1、mux = 0（VP0）
#define RKG_DISP_VOP2_DSP_IF_POL          0x030u
#define RKG_DISP_VOP2_DSP_IF_POL_DP0_MASK 0x00000700u      // [10:8] = dp0 的行、场同步极性
#define RKG_DISP_VOP2_DSP_IF_POL_DP0_SHIFT 8u
#define RKG_DISP_VOP2_DSP_IF_POL_HSYNC_POS 0x00000001u     // bit8：行同步正
#define RKG_DISP_VOP2_DSP_IF_POL_VSYNC_POS 0x00000002u     // bit9：场同步正
#define RKG_DISP_VOP2_DSP_IF_POL_CFG_DONE_IMD 0x10000000u  // bit28：立即生效；关 DP0 使能那一笔按掩码写 1，其余读改写保留

// 混合器：每个 VP 的 port mux 占 4 位（[3:0] VP0、[7:4] VP1、[11:8] VP2）；混合槽总数 = 7（EDK2 的 NrMixers）。
// OVL_PORT_SEL 是共享寄存器，只读。
#define RKG_DISP_VOP2_OVL_PORT_SEL        0x608u
#define RKG_DISP_VOP2_OVL_PORT_MUX_MASK   0x0000000Fu
#define RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(Vp) ((Vp) * 4u)
#define RKG_DISP_VOP2_NR_MIXERS           7u

// pre_scan_max_dly：RK3588 的 VP0、VP1 带 HDR 表，无 HDR 时取 sdr2sdr 一档 54；VP2、VP3 没有 HDR 表，取第一档 52
// [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3048、3062、3078、3089；rockchip_drm_vop2.c:14645-14660]。
// 第二个口是 VP1、第一个口是 VP2、目标 2（DP）是 VP0。开发板读回第一个口固件设的 BG_MIX_CTRL（0x6E8）为 0x34000000，
// 即 bg_dly 52。按端口取值见 RkgDispCalcVpPortParam，VP0 由 RkgDispCalcDpVpTiming 直接取本值。
#define RKG_DISP_VP0_PRE_SCAN_MAX_DLY     54u
#define RKG_DISP_VP1_PRE_SCAN_MAX_DLY     54u
#define RKG_DISP_VP2_PRE_SCAN_MAX_DLY     52u

// 点亮时写的固定分频：接口分频（DSP_IF_CTRL）与 DSP_CLK_CTRL 的 out 分频在像素时钟上限 600 MHz 内都取这一组；
// core 分频随编码（4:2:0 的 dclk 是像素时钟的一半，core 分频减一档）。参考对 HDMI 用 PHY 时钟的上限是
// VOP2_MAX_DCLK_RATE × 8 / bpc [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1901-1904]。
#define RKG_DISP_VOP2_VP_CLK_CTRL(Vp)     (RKG_DISP_VOP2_VP_BASE(Vp) + 0x0Cu)   // DSP_CLK_CTRL
#define RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK 0x00000003u    // [1:0] core 分频，值是 log2(分频)
#define RKG_DISP_VOP2_VP_CLK_CTRL_OUT_MASK 0x0000000Cu     // [3:2] out 分频，值是 log2(分频)
#define RKG_DISP_VOP2_VP_CLK_CTRL_OUT_SHIFT 2u             // out 分频在 DSP_CLK_CTRL 里的最低位
#define RKG_DISP_VOP2_VP_CLK_CTRL_DIV     0x00000002u      // core div 4（log2 = 2）/ out div 0：RGB 与 YUV422/444
#define RKG_DISP_VOP2_VP_CLK_CTRL_DIV_420 0x00000001u      // core div 2（log2 = 1）：YUV420 的 dclk 是像素时钟的一半
// 目标 2（DP）的 DSP_CLK_CTRL：RGB 四像素模式，core 与 out 分频都取 4（log2 = 2，值 0xA）。
// rk3588_calc_cru_cfg 的 DP 分支把 dclk_out 定为像素时钟的 1/4、CRU 的 dclk 定为像素时钟本身，
// dclk_core_div = dclk_rate / (像素时钟/4) = 4、dclk_out_div = 4
// [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1612-1625、1650-1654]。
#define RKG_DISP_VOP2_VP_CLK_CTRL_DP      0x0000000Au
// DSP_CTRL 里由视频端口一层整字算出的位（RkgDispCalcVpDspCtrl）：standby、R2Y、两位交换、OUT_MODE、P2I、场极性、隔行与
// 全部抖动位（[20:16]）。其余位（开表 bit28、表更新 bit22 等）属别的模块，按现值保留。位置与 Linux 一致
// [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h:640-654；
// ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:2828-2831、2922-2925 的 RK3588 VP1、VP2 字段表]。
// bit5 与 bit7 是隔行的两场取数；bit6 是场极性（本驱动写 1，与厂商内核与主线的 RW/FIELD_POL 取值相同）
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:650-653；rockchip_drm_vop2.c:1846-1856 的 dsp_ctrl 拼接]。
#define RKG_DISP_VOP2_VP_DSP_CTRL_P2I        0x00000020u   // bit5
#define RKG_DISP_VOP2_VP_DSP_CTRL_FIELD_POL  0x00000040u   // bit6
#define RKG_DISP_VOP2_VP_DSP_CTRL_INTERLACE  0x00000080u   // bit7
#define RKG_DISP_VOP2_VP_DSP_CTRL_PRE_DITHER 0x00010000u   // bit16 pre_dither_down_en
#define RKG_DISP_VOP2_VP_DSP_CTRL_DITHER     0x00020000u   // bit17 dither_down_en
#define RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_SEL_MASK  0x000C0000u   // [19:18] dither_down_sel
#define RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_SEL_SHIFT 18u
#define RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_MODE      0x00100000u   // bit20 dither_down_mode
// dither_down_sel 与 dither_down_mode 的取值 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop.h]：
// enum dither_down_mode_sel 的 DITHER_DOWN_ALLEGRO = 0、DITHER_DOWN_FRC = 1；enum dither_down_mode 的
// RGB888_TO_RGB565 = 0、RGB888_TO_RGB666 = 1。
#define RKG_DISP_VOP2_DITHER_DOWN_ALLEGRO    0u
#define RKG_DISP_VOP2_DITHER_DOWN_FRC        1u
#define RKG_DISP_VOP2_DITHER_RGB888_TO_RGB565 0u
#define RKG_DISP_VOP2_DITHER_RGB888_TO_RGB666 1u
#define RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_ALL \
  (RKG_DISP_VOP2_VP_DSP_CTRL_PRE_DITHER | RKG_DISP_VOP2_VP_DSP_CTRL_DITHER | \
   RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_SEL_MASK | RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_MODE)
#define RKG_DISP_VOP2_VP_DSP_CTRL_OWN \
  (RKG_DISP_VOP2_VP_STANDBY | RKG_DISP_VOP2_VP_DSP_CTRL_R2Y | RKG_DISP_VOP2_VP_DSP_CTRL_RB_SWAP | \
   RKG_DISP_VOP2_VP_DSP_CTRL_RG_SWAP | RKG_DISP_VOP2_VP_DSP_CTRL_OUT_MASK | RKG_DISP_VOP2_VP_DSP_CTRL_P2I | \
   RKG_DISP_VOP2_VP_DSP_CTRL_FIELD_POL | RKG_DISP_VOP2_VP_DSP_CTRL_INTERLACE | RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_ALL)

// 视频端口一层按端口取的常量。端口 0 = VP2（hdmi0），端口 1 = VP1（hdmi1）。CruMask 为 0 表示这一口的像素时钟源
// 不由视频端口一层切（第一个口的 dclk 源由固件设好），点亮与撤回跳过 CRU 一步。
typedef struct _RKG_DISP_VP_PORT_PARAM {
  uint32_t PreScanMaxDly;  // pre_scan_max_dly
  uint32_t PolMask;        // VO1_GRF CON0 里本口的极性字段
  uint32_t PolShift;       // 极性字段的最低位
  uint32_t VopCon2En;      // VOP_GRF VOP_CON2 里本口的 HDMITX 使能位
  uint32_t IfEnMask;       // DSP_IF_EN 里本口的字段
  uint32_t IfEnVal;
  uint32_t IfCtrlMask;     // DSP_IF_CTRL 里本口的分频字段
  uint32_t IfCtrlVal;
  uint32_t CruOff;         // CRU 里本口 dclk 源选择寄存器的偏移
  uint32_t CruMask;        // dclk 源字段；0 = 视频端口一层不切
  uint32_t CruShift;
  uint32_t CruVal;         // 选 PHY 像素时钟时的字段值（已移位）
} RKG_DISP_VP_PORT_PARAM;
// 后处理区在 VP 块内的偏移（+0x34～+0x40）；LINE_FLAG 与 BG_MIX_CTRL 不按 VP 块基址排，每 VP 各差 4 字节
// （VP1 0x74 / 0x6E4，VP2 0x78 / 0x6E8）。点亮序列与按模式算后处理五笔的纯函数共用这组偏移。
#define RKG_DISP_VOP2_VP_POST_HACT(Vp)      (RKG_DISP_VOP2_VP_BASE(Vp) + 0x34u)
#define RKG_DISP_VOP2_VP_POST_VACT(Vp)      (RKG_DISP_VOP2_VP_BASE(Vp) + 0x38u)
#define RKG_DISP_VOP2_VP_POST_SCL_FAC(Vp)   (RKG_DISP_VOP2_VP_BASE(Vp) + 0x3Cu)
#define RKG_DISP_VOP2_VP_POST_SCL_CTRL(Vp)  (RKG_DISP_VOP2_VP_BASE(Vp) + 0x40u)
// 隔行的第二场有效区（+0x44，第一场在 +0x38）与两个场时序寄存器（+0x58、+0x5C）。隔行时 VOP2 由 P2I
// 把整帧逐行取数转成两场输出，第一场的行时序写在 +0x48～+0x54，两场的场时序另写这两个寄存器
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:500、505-506；rockchip_drm_vop2.c:1700-1745、1759-1890]。
#define RKG_DISP_VOP2_VP_POST_VACT_F1(Vp)   (RKG_DISP_VOP2_VP_BASE(Vp) + 0x44u)
#define RKG_DISP_VOP2_VP_VS_ST_END_F1(Vp)   (RKG_DISP_VOP2_VP_BASE(Vp) + 0x58u)
#define RKG_DISP_VOP2_VP_VACT_ST_END_F1(Vp) (RKG_DISP_VOP2_VP_BASE(Vp) + 0x5Cu)
#define RKG_DISP_VOP2_VP_LINE_FLAG(Vp)      (0x070u + ((Vp) * 4u))
#define RKG_DISP_VOP2_VP_BG_MIX(Vp)         (0x6E0u + ((Vp) * 4u))
#define RKG_DISP_VOP2_VP_POST_SCL_FAC_1TO1 0x10001000u     // 1:1 → 4096 << 16 | 4096
#define RKG_DISP_VOP2_VP_LINE_FLAG_NUM0   0x1FFFu          // LINE_FLAG 的 [12:0] 是比较值，其余位保留
#define RKG_DISP_VP_POST_WRITES            5u              // 后处理四笔 + BG_MIX_CTRL 的 bg_dly

// 时序写表的容量：RkgDispCalcVpTiming 一次填四个时序寄存器加 PRE_SCAN_HTIMING（逐行 5 笔），隔行再加
// DSP_VS_ST_END_F1 与 DSP_VACT_ST_END_F1 两笔（共 7 笔）。容量按最大 7 笔开；算法按模式回实际笔数，容量不够时
// 它返回 0、一个字都不写，点亮序列据此拒绝，不会半组写进去。
#define RKG_DISP_VP_TIMING_WRITES         7u

// ---- 图层绑定 -----------------------------------------------------------------------------------------------------
// 绑定按（窗口, 端口）取参数：端口参数在 RkgDispPortHw，窗口参数是本节的表。出处：
//   * 八个窗口的 WinOffset / LayerSelWinID / WinSelPortOffset 见 docs/external/vop2-hdmi/README.md 的
//     "窗口、编号与各口的分配"（开发板 dmesg 转储 + 厂商 rk3588_vop_win_data）；ESMART0 的 ID 2 与归属序号 4
//     在本地另有核实：archive/display/vop2.c:477-480。
//   * 窗口块内的寄存器偏移与写入值见 archive/display/vop2.c:461-507（RK3568_ESMART0_* 与 SetMode 的取值）。
//   * 共享寄存器 OVL_LAYER_SEL 0x604、OVL_PORT_SEL 0x608 见 archive/display/vop2.c:476-477。
//
// 表按窗口编号升序。RK3588 没有编号 4、5 的窗口（那是 RK3568 的 SMART0、SMART1），所以表里跳开这两个号。

#define RKG_DISP_LAYER_WIN_COUNT          8u     // 表项数
#define RKG_DISP_LAYER_WRITES             11u    // 一个窗口绑一次要写的窗口寄存器笔数

#define RKG_DISP_WIN_CLUSTER0             0u     // 编号 = 设备树 plane-mask 的位号 = 开发板的 phy id
#define RKG_DISP_WIN_CLUSTER1             1u
#define RKG_DISP_WIN_ESMART0              2u     // 第二个口的桌面窗口（VP1）
#define RKG_DISP_WIN_ESMART1              3u
#define RKG_DISP_WIN_CLUSTER2             6u
#define RKG_DISP_WIN_CLUSTER3             7u
#define RKG_DISP_WIN_ESMART2              8u     // 第一个口的桌面窗口（VP2）
#define RKG_DISP_WIN_ESMART3              9u

// DeskCluster 开关（注册表 DWORD 位掩码，缺省 0，见 dispout.h 的 RKG_DISP_REG_DESK_CLUSTER）的位定义。
// 两个口各自只认自己那一位，其它位不起作用。位常量放本头：图层池（dispout_mpo.h 一侧）与显示上下文
// （dispout.h 一侧）都要用它，两边不能各写一份。
#define RKG_DISP_DESK_CL_VP0              0x1u    // bit0：第一个口接管之后桌面换到 CLUSTER2（换窗路径接线）
#define RKG_DISP_DESK_CL_VP1              0x2u    // bit1：第二个口的桌面绑 CLUSTER1，叠加平面改 ESMART0、ESMART1

// 第一个口换桌面窗口的结果码（RkgDispCalcPort0DeskFwdPlan 的回值、RKG_DISP.DeskSwLastResult 与
// 0xE03 尾块的 LastResult）。名字见 RkgDispCalcDeskSwName（dispout_calc.c）。放本头的理由同上：换窗计划
// （dispout_calc.c）与主机单测（test/hosttest_disp.c，只包含本头）都要用。
#define RKG_DISP_DESK_R_OK         0u   // 提交确认且读回一致
#define RKG_DISP_DESK_R_OFF        1u   // DeskCluster bit0 没设：缺省桌面，不换（不写日志）
#define RKG_DISP_DESK_R_NOTAKEN    2u   // 第一个口没接管（FwScanPa 不可用），没有可搬的地址
#define RKG_DISP_DESK_R_STANDBY    3u   // VP2 在待机：提交位不会自清，换窗无从确认
#define RKG_DISP_DESK_R_NOSNAP     4u   // 没有第一个口快照（或缺 REGION0_CTRL 那项），写回没有基准
#define RKG_DISP_DESK_R_NOCLUSTER  5u   // 快照缺 CLUSTER2/CLUSTER3/混合器项（ClusterValid = 0），bit0 不生效
#define RKG_DISP_DESK_R_STATE      6u   // 当前记录不是 ESMART2/CLUSTER2：层序不是可用的样子
#define RKG_DISP_DESK_R_BADMST     7u   // 读回的扫描地址不可用（0、≥ 4 GiB、非页对齐）或窗口几何读不出
#define RKG_DISP_DESK_R_POWER      8u   // CLUSTER 电源域核对不过（父域 CLUSTER0 或本域关着）
#define RKG_DISP_DESK_R_TABLE      9u   // Cluster 打开写表拒绝（结论码在日志里）
#define RKG_DISP_DESK_R_TIMEOUT   10u   // 提交位没自清（100 ms 预算）
#define RKG_DISP_DESK_R_MISMATCH  11u   // 读回比对不符：正向当场按快照写回（ESMART2 开、CLUSTER2 关）
#define RKG_DISP_DESK_R_SCALE     12u   // 第 6 步：本次窗口几何的缩放 Cluster 窗口做不了（倍率超过 4 等），留在 ESMART2

// 接管时第一个口的桌面换到 CLUSTER2 的两条路（RkgDispCalcPort0DeskTakeoverHow 的回值）。
#define RKG_DISP_DESK_TAKE_LIVE    0u   // ESMART2 正在扫描固件帧缓冲：按同一地址与几何当场打开 CLUSTER2
#define RKG_DISP_DESK_TAKE_CLOSED  1u   // VP2 不出帧或桌面窗口已关：只关两个窗口、写层序、改记录

typedef struct _RKG_DISP_LAYER_WIN {
  uint32_t Id;             // 窗口编号：设备树 plane-mask 的位号，也是本表的查找键
  uint32_t Offset;         // WinOffset：窗口寄存器块在 VOP2 窗内的偏移
  uint32_t LayerSelId;     // LayerSelWinID：OVL_LAYER_SEL 每 4 位里代表本窗口的值
  uint32_t PortOffset;     // WinSelPortOffset：OVL_PORT_SEL 里本窗口归属字段的序号
} RKG_DISP_LAYER_WIN, *PRKG_DISP_LAYER_WIN;

// 八项与 docs/external/vop2-hdmi/README.md 的表逐项相同，主机单测逐项核对。
static const RKG_DISP_LAYER_WIN RkgDispLayerWin[RKG_DISP_LAYER_WIN_COUNT] = {
    { RKG_DISP_WIN_CLUSTER0, 0x1000u, 0u, 0u },
    { RKG_DISP_WIN_CLUSTER1, 0x1200u, 1u, 1u },
    { RKG_DISP_WIN_ESMART0,  0x1800u, 2u, 4u },
    { RKG_DISP_WIN_ESMART1,  0x1A00u, 3u, 5u },
    { RKG_DISP_WIN_CLUSTER2, 0x1400u, 4u, 2u },
    { RKG_DISP_WIN_CLUSTER3, 0x1600u, 5u, 3u },
    { RKG_DISP_WIN_ESMART2,  0x1C00u, 6u, 6u },
    { RKG_DISP_WIN_ESMART3,  0x1E00u, 7u, 7u },
};

// 窗口寄存器块内的偏移（archive/display/vop2.c:461-471，ESMART0 的 RegOffset = 0）。
#define RKG_DISP_WIN_CTRL0_OFF            0x00u    // RGB2YUV_EN bit1、CSC_MODE [3:2]
#define RKG_DISP_WIN_CTRL1_OFF            0x04u    // YMIRROR_EN bit31
#define RKG_DISP_WIN_AXI_CTRL_OFF         0x08u    // 只读进日志
#define RKG_DISP_WIN_REGION0_CTRL_OFF     0x10u    // WIN_EN bit0、WIN_FORMAT [5:1]、GT2/GT4 bit8/bit9
#define RKG_DISP_WIN_YRGB_MST_OFF         0x14u
// 色度平面的扫描地址：半平面格式（NV12、NV16、NV24）的 UV 起点，见本文件末尾的 YUV 窗口位
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15163-15170]。
#define RKG_DISP_WIN_MST_CBCR_OFF         0x18u
#define RKG_DISP_WIN_VIR_OFF              0x1Cu    // 行距，单位 32 位字
#define RKG_DISP_WIN_ACT_INFO_OFF         0x20u
#define RKG_DISP_WIN_DSP_INFO_OFF         0x24u
#define RKG_DISP_WIN_DSP_ST_OFF           0x28u
#define RKG_DISP_WIN_SCL_CTRL_OFF         0x30u
#define RKG_DISP_WIN_SCL_FACTOR_OFF       0x34u
#define RKG_DISP_WIN_SCL_FACTOR_CBCR_OFF  0x38u    // 色度一组两个轴的缩放因子，位布局同 SCL_FACTOR_YRGB

// 绑定时写的固定几何与格式：1920×1080 的 ARGB8888 全屏扫描缓冲（archive/display/vop2.c:488-507）。
// 几何按 EDID 模式取（RkgDispCalcLayerGeom 算宽高、行距与行同步宽度），这几个常量只作 1080p60 的
// 参照值（主机单测的金标准与文档举例用），不再写进窗口寄存器。
#define RKG_DISP_LAYER_WIDTH              1920u
#define RKG_DISP_LAYER_HEIGHT             1080u
#define RKG_DISP_LAYER_PITCH              7680u                              // 1920 × 4 字节
#define RKG_DISP_LAYER_LEN                (RKG_DISP_LAYER_PITCH * RKG_DISP_LAYER_HEIGHT)   // 8,294,400
#define RKG_DISP_LAYER_VIR                (RKG_DISP_LAYER_PITCH / 4u)       // 1920 个 32 位字

// 写入值。Mask = 0xFFFFFFFF 是整字写，否则读改写（同一寄存器里的其它位属别的功能或别的窗口的配置）。
// 1:1 不缩放、ARGB8888、不开镜像、RGB 输出 CSC_BT709L、打开 WIN_EN（archive/display/vop2.c:498-507）。
#define RKG_DISP_LAYER_ANY                0xFFFFFFFFu
#define RKG_DISP_LAYER_SCL_FACTOR         0x00000000u
#define RKG_DISP_LAYER_SCL_CTRL_MASK      0x000000FFu
#define RKG_DISP_LAYER_SCL_CTRL           0x00000044u
#define RKG_DISP_LAYER_CTRL1_MASK         0x80000000u
#define RKG_DISP_LAYER_FMT_MASK           0x0000033Eu
#define RKG_DISP_LAYER_FMT_ARGB8888       0x00000000u
#define RKG_DISP_LAYER_WIN_EN             0x00000001u
#define RKG_DISP_LAYER_CTRL0_MASK         0x0000000Eu
#define RKG_DISP_LAYER_CTRL0_CSC709L      0x00000004u
// REGION0_CTRL 的竖向隔行取位（GT2/GT4）：源高不小于目标高 2 倍的缩小时隔 1 行取（bit8）、
// 不小于 4 倍时隔 3 行取（bit9），两档互斥
// [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_setup_scale 的 ygt2/ygt4）]。
#define RKG_DISP_LAYER_GT2                0x00000100u
#define RKG_DISP_LAYER_GT4                0x00000200u
// REGION0_CTRL 里 YUV 平面才用的三位：UV 交换（bit16）、垂直隔行取样的色度两档（bit10、bit11）。
// 色度两档是"色度源高不小于目标高 2 倍/4 倍时隔行取"，本驱动不置（写 0），清位时要一起清
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15051-15104]。
#define RKG_DISP_LAYER_UV_SWAP            0x00010000u
#define RKG_DISP_LAYER_CBCR_GT2           0x00000400u
#define RKG_DISP_LAYER_CBCR_GT4           0x00000800u

// ---- 线路格式输出：YCbCr 的窗口位 ------------------------------------------------------------------
// Esmart/Smart 窗口的 CTRL0：bit1 R2Y、[3:2] CSC 模式（0 = BT601L、1 = BT709L、2 = BT601F、3 = BT2020）。
// Cluster 窗口的 WIN_CTRL0：bit9 R2Y、[11:10] CSC 模式。编码取值与 VO GRF 的编码字段同值：
// RGB 0、YUV422 1、YUV444 2、YUV420 3（RKG_DISP_WIRE_* 同值）。
#define RKG_DISP_WIN_CTRL0_R2Y            0x00000002u
#define RKG_DISP_WIN_CTRL0_CSC_MASK       0x0000000Cu
#define RKG_DISP_WIN_CTRL0_CSC_SHIFT      2u
#define RKG_DISP_CL_CTRL0_R2Y             0x00000200u
#define RKG_DISP_CL_CTRL0_CSC_MASK        0x00000C00u
#define RKG_DISP_CL_CTRL0_CSC_SHIFT       10u
// CSC 模式的取值（EDK2 Vop2Dxe.h 的 VOP2_CSC_FORMAT）。
#define RKG_DISP_CSC_BT601L               0u
#define RKG_DISP_CSC_BT709L               1u
#define RKG_DISP_CSC_BT601F               2u
#define RKG_DISP_CSC_BT2020               3u

// 一条路径记在目标上的线路格式（时序提交入口在提交本体之前写成 pending，本体取完提交前的记录后写进 Tgt[]）。
typedef struct _RKG_DISP_SET_TIMING_REC {
  uint32_t Valid;        // 1 = 这条路径收下并已生效
  uint32_t Update;       // Input.VidPnPathUpdates 原值
  uint32_t Active;       // Input.Active
  uint32_t Encoding;     // RKG_DISP_WIRE_*
  uint32_t Bits;         // 8 / 10 / 12（记录值；实际位深由 DSP-CLR 的策略定）
  uint32_t ColorSpace;   // OutputWireColorSpace
} RKG_DISP_SET_TIMING_REC, *PRKG_DISP_SET_TIMING_REC;
// 一次提交里要写成记录的一条路径。Valid/Update/Active/Encoding/Bits/ColorSpace 与时序提交入口解出的输出一致。
typedef struct _RKG_DISP_SET_TIMING_REC_IN {
  uint32_t Target;
  uint32_t Valid;
  uint32_t Update;
  uint32_t Active;
  uint32_t Encoding;
  uint32_t Bits;
  uint32_t ColorSpace;
} RKG_DISP_SET_TIMING_REC_IN, *PRKG_DISP_SET_TIMING_REC_IN;
// VP 级 DSP_CTRL 以外的三笔写（OVL_CTRL 的本 VP 位、DSP_BG、DSP_CLK_CTRL 的 core 分频）。编码为 RGB 时写 0 或起点值
// （CLK_CTRL 返回 0x2）。DSP_CTRL 由 RkgDispCalcVpDspCtrl 整字算。
#define RKG_DISP_YUV_VP_WRITES            3u

// 混合槽：OVL_LAYER_SEL 每 4 位一个槽，槽号小的在下；port mux 是本 VP 最后一个槽号，8 = 该 VP 没有层。
// 槽号 0～7 共八个：开发板 OVL_PORT_SEL 0xa5a47738 的 VP2 mux = 7、OVL_LAYER_SEL 0x76543210 的槽 4～7
// 都在用（开发板实测），所以这里另有槽数 8；
// RKG_DISP_VOP2_NR_MIXERS = 7 只用于 bg_ovl_dly 的 Linux 算式，不是槽数。
#define RKG_DISP_LAYER_SLOT_COUNT         8u
#define RKG_DISP_LAYER_MUX_NONE           8u     // port mux 的"没有层"取值
#define RKG_DISP_VOP2_OVL_LAYER_SEL       0x604u
#define RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK 0x0000000Fu
#define RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(Slot) ((Slot) * 4u)
#define RKG_DISP_VOP2_OVL_PORT_OWNER_MASK 0x00000003u
#define RKG_DISP_VOP2_OVL_PORT_OWNER_SHIFT(PortOffset) (16u + ((PortOffset) * 2u))

// BG_MIX_CTRL 的 [31:24] 是 bg_dly，其余位属别的功能，只读改写这一组。
#define RKG_DISP_VOP2_BG_MIX_DLY_MASK     0xFF000000u
#define RKG_DISP_VOP2_BG_MIX_DLY_SHIFT    24u

// 绑定前的只读核对：ESMART 电源域（SYS_PD_CTRL bit7 = 0 表示没关、SYS_STATUS0 bit15 = 0 表示已上电）
// 与窗口自己的 WIN_EN。出处 archive/display/vop2.c:474-475、:1427-1437。
#define RKG_DISP_VOP2_SYS_PD_CTRL         0x034u
#define RKG_DISP_VOP2_SYS_PD_EN_BIT       7u
#define RKG_DISP_VOP2_SYS_STATUS0         0x060u
#define RKG_DISP_VOP2_ESMART_PD_STATUS_BIT 15u
// SYS_STATUS0 的电源域状态位：CLUSTER0～3 落在 bit8～11（1 = 已关），ESMART 落在 bit15。
// SYS_PD_CTRL 的域位 bit0～3 是 CLUSTER0～3、bit7 是 ESMART。
#define RKG_DISP_VOP2_CLUSTER_PD_STATUS_BIT 8u

// 窗口块：Cluster0～3 与 ESMART0～3 的窗口寄存器在 VOP2 主窗内 0x1000 起、到 0x2400 之前（窗口基址见
// RkgDispLayerWin，最大的是 ESMART3 0x1E00 加块内偏移）。这段寄存器属于 VOP2 的窗口电源域（SYS_PD_CTRL 的五位）：
// 域关着时读写都不做（dispout_pwr.c 的 RkgDispPwrWindowBlocked）。
#define RKG_DISP_VOP2_WIN_BLOCK_FIRST     0x1000u
#define RKG_DISP_VOP2_WIN_BLOCK_END       0x2400u
// 一个窗口的寄存器块长：相邻两个 Cluster 块的基址差（RkgDispLayerWin 的 0x1000、0x1200、0x1400、0x1600）。
#define RKG_DISP_VOP2_WIN_BLOCK_LEN       0x200u

// 绑定的 pre-scan 要用的行同步宽度：按本口正在跑的模式取（同步结束 − 同步起点），这里只留
// 1080p60 的参照值（CEA 的行同步长度 44，archive/display/vop2.c:433），供主机单测的金标准与文档举例用。
#define RKG_DISP_VP1_HSYNC_LEN            44u

// 窗口寄存器的一笔写：Mask = 0xFFFFFFFF 整字写，否则读改写。与 RKG_DISP_BASE_WRITE 分开，因为换基址那两笔
// 从来是整字写，给它加 Mask 会牵动已有的单测。
typedef struct _RKG_DISP_WIN_WRITE {
  uint32_t Off;            // VOP2 窗内偏移
  uint32_t Mask;           // 读改写的位掩码；0xFFFFFFFF = 整字写
  uint32_t Val;            // 整字写值（读改写时要与 Mask 合取）
} RKG_DISP_WIN_WRITE, *PRKG_DISP_WIN_WRITE;

// 把 Esmart 窗口的两个 AXI 读通道号（CTRL1 的 [8:4]、[16:12]，取值来自读通道号表，Ctrl1 是按表算好的 CTRL1 整字）并进
// 这个窗口整张写表的 CTRL1 一笔，掩码取并集，CTRL1 的其它位按写表原样。写表按读改写合入，单独先写会被这一笔盖掉。
// 返回 1 = 并入；不是 Esmart 窗口、表里没有这一笔或参数为空时返回 0，表不动。纯函数。
#define RKG_DISP_WIN_CTRL1_ID_MASK        0x0001F1F0u

// ---- 窗口缩放计划 -------------------------------------------------------------------------------------------------
// 复制模式两个口各用自己的分辨率时，源与目标尺寸不同的口由桌面窗口缩放。缩放计划是纯函数
// （RkgDispCalcScalePlan，定义在 dispout_calc.c）的产出：目标矩形、两轴因子、两轴模式与竖向隔行取档位。
// 规则照 Linux 厂商内核 develop-6.1 的 vop2_scale_factor 与 vop2_setup_scale
// [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c]。
// 缩放方式的取值就是 d3dkmdt.h 的 D3DKMDT_VIDPN_PRESENT_PATH_SCALING 1～4，VidPn 侧直接可用
// [SDK: d3dkmdt.h（D3DKMDT_VIDPN_PRESENT_PATH_SCALING）]。
#define RKG_DISP_SCALE_WIN_ESMART         0u     // ESMART0～3：放大与缩小上限 8 倍
#define RKG_DISP_SCALE_WIN_CLUSTER        1u     // CLUSTER0～3 的 win0：上限 4 倍
// 没有窗口类别、只按 Identity 判的口（第一个口的开关为 0 时）：不属于任何窗口，缩放计划一律拒绝。
#define RKG_DISP_SCALE_WIN_NONE           0xFFFFFFFFu
#define RKG_DISP_SCALE_MAX_SRCW           4096u  // 两类窗口共同的源宽上限

#define RKG_DISP_SCALE_IDENTITY           1u     // D3DKMDT_VPPS_IDENTITY
#define RKG_DISP_SCALE_CENTERED           2u     // D3DKMDT_VPPS_CENTERED
#define RKG_DISP_SCALE_STRETCHED          3u     // D3DKMDT_VPPS_STRETCHED
#define RKG_DISP_SCALE_ARCENTEREDMAX      4u     // D3DKMDT_VPPS_ASPECTRATIOCENTEREDMAX

// 每轴的缩放模式，SCL 的模式位取值（Esmart 在 SCL_CTRL [1:0]/[5:4]，Cluster 在 WIN_CTRL1 [13:12]/[15:14]）。
#define RKG_DISP_SCALE_MODE_NONE          0u
#define RKG_DISP_SCALE_MODE_UP            1u
#define RKG_DISP_SCALE_MODE_DOWN          2u

// 竖向隔行取档位：源高不小于目标高 2 倍时隔 1 行取、不小于 4 倍时隔 3 行取，因子按取行之后的源高算。
#define RKG_DISP_SCALE_SKIP_NONE          0u
#define RKG_DISP_SCALE_SKIP_2             1u     // 隔 1 行取（Esmart 的 REGION0_CTRL bit8、Cluster 的 WIN_CTRL1 bit28）
#define RKG_DISP_SCALE_SKIP_4             2u     // 隔 3 行取（Esmart 的 bit9、Cluster 的 bit29）

// 拒因。拒绝时写出原因（RkgDispCalcScaleName 的固定英文说明），同一原因只写第一次、之后计数由调用方记。
#define RKG_DISP_SCALE_OK                 0u
#define RKG_DISP_SCALE_REJ_PARAM          1u     // 出参为空、源或目标宽高为 0、窗口类别或缩放方式取值不对
#define RKG_DISP_SCALE_REJ_LIMIT          2u     // 两轴倍率之一超过窗口类别的上限（Esmart 8、Cluster 4）
#define RKG_DISP_SCALE_REJ_SRCW           3u     // 源宽超过 4096（两类窗口的源宽上限）
#define RKG_DISP_SCALE_REJ_ODD            4u     // Esmart 横向缩小时源宽或目标宽为奇数（硬件要求两者都是偶数）
#define RKG_DISP_SCALE_REJ_MISMATCH       5u     // 缩放与尺寸不配：IDENTITY 而尺寸不等、CENTERED 而源大于目标

// 缩放支持位：D3DKMDT_VIDPN_PRESENT_PATH_SCALING_SUPPORT 五位的位型（纯函数不包含 WDK 头，
// VidPn 侧按位填进 ScalingSupport）。本驱动不报 CUSTOM，那一位恒 0。
#define RKG_DISP_SCALE_SUP_IDENTITY       0x01u
#define RKG_DISP_SCALE_SUP_CENTERED       0x02u
#define RKG_DISP_SCALE_SUP_STRETCHED      0x04u
#define RKG_DISP_SCALE_SUP_ARCENTEREDMAX  0x08u
#define RKG_DISP_SCALE_SUP_CUSTOM         0x10u

typedef struct _RKG_DISP_SCALE_PLAN {
  uint32_t Result;   // RKG_DISP_SCALE_*：OK 或拒因；拒绝时其余字段无意义
  uint32_t DstX;     // 目标矩形左上角（本口有效区内的像素坐标）
  uint32_t DstY;
  uint32_t DstW;     // 目标矩形宽高：IDENTITY、CENTERED 取源宽高，STRETCHED 取整个目标有效区
  uint32_t DstH;
  uint32_t FactorX;  // SCL_FACTOR_YRGB 的横向因子（[15:0]），不缩放的轴写 0
  uint32_t FactorY;  // 竖向因子（[31:16]）；放大的因子按 16 位小数、双线性缩小按 12 位小数
  uint32_t ModeX;    // 横向模式（RKG_DISP_SCALE_MODE_*，按隔行取之后的源尺寸判）
  uint32_t ModeY;    // 竖向模式
  uint32_t Skip;     // 竖向隔行取档位（RKG_DISP_SCALE_SKIP_*）
} RKG_DISP_SCALE_PLAN, *PRKG_DISP_SCALE_PLAN;

// 窗口几何：写表函数（RkgDispCalcLayerGeom、RkgDispCalcLayerWindowWrites 与 CLUSTER2 的两张桌面写表）的
// 输入。源宽高与行距是窗口取数的缓冲，缩放计划给出显示的目标矩形与缩放寄存器的值；1:1 时目标矩形是
// (0, 0, 源宽, 源高)、因子 0、模式 NONE、不隔行取，写表与改动前逐笔相同。DstW/DstH 是本口时序的有效区
// （缩放计划的输入），CLUSTER2 桌面写表按它核对目标矩形在屏内。
typedef struct _RKG_DISP_WIN_GEOM {
  uint32_t SrcW;            // 源宽
  uint32_t SrcH;            // 源高
  uint32_t Pitch;           // 源行距（字节）
  uint32_t DstW;            // 本口时序的有效区宽
  uint32_t DstH;            // 本口时序的有效区高
  RKG_DISP_SCALE_PLAN Plan;
} RKG_DISP_WIN_GEOM, *PRKG_DISP_WIN_GEOM;

// 复制源的源模式集没收的一条尺寸：哪个目标对它不可行、那个目标当时 pin 住的有效区（没 pin 时为 0，按整张表核对）
// 与拒因：缩放计划的拒因（RKG_DISP_SCALE_REJ_*；目标没有模式表时为 RKG_DISP_SCALE_REJ_PARAM），或
// RKG_DISP_CLONE_REJ_LARGER（尺寸超过复制源的共同上限，见 RkgDispCalcCloneSrcBound）。枚举的日志按它写"为什么不收"。
typedef struct _RKG_DISP_CLONE_SRC_DROP {
  uint32_t Width;
  uint32_t Height;
  uint32_t Target;   // 不可行的目标：0 或 1；超过共同上限时是限住这一维的目标
  uint32_t PinW;     // 该目标 pin 住的有效区；0 = 没 pin
  uint32_t PinH;
  uint32_t Result;   // 拒因
} RKG_DISP_CLONE_SRC_DROP, *PRKG_DISP_CLONE_SRC_DROP;

// 复制源的拒因（只出现在 RKG_DISP_CLONE_SRC_DROP.Result，与 RKG_DISP_SCALE_REJ_* 不重号）：尺寸的宽超过共同上限的宽，
// 或高超过共同上限的高。系统给复制源选源模式时不选这样的尺寸，列进源模式集只会让设置页出现选了必失败的分辨率。
#define RKG_DISP_CLONE_REJ_LARGER         16u

// 第一个口按窗口几何重算一条路径的窗口几何（目标有效区取生效模式）：缩放可行时按缩放计划填，否则返回 0。
// 唤醒重做六步与提交失败换回提交前的模式用它，窗口几何的来源因此只有一处算式。
#define RKG_DISP_P0CHG_NONE  0u   // 生效时序与窗口几何都相同：一笔不写
#define RKG_DISP_P0CHG_LAYER 1u   // 生效时序相同、窗口几何不同：只做第 6 步
#define RKG_DISP_P0CHG_MODE  2u   // 生效时序不同：做六步

// 图层的纯函数输入：一笔绑定要在两个共享寄存器里改的字段，全部以读到的原值为底。
typedef struct _RKG_DISP_LAYER_BIND {
  uint32_t PortSel;        // 读到的 OVL_PORT_SEL
  uint32_t LayerSel;       // 读到的 OVL_LAYER_SEL
  uint32_t Port;           // 端口号（RKG_DISP_PORT0/PORT1）
  uint32_t Window;         // 窗口编号（RKG_DISP_WIN_*）
  uint32_t HDisplay;       // 本口有效宽（pre-scan 用）
  uint32_t HSyncLen;       // 本口行同步宽度（pre-scan 用）
} RKG_DISP_LAYER_BIND, *PRKG_DISP_LAYER_BIND;

// 下面这组常量只在 dispout_calc.c 与 test/hosttest_disp.c 里各写一份（hosttest 不包含 dispout.h），
// 改一处要同时改另一处。0 = 计算成功，其余是拒绝原因。
#define RKG_DISP_LAYER_OK        0u
#define RKG_DISP_LAYER_REJ_WIN   1u   // 窗口编号不存在（RK3588 没有 4、5，10 起也没有）
#define RKG_DISP_LAYER_REJ_PORT  2u   // 端口号越界
#define RKG_DISP_LAYER_REJ_MUX   3u   // 本口的 port mux 与前一口的区间矛盾
#define RKG_DISP_LAYER_REJ_FULL  4u   // 本口的槽用完了，加不进一层

// 图层的绑定计划：槽、归属字段、两笔共享寄存器的读改写值与背景延迟。全部是纯值，写由 dispout_vop2.c 做。
typedef struct _RKG_DISP_LAYER_PLAN {
  uint32_t WinOffset;      // 窗口寄存器块偏移
  uint32_t LayerSelId;     // 本窗口在 OVL_LAYER_SEL 里的值
  uint32_t Vp;             // 端口的视频端口号
  uint32_t PortMux;        // 本口现在的 port mux（8 = 没有层）
  uint32_t FirstSlot;      // 本口槽区间的第一个槽
  uint32_t LastSlot;       // 本口槽区间的最后一个槽（没有层时与 FirstSlot 相同，是空区间）
  uint32_t Slot;           // 本窗口在这次绑定里占的槽
  uint32_t NewMux;         // 写回 OVL_PORT_SEL 的 port mux
  uint32_t OwnerShift;     // OVL_PORT_SEL 里本窗口归属字段的位移
  uint32_t OwnerValue;     // 归属字段的值 = 端口的视频端口号
  uint32_t LayerSelMask;   // 本槽在 OVL_LAYER_SEL 里的掩码
  uint32_t NewLayerSel;    // 写 OVL_LAYER_SEL 的整字（只改本槽那 4 位）
  uint32_t PortSelMask;    // 本口在 OVL_PORT_SEL 里的掩码（port mux 4 位 + 本窗口归属 2 位）
  uint32_t NewPortSel;     // 写 OVL_PORT_SEL 的整字（只改本口那两处）
  uint32_t BgOvlDly;       // (7 − port mux) << 1
  uint32_t BgDly;          // pre_scan_max_dly − bg_ovl_dly
  uint32_t PreScan;        // PRE_SCAN_HTIMING 的整字
  uint32_t WindowWrites;   // 窗口寄存器的笔数
} RKG_DISP_LAYER_PLAN, *PRKG_DISP_LAYER_PLAN;

// ---- 第二个口的上电前提 ---------------------------------------------------------------------------------------------
// 点亮第二个口之前要核对的只读前提：电源域、hdmi1 与 PHY1 的时钟门、HPD 电平与接口位。出处是 archive/display/hw.c 的
// 只读探测与 Hdmi1Light 的门条件。驱动不开电源域、不开时钟门，所以这些项必须由固件或别的驱动预先满足；
// 不满足时调用者不点亮。本模块只读核对、只记日志。
//
// CRU 门位（GFLAGS 语义：bit = 0 门开、1 门关；archive/display/hw.c:223-247、:128-145）。
#define RKG_DISP_CRU_GATE_CON(n)           (0x800u + 4u * (n))
#define RKG_DISP_CRU_GATE59_VO1_BITS       ((1u << 2) | (1u << 4) | (1u << 9))  // VO1 行：HCLK/PCLK_VO1_ROOT、HCLK_VO1
#define RKG_DISP_CRU_GATE59_VO1GRF_BIT     12u    // PCLK_VO1GRF（VO1_GRF 守卫）
#define RKG_DISP_CRU_GATE61_HDMITX1_BIT    2u     // PCLK_HDMITX1（hdmi1 行走守）
#define RKG_DISP_CRU_GATE61_HDMITX1_REF_BIT 7u    // CLK_HDMITX1_REF（读 EDID 前要开）
#define RKG_DISP_CRU_GATE72_PCLK_HDPTX1_BIT 6u    // PCLK_HDPTX1
#define RKG_DISP_CRU_GATE73_HDMIHDP1_BIT   13u    // CLK_HDMIHDP1

// PMU1 电源域（archive/display/hw.c:256-262）：+0x150 是请求位（bit = 0 请求开），+0x290 是上电完成位（bit = 1 已完成）。
#define RKG_DISP_PMU1_PHYS                 0xFD8D8000ull
#define RKG_DISP_PMU1_LEN                  0x1000u
#define RKG_DISP_PMU1_PWR_OFF              0x150u
#define RKG_DISP_PMU1_STATUS_OFF           0x290u
#define RKG_DISP_PMU1_PD_VO1_BIT           3u     // +0x150 bit3
#define RKG_DISP_PMU1_PD_VO1_ST_BIT        18u    // +0x290 bit18

// PMU1CRU 的 PCLK_GPIO0 门（archive/display/hw.c:249-250）：bit = 0 门开。第二个口的 TX_ON 在 GPIO0。
#define RKG_DISP_PMU1CRU_GATE5_OFF         0x814u
#define RKG_DISP_PMU1CRU_GATE5_PCLK_GPIO0_BIT 5u

// SYS_GRF 的 HPD 电平（archive/display/hw.c:265-269）：+0x384 bit24 = HDMI1 HPD；同一个寄存器的 bit16 = HDMI0 HPD
// （端口 0 也读它，两个位的来历见文末"每口的 HPD 电平位"一节）。
#define RKG_DISP_SYS_GRF_PHYS              0xFD58C000ull
#define RKG_DISP_SYS_GRF_SOC_STATUS1_OFF   0x384u
#define RKG_DISP_SYS_GRF_HDMI1_HPD_BIT     24u
#define RKG_DISP_SYS_GRF_HDMI0_HPD_BIT     16u

// VOP2 的 DSP_IF_EN bit5 = hdmi1_en。固件在用它（= 1）时不许点亮第二个口。
#define RKG_DISP_VOP2_DSP_IF_HDMI1_EN      0x00000020u

// ---- 第一个口快照 ---------------------------------------------------------------------------------------------------
// 快照只读一次，按“点亮顺序”把第一个口要恢复的寄存器排成一张项表；RkgDispRestorePort0 倒着走这张表，所以写回
// 顺序与点亮顺序相反。块顺序：PHY0 锁相环 → VOP2 接口位 → VP2 时序与层序 → HDMI0 控制器 → ESMART2 窗口几何
// （换模式第 6 步最后写图层，写回就最先写它；这一块末尾接光标图层的 6 项，再接 CLUSTER2、CLUSTER3 的窗口项
// 与混合器 4、5 的四个 Alpha——写回先关两个 Cluster，再写 ESMART2 的项）。
// 项表本体与取值函数是纯函数（dispout_calc.c），读寄存器与按表写回由 dispout_mode.c 做，读到的值存在
// RKG_DISP.Port0Snap（dispout.h）。主机单测逐项核对寄存器、掩码与顺序。
//
// 两个基址在端口表那一节定义（RKG_DISP_HDMI0_PHYS、RKG_DISP_PHY0_PHYS），端口表填同样的值：
//   * HDMI0 0xFDE80000，控制器一页（RKG_DISP_HDMIQP_HDMI_LEN）。只访问第二个口已经访问过的偏移，
//     访问 0xB0 以上的偏移之前先读 CMU_STATUS（dispout_hdmiqp.h:36-42 的同一守卫）。
//   * PHY0 0xFED60000，与 PHY1 同长（RKG_DISP_PHY_WIN_LEN）。

// 块号。值就是点亮顺序，写回按它倒序；写回序列里最后一笔 VOP2 影子寄存器（接口位、VP2、ESMART2 三块）之后
// 发 CFG_DONE（见 RkgDispCalcSnapCommitAfter）。
#define RKG_DISP_SNAP_BLK_PHY              0u
#define RKG_DISP_SNAP_BLK_IF               1u
#define RKG_DISP_SNAP_BLK_VP2              2u
#define RKG_DISP_SNAP_BLK_HDMI             3u
#define RKG_DISP_SNAP_BLK_WIN              4u    // 窗口块：ESMART2、光标、CLUSTER2/3 与混合器 4/5（VOP2 主窗内的影子寄存器）
#define RKG_DISP_SNAP_BLK_GRF              5u    // VO1_GRF：第一个口的同步极性（CON0 [6:5]）与颜色字段（CON3 [7:0]），hiword 写
#define RKG_DISP_SNAP_BLK_COUNT            6u

// 一项 = 块、块内序号、块内偏移与读改写的位掩码。Mask = 0xFFFFFFFF 表示整字写。
// 快照存的是“原值 & Mask”，写回时按 (现值 & ~Mask) | 原值 合入，别的口的字段一位不动。
typedef struct _RKG_DISP_SNAP_ITEM {
  uint32_t Block;          // RKG_DISP_SNAP_BLK_*
  uint32_t Slot;           // 块内序号：PHY 0～11、IF 0～1、VP2 0～15、HDMI 0～10、WIN 0～42、GRF 0
  uint32_t Off;            // 块内偏移（相对本块基址）
  uint32_t Mask;           // 读改写的位掩码；0xFFFFFFFF = 整字
} RKG_DISP_SNAP_ITEM, *PRKG_DISP_SNAP_ITEM;

// 每块的项数。项表在 dispout_calc.c 按 RKG_DISP_SNAP_ITEM_COUNT 定长，多一项少一项都编不过；
// 存值的数组容量（dispout.h 的 RKG_DISP_SNAP_*_MAX）由 dispout_mode.c 的 C_ASSERT 核对。
#define RKG_DISP_SNAP_PHY_COUNT            12u   // 锁相环的 8 个整字与 4 处读改写
#define RKG_DISP_SNAP_IF_COUNT             2u    // DSP_IF_CTRL 与 DSP_IF_EN 里 hdmi0 的字段
#define RKG_DISP_SNAP_VP2_COUNT            16u   // VP2 时序、背景、后处理、层序与 bg_dly
#define RKG_DISP_SNAP_HDMI_COUNT           11u   // HDMI0 控制器的字段与 AVI 的五个字
// 窗口块在 ESMART2 的 9 项之后接光标图层用到的 6 项（混合器 6 的四个 Alpha、ESMART3 的 REGION0_CTRL 与 CTRL0），
// 槽 9～14。放在窗口块而不另开一块：取快照与写回按块号分派存值的数组（dispout_mode.c），窗口块的数组还有空位。
// 槽 15～42 接 DeskCluster bit0 要动的三组——CLUSTER2、CLUSTER3 的窗口项与 CLUSTER_CTRL（每窗 10 项，
// 块内偏移与掩码就是打开写表的那几笔，两个 CTRL0 写并成一项；YRGB_MST 不进快照，理由同 ESMART2）、混合器 4
// 与 5 的四个 Alpha（叠加平面改道后它们经这两个混合器）。整组写回倒序先关两个 Cluster、再写 ESMART2 的项，
// 同一笔 CFG_DONE 提交。缺任一新项时 ClusterValid = 0，DeskCluster bit0 不生效（dispout.h）。
#define RKG_DISP_SNAP_WIN_ESMART2_COUNT    9u    // ESMART2 换模式写的窗口寄存器，扫描地址 YRGB_MST 除外
#define RKG_DISP_SNAP_WIN_CURSOR_COUNT     6u    // 光标图层：四个 Alpha、ESMART3 的 REGION0_CTRL 与 CTRL0
#define RKG_DISP_SNAP_WIN_CLUSTER_COUNT    10u   // 每个 Cluster 的 10 项（CLUSTER2、CLUSTER3 各一份）
#define RKG_DISP_SNAP_WIN_MIXER_COUNT      8u    // 混合器 4（0x690）与 5（0x6A0）各四个 Alpha
#define RKG_DISP_SNAP_WIN_COUNT            (RKG_DISP_SNAP_WIN_ESMART2_COUNT + RKG_DISP_SNAP_WIN_CURSOR_COUNT + \
                                            2u * RKG_DISP_SNAP_WIN_CLUSTER_COUNT + RKG_DISP_SNAP_WIN_MIXER_COUNT)
// 上面三组（CLUSTER2、CLUSTER3、混合器 4/5）的基址。Cluster 块基址与 RkgDispLayerWin 表里 CLUSTER2、CLUSTER3 的 WinOffset 同值（静态初始化用不了
// 那张表的值，这里另写一份，主机单测按字面值与表逐项核对）；混合器基址 = RKG_DISP_MIX_ALPHA_BASE +
// 混合器号 × RKG_DISP_MIX_ALPHA_STEP（两个宏定义在本文件后面，用到时都已展开）。
#define RKG_DISP_SNAP_CLUSTER2             0x1400u
#define RKG_DISP_SNAP_CLUSTER3             0x1600u
#define RKG_DISP_SNAP_MIXER4               (RKG_DISP_MIX_ALPHA_BASE + 4u * RKG_DISP_MIX_ALPHA_STEP)   // 0x690
#define RKG_DISP_SNAP_MIXER5               (RKG_DISP_MIX_ALPHA_BASE + 5u * RKG_DISP_MIX_ALPHA_STEP)   // 0x6A0
// VO1_GRF 两项：第一个口的同步极性（CON0 [6:5]）与颜色格式、位深（CON3 [7:0]）。换模式按新模式写，写回还原固件的
// 值。放在项表末尾，写回时最先写（hiword 写，立即生效）。
#define RKG_DISP_SNAP_GRF_COUNT            2u
#define RKG_DISP_SNAP_ITEM_COUNT           (RKG_DISP_SNAP_PHY_COUNT + RKG_DISP_SNAP_IF_COUNT + \
                                            RKG_DISP_SNAP_VP2_COUNT + RKG_DISP_SNAP_HDMI_COUNT + \
                                            RKG_DISP_SNAP_WIN_COUNT + RKG_DISP_SNAP_GRF_COUNT)

// 三个共享寄存器里属于第一个口的字段（项表与光标的写前比对共用）。开发板 OVL_LAYER_SEL 0x76543210、OVL_PORT_SEL
// 0xa5a47738（开发板实测）。
#define RKG_DISP_SNAP_LAYER_SEL_MASK       0xFFFF0000u   // OVL_LAYER_SEL 的槽 4～7
#define RKG_DISP_SNAP_PORT_SEL_MASK        0xF0000F00u   // OVL_PORT_SEL 的 VP2 port mux 与 ESMART2、ESMART3 的归属
#define RKG_DISP_SNAP_BG_MIX_MASK          0xFF000000u   // BG_MIX_CTRL 的 bg_dly

// ---- 每口的 HPD 电平位 ----------------------------------------------------------------------------------------------
// 两个口的 HPD 电平都在 SYS_GRF 的 SOC_STATUS1（+0x384）：hdmi0 = bit16、hdmi1 = bit24（分别是 EDK2 的
// RK3588_HDMI0_LEVEL_INT 与 RK3588_HDMI1_LEVEL_INT）。端口 1 一直是 bit24，端口 0 是 bit16；同一寄存器里的
// HPD 通路位（SOC_CON7 的 [13:12]）与 pad 电平原值（[27:19] 的 PORT_LEVEL）不是这两个位。
// 依据 EDK2 DwHdmiQpLib.c 的两个 LEVEL_INT 定义与按 Id 取位的写法，以及 driver/dispout_ddc.c 的端口 1 用法。
static const uint32_t RkgDispPortHpdLevelBit[RKG_DISP_PORT_COUNT] = {
  RKG_DISP_SYS_GRF_HDMI0_HPD_BIT,   // 端口 0：SYS_GRF +0x384 bit16
  RKG_DISP_SYS_GRF_HDMI1_HPD_BIT,   // 端口 1：SYS_GRF +0x384 bit24
};

// ---- hdmi0 控制器的访问白名单 ---------------------------------------------------------------------------------------
// hdmi0 只访问 hdmi1 已经访问过的偏移：读了会挂住总线的 0x40、0x148、0x804 一个都不访问，0xEC 只写不读
// （写 1 = I2CM 软复位）。白名单本身在 dispout_calc.c 的 RkgDispCalcHdmi0Access 里，原因的取值在这里，供
// 调用方写日志。第二个口不加这道检查（它的偏移早就在用）。
// 偏移与 driver/dispout_ddc.c 的 I2CM 偏移表一致。
#define RKG_DISP_HDMI0_ACCESS_OK           0u   // 可以访问
#define RKG_DISP_HDMI0_ACCESS_HANG         1u   // 读了会挂住总线的偏移（0x40、0x148、0x804）
#define RKG_DISP_HDMI0_ACCESS_WRITE_ONLY   2u   // 只写寄存器被读（0xEC）
#define RKG_DISP_HDMI0_ACCESS_UNKNOWN      3u   // 第二个口没访问过这个偏移
#define RKG_DISP_HDMI0_ACCESS_READ_ONLY    4u   // 只读寄存器被写

// ---- 第一个口的 TX_ON 引脚 -------------------------------------------------------------------------------------------
// TX_ON = GPIO4_PB1 = GPIO4 bit9（PB1 = 8 + 1）。Linux 设备树不叫 TX_ON：hdmi0 节点写 frl-enable-gpios（ACTIVE_LOW），
// pinctrl 名 hdmi0_tx_on_h；原理图第 14 页 GPIO4_B1_d 的网络名是 HDMI0_TX_ON_H。物理高 = 普通 HDMI（TMDS）模式，
// 所有 TMDS 模式（字符率到 600 MHz）都用这一档，只有 HDMI 2.1 的 FRL 才拉低（本项目不实施 FRL），换模式不用改它
// [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c]。GPIO4 整组归 Windows 的 GPIO 驱动
//（ACPI 设备 GPI4），驱动只读不写；
// 读之前先看 CRU GATE_CON17 bit4（PCLK_GPIO4，0 = 门开）。
// [参考: ref/linux/soc/rk3588-rock-5b-5bp-5t.dtsi；archive/display/hw.c]
#define RKG_DISP_GPIO4_PHYS                0xFEC50000ull
#define RKG_DISP_PORT0_TX_ON_BIT           9u       // GPIO4_PB1
#define RKG_DISP_CRU_GATE17_PCLK_GPIO4_BIT 4u       // GATE_CON17（CRU +0x844）bit4

// ---- 停止设备的先后、第一个口换模式失败后的处置 ---------------------------------------------------------------------
// RkgDispStop 按 RkgDispCalcStopNext 一步步走：停热插拔线程 → 取消并等 10 秒重写回线程退出 → 解绑光标（绑着时）→
// 关两个口的 Gamma 表→ 按快照写回（FirstPortModeset 非 0 且重写回线程确已退出）→ 交还扫描地址。
// 两条线程都写共享寄存器、都发 CFG_DONE，所以写回、关表与交还排在它们退出之后。重写回线程没等到退出时跳过写回
// （它可能正在写同一批寄存器），关表与交还照做：关表只动 DSP_CTRL 的 bit28，交还只改扫描地址，不交还则第 2 段
// 释放后 VOP2 还在扫那块内存。
#define RKG_DISP_STOP_STEP_BEGIN           0u   // 起点：一步都没做
#define RKG_DISP_STOP_STEP_HPD             1u   // 停热插拔线程并等它退出
#define RKG_DISP_STOP_STEP_RETRY           2u   // 取消 10 秒重写回并等线程退出
#define RKG_DISP_STOP_STEP_RESTORE         3u   // 按快照写回第一个口
#define RKG_DISP_STOP_STEP_HANDOVER        4u   // 交还固件扫描地址
#define RKG_DISP_STOP_STEP_DONE            5u   // 做完
// 光标图层绑着时，两条线程停了之后、整组写回之前先解绑光标并按快照写回它改过的项。重写回线程没等到也解绑：
// 不关窗口则第 2 段释放后 VOP2 还在扫光标缓冲；解绑写的都是快照值，与那条线程写的相同，读改写不会丢位。
#define RKG_DISP_STOP_STEP_CURSOR          6u
// 整组写回之前关两个口的 Gamma 表。两条线程都已退出，写回与交还还没到：表关掉之前不能把口交回固件。
// 停止设备把第二个口的关输出分成两段时，这一步只关第一个口（第二个口的 Gamma 事件在 RkgDispPort1OffFinish 的末尾）。
#define RKG_DISP_STOP_STEP_GAMMA           7u

// 第一个口换模式的步号（RkgDispPort0SetMode）。第 0 步只读不写；第 1 步一开始就置 PHY0 的 lane 复位，之后都写硬件。
#define RKG_DISP_P0SET_STEP_CHECK          0u   // 一次性准备的只读核对（GRF、HPD 通路、GRANT_SEL、TX_ON）
#define RKG_DISP_P0SET_STEP_PHY_PLL        1u   // PHY0 锁相环
#define RKG_DISP_P0SET_STEP_VP2            2u   // VP2 时序与一笔 CFG_DONE
#define RKG_DISP_P0SET_STEP_CTRL           3u   // hdmi0 控制器
#define RKG_DISP_P0SET_STEP_LANE           4u   // PHY0 lane
#define RKG_DISP_P0SET_STEP_AVMUTE         5u   // 清 avmute
#define RKG_DISP_P0SET_STEP_LAYER          6u   // ESMART2 窗口与第二笔 CFG_DONE
#define RKG_DISP_P0SET_STEP_COUNT          7u
// 某一步失败后要做的事（位或）。0 = 一笔都没写，什么都不做。
#define RKG_DISP_P0SET_FAIL_RESTORE        0x1u // 按快照写回
#define RKG_DISP_P0SET_FAIL_RETRY          0x2u // 排一次 10 秒重写回

// ---- 两个口共用的点亮序列：已完成的步骤与失败时撤回的步骤 ---------------------------------------------------------
// 点亮序列（dispout_mode.c 的 RkgDispModeProgram）每做完一步记一位 RKG_DISP_MODE_DONE_*；失败时按
// RkgDispCalcModeUndo 给出的 RKG_DISP_MODE_UNDO_* 反序撤回。VP 点亮之后任何一步失败都撤回 VP；PHY 锁相环一步开始时
// 先置复位，所以进到这一步就算 PHY 已动。第一个口不在序列里撤回：入口按快照写回固件时序，RkgDispCalcModeUndo 返回 0。
#define RKG_DISP_MODE_DONE_PREP            0x1u // 一次性准备（GRF 复用、TX_ON）已在本次做过
#define RKG_DISP_MODE_DONE_PHY             0x2u // PHY 锁相环一步已开始（复位已置）
#define RKG_DISP_MODE_DONE_VP              0x4u // VP 时序已写并提交（RkgDispVpLightUp 成功）
#define RKG_DISP_MODE_UNDO_VP              0x1u // RkgDispVpRestore
#define RKG_DISP_MODE_UNDO_PHY             0x2u // RkgDispHdptxPhyAbort（三个复位置位）
#define RKG_DISP_MODE_UNDO_TXON            0x4u // RkgDispHdmiQpTxOnRestore，并清"已做一次性准备"

// ---- 端口 0 只扫长度够当前窗口的缓冲 --------------------------------------------------------------------------------
// RkgDispCalcPort0ScanPick 的结果：写送来的缓冲，或扫固件帧缓冲（缓冲比窗口的行距 × 高短）。
#define RKG_DISP_P0SCAN_BUF                0u   // 写这块缓冲
#define RKG_DISP_P0SCAN_FW                 1u   // 扫固件帧缓冲，这块缓冲只记账

// ---- 硬件光标图层 ---------------------------------------------------------------------------------------------------
// 第一个口的光标是 ESMART3（槽 7，在桌面 ESMART2 的槽 6 之上），64×64 的 ARGB8888；缓冲占光标区间 IOVA 0x00400000 起的 64 KiB。
// 窗口、写表与撤回值见 docs/display/scanout/cursor/platform.md；混合器 Alpha 的基址、位域与四个值见
// docs/external/vop2-hdmi/README.md 的 Alpha 一节。
#define RKG_DISP_CURSOR_WINDOW             RKG_DISP_WIN_ESMART3
// 第二个口的光标是 ESMART1（状态 A 下槽 3，在桌面 ESMART0 的槽 2 与 CLUSTER1 的槽 1 之上），与第一个口共用同一块
// 光标缓冲。它随第二个口的桌面窗口绑上与撤回。两个口的光标图层走同一个绑定与撤回，撤回值都在写前读出、记在显示上下文里。
#define RKG_DISP_CURSOR_WINDOW1            RKG_DISP_WIN_ESMART1
#define RKG_DISP_CURSOR_SIZE               64u        // 槽里一张图的宽与高（像素）
#define RKG_DISP_CURSOR_PITCH              256u       // 行距 = 64 × 4 字节
#define RKG_DISP_CURSOR_BUF_LEN            0x10000u   // 光标缓冲 64 KiB

// 混合器 Alpha：0x650～0x6BC 是 7 个混合器（MIX0～MIX6），各四个寄存器（src_color、dst_color、src_alpha、dst_alpha），
// 每 0x10 一个。8 个槽共用这 7 个混合器、按槽号统一编号，不按 VP 各自从 0 起：VP 的起始混合器号 = 编号更小的 VP 占用的
// 槽数之和，槽位 zpos（本 VP 内从 0 起）的层用"起始号 + zpos − 1"，zpos 0 的最底层不经混合器（RkgDispCalcMixer）
// [参考: edk2-rockchip Vop2Regs.h（MIX0 0x650 到 HDR0 0x6C0 正好 7 组）、Vop2Dxe.c]。
// 状态 A（0x76543210 / 0xa5a47738）：VP2 起始号 4，桌面 ESMART2（槽 6）用混合器 5（0x6A0），光标 ESMART3（槽 7）用混合器 6。
// 第一个口的快照项表只能放固定偏移，取的是状态 A 下光标的混合器 6（0x6B0～0x6BC）；光标绑定按算出的混合器写，撤回写回
// 绑定前读出的值，不依赖这一组快照项。
#define RKG_DISP_MIX_ALPHA_BASE            0x650u
#define RKG_DISP_MIX_ALPHA_STEP            0x10u
#define RKG_DISP_MIX_ALPHA_REGS            4u
#define RKG_DISP_CURSOR_MIXER              6u         // 状态 A 下光标所在的混合器（槽 7 − 1），只给快照项表用
#define RKG_DISP_CURSOR_ALPHA_OFF          (RKG_DISP_MIX_ALPHA_BASE + RKG_DISP_CURSOR_MIXER * RKG_DISP_MIX_ALPHA_STEP)
// 直通像素 Alpha、全局 Alpha 0xFF：Cd = Cs + (1 − As) × Cd。Linux（Armbian）会话的转储里 0x650、0x660、0x670 都是这四个值，
// 由 Linux 驱动写入（开发板实测）。EDK2 的 Vop2Dxe.c 不写这组
// 寄存器；Windows 开机时 0x660～0x66C 读 0，0x6B0 没读过（开发板实测）。
static const uint32_t RkgDispCursorAlphaVal[RKG_DISP_MIX_ALPHA_REGS] = {
  0x00FF0124u, 0x00FF0060u, 0x00000024u, 0x00000074u,
};
// 绑定读回比对的笔数（RkgDispCalcReadbackMismatch）：先四个 Alpha，再窗口 11 笔，与写入顺序相同。
#define RKG_DISP_CURSOR_CHECKS             (RKG_DISP_MIX_ALPHA_REGS + RKG_DISP_LAYER_WRITES)

// 一个口的光标图层的计划（RkgDispCalcCursorPlan）。光标是本口最上层的普通平面 [参考:
// ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2135-2312 rk3568_vop2_setup_layer_mixer]：层序与 port mux 按图层绑定
// 的同一份计划（RkgDispCalcLayerPlan）算，窗口已在本口槽区间里时不改，不在时排到区间末尾、port mux 加 1；混合器按算出
// 的层序取（RkgDispCalcMixer）。两个口同一个函数，光标窗口按 RkgDispCalcCursorWindowOf 取。
typedef struct _RKG_DISP_CURSOR_PLAN {
  RKG_DISP_LAYER_PLAN Layer;   // 层序计划（NewPortSel、NewLayerSel、NewMux、BgDly）；PreScan 不用（见 RkgDispCalcPreScanRebase）
  uint32_t Window;             // 本口的光标窗口
  uint32_t DeskSlot;           // 桌面窗口所在的混合槽
  uint32_t Mixer;              // 光标的混合器号
  uint32_t AlphaOff;           // 这个混合器的第一个 Alpha 寄存器
  uint32_t OrderChange;        // 1 = 层序或 port mux 要改（窗口不在本口槽区间里）
} RKG_DISP_CURSOR_PLAN, *PRKG_DISP_CURSOR_PLAN;

// RkgDispCalcCursorPlan 的结果。
#define RKG_DISP_CURSOR_OK                 0u
#define RKG_DISP_CURSOR_REJ_PARAM          1u   // 输入为空、端口越界，或桌面窗口不在窗口表里、就是光标窗口
#define RKG_DISP_CURSOR_REJ_MUX            2u   // 本口或下一口的 port mux 编码不合格（RkgDispCalcVpSlots 拒绝）
#define RKG_DISP_CURSOR_REJ_OWNER          3u   // 光标窗口归别的视频端口：不在两个 VP 之间搬窗口
#define RKG_DISP_CURSOR_REJ_SLOT           4u   // 本口没有可加的槽，或桌面窗口不在本口的槽区间里
#define RKG_DISP_CURSOR_REJ_MIXER          5u   // 按算出的层序推不出光标的混合器（光标会是本口最底层）
#define RKG_DISP_CURSOR_REJ_BELOW          6u   // 光标窗口已在本口，但不在最上面的槽：不挪别的窗口的槽
#define RKG_DISP_CURSOR_REASONS            7u

// ---- 光标的形状与位置 -----------------------------------------------------------------------------------------------
// 64 KiB 缓冲分成 4 个 16 KiB 的槽，每槽一张 64×64 的 ARGB 图。槽 0 是绑定时清成全透明的那张，不再写；槽 1～3 放形状：
// 两个源各占一个槽，新形状写进两个源都没在用的那一个（RkgDispCalcCursorFreeSlot），写完再把扫描地址换过去，VOP2 不会
// 扫到写了一半的图。
#define RKG_DISP_CURSOR_SLOT_LEN           (RKG_DISP_CURSOR_PITCH * RKG_DISP_CURSOR_SIZE)   // 0x4000
#define RKG_DISP_CURSOR_SLOT_CLEAR         0u   // 全透明的槽；也表示"这个源还没有形状"
#define RKG_DISP_CURSOR_SLOT_A             1u   // 放形状的三个槽
#define RKG_DISP_CURSOR_SLOT_B             2u
#define RKG_DISP_CURSOR_SLOT_C             3u
#define RKG_DISP_CURSOR_SLOTS              4u
// 窗口的源与目标不小于 4×4（docs/external/vop2-hdmi/README.md 的"位置、尺寸与缩放"）。形状小于 4 时按 4 显示，多出的是
// 槽里的透明像素；贴边只剩不到 4 像素时窗口仍取 4 像素宽（高），图像最多错开 3 像素。
#define RKG_DISP_CURSOR_MIN                4u

// DXGK_POINTERFLAGS 的三位 [SDK: d3dkmddi.h（DXGK_POINTERFLAGS）]。驱动能力 PointerCaps 报这三位（qai.c）。
#define RKG_DISP_CPTR_MONOCHROME           0x1u
#define RKG_DISP_CPTR_COLOR                0x2u
#define RKG_DISP_CPTR_MASKED_COLOR         0x4u
#define RKG_DISP_CPTR_CAPS                 (RKG_DISP_CPTR_MONOCHROME | RKG_DISP_CPTR_COLOR | RKG_DISP_CPTR_MASKED_COLOR)

// SetPointerShape 不收某个形状的原因（RkgDispCalcCursorShapeName 给英文说明）。驱动对这些形状返回失败，系统改画软件光标。
#define RKG_DISP_CSHAPE_OK                 0u
#define RKG_DISP_CSHAPE_REJ_FLAGS          1u   // 标志不是三种之一：0、保留位、单色与彩色同时置
#define RKG_DISP_CSHAPE_REJ_SIZE           2u   // 宽或高为 0，或超过 64
#define RKG_DISP_CSHAPE_REJ_PITCH          3u   // 行距装不下一行
#define RKG_DISP_CSHAPE_REJ_PIXELS         4u   // 像素指针为空
#define RKG_DISP_CSHAPE_REJ_XOR            5u   // 有要和屏幕异或的像素（反色），ARGB 混合做不出来
#define RKG_DISP_CSHAPE_REJ_UNBOUND        6u   // 这个源接的某个目标没有可用的光标图层（目标 2 一律没有）
#define RKG_DISP_CSHAPE_REJ_SOURCE         7u   // 源号越界或这个源没有接任何一个目标
#define RKG_DISP_CSHAPE_REJ_ROTATION       8u   // 源带旋转：光标图层不旋转
#define RKG_DISP_CSHAPE_REASONS            9u

// 光标窗口"该不该开"的判定结果（RkgDispCalcCursorGate，RkgDispCalcCursorWinName 给英文说明）。开窗口要这几条都满足，
// 回值是第一条不满足的；顺序即优先序。RKG_DISP_CWIN_OK = 全满足。
#define RKG_DISP_CWIN_OK                   0u
#define RKG_DISP_CWIN_UNBOUND              1u   // 本口的光标图层没绑
#define RKG_DISP_CWIN_NOSHAPE              2u   // 为本口提供画面的那个源没装形状
#define RKG_DISP_CWIN_INVSRC               3u   // 本口没有源提供画面（源号越界）
#define RKG_DISP_CWIN_HIDDEN               4u   // 系统最近一次对这个源说不可见
#define RKG_DISP_CWIN_NOPORT               5u   // 这个源接的目标里有一个没有可用的光标图层（目标 2 一律没有；这个源改由系统画软件光标）
#define RKG_DISP_CWIN_ROTATED              6u   // 这个源带旋转
#define RKG_DISP_CWIN_OFFSCREEN            7u   // 图完全在屏外，或按本口的桌面缩放排不出窗口
#define RKG_DISP_CWIN_REASONS              8u

// 光标在一个口上的放置（RkgDispCalcCursorPlace、RkgDispCalcCursorPlaceGeom 的结果）。前七项是从槽里取哪一块、放在本口
// 有效区的哪里；后五项是缩放：桌面按 1:1 显示时目标宽高等于源宽高、因子 0、SCL_CTRL 0x44、不隔行取，窗口写表与不带
// 缩放时逐笔相同。
typedef struct _RKG_DISP_CURSOR_PLACE {
  uint32_t SrcX;           // 槽里第一个显示的像素（列）
  uint32_t SrcY;           // 槽里第一个显示的像素（行）
  uint32_t Width;          // 从槽里取的宽（ACT_INFO）
  uint32_t Height;         // 从槽里取的高
  uint32_t DstX;           // DSP_ST 的 x（本口有效区内）
  uint32_t DstY;           // DSP_ST 的 y
  uint32_t MstOff;         // 扫描地址相对槽首的字节偏移 = SrcY × 256 + SrcX × 4
  uint32_t DstW;           // 显示的宽（DSP_INFO）
  uint32_t DstH;           // 显示的高
  uint32_t Factor;         // SCL_FACTOR_YRGB 整字：[31:16] 竖向因子、[15:0] 横向因子
  uint32_t SclCtrl;        // SCL_CTRL 的低 8 位：每轴 0x4 不缩放、0x5 放大、0x6 缩小
  uint32_t Gt;             // REGION0_CTRL 的隔行取位（RKG_DISP_LAYER_GT2 / GT4），不隔行取时为 0
} RKG_DISP_CURSOR_PLACE, *PRKG_DISP_CURSOR_PLACE;

// RkgDispCalcCursorWindowWritesWin 的 Full 参数。
#define RKG_DISP_CURSOR_WR_MOVE            0u   // 位置与形状的更新：1:1 的放置 5 笔，带缩放的放置 7 笔
#define RKG_DISP_CURSOR_WR_BIND            1u   // 绑定写表的 11 笔，扫描地址、尺寸、位置、缩放与 WIN_EN 换成当前放置
#define RKG_DISP_CURSOR_WR_MOVE_SCL        2u   // 位置更新且一定带上缩放的两笔（7 笔）：上一次写的放置带缩放时用

// 整组写回之后光标怎么办（RkgDispCalcCursorAfterRestore）。写回把 ESMART3 的 REGION0_CTRL、CTRL0 与光标混合器的 Alpha 写回
// 启动时的值，光标窗口因此关掉。
#define RKG_DISP_RESTORE_KIND_STOP         0u   // 停止设备：先撤回光标再写回，不重绑
#define RKG_DISP_RESTORE_KIND_COMMIT_FAIL  1u   // 换模式失败后的写回
#define RKG_DISP_RESTORE_KIND_RETRY        2u   // 10 秒重写回
#define RKG_DISP_CURSOR_AFTER_NONE         0u   // 什么都不做
#define RKG_DISP_CURSOR_AFTER_CLOSED       1u   // 按绑定写表重写，窗口保持关
#define RKG_DISP_CURSOR_AFTER_OPEN         2u   // 按绑定写表重写，并按当前形状与位置开窗口
#define RKG_DISP_CURSOR_AFTER_DROP         3u   // 写回的提交没确认自清：不重写，记为没绑

// ---- 混合器编号 -----------------------------------------------------------------------------------------------------
// RkgDispCalcMixer 按 OVL_PORT_SEL 的 port mux 与 OVL_LAYER_SEL 算一个窗口
// 用哪个混合器，规则见上面"混合器 Alpha"一段。port mux 记的是该 VP 的最后一个槽号，8 = 该 VP 没有槽。
#define RKG_DISP_MIX_VP_COUNT              4u   // OVL_PORT_SEL 里 port mux 的个数（VP0～VP3）
typedef struct _RKG_DISP_MIXER {
  uint32_t Slot;           // 窗口所在的槽
  uint32_t StartMixer;     // 本 VP 的起始混合器号 = 编号更小的 VP 占用的槽数之和 = 本 VP 的首槽号
  uint32_t Zpos;           // 窗口在本 VP 内的槽位（从 0 起）
  uint32_t Mixer;          // StartMixer + Zpos − 1（= Slot − 1）
  uint32_t AlphaOff;       // 这个混合器的第一个 Alpha 寄存器 = 0x650 + Mixer × 0x10
} RKG_DISP_MIXER, *PRKG_DISP_MIXER;
#define RKG_DISP_MIXER_OK                  0u
#define RKG_DISP_MIXER_REJ_PARAM           1u   // Out 为空或 VP 号不在 0～3
#define RKG_DISP_MIXER_REJ_MUX             2u   // 槽区间倒退或越过槽 7（槽表不可信），或本 VP 没有槽
#define RKG_DISP_MIXER_REJ_SLOT            3u   // 窗口不在本 VP 的槽区间里
#define RKG_DISP_MIXER_REJ_BOTTOM          4u   // 窗口在本 VP 的首槽（zpos 0）：最底层不经混合器
#define RKG_DISP_MIXER_REASONS             5u

// ---- CLUSTER0 的搬口计划 -------------------------------------------------------------------------------------------
// 目标 2（DP）的桌面窗口是 CLUSTER0，按"目标 2 在不在已提交拓扑"在 VP0 与第二个口之间搬。两个方向共用一份步骤表：
//   给 VP0：关第二个口放在 CLUSTER0 上的窗口（还开着时）并等提交位自清 → 写 OVL_PORT_SEL 的 port mux 与
//     cluster0_sel_port（中断同步写、自旋等读回）→ 层序（与第二个口层 1 的混合器）排进第二个口的写组一笔提交。
//   还给第二个口：同样写两笔、写层序，成功后按池核对 CLUSTER0 能不能交给翻页（窗口由下一次翻页打开）。
// 次序的依据是厂商内核的注释"a win move from one VP to another need wait one vsync until port_mut take effect before
// this win can be enabled"：窗口搬到别的 VP 之后要等 port mux 生效才能打开，所以先关窗、再改归属、最后才排层序。
// 两笔目标值与层序那一步的结果不在这里算：调用方用混合槽划分的纯函数 RkgDispCalcMpoSlotSplit 算好传进来，本计划只判
// 能不能搬、排步骤。判据、时机与失败处置见 docs/display/mpo/layer-pool/design.md 的"CLUSTER0 的归属"一节。
#define RKG_DISP_CL0_STEP_CLOSE            1u   // 关第二个口放在 CLUSTER0 上的窗口，等提交位自清并读回使能位
#define RKG_DISP_CL0_STEP_WRITE            2u   // 写 port mux 与 cluster0_sel_port（中断同步写、自旋等读回）
#define RKG_DISP_CL0_STEP_ORDER            3u   // 层序（与第二个口层 1 的混合器）排进第二个口的写组一笔提交
#define RKG_DISP_CL0_STEP_ENABLE           4u   // 按池核对 CLUSTER0（还给第二个口之后）
#define RKG_DISP_CL0_STEP_MAX              4u
// 计划的结论。0 是可用（Changed 为 0 时一笔不写）；其余是拒绝原因，驱动按它写一行 W。
#define RKG_DISP_CL0_OK                    0u   // 计划可用
#define RKG_DISP_CL0_PARAM                 1u   // 入参或输出为空，或窗口表里没有 CLUSTER0
#define RKG_DISP_CL0_CL0_ON                2u   // 还给第二个口时 CLUSTER0 的使能位还是 1：目标 2 的桌面窗口还开着
#define RKG_DISP_CL0_ORDER                 3u   // 层序排不出来，OrderResult 给出哪一步（RKG_DISP_MPO_ORD_*）
#define RKG_DISP_CL0_TARGET                4u   // 两笔目标值与方向不符（给 VP0 时 VP0 要一个槽、CLUSTER0 归 VP0）
#define RKG_DISP_CL0_PARAMS                5u   // 计划的结论码个数

// 搬口计划入参：方向、两个共享寄存器的现值、调用方算好的两笔目标值与层序结果、CLUSTER0 的使能位。
typedef struct _RKG_DISP_CL0_IN {
  uint32_t ToVp0;           // 1 = 给 VP0（目标 2 进入已提交拓扑），0 = 还给第二个口
  uint32_t LayerSel;        // OVL_LAYER_SEL 最后写入的值（RkgDispVop2OvlRead）
  uint32_t PortSel;         // OVL_PORT_SEL 最后写入的值
  uint32_t TargetLayerSel;  // 目标值（RkgDispCalcMpoSlotSplit 的 NewLayerSel）
  uint32_t TargetPortSel;   // 目标值（同函数的 NewPortSel）
  uint32_t OrderResult;     // 层序那一步的结果（同函数的 OrderResult，RKG_DISP_MPO_ORD_*）
  uint32_t Cl0On;           // CLUSTER0 的使能位现值（WIN_CTRL0 bit0）
  uint32_t Layer1IsCl0;     // 1 = 第二个口的层 1 现在就是 CLUSTER0
} RKG_DISP_CL0_IN, *PRKG_DISP_CL0_IN;

typedef struct _RKG_DISP_CL0_PLAN {
  uint32_t Result;          // RKG_DISP_CL0_*
  uint32_t NewLayerSel;     // 要写的 OVL_LAYER_SEL
  uint32_t NewPortSel;      // 要写的 OVL_PORT_SEL
  uint32_t Changed;         // 1 = 两笔里至少一笔与现值不同；0 = 已是目标值，一笔不写
  uint32_t CloseWin;        // 1 = 第一步要关第二个口的 CLUSTER0
  uint32_t Layer1Closed;    // 1 = 关掉的正是第二个口的层 1（日志用）
  uint32_t Enable;          // 1 = 最后一步按池核对 CLUSTER0
  uint32_t MixWrites;       // 1 = 层序那一步还要写第二个口层 1 的混合器（MixAlphaOff 给偏移）
  uint32_t MixAlphaOff;     // 那个混合器的第一个 Alpha 寄存器
  uint32_t OrderResult;     // 层序那一步的结果（RKG_DISP_MPO_ORD_*）
  uint32_t NSteps;
  uint32_t Step[RKG_DISP_CL0_STEP_MAX];
} RKG_DISP_CL0_PLAN, *PRKG_DISP_CL0_PLAN;

// ---- 写点拒绝的原因 -------------------------------------------------------------------------------------------------
// 写点核参数不过时，第一项不满足的条件：字段名、取值与要求（英文，进日志）。HasLimit 非 0 时要求后面跟着界限值 Limit
// （例如"不小于 15360"）。Field 为 NULL 表示各项都满足。字符串都是常量，记录可以留到日志写完之后。
typedef struct _RKG_DISP_WRITE_WHY {
  const char *Field;
  uint64_t    Value;
  const char *Need;
  uint64_t    Limit;
  uint32_t    HasLimit;
} RKG_DISP_WRITE_WHY, *PRKG_DISP_WRITE_WHY;

// ---- 显示开关的缺省值 -----------------------------------------------------------------------------------------------
// 注册表 Parameters 下没有写某个显示开关时取这里的值。放在本文件（不放 dispout.h）是因为主机单测包含不了
// dispout.h（要 ntddk.h）：驱动的读取与单测引用同一个常量，缺省值只有这一处定义。
// 输出位深开关 DeepColor：1 = 满足条件的口按 10 位 RGB 输出（条件见 RkgDispCalcDeepColor）；注册表写 0 时
// 两个口都按 8 位输出。
#define RKG_DISP_DEF_DEEP_COLOR            1u
// 色彩变换矩阵开关 ColorTransform：1 = 给每个报给系统的口分配一块 3D 查找表缓冲、报 3×4 矩阵能力位、第一个口的
// 快照项表多一项 3D 表控制寄存器；注册表写 0 时不分配缓冲、不访问 3D 表寄存器、不报能力位，项表不含这一项。
#define RKG_DISP_DEF_COLOR_TRANSFORM       1u
// 显示器关闭时第一个口也停输出的开关 Port0PowerOff：1 = 系统关显示器（子设备 D3）时第一个口置 PHY0 的三个复位、
// 停止输出，唤醒（子设备 D0）时按生效模式重做换模式六步；注册表写 0 时第一个口只记录电源请求、保持输出。
// 生效还要 FirstPortModeset 非 0（门槛 RkgDispCalcPowerPort0Gate）。
#define RKG_DISP_DEF_PORT0_POWER_OFF       1u
// 第一个口换模式的开关 FirstPortModeset：1 = 第一个口的时序、PHY0 与 hdmi0 由本驱动按提交的模式重配，停止设备时
// 按快照写回；注册表写 0 时第一个口的寄存器留给固件。
#define RKG_DISP_DEF_FIRST_PORT_MODESET    1u
// 时序提交新接口的开关 SetTimings：1 = 显示 DDI 表挂 DxgkDdiSetTimingsFromVidPn，系统经它提交时序并给出每条路径的
// 线路格式与输出色彩空间，目标模式集报 YCbCr 4:2:0 的位；注册表写 0 时不挂，时序提交走 DxgkDdiCommitVidPn，
// 4:2:0 的位不报、只支持 4:2:0 的模式不进模式表。
#define RKG_DISP_DEF_SET_TIMINGS           1u
// HDR10 开关 HdrCaps：恰为 1 = 显示能力扩展结构报 HdrARGB10ScanoutSupport 与 Hdr10MetadataSupport，声明 HDR 的
// 显示器另报链路能力位、格式 31 的源模式与类型 19 的色度，系统把输出色彩空间切到 G2084_P2020 时重写 AVI 并发
// DRM 静态元数据信息帧；注册表写 0（或 1 以外的值）时这些都不做。按原值读、不归一。生效还要 GpuDisplay 非 0 且
// DxgkDdiSetTimingsFromVidPn 挂着（判定 RkgDispCalcHdrCapsEffective）。
#define RKG_DISP_DEF_HDR_CAPS              1u

// 开关 HdrCaps 的有效值是怎么定的（RkgDispCalcHdrCapsEffective 的 *Why；启动日志按它写原因）。
#define RKG_DISP_HDR_EFF_ON                0u   // 开关恰为 1，显示 DDI 与 DxgkDdiSetTimingsFromVidPn 都挂着：有效值 1
#define RKG_DISP_HDR_EFF_SWITCH            1u   // 开关不为 1：有效值就是原值，HDR 各项都不做
#define RKG_DISP_HDR_EFF_NO_DISPLAY        2u   // 开关为 1 而 GpuDisplay 为 0：显示 DDI 没挂，有效值 0
#define RKG_DISP_HDR_EFF_NO_SET_TIMINGS    3u   // 开关为 1 而 DxgkDdiSetTimingsFromVidPn 没挂：有效值 0

// 合成后缩放开关 PostComp：恰为 1 = 显示能力扩展结构（类型 16）报 VirtualModeSupport，并安装
// DxgkDdiGetPostCompositionCaps；没写、写 0 或写 1 以外的值时两项都不做。按原值读、不归一。生效还要全部视频输出
// 子设备的 ChildUid 高 8 位为 0（判定 RkgDispCalcMpoPostCompSwitch）：系统对声明了 VirtualModeSupport 而子设备号
// 不满足这一条的适配器，初始化时返回 0xC0000059。
#define RKG_DISP_DEF_POST_COMP             0u

// 一条源模式另报不报 10 位的 HDR 源模式格式（RkgDispCalcHdrSourceModeFormat 的 *Why）。前三个原因是这条路径
// 不走 HDR（开关没开或显示器没声明），枚举不写日志；后两个是路径走 HDR 而硬件扫不了这条模式，枚举写原因行。
#define RKG_DISP_HDR_SRC_OK                0u   // 报：这条模式另加一份格式 31 的源模式
#define RKG_DISP_HDR_SRC_SWITCH            1u   // 开关 HdrCaps 的有效值不为 1
#define RKG_DISP_HDR_SRC_SET_TIMINGS       2u   // 开关 SetTimings 为 0：驱动收不到 G2084_P2020
#define RKG_DISP_HDR_SRC_LINK              3u   // 这条路径的目标没有报链路能力位 2（HighColorSpace）
#define RKG_DISP_HDR_SRC_WINDOW            4u   // 这个口的桌面窗口不是 Cluster：10 位只能经 Cluster 的 AFBC 解码器扫
#define RKG_DISP_HDR_SRC_SIZE              5u   // 模式的宽或高为 0，或超过 Cluster 窗口的源尺寸上限
#define RKG_DISP_HDR_SRC_WHY_COUNT         6u
// 10 位 AFBC 桌面的源尺寸上限：VOP2 窗口的输入上限，与 Cluster 写表核对源矩形用的上限同值
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2565]。
#define RKG_DISP_HDR_SRC_MAX_W             4096u
#define RKG_DISP_HDR_SRC_MAX_H             4320u

// ---- 显示器电源：子设备电源请求的处置、重写回线程的判据、颜色表的口状态 ---------------------------------------------
// 这几组取值只在本文件定义一份，驱动、纯函数（dispout_calc.c）与主机单测引用同一组常量。
//
// 子设备电源请求怎么办（RkgDispCalcChildPowerAction）。恢复接管重做第一个口失败时把这一口记成关着、等子设备 D0
// 重做；门槛（RkgDispCalcPowerPort0Gate）为 0 时子设备电源请求本来只记录，这一种待重试要单独放行，否则没有路径
// 把这一口带回来。
#define RKG_DISP_CHILD_PWR_RECORD          0u   // 只记录电源状态，一笔寄存器都不写
#define RKG_DISP_CHILD_PWR_HW              1u   // 按显示器电源的步骤表关停或唤醒
#define RKG_DISP_CHILD_PWR_RESUME_RETRY    2u   // 门槛为 0，但恢复接管留下了待重试：这一次 D0 重做唤醒步骤

// 显示器电源请求的来源。两个来源经同一个入口（dispout_child.c 的 RkgDispPortPowerRequest）走同一套关停与唤醒步骤：
// 系统没挂 DxgkDdiSetTimingsFromVidPn 时关开显示器送子设备电源请求；挂上之后改在时序提交里按路径给 Active 位。
#define RKG_DISP_PWR_SRC_NONE              0u   // 还没有收到过请求
#define RKG_DISP_PWR_SRC_CHILD             1u   // 子设备电源请求（DxgkDdiSetPowerState，D0 与 D3）
#define RKG_DISP_PWR_SRC_TIMING            2u   // 时序提交里这条路径的 Active 位（DxgkDdiSetTimingsFromVidPn）

// 时序提交的一条路径要不要向显示器电源提请求（RkgDispCalcSetTimingPower 的输出 Action）。
#define RKG_DISP_STPWR_NONE                0u   // 不提请求
#define RKG_DISP_STPWR_OFF                 1u   // 提"关"：Active 为 0 而这个口还开着
#define RKG_DISP_STPWR_ON                  2u   // 提"开"：Active 为 1 而这个口记着关
// 同一个输出里的原因 Why（进日志）。
#define RKG_DISP_STPWR_WHY_EDGE            0u   // Active 与这个目标上一次收下的取值不同
#define RKG_DISP_STPWR_WHY_LEVEL           1u   // Active 没变，但口的关开状态与它不符（上一次没做成，或另一个来源改过）
#define RKG_DISP_STPWR_WHY_SAME            2u   // 口的关开状态已与 Active 相符
#define RKG_DISP_STPWR_WHY_REMOVED         3u   // 路径被移除（更新类型 3）：这是拓扑变化，不是关显示器
#define RKG_DISP_STPWR_WHY_NOT_ACCEPTED    4u   // 提交失败或这条路径没被收下：电源状态不动
#define RKG_DISP_STPWR_WHY_GATE_QUIET      5u   // 门槛为 0 而 Active 没变：只记录的那一行上一次已经写过
#define RKG_DISP_STPWR_WHY_COUNT           6u

// RkgDispCalcSetTimingPower 的输入：一条路径与这个目标当前的状态。Accepted = 提交本体成功且这条路径被收下
// （色彩空间不支持的路径不算）。PrevActive 是这个目标上一次收下的未移除路径的 Active（驱动启动时为 1：口在出图）。
// PortOff 是 PortPowerOff[口]，Gate 是这个口的门槛（第二个口恒为 1，第一个口取 RkgDispCalcPowerPort0Gate），
// ResumeRetry 是 PortResumeRetry[口]。
typedef struct _RKG_DISP_STPWR_IN {
  uint32_t Update;        // Input.VidPnPathUpdates：0 未变、1 新增、2 修改、3 移除
  uint32_t Active;        // Input.Active
  uint32_t Accepted;
  uint32_t PrevActive;
  uint32_t PortOff;
  uint32_t Gate;
  uint32_t ResumeRetry;
} RKG_DISP_STPWR_IN;

// 输出。NextActive 是这次调用之后要记下的 PrevActive：路径被收下且未移除时取本次的 Active，否则保持原值。
typedef struct _RKG_DISP_STPWR_OUT {
  uint32_t Action;        // RKG_DISP_STPWR_NONE / _OFF / _ON
  uint32_t Why;           // RKG_DISP_STPWR_WHY_*
  uint32_t NextActive;
} RKG_DISP_STPWR_OUT;

// 10 秒重写回线程判第一个口有没有出帧（RkgDispCalcPort0RetryFirst、RkgDispCalcPort0RetryProbe）。垂直同步计数由
// 中断服务例程累加；系统关着 CRTC_VSYNC 时 VP2 的 FS_FIELD 中断被屏蔽，计数不涨不代表没有出帧。这时改看 VP2 的
// INT_RAW：它不受 INT_EN 影响，先清 FS_FIELD 一位、等几帧再读，置位就是这段时间里有帧开始。
#define RKG_DISP_P0RETRY_ALIVE_VSYNC       0u   // 垂直同步计数涨了：在出帧
#define RKG_DISP_P0RETRY_ALIVE_RAW         1u   // 计数没涨，INT_RAW 的 FS_FIELD 在观察窗口里置位：在出帧
#define RKG_DISP_P0RETRY_PROBE             2u   // 计数没涨而 FS_FIELD 中断被屏蔽：计数来源不可用，要看 INT_RAW
#define RKG_DISP_P0RETRY_DEAD              3u   // 没有出帧：再按快照写回一次
#define RKG_DISP_P0RETRY_PROBE_MS          200u // INT_RAW 的观察窗口：24 Hz 时一帧约 42 ms，200 ms 至少四帧

// 系统送来颜色表时这个口的状态（RkgDispCalcColorPortState）。第一个口随显示器关停时只置 PHY0 的复位，VP2 不进
// 待机但没有像素时钟：CFG_DONE 不会自清，装表会在持锁状态下等满轮询预算。这时只缓存、记为待装，唤醒后重装。
#define RKG_DISP_COLOR_PORT_LIVE           0u   // 在出帧：仍然装表
#define RKG_DISP_COLOR_PORT_STANDBY        1u   // VP 在待机：不取影子寄存器，按待机的既有处置
#define RKG_DISP_COLOR_PORT_NO_CLOCK       2u   // 显示器电源关着而 VP 不在待机：没有像素时钟，只缓存不写

// 显示器电源恢复的末尾还要补做哪几样颜色表（RkgDispCalcPowerOnColor，位图）。
#define RKG_DISP_PWRON_COLOR_GAMMA         0x1u // 本次唤醒没有装过 Gamma 表：发一次电源恢复事件的 Gamma 部分
#define RKG_DISP_PWRON_COLOR_CTM           0x2u // 本次唤醒没有重装过 3D 表：按缓存重装一次

// 输出色彩空间在 G22_P709 与 G2084_P2020 之间切换后，这个口的结果（dispout_mode.c 的 RkgDispModeHdrSwitch）。
// 后三个也是 RkgDispCalcHdrSwitchGate 的返回值：DONE 在那里表示"可以写硬件"。
#define RKG_DISP_HDR_SWITCH_FAILED         0u   // AVI 或信息帧没有写成
#define RKG_DISP_HDR_SWITCH_DONE           1u   // AVI 已带新的色度重写，信息帧已开或已停
#define RKG_DISP_HDR_SWITCH_NOT_LIT        2u   // 端口没点亮：记录留给下一次点亮
#define RKG_DISP_HDR_SWITCH_POWER_OFF      3u   // 显示器关着（PortPowerOff 非 0）：记录留给唤醒时的换模式或点亮

// 时序提交只记录、不写寄存器的原因（RkgDispCalcCommitRecordWhy；日志按它写原因）。两种情形 PortPowerOff 都非 0。
#define RKG_DISP_COMMIT_RECORD_DISPLAY_OFF 0u   // 系统关了显示器：唤醒时按记录的模式重做
#define RKG_DISP_COMMIT_RECORD_RESUME_RETRY 1u  // 恢复接管重做这个口失败后记成关着：等子设备 D0 重试

// ---- 第二个口的关键状态：DP 动作前后的两次读回与比较（日志行 `disp.dp: port 1 check`） --------------------------------
// 目标 2 的换模式、关输出与控制器上下电会写 VOP2 的共享寄存器与 CRU。第二个口有没有被牵连，只能按"同一件事前后两次
// 读回里属于第二个口的那些位"判：只比第二个口自己的寄存器（VP1 的块内寄存器、ESMART0 的窗口）、它选用的时钟源与两个
// 门、它的五个复位位（HDMI1 与 PHY1 的 APB、PHY1 的 init/cmn/lane），以及共享寄存器里属于它的字段。DP0 自己的字段（`DSP_IF_EN` 的 bit0 与 bit13:12、`DSP_IF_POL` 的
// bit10:8、`OVL_CTRL` 的 bit0 等）不算第二个口的变化。
// 每项的掩码只取第二个口的字段：整字相同、但只改了 DP0 的字段时不算变化。写一行日志的正文由
// RkgDispCalcP1CheckText 给，读一次快照的代码在 dispout_dptgt.c（RkgDispDpP1Snap）。用途与判读见
// docs/usbc-dp/output/target/reference.md 的"日志行"一节。
//
// 各项的寄存器与字段：
//   clksel_con111          dclk_vop1_src 的 mux [15:14] 与分频 [13:9]
//   clksel_con112          dclk_vop1 的 mux [10:9]（2 = HDMI PHY1 的像素时钟）
//   gate_con52             dclk_vop1_src 的门 bit11（0 = 门开）
//   gate_con53             dclk_vop1 的门 bit0（0 = 门开）
//   softrst_con61          HDMI1 控制器的 APB 复位 bit2（SRST_P_HDMITX1）
//   softrst_con72          HDPTX PHY1 的 APB 复位 bit6（SRST_P_HDPTX1）
//   pmu1_softrst_con03     PHY1 的 init 复位 bit15
//   pmu1_softrst_con04     PHY1 的 cmn（bit0）、lane（bit1）复位
//   phy1_grf               HDPTX1 GRF 的 STATUS：pll_lock_done bit3、phy_rdy bit1
//   cmu_status             HDMI1 控制器的时钟状态（三路时钟的 off 位）
//   vp1_dsp_ctrl           VP1 的 DSP_CTRL（bit31 待机）
//   vp1_bg_mix_ctrl        VP1 的 BG_MIX_CTRL 的 [31:24]（bg_dly）
//   vp1_pre_scan_htiming   VP1 的 PRE_SCAN_HTIMING
//   dsp_if_en              共享：bit5（HDMI1 使能）与 [19:18]（HDMI1 选哪个视频端口）
//   dsp_if_ctrl            共享：[23:20]（HDMI1 的 dclk/pixclk 分频）
//   ovl_ctrl               共享：[31:30]（层序寄存器随哪个 VP 的帧同步生效）与 bit1（VP1 的 YUV 合成位）
//   ovl_port_sel           共享：VP1 的 port mux [7:4]
//   ovl_layer_sel          共享：第二个口的槽（0 到它在 ovl_port_sel 里的 mux，含）；mux 为 8 时比整个寄存器
//   esmart0_ctrl           第二个口的桌面窗口：REGION0_CTRL 的 WIN_EN bit0
//   esmart0_yrgb_mst       同上：REGION0_YRGB_MST 的扫描地址
// [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2100-2123（四个 VP 的 dclk 源、门与
// 分频的位）、同目录 rst-rk3588.c:565、:600（SRST_DP0 = (56, 8)、SRST_P_HDMITX1 = (61, 2)）、rst-rk3588.c:29-31；
// ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:409-412、:688-712（三个接口寄存器共用）、:721；
// docs/usbc-dp/output/target/platform.md（接口位、窗口与 CRU）]。
#define RKG_DISP_P1CHK_SEL111             0u
#define RKG_DISP_P1CHK_SEL112             1u
#define RKG_DISP_P1CHK_GATE52             2u
#define RKG_DISP_P1CHK_GATE53             3u
#define RKG_DISP_P1CHK_SOFTRST61          4u
#define RKG_DISP_P1CHK_SOFTRST72          5u
#define RKG_DISP_P1CHK_PMU_SOFTRST03      6u
#define RKG_DISP_P1CHK_PMU_SOFTRST04      7u
#define RKG_DISP_P1CHK_PHY_GRF            8u
#define RKG_DISP_P1CHK_CMU_STATUS         9u
#define RKG_DISP_P1CHK_VP_DSP_CTRL        10u
#define RKG_DISP_P1CHK_VP_BG_MIX          11u
#define RKG_DISP_P1CHK_VP_PRE_SCAN        12u
#define RKG_DISP_P1CHK_DSP_IF_EN          13u
#define RKG_DISP_P1CHK_DSP_IF_CTRL        14u
#define RKG_DISP_P1CHK_OVL_CTRL           15u
#define RKG_DISP_P1CHK_OVL_PORT_SEL       16u
#define RKG_DISP_P1CHK_OVL_LAYER_SEL      17u
#define RKG_DISP_P1CHK_ESMART0_CTRL       18u
#define RKG_DISP_P1CHK_ESMART0_MST        19u
#define RKG_DISP_P1_CHECK_FIELDS          20u

// 一次快照：每项读到的整字（没读到的项留着 0），Valid 的位 i = 1 表示第 i 项读到了。Valid 为 0 的项不参与比较，
// 日志在括号里写个数。出参由 RtlZeroMemory 清成"一项都没读到"。
typedef struct _RKG_DISP_P1_CHECK {
  uint32_t V[RKG_DISP_P1_CHECK_FIELDS];
  uint32_t Valid;
} RKG_DISP_P1_CHECK, *PRKG_DISP_P1_CHECK;

// 第 Idx 项的字段名（日志用）；越界返回 "unknown"。
static __inline const char *
RkgDispCalcP1CheckName (uint32_t Idx)
{
  switch (Idx) {
    case RKG_DISP_P1CHK_SEL111:         return "clksel_con111";
    case RKG_DISP_P1CHK_SEL112:         return "clksel_con112";
    case RKG_DISP_P1CHK_GATE52:         return "gate_con52";
    case RKG_DISP_P1CHK_GATE53:         return "gate_con53";
    case RKG_DISP_P1CHK_SOFTRST61:      return "softrst_con61";
    case RKG_DISP_P1CHK_SOFTRST72:      return "softrst_con72";
    case RKG_DISP_P1CHK_PMU_SOFTRST03:  return "pmu1_softrst_con03";
    case RKG_DISP_P1CHK_PMU_SOFTRST04:  return "pmu1_softrst_con04";
    case RKG_DISP_P1CHK_PHY_GRF:        return "phy1_grf";
    case RKG_DISP_P1CHK_CMU_STATUS:     return "cmu_status";
    case RKG_DISP_P1CHK_VP_DSP_CTRL:    return "vp1_dsp_ctrl";
    case RKG_DISP_P1CHK_VP_BG_MIX:      return "vp1_bg_mix_ctrl";
    case RKG_DISP_P1CHK_VP_PRE_SCAN:    return "vp1_pre_scan_htiming";
    case RKG_DISP_P1CHK_DSP_IF_EN:      return "dsp_if_en";
    case RKG_DISP_P1CHK_DSP_IF_CTRL:    return "dsp_if_ctrl";
    case RKG_DISP_P1CHK_OVL_CTRL:       return "ovl_ctrl";
    case RKG_DISP_P1CHK_OVL_PORT_SEL:   return "ovl_port_sel";
    case RKG_DISP_P1CHK_OVL_LAYER_SEL:  return "ovl_layer_sel";
    case RKG_DISP_P1CHK_ESMART0_CTRL:   return "esmart0_ctrl";
    case RKG_DISP_P1CHK_ESMART0_MST:    return "esmart0_yrgb_mst";
    default:                            return "unknown";
  }
}

// 第二个口（VP1）在一份快照里的层序：按这份快照自己的 `ovl_port_sel` 求 VP1 的槽区间（规则同 dispout_calc.c 的
// RkgDispCalcVpSlots：VP0 的 mux 为 8 时从槽 0 起，否则从 VP0 的 mux + 1 起，到 VP1 的 mux 止；VP1 的 mux 为 8 或等于
// VP0 的 mux 时没有层），按槽的次序取每槽的层号，跳过 CLUSTER0，依次压进 *View（每层 4 位，最先的槽在最低位），层数
// 写进 *Count。跳过 CLUSTER0：DP 设模式时驱动把它从第二个口借给 VP0，DP 离开时还回来（dispout_vop2.c 的
// cluster0 move），借走之前它的窗口开着就先关掉（dispout_calc.c 的 RkgDispCalcCluster0MovePlan）；第二个口的桌面窗口
// 与其余各层的先后不受影响。开发板实测
// （开发板实测）：`ovl_port_sel` 0xa5a57738 -> 0xa5a47730、`ovl_layer_sel` 0x74563102 -> 0x74563120，
// VP1 的层由 ESMART0、CLUSTER0、CLUSTER1、ESMART1 变成 ESMART0、CLUSTER1、ESMART1，第二个口全程有画面。
// 返回 1 = 求出了视图；0 = 编码不合格（VP0 的 mux 越过槽 7，或 VP1 的 mux 小于起点、越过槽 7），调用方按整字比。纯函数。
static __inline uint32_t
RkgDispCalcP1LayerView (uint32_t LayerSel, uint32_t PortSel, uint32_t *View, uint32_t *Count)
{
  uint32_t Mux0 = (PortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP0)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
  uint32_t Mux1 = (PortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP1)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
  uint32_t Start;
  uint32_t S;
  uint32_t Id;
  uint32_t V = 0u;
  uint32_t N = 0u;

  if (View != 0) {
    *View = 0u;
  }
  if (Count != 0) {
    *Count = 0u;
  }
  if (Mux0 != RKG_DISP_LAYER_MUX_NONE && Mux0 >= RKG_DISP_LAYER_SLOT_COUNT) {
    return 0u;
  }
  Start = (Mux0 == RKG_DISP_LAYER_MUX_NONE) ? 0u : Mux0 + 1u;
  if (Mux1 == RKG_DISP_LAYER_MUX_NONE || (Mux0 != RKG_DISP_LAYER_MUX_NONE && Mux1 == Mux0)) {
    return 1u;                                 // VP1 没有层：视图为空
  }
  if (Mux1 < Start || Mux1 >= RKG_DISP_LAYER_SLOT_COUNT) {
    return 0u;
  }
  for (S = Start; S <= Mux1; S++) {
    Id = (LayerSel >> RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(S)) & RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK;
    if (Id == RkgDispLayerWin[RKG_DISP_WIN_CLUSTER0].LayerSelId) {
      continue;
    }
    V |= Id << (4u * N);
    N++;
  }
  if (View != 0) {
    *View = V;
  }
  if (Count != 0) {
    *Count = N;
  }
  return 1u;
}

// `ovl_layer_sel` 两份快照里第二个口的层序是否相同：两份的 `ovl_port_sel` 与 `ovl_layer_sel` 都读到、视图都求得出时
// 比视图（RkgDispCalcP1LayerView），返回 1 = 相同、0 = 不同；求不出时返回 2，调用方退回按 Before 的掩码比整字的槽。纯函数。
static __inline uint32_t
RkgDispCalcP1LayerSame (const RKG_DISP_P1_CHECK *Before, const RKG_DISP_P1_CHECK *After)
{
  const uint32_t Need = (1u << RKG_DISP_P1CHK_OVL_PORT_SEL) | (1u << RKG_DISP_P1CHK_OVL_LAYER_SEL);
  uint32_t VB;
  uint32_t VA;
  uint32_t NB;
  uint32_t NA;

  if (Before == 0 || After == 0 || (Before->Valid & Need) != Need || (After->Valid & Need) != Need) {
    return 2u;
  }
  if (RkgDispCalcP1LayerView(Before->V[RKG_DISP_P1CHK_OVL_LAYER_SEL], Before->V[RKG_DISP_P1CHK_OVL_PORT_SEL], &VB,
                             &NB) == 0u ||
      RkgDispCalcP1LayerView(After->V[RKG_DISP_P1CHK_OVL_LAYER_SEL], After->V[RKG_DISP_P1CHK_OVL_PORT_SEL], &VA,
                             &NA) == 0u) {
    return 2u;
  }
  return (VB == VA && NB == NA) ? 1u : 0u;
}

// 第 Idx 项里属于第二个口的位。两项由 Before 的读数推：`ovl_layer_sel` 只比第二个口的槽（0 到 VP1 在 `ovl_port_sel`
// 里的 mux，含；mux 为 8 = VP1 没有层时比整个寄存器）。纯函数，用的都是 Before 的读数，After 不参与定掩码。
// `ovl_layer_sel` 先按 RkgDispCalcP1LayerSame 比第二个口的层序，求不出视图时才用这里的掩码（见 RkgDispCalcP1CheckDiff）。
static __inline uint32_t
RkgDispCalcP1CheckMask (uint32_t Idx, const RKG_DISP_P1_CHECK *Before)
{
  uint32_t Mux;

  switch (Idx) {
    case RKG_DISP_P1CHK_SEL111:         return 0x0000FE00u;   // mux [15:14] 与分频 [13:9]
    case RKG_DISP_P1CHK_SEL112:         return RKG_DISP_CRU_CLKSEL112_MUX_MASK;
    case RKG_DISP_P1CHK_GATE52:         return 0x00000800u;   // bit11：dclk_vop1_src 的门
    case RKG_DISP_P1CHK_GATE53:         return RKG_DISP_CRU_GATE53_DCLK1_BIT;
    case RKG_DISP_P1CHK_SOFTRST61:      return RKG_DISP_PORT1_RST_TX;
    case RKG_DISP_P1CHK_SOFTRST72:      return RKG_DISP_PORT1_RST_APB;
    case RKG_DISP_P1CHK_PMU_SOFTRST03:  return RKG_DISP_PHY_RESET_INIT;
    case RKG_DISP_P1CHK_PMU_SOFTRST04:  return (RKG_DISP_PHY_RESET_CMN | RKG_DISP_PHY_RESET_LANE);
    case RKG_DISP_P1CHK_PHY_GRF:        return 0x0000000Au;   // pll_lock_done bit3、phy_rdy bit1
    case RKG_DISP_P1CHK_VP_BG_MIX:      return 0xFF000000u;   // bg_dly [31:24]
    case RKG_DISP_P1CHK_DSP_IF_EN:      return RKG_DISP_VOP2_DSP_IF_EN_MASK;
    case RKG_DISP_P1CHK_DSP_IF_CTRL:    return RKG_DISP_VOP2_DSP_IF_CTRL_MASK;
    case RKG_DISP_P1CHK_OVL_CTRL:       return (RKG_DISP_VOP2_OVL_CTRL_REGDONE_SEL_MASK |
                                                RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP1));
    case RKG_DISP_P1CHK_OVL_PORT_SEL:   return (RKG_DISP_VOP2_OVL_PORT_MUX_MASK <<
                                                RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP1));
    case RKG_DISP_P1CHK_OVL_LAYER_SEL:
      if (Before == 0) {
        return 0xFFFFFFFFu;
      }
      Mux = (Before->V[RKG_DISP_P1CHK_OVL_PORT_SEL] >>
             RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP1)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
      return (Mux < RKG_DISP_VOP2_NR_MIXERS) ? ((1u << (4u * (Mux + 1u))) - 1u) : 0xFFFFFFFFu;
    case RKG_DISP_P1CHK_ESMART0_CTRL:   return RKG_DISP_LAYER_WIN_EN;
    default:                            return 0xFFFFFFFFu;   // 整字比：cmu_status、vp1_*、esmart0_yrgb_mst
  }
}

// `ovl_ctrl` 的变化是不是 CLUSTER0 搬家带出来的：两份的 `ovl_ctrl` 在第二个口的掩码里只有 [31:30] 不同（第二个口的
// YUV 合成位 bit1 相同），同一对快照里 `ovl_layer_sel` 整字变了、第二个口的层序却没变（RkgDispCalcP1LayerSame 返回 1）。
// 改层序或 port mux 时驱动先把 [31:30] 写成这一笔所在的那个 VP（dispout_vop2.c 的 RkgDispVop2OvlApply 第 2 步），
// 这两位只决定那一笔随哪个 VP 的帧同步生效；下一次改层序又会先写成自己的 VP，第二个口的输出与它以后的改动都不受
// 前一次取值的影响。开发板实测：USB-C 插入设 1920x1080 时 `ovl_ctrl` 0x80000000 ->
// 0x40000000，与同一行的 `ovl_layer_sel` 0x74563102 -> 0x74563120 一起出现，第二个口全程有画面。
// 返回 1 = 是，不算第二个口的变化；0 = 不是（或有一项没读到），按掩码比。纯函数。
static __inline uint32_t
RkgDispCalcP1OvlCtrlMoved (const RKG_DISP_P1_CHECK *Before, const RKG_DISP_P1_CHECK *After)
{
  const uint32_t Need = 1u << RKG_DISP_P1CHK_OVL_CTRL;
  uint32_t       Diff;

  if (Before == 0 || After == 0 || (Before->Valid & Need) == 0u || (After->Valid & Need) == 0u) {
    return 0u;
  }
  Diff = (Before->V[RKG_DISP_P1CHK_OVL_CTRL] ^ After->V[RKG_DISP_P1CHK_OVL_CTRL]) &
         RkgDispCalcP1CheckMask(RKG_DISP_P1CHK_OVL_CTRL, Before);
  if (Diff == 0u || (Diff & ~RKG_DISP_VOP2_OVL_CTRL_REGDONE_SEL_MASK) != 0u) {
    return 0u;
  }
  if (Before->V[RKG_DISP_P1CHK_OVL_LAYER_SEL] == After->V[RKG_DISP_P1CHK_OVL_LAYER_SEL]) {
    return 0u;
  }
  return (RkgDispCalcP1LayerSame(Before, After) == 1u) ? 1u : 0u;
}

// 比较两份快照，把变化的项按项的次序写进 Idx（最多 Max 项），回变化的项数（可能大于 Max：那时 Idx 里只有前 Max 项）。
// 有一侧没读到的项不比较。`ovl_layer_sel` 比第二个口的层序（RkgDispCalcP1LayerSame），求不出时按掩码比；`ovl_ctrl`
// 只是 CLUSTER0 搬家带出的 [31:30] 变化时不算（RkgDispCalcP1OvlCtrlMoved）。纯函数。
static __inline uint32_t
RkgDispCalcP1CheckDiff (const RKG_DISP_P1_CHECK *Before, const RKG_DISP_P1_CHECK *After, uint32_t *Idx, uint32_t Max)
{
  uint32_t Count = 0u;
  uint32_t I;
  uint32_t Mask;
  uint32_t Same;

  if (Before == 0 || After == 0) {
    return 0u;
  }
  for (I = 0u; I < RKG_DISP_P1_CHECK_FIELDS; I++) {
    if ((Before->Valid & (1u << I)) == 0u || (After->Valid & (1u << I)) == 0u) {
      continue;
    }
    if (I == RKG_DISP_P1CHK_OVL_CTRL && RkgDispCalcP1OvlCtrlMoved(Before, After) != 0u) {
      continue;                                // 层序生效口跟着 CLUSTER0 搬家变了，第二个口的输出不受影响
    }
    if (I == RKG_DISP_P1CHK_OVL_LAYER_SEL) {
      Same = RkgDispCalcP1LayerSame(Before, After);
      if (Same == 1u) {
        continue;                              // 第二个口的层序没变（CLUSTER0 被借走或还回不算）
      }
      if (Same == 0u) {
        if (Idx != 0 && Count < Max) {
          Idx[Count] = I;
        }
        Count++;
        continue;
      }
    }
    Mask = RkgDispCalcP1CheckMask(I, Before);
    if (((Before->V[I] ^ After->V[I]) & Mask) == 0u) {
      continue;
    }
    if (Idx != 0 && Count < Max) {
      Idx[Count] = I;
    }
    Count++;
  }
  return Count;
}

// 往 Buf 的 Pos 处追加一段文字，回新的长度。装不下时按 Cap 截断（不写结尾的 0，调用方自己加）。
static __inline uint32_t
RkgDispCalcP1CheckPut (char *Buf, uint32_t Cap, uint32_t Pos, const char *Text)
{
  while (*Text != '\0' && Pos + 1u < Cap) {
    Buf[Pos++] = *Text++;
  }
  return Pos;
}

// 追加一个十进制数。
static __inline uint32_t
RkgDispCalcP1CheckPutU (char *Buf, uint32_t Cap, uint32_t Pos, uint32_t Val)
{
  char     Tmp[10];
  uint32_t N = 0u;

  do {
    Tmp[N++] = (char)('0' + (Val % 10u));
    Val /= 10u;
  } while (Val != 0u && N < sizeof(Tmp));
  while (N != 0u && Pos + 1u < Cap) {
    Buf[Pos++] = Tmp[--N];
  }
  return Pos;
}

// 追加一个八位十六进制数，写成 0x00001401。
static __inline uint32_t
RkgDispCalcP1CheckPutHex (char *Buf, uint32_t Cap, uint32_t Pos, uint32_t Val)
{
  static const char Hex[] = "0123456789abcdef";
  uint32_t          Shift;

  Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, "0x");
  for (Shift = 8u; Shift != 0u; Shift--) {
    if (Pos + 1u < Cap) {
      Buf[Pos++] = Hex[(Val >> ((Shift - 1u) * 4u)) & 0x0Fu];
    }
  }
  return Pos;
}

// 一行 `port 1 check` 的正文（事件名由调用方拼在前面），回长度；Buf 或 Cap 为 0 时返回 0。两种正文：
//   * 一项都没变：`<n> field(s) unchanged`，n 是两边都读到、比过的项数；
//   * 有变化：`<字段> 0x<前> -> 0x<后>[, …] changed`，按项的次序逐个列出变化的字段（装不下的部分记成 `<k> more`）。
// 有一侧没读到的项在末尾的括号里写个数：`(2 not readable)`。纯函数，任意 IRQL，不调用任何库函数。
static __inline uint32_t
RkgDispCalcP1CheckText (const RKG_DISP_P1_CHECK *Before, const RKG_DISP_P1_CHECK *After, char *Buf, uint32_t Cap)
{
  uint32_t Idx[RKG_DISP_P1_CHECK_FIELDS];
  uint32_t Changed;
  uint32_t Compared = 0u;
  uint32_t Unread = 0u;
  uint32_t Pos = 0u;
  uint32_t Shown = 0u;
  uint32_t I;

  if (Before == 0 || After == 0 || Buf == 0 || Cap == 0u) {
    return 0u;
  }
  Changed = RkgDispCalcP1CheckDiff(Before, After, Idx, RKG_DISP_P1_CHECK_FIELDS);
  for (I = 0u; I < RKG_DISP_P1_CHECK_FIELDS; I++) {
    if ((Before->Valid & (1u << I)) == 0u || (After->Valid & (1u << I)) == 0u) {
      Unread++;
    } else {
      Compared++;
    }
  }
  if (Changed == 0u) {
    Pos = RkgDispCalcP1CheckPutU(Buf, Cap, Pos, Compared);
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " field(s) unchanged");
  } else {
    for (I = 0u; I < Changed && I < RKG_DISP_P1_CHECK_FIELDS; I++) {
      if (Pos + 52u >= Cap) {
        break;                                 // 装不下一个字段了：剩下的记成个数，末尾的 changed 一定写得下
      }
      if (Shown != 0u) {
        Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, ", ");
      }
      Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, RkgDispCalcP1CheckName(Idx[I]));
      Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " ");
      Pos = RkgDispCalcP1CheckPutHex(Buf, Cap, Pos, Before->V[Idx[I]]);
      Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " -> ");
      Pos = RkgDispCalcP1CheckPutHex(Buf, Cap, Pos, After->V[Idx[I]]);
      Shown++;
    }
    if (Changed > Shown) {
      Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, ", ");
      Pos = RkgDispCalcP1CheckPutU(Buf, Cap, Pos, Changed - Shown);
      Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " more");
    }
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " changed");
  }
  // 整字变了但第二个口的层序没变（CLUSTER0 被借走或还回）：原值照写进括号，证据留在同一行，不计入变化。
  if (Before->V[RKG_DISP_P1CHK_OVL_LAYER_SEL] != After->V[RKG_DISP_P1CHK_OVL_LAYER_SEL] &&
      RkgDispCalcP1LayerSame(Before, After) == 1u) {
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " (ovl_layer_sel ");
    Pos = RkgDispCalcP1CheckPutHex(Buf, Cap, Pos, Before->V[RKG_DISP_P1CHK_OVL_LAYER_SEL]);
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " -> ");
    Pos = RkgDispCalcP1CheckPutHex(Buf, Cap, Pos, After->V[RKG_DISP_P1CHK_OVL_LAYER_SEL]);
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, ", ovl_port_sel ");
    Pos = RkgDispCalcP1CheckPutHex(Buf, Cap, Pos, Before->V[RKG_DISP_P1CHK_OVL_PORT_SEL]);
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " -> ");
    Pos = RkgDispCalcP1CheckPutHex(Buf, Cap, Pos, After->V[RKG_DISP_P1CHK_OVL_PORT_SEL]);
    if (RkgDispCalcP1OvlCtrlMoved(Before, After) != 0u) {
      Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, ", ovl_ctrl ");
      Pos = RkgDispCalcP1CheckPutHex(Buf, Cap, Pos, Before->V[RKG_DISP_P1CHK_OVL_CTRL]);
      Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " -> ");
      Pos = RkgDispCalcP1CheckPutHex(Buf, Cap, Pos, After->V[RKG_DISP_P1CHK_OVL_CTRL]);
    }
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, ": cluster0 moved, the second port keeps its layer order)");
  }
  if (Unread != 0u) {
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " (");
    Pos = RkgDispCalcP1CheckPutU(Buf, Cap, Pos, Unread);
    Pos = RkgDispCalcP1CheckPut(Buf, Cap, Pos, " not readable)");
  }
  Buf[Pos] = '\0';
  return Pos;
}

