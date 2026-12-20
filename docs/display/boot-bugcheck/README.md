---
id: DSP-BOOT
title: 开机与蓝屏画面
paths: []
---
# 开机与蓝屏画面

四个小模块都围绕第一个口正在显示的缓冲工作，分别管设备生命周期的三个时刻与固件接管显示之后的恢复。

1. 启动设备时[接管开机画面](boot-takeover/README.md)：向系统查询开机画面信息；取不到时，用接管读回的扫描地址与时序作为源 0 的初值。
2. 停止设备时[停机交回](stop-handback/README.md)：把扫描地址写回接管时读到的值，并把固件帧缓冲的信息报告给系统。
3. 蓝屏时[蓝屏画面](bugcheck-screen/README.md)：把系统的蓝屏画面写进当前正在扫描的缓冲。
4. 适配器回到 D0 时[休眠恢复后的重新接管](resume-takeover/README.md)：判断固件是否改写了显示，按软件状态重新点亮两个口。

四个模块共用 `RKG_DISP` 的两组字段：

- `FwScanPa` 与 `AcquireInfo`：接管时确定，停机交回时使用。
- `Src[0].ScanPa` 与 `Src[0].Mode`：翻页与模式提交在运行中更新，蓝屏画面读取。

写第一个口的扫描地址寄存器只有一条路径：`RkgDispStop` 经唯一写点写回 `FwScanPa`，见[第一个口接管](../scanout/port0-takeover/design.md#写第一个口的寄存器)。接管与蓝屏都不写寄存器。

## 下级模块

<!-- docs-tree:begin -->
- [接管开机画面](boot-takeover/README.md)（`DSP-BOOT-TAKE`）：从固件接过正在显示的画面。
- [停机交回](stop-handback/README.md)（`DSP-BOOT-HAND`）：停止设备时把画面交回固件帧缓冲；原地升级后 Basic Display 留在主屏时，装包脚本多重启一次 GPU 设备。
- [蓝屏画面](bugcheck-screen/README.md)（`DSP-BOOT-BUGC`）：蓝屏时把画面写进正在扫描的缓冲。
- [休眠恢复后的重新接管](resume-takeover/README.md)（`DSP-BOOT-RESM`）：适配器回到 D0 时判断固件是否改写了显示，按软件状态重新点亮两个口；带模拟固件接管的测试入口。
<!-- docs-tree:end -->
