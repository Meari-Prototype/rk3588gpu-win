---
id: INS-ACPI-DISP
title: 显示控制器节点
paths:
  - acpi/gpu0-ssdt.asl
  - driver/device.c
  - driver/dispout_regs.h
  - tools/build-ssdt.ps1
---
# 显示控制器节点

显示控制器节点 `\_SB.DSP0`（`ACPI\RKCP3006\1`）已删除。它的四个寄存器窗口并进 GPU 设备节点 `GPU0`，显示寄存器现在由 GPU 内核驱动映射。

## 职责

- 记录已删除的显示控制器节点，以及它原来声明的资源现在在哪里。
- 记录新表里显示窗口的顺序与驱动取用它们的方式。
- 不负责 GPU 设备的声明与资源解析，归 [GPU 设备节点](../gpu-node/README.md)（`INS-ACPI-GPU`）。

## 现状

- 显示控制器、两个 HDMI 控制器与两个 PHY 的窗口都在 `GPU0` 的 `_CRS` 里，顺序是 VOP2、HDMI0、HDMI1、PHY0、PHY1。
- 驱动在 `GpuParseResources` 里接受第 2～6 块内存资源，新表另接受第 7 块 Gamma 查找表。运行时窗口基址取自资源表（`driver/device.c`、`driver/dispout_core.c`）。
- 显示控制器的中断仍写在 `GPU0`，是第 4 路 GSIV 188（`acpi/gpu0-ssdt.asl` 的 `_CRS`）。

## 旧表

- 旧显示路径（已退役）用的旧表里仍有 `DSP0`（`RKCP3006`）与四个窗口：VOP2、gamma-lut、HDMI1、PHY1。
- 旧表上 GPU 内核驱动按固定地址自映射显示窗口，不读 `_CRS` 里的显示窗口（`driver/dispout_regs.h` 的 `RkgDispCalcWinFromRes`）。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 显示输出的驱动行为、模式与翻页 | [显示输出](../../../display/README.md) |
| 窗口并入 GPU 节点的两步过程 | [显示资源并入 GPU 节点](../merge-display/README.md) |
| GPU 设备的声明与资源解析 | [GPU 设备节点](../gpu-node/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `acpi/gpu0-ssdt.asl` | `GPU0` 的第 2～7 块共六块显示窗口 |
| `driver/device.c` | 第 2～7 块内存资源的受理与来源日志（`GpuParseResources`） |
| `driver/dispout_regs.h` | 窗口能否取自资源表的纯判定（`RkgDispCalcWinFromRes`） |
| `tools/build-ssdt.ps1` | 断言新表没有 `DSP0` 与 `RKCP3006` |

## 依赖

- 依赖 [GPU 设备节点](../gpu-node/README.md)：显示窗口与显示中断都写在这个节点的 `_CRS` 里。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [testing.md](testing.md) | 主机单元测试、编译脚本的断言与开发板验证记录。 |
