---
id: DPA-TC-PHY
title: USB 与 DP 组合 PHY
paths:
  - usbc/phy_usbdp.c
  - usbc/phy_calc.h
---
# USB 与 DP 组合 PHY

按插头方向与引脚分配给 USB 与 DP 分通道（2 通道或 4 通道 DP），DP 模式的初始化与链路速率。USB 一侧不能因此断开。

- 文档状态：已实现，方向与模式切换、DP 侧在开发板上通过：插头两个方向都是 4 通道 DP（开发板实测）。

## 职责

- 负责：组合 PHY0 的只读探测与接管固件留下的状态。
- 负责：按插头方向与引脚分配初始化 PHY0、切换通道用途；重新初始化前后关闭与打开 USB3 OTG0 的 SuperSpeed 口；失败时回到"USB3 加 DP 2 通道"。
- 负责：DP 侧的上电与下电、链路速率、每通道的摆幅与预加重；VO0 GRF 里 PHY0 的 DP 通道选择、AUX 极性与 HPD 模拟位。
- 不负责：什么时候设方向、什么时候切引脚分配，由 UcmTcpciCx 决定，经[连接器驱动](../connector/README.md)（`DPA-TC-CONN`）调用本模块。
- 不负责：SBU 直流偏置的两个 GPIO，归连接器驱动。
- 不负责：链路训练的策略（何时调速率、摆幅取多少），归 [DP 控制器与链路训练](../../output/controller/README.md)（`DPA-OUT-CTRL`）。
- 不负责：`PD_VO0` 电源域与 VO0 时钟的打开，归 DP 控制器与链路训练。
- 不负责：组合 PHY1。本板 PHY1 仅作 USB3 主机，由固件初始化，本模块不访问。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 只读探测 | `DPA-TC-PHY-PROBE` | 读时钟门、复位、PMA 与 GRF，解码并判定是否沿用固件状态 | `usbc/phy_usbdp.c`、`usbc/phy_calc.h` |
| 方向与缺省映射 | `DPA-TC-PHY-ORIEN` | 按方向切到"USB3 加 DP 2 通道" | `usbc/phy_usbdp.c` |
| 引脚分配与模式 | `DPA-TC-PHY-MODE` | C、D、E 与退出时的模式切换、带 USB 保护的重新初始化、回退 | `usbc/phy_usbdp.c` |
| DP 侧 | `DPA-TC-PHY-DP` | 上电、下电、设速率、设摆幅、HPD 模拟位 | `usbc/phy_usbdp.c` |

## 代码位置

代码在连接器驱动里。只读探测已在开发板上验证；方向与模式切换、DP 侧只在电脑上编译并通过主机单测，尚未在开发板上运行，见 [testing.md](testing.md#验证记录)。

| 文件 | 内容 |
|---|---|
| `usbc/phy_usbdp.c` | PHY0 的映射与只读探测；接管固件状态；带 USB 保护的重新初始化、设方向、按引脚分配切模式与回退、退出 DP；DP 侧的上电、下电、设速率、设摆幅；HPD 模拟位 |
| `usbc/phy_calc.h` | 纯函数：读前核对、读数解码、沿用固件状态的判定；通道映射、VO0 GRF 的取值、速率档、通道数与摆幅的核对、驱动参数表（主机单测与驱动共用） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[DP 输出](../../output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：状态、只读探测与接管、方向与模式切换、USB 保护与回退、DP 侧、并发、设计选择。
- [platform.md](platform.md)：两个 PHY 在本板的用途、走线、时钟与电源、固件交给系统时的状态。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。
