---
id: DPA-TC
title: Type-C 与交替模式
paths: []
---
# Type-C 与交替模式

本中模块让 USB-C 口在 Windows 下完成插入检测、供电、PD 协商与 DP 交替模式，并按插头方向与引脚分配切换组合 PHY 的通道。

- 文档状态：设计。

## 两个小模块怎样配合

两个小模块编进同一个驱动 `rk3588usbc.sys`：

| 时机 | [Type-C 连接器驱动](connector/README.md)（`DPA-TC-CONN`） | [USB 与 DP 组合 PHY](usbdp-phy/README.md)（`DPA-TC-PHY`） |
|---|---|---|
| 驱动进入 D0 | 关 5V，初始化 FUSB302，启动 UcmTcpciCx | 只读探测，接管固件留下的"USB3 加 DP 2 通道、正插" |
| UcmTcpciCx 设插头方向 | 设 FUSB302 的通信 CC，写 SBU 偏置 | 方向不同时带 USB 保护重新初始化 |
| UcmTcpciCx 开 5V | 核对 VBUS 不存在后开 5V | — |
| DP 配置为 C、E 或 D | 记引脚分配，发 DP 事件 | C、E 切 DP 4 通道（SuperSpeed 关）；D 不动 |
| HPD 变化 | 记 HPD，发 DP 事件 | 写 VO0 GRF 的 HPD 模拟位 |
| GPU 内核驱动训练链路 | 转调 | DP 侧上电、设速率、设摆幅 |
| 退出 DP 模式、拔出 | 发断开事件，SBU 偏置写低 | 从 DP 4 通道回到"USB3 加 DP 2 通道" |

- 锁：连接器驱动的 `SpbLock` 与 PHY 的 `PhyLock` 互不嵌套。
- 本中模块对外仅有一个接口：连接器驱动提供给 GPU 内核驱动的 DP 接口。

## 下级模块

<!-- docs-tree:begin -->
- [Type-C 连接器驱动](connector/README.md)（`DPA-TC-CONN`）：独立的连接器驱动：插入与方向检测，PD 协商进入 DP 交替模式，把热插拔与 IRQ_HPD 转交显示一侧。
- [USB 与 DP 组合 PHY](usbdp-phy/README.md)（`DPA-TC-PHY`）：按插头方向与引脚分配给 USB 与 DP 分通道，DP 模式的初始化与链路速率。
<!-- docs-tree:end -->
