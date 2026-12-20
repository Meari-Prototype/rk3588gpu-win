---
id: DSP-TOP-SRC
title: 显示源与 DDI 挂接
paths:
  - driver/dispout_core.c
  - driver/ddi.c
  - driver/device.c
  - driver/dispout_regs.h
  - driver/dispout_calc.c
  - driver/dispout.h
---
# 显示源与 DDI 挂接

本模块建立显示上下文，报告显示源与子设备数，挂接显示 DDI，并在启动时接管第一个口、按 `PortMask` 点亮第二个口、起热插拔线程；停止设备时交还第一个口。

## 职责

- 负责：读显示开关并建立 `RKG_DISP` 上下文；按 ACPI 资源映射 VOP2 与 Gamma 窗口；报告源数与子设备数；在 `DriverEntry` 决定是否挂接显示 DDI；启动时接管第一个口、点亮第二个口、起热插拔线程；停止时按固定顺序停线程、关表、写回第一个口的快照并交还固件扫描地址。
- 不负责：回答子设备关系、连接状态与描述符，归[子设备与连接状态](../child-devices/README.md)（`DSP-TOP-CHILD`）；拓扑校验、模式枚举与推荐归 [VidPn 与模式枚举](../vidpn/README.md)（`DSP-TOP-VIDPN`）；第二个口的点亮、换模式与关输出归[模式设置](../mode-set/README.md)（`DSP-TOP-MODE`）；第一个口的扫描地址与翻页归[翻页](../../scanout/flip/README.md)与[第一个口接管](../../scanout/port0-takeover/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 显示上下文与窗口映射 | `DSP-TOP-SRC-CTX` | 读开关、分配上下文、映射 VOP2 与 Gamma 窗口、初始化锁与记录，停止时解映射并释放 | `driver/dispout_core.c` 的 `RkgDispCreate`、`RkgDispDestroy`、`RkgDispSetWinResources`、`RkgDispMapPhys`、`RkgDispSetParams` |
| 启动接管与停止交还 | `DSP-TOP-SRC-BOOT` | 启动时读第一个口的扫描地址与时序、点亮第二个口、起热插拔线程；停止时停线程、关表、写回并交还 | `driver/dispout_core.c` 的 `RkgDispStart`、`RkgDispStop`、`RkgDispStopHandover`、`RkgDispPort0ScanToFw`、`RkgDispPort1StandbySettle` |
| 显示 DDI 挂接与开关 | `DSP-TOP-SRC-HOOK` | 在 `DriverEntry` 读 `GpuDisplay` 与启动标记、挂接显示 DDI；报告源数与子设备数 | `driver/ddi.c` 的 `DriverEntry`；`driver/dispout_core.c` 的 `RkgDispWantedAtLoad`、`RkgDispReadParam`、`RkgDispReadSwitchKind`、`RkgDispCounts`；`driver/dispout_calc.c` 的 `RkgDispCalcSwitchValue` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_core.c` | 显示上下文、开关、窗口映射、源数与子设备数、启动接管、停止交还、蓝屏两个 DDI 的计数包装 |
| `driver/ddi.c` | `DriverEntry` 里的显示 DDI 挂接（缺省 27 项，`SetTimings` 写 0 时 24 项）与 `GpuDisplay` 的读取时机 |
| `driver/device.c` | 解析 ACPI 资源后调 `RkgDispSetWinResources`，决定显示窗口取自资源还是固定地址 |
| `driver/dispout_regs.h` | `RkgDispCalcWinFromRes` 与窗口下标、固定地址常量 |
| `driver/dispout_calc.c` | `RkgDispCalcDisplaySwitch`、`RkgDispCalcSwitchAtLoad`、`RkgDispCalcStopNext`、`RkgDispCalcPort1HoldAction` |
| `driver/dispout.h` | `RKG_DISP` 与各入口的原型 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：上下文的建立与销毁、启动接管与停止交还的顺序、DDI 挂接与开关、设计选择。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。
