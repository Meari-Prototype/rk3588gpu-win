---
id: DSP-MON
title: 显示器管理
paths: []
---
# 显示器管理

本组模块管理两个口的显示器：经 DDC 读取与解析 EDID，检测插拔并把连接态报告给系统，在系统关闭显示器时停输出、唤醒时恢复，并回答显示器的容器 ID。

## 共用的数据结构与规则

显示器的 EDID 与连接态缓存在 `RKG_DISP_TARGET` 里，每口一项：

| 字段 | 含义 |
|---|---|
| `Edid` | 原始 EDID 字节，上限 512 字节（4 块） |
| `EdidLen` | 实际字节数 |
| `EdidValid` | 1 = 缓存可用 |
| `Connected` | HPD 去抖后的连接态（端口 0 在开关关闭时恒为 1） |
| `PowerState` | 子设备电源态 |

- 写入只有两处：EDID 由 [EDID 读取与解析](edid/README.md) 写，连接态由[热插拔](hotplug/README.md) 写。都持 `Disp->Lock` 改。
- 读出（子设备描述符查询）不持锁，按 `EdidLen` 分批拷给系统。
- 缓存放不下显示器声明的块数时，写入方把块 0 的声明块数改小并补校验和，因此系统看到的块数可能比显示器声明的少。
- 连接态与 EDID 分开：连接着不代表 EDID 已读到，读到之前描述符查询返回 `STATUS_MONITOR_NO_DESCRIPTOR`。
- 两个口的 DDC 传输各有一把 `DdcLock`，锁序是持 `Disp->Lock` 时可以拿 DDC 锁、反过来不行。

## 边界

- EDID 的读取时机与解析归 [EDID 读取与解析](edid/README.md)；插拔检测与连接态归[热插拔](hotplug/README.md)；停输出与恢复归[显示器电源](monitor-power/README.md)；容器 ID 归[显示器容器 ID](container-id/README.md)。
- 点亮、换模式、关输出的寄存器序列、HDMI 控制器与 PHY 不归本组模块，归 [HDMI 输出通路](../hdmi/README.md)。
- 上报到系统的模式表、目标模式与拓扑过滤归 [VidPn 与模式枚举](../topology/vidpn/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [EDID 读取与解析](edid/README.md)（`DSP-MON-EDID`）：经 DDC 读取 EDID，解析出支持的模式；解析 HDMI 与 HDMI 论坛能力块，按显示器链路上限和视频端口上限过滤，超过 600 MHz 的不报。
- [热插拔](hotplug/README.md)（`DSP-MON-HPD`）：检测显示器插拔并通知 Windows，开机后才接上的显示器也能点亮；拔掉时清 EDID 缓存；测试开关模拟第二个口的插拔、显示器重新上电与换显示器。
- [显示器电源](monitor-power/README.md)（`DSP-MON-MPWR`）：显示器自动关闭时停止 HDMI 输出。
- [显示器容器 ID](container-id/README.md)（`DSP-MON-CID`）：实现 GetChildContainerId，供设备界面归并显示器。
- [DDC/CI 与 I2C 接口](ddc-ci/README.md)（`DSP-MON-DDCCI`）：实现 DxgkDdiI2CTransmitDataToDisplay 与 DxgkDdiI2CReceiveDataFromDisplay；系统的显示器配置接口经它们调外接显示器的亮度与对比度。
- [连接变化队列](connector-change/README.md)（`DSP-MON-CCHG`）：WDDM 2.2 的连接变化模型（IndicateConnectorChange、QueryConnectionChange、DisplayDetectControl），取代子设备状态模型；DP 多流与 USB-C 的动态连接依赖它。
<!-- docs-tree:end -->
