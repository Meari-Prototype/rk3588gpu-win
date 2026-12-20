---
id: DPA-OUT-MST
title: DP 多流
paths:
  - driver/dispout_dp.c
  - driver/dispout_dp.h
  - test/hosttest_dp.c
state: 不实施
---
# DP 多流

RK3588 的 DP0 不支持多流传输（MST），本模块不实施多流。驱动接多流转接头时仍发送单流（SST）。硬件与参考实现的依据列于下文。

- 文档状态：现行。

## 职责

- 不负责：MST 拓扑发现、边带消息、虚拟通道负载表分配，以及为每个下游显示器报告独立目标。
- 驱动每次上电后读取控制器的版本号、版本类型与配置寄存器，记录原值、流数与像素模式。流数不是 1 时写警告，仍只使用流 0。
- 接上时，DPCD 版本不低于 1.2 才读 `DP_MSTM_CAP`（`0x0021`）。bit0 为 1 时记为 `mst`；否则 bit1 为 1 时记为 `sst-sideband`；其余记为 `sst`。读取失败按单流处理。判定次序与 Linux `drm_dp_read_mst_cap` 相同。[参考: ext-src/linux-drm-dp-mst/drm_dp_mst_topology.c:3623-3641]
- 对端为 `mst` 时再读 `DP_MSTM_CTRL`（`0x0111`）。只有 bit0 `MST_EN` 为 1 时写 `0x00`，写后不重读。Linux 退出多流时同样向该地址写零，写失败不使退出失败。[参考: ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h:702-705][参考: ext-src/linux-drm-dp-mst/drm_dp_mst_topology.c:3698-3706]
- 两个 DPCD 字节的读写失败只写日志，不使检测失败。之后的 `SINK_COUNT`、单流训练与输出按原流程执行。
- 读数保存在 `RKG_DP`，不加入 0xE03 的定长 DP 诊断块。每次检测先将能力与控制读数设为 `0xFF`、类别设为单流、清零成功标志设为 0。`MstCtrl` 保留写零前的读数，`MstCleared` 仅在写零成功时为 1。未读或读失败的字段在状态中为 `0xFF`，日志中为 `--`；实际读到 `0xFF` 时日志写 `0xff`。

## 不实施的依据

本节的外部参考源码路径均以工作区上级目录为根。

| 依据 | 结论与出处 |
|---|---|
| RK3588 TRM 第二册 9.2 Features | 支持项列出 SST；不支持项明确列出 MST、DSC 与 Dual Mode。[参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:31-58] |
| RK3588 TRM 第二册 9.4 `DPTX_CONFIG_REG1` | `0x0100` 为只读配置寄存器，复位值 `0x02212D0D`；bit18:16 `NUM_STREAMS` 为 1，即 SST。bit21:19 `MP_MODE` 为 4，即四像素模式。复位值不是开发板实测值。[参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:490][参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:687-733] |
| RK3588 TRM 第二册 7.4 `SYS_DSP_INFACE_EN` | `dp0_port_sel` 只为 DP0 选择一个视频源：`00` 为 VP0、`01` 为 VP1、`1x` 为 VP2。[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5018-5028] |
| 瑞芯微 develop-6.1 驱动 | RK3588 的两个 DP 控制器均为 `.mst = false`；RK3576 才设为 `.mst = true, .mst_port_num = 3`，并在 VOP2 中另有 `DP1_IF_CTRL`、`DP2_IF_CTRL` 两路输入。[参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/dw-dp.c:6618-6660][参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:6795-6813] |

瑞芯微驱动在 RK3588 上也读取并记录对端的多流能力，但不进入拓扑管理分支。本驱动额外检查并清除对端遗留的 `MST_EN`，用于接回曾由其他源启用多流的转接头。[参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/dw-dp.c:2032][参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/dw-dp.c:5009-5025]

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_dp.c`：`RkgDpPowerOn` | 控制器上电后读取版本与配置，记录流数与像素模式 |
| `driver/dispout_dp.c`：`RkgDpDetect`、`RkgDpSetConnector` | 读取对端能力、按需清除 `MST_EN`、解绑时清除类别与清零成功标志 |
| `driver/dispout_dp.h`：`RkgDpCalcHwStreams`、`RkgDpCalcHwPixelMode` | 解出只读配置寄存器的流数与原始像素模式 |
| `driver/dispout_dp.h`：`RkgDpCalcMstNeedCap`、`RkgDpCalcMstKind`、`RkgDpCalcMstNeedClear` | 判定能力读取条件、类别与是否需要清除多流使能位 |
| `test/hosttest_dp.c`：`DPA-OUT-MST` | TRM 复位值、指定边界值与 DPCD 字节全部取值的主机单测 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Type-C 与交替模式](../../typec/README.md)（`DPA-TC`）、[HDMI 输出通路](../../../display/hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../../display/monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
