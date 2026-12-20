---
id: DSP-MON-CID
title: 显示器容器 ID
paths:
  - driver/dispout_child.c
  - driver/ddi.c
  - driver/dispout.h
---
# 显示器容器 ID

本模块实现 `GetChildContainerId`：操作系统先按显示器的 EDID 生成容器 ID 并填进结构，再询问驱动是否沿用；驱动核对子设备号后沿用这个 ID。

## 职责

- 负责：回答 `DxgkDdiGetChildContainerId`，只读 `ContainerId->ContainerId` 并记一行日志，返回 `STATUS_SUCCESS`，不改结构。
- 不负责：容器 ID 本身的生成，归操作系统；EDID 的读取与解析归 [EDID 读取与解析](../edid/README.md)（`DSP-MON-EDID`）；子设备与连接态归[子设备与连接状态](../../topology/child-devices/README.md)（`DSP-TOP-CHILD`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_child.c` | `RkgDispGetChildContainerId`：参数与子设备号检查、日志、返回值 |
| `driver/ddi.c` | `DriverEntry` 把 `DxgkDdiGetChildContainerId` 挂到 `RkgDispGetChildContainerId` |
| `driver/dispout.h` | 入口原型 `RkgDispGetChildContainerId` |

## 行为

- 当 `MiniportDeviceContext`、显示上下文或 `ContainerId` 为空时，返回 `STATUS_INVALID_PARAMETER`，不写日志。
- 当子设备号不在 `PortMask` 里时，写一行 `E`，返回 `STATUS_INVALID_PARAMETER`。这一行写出子设备号与 `PortMask`。
- 子设备号合格时，读出 `ContainerId->ContainerId`，写一行 `I` 列出这个 GUID，返回 `STATUS_SUCCESS`。两个口都用操作系统填好的值。
- 第一个口在 `FirstPortModeset` 为 0 时没有 EDID，容器 ID 仍由操作系统按同一路径生成。
- IRQL 为 PASSIVE [SDK: dispmprt.h:2601]。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[受保护内容](../../protected/README.md)（`DSP-PROT`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：容器 ID 的检查方法与开发板判据。
