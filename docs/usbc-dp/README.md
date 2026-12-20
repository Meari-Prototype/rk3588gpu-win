---
id: DPA
title: USB-C DisplayPort 输出
paths: []
---
# USB-C DisplayPort 输出

本大模块让 ROCK 5T 的 USB-C 口在 Windows 下输出 DisplayPort：插上 USB-C 转 DP 或 HDMI 的转接头、或带 USB-C 输入的显示器，显示器作为第三个显示器出现，同时这个口上的 USB 保持可用。

## 职责

- 负责：USB-C 口的 Type-C 检测、5V 供电、PD 协商与 DP 交替模式（经系统的 UcmTcpciCx）。
- 负责：组合 PHY0 按插头方向与引脚分配切换 USB 与 DP 的通道，USB 一侧不因 DP 而断开。
- 负责：DP0 控制器、链路训练与单流视频输出。
- 负责：DP 作为 GPU 内核驱动的第三个显示目标接入，与两个 HDMI 口共存。
- 负责：DP0 的 I2S 音频输入与音频 SDP、线路格式（YCbCr 与位深）与 HDR 信令，以及交给系统的 AUX 接口（读写 DPCD 与 AUX 上的 I2C）。
- 不负责：多流（MST）、DP 的 HDCP。
- 不负责：I2S 控制器、DMA 与音频播放端点，归社区的 `rk3xi2sbus`、`csaudiork3x` 与 `pl330dma`；DP 的 SPDIF 音频输入不实施，因为 Windows 上没有 SPDIF 控制器的驱动。
- 不负责：USB 设备模式。桌面版 Windows 没有 USB 功能栈，见 [Windows Type-C 连接器框架](../external/windows-typec/README.md#USB%20双角色)。

## 组成与在系统里的位置

```
              ┌──────────────── Windows ─────────────────┐
FUSB302 ─I2C4─ rk3xi2c ─┐                                 │
GPIO（INT、5V、SBU）─ rk3xgpio ─┤                          │
                        rk3588usbc.sys（UcmTcpciCx 客户端）│◀── UcmCx、UcmTcpciCx（系统）
                          ├─ Type-C 连接器驱动 DPA-TC-CONN │
                          └─ 组合 PHY      DPA-TC-PHY ─MMIO─ 组合 PHY0 ─┬─ USB3 通道 ─ USB3 OTG0 ─ xHCI（系统）
                               │ DP 接口                                 │
                        rk3588gpu.sys（GPU 内核驱动）                    │
                          ├─ 显示目标接入 DPA-OUT-TGT ─ VOP2 VP0 ─┐     │
                          └─ DP 控制器    DPA-OUT-CTRL ─ DP0 ──────┴─────┴─ DP 通道、AUX ─ USB-C 口 J11
```

| 中模块 | 小模块 | 运行在 | 说明 |
|---|---|---|---|
| [Type-C 与交替模式](typec/README.md)（`DPA-TC`） | [Type-C 连接器驱动](typec/connector/README.md)（`DPA-TC-CONN`） | `rk3588usbc.sys`（新驱动） | FUSB302 映射为端口控制器接口；5V；交替模式通知；对 GPU 内核驱动的接口 |
| 同上 | [USB 与 DP 组合 PHY](typec/usbdp-phy/README.md)（`DPA-TC-PHY`） | `rk3588usbc.sys` | PHY0 的方向、通道、DP 速率与摆幅 |
| [DP 输出](output/README.md)（`DPA-OUT`） | [DP 控制器与链路训练](output/controller/README.md)（`DPA-OUT-CTRL`） | `rk3588gpu.sys` | DP0 控制器、AUX、训练、视频 |
| 同上 | [显示目标接入](output/target/README.md)（`DPA-OUT-TGT`） | `rk3588gpu.sys` | 目标 2、VP0、模式表、热插拔、蓝屏与停机 |

## 硬件结论

| 问题 | 结论 | 文档 |
|---|---|---|
| USB-C 口接哪个组合 PHY 与 DP 控制器 | 组合 PHY0（`0xFED80000`）、USB3 OTG0、DP0（`0xFDE50000`） | [连接器驱动的平台事实](typec/connector/platform.md#J11%20的走线) |
| 有没有方向切换芯片 | 没有；四对高速线直连 PHY0，方向由 PHY0 内部切换 | 同上 |
| CC 与 SBU | CC 接 FUSB302（I2C4、地址 `0x22`、中断 `GPIO3_B4`）；SBU 经隔直电容接 DP0 的 AUX，直流偏置由 `GPIO0_C4`、`GPIO0_C5` 提供 | 同上 |
| 5V | 开关 FPF2595，使能 `GPIO2_B6`；这个口不能为开发板供电 | [连接器驱动的平台事实](typec/connector/platform.md#FUSB302%20与%205V) |
| DP 能接哪个视频端口 | VP0～VP2 可接；VP1、VP2 已分配给两个 HDMI 口，DP 接 VP0 | [显示目标接入的平台事实](output/target/platform.md#视频端口) |
| USB3 与 DP 的通道 | 引脚分配 D：DP 2 通道加 USB3；C、E：DP 4 通道，USB 仅剩 USB2 | [RK3588 USB 与 DP 组合 PHY](../external/rk3588-usbdp-phy/README.md#通道对应表) |
| 切换时 USB 控制器要做什么 | 重新初始化 PHY 前关 USB3 OTG0 的 SuperSpeed 口，之后再打开 | [组合 PHY 的设计](typec/usbdp-phy/design.md#带%20USB%20保护的重新初始化) |
| HPD 与 IRQ_HPD 从哪来 | PD 的 Attention 与 DP Status Update 消息；DP 控制器置 `FORCE_HPD`，HPD 以软件事件为准 | [Type-C、PD 与 DP 交替模式](../external/typec-pd/README.md#热插拔与%20IRQ_HPD) |

## 一次插入到出画面

1. 转接头插入。FUSB302 的硬件轮询发现 Rd，拉低中断；连接器驱动把 CC 状态报告给 UcmTcpciCx。
2. UcmTcpciCx 去抖后设插头方向。连接器驱动写 SBU 偏置；组合 PHY 按方向切到"USB3 加 DP 2 通道"。
3. UcmTcpciCx 请求开 5V。连接器驱动核对 VBUS 上没有电压后开 5V。转接头得电，USB 部分开始枚举。
4. UcmTcpciCx 发 Source_Capabilities、完成 PD 合约，再按能力表发现并进入 DP 交替模式，按对端能力选引脚分配并配置。
5. 连接器驱动收到 DP 配置：引脚分配 C、E 时 PHY 切到 DP 4 通道；记 DP 通道数；向 GPU 内核驱动发事件。
6. 收到 HPD 为高。连接器驱动写 HPD 模拟位并发事件。
7. GPU 内核驱动的热插拔线程醒来：打开 `PD_VO0` 与 DP0 时钟，PHY 的 DP 侧上电，经 AUX 读 DPCD 与 EDID，按带宽建模式表，向系统报告目标 2 已连接。
8. 系统提交含目标 2 的拓扑。GPU 内核驱动设 V0PLL 与 VP0、绑定 CLUSTER0，链路训练，打开视频流。显示器出画面。
9. 拔出时顺序相反：UcmTcpciCx 关 5V、退出交替模式；连接器驱动发断开事件；GPU 内核驱动关输出并报告断开。

## 与其他大模块的接口

| 大模块 | 接口 | 本大模块要的改动 |
|---|---|---|
| [显示输出](../display/README.md)（`DSP`） | 源与目标数、子设备、VidPn、翻页与中断、蓝屏画面、停机交回、图层池与槽位 | 源与目标数由 2 改为 3；VP0 的槽（VP0 0、VP1 1～3、VP2 4～7）；`BsOther*` 扩到两路；停机交回不保留目标 2；开机清固件留下的 DP0 接口位 |
| [GPU 内核驱动](../kmd/README.md)（`KMD`） | 光圈段 | 容量能同时容纳三个源的主表面 |
| [安装与发布](../install/README.md)（`INS`） | 测试 ACPI 表、驱动包 | `\_SB.USBC` 与 `CON0` 节点；GPU 节点加 DP0 窗口；连接器驱动的 INF 与安装 |
| 社区驱动 | `rk3xi2c`、`rk3xgpio` | 依赖它们驱动 I2C4 与三个 GPIO 控制器，见 [Rockchip Windows 社区驱动与固件 ACPI](../external/rockchip-windows-drivers/README.md) |

### 第三个目标对现有拓扑的影响

- 两个 HDMI 口的视频端口、像素时钟与接口字段不变。
- VP1 的槽区间由 0～3 缩为 1～3：第二个口的 port mux 与背景延迟按新区间计算。
- VOP2 的八个窗口全部分配：目标 2 仅有 CLUSTER0 桌面，没有硬件光标与叠加平面。
- VidPn 的源与目标各增加一个；推荐拓扑在目标 2 接着时增加源 2 → 目标 2；复制拓扑可以包含目标 2。

## 未确认的事项

以下各项在文档里没有依据，需要在开发板上核对：

1. 开发板的 Windows 是否带 `UcmCx.sys` 与 `UcmTcpciCx.sys`；`rk3xi2c` 在 I2C4、`rk3xgpio` 在 GPIO0、2、3 上是否都已启动。
2. UcmTcpciCx 是否按能力表主动进入 DP 交替模式、是否转交 IRQ_HPD、作受电端时是否主动交换数据角色。
3. Windows 启动时组合 PHY0、`PD_VO0`、VO0 时钟、V0PLL 与 VOP2 `DSP_IF_EN` 的状态。
4. 5V 开关 FPF2595 的限流值与关断时的反向阻断。

## 下级模块

<!-- docs-tree:begin -->
- [Type-C 与交替模式](typec/README.md)（`DPA-TC`）
- [DP 输出](output/README.md)（`DPA-OUT`）
<!-- docs-tree:end -->

## 外部组件

| 组件 | 文档 |
|---|---|
| FUSB302 | [FUSB302 Type-C 端口控制器](../external/fusb302/README.md)（`EXT-FUSB`） |
| Type-C、PD 与 DP 交替模式 | [Type-C、PD 与 DisplayPort 交替模式](../external/typec-pd/README.md)（`EXT-TCPD`） |
| 组合 PHY | [RK3588 USB 与 DP 组合 PHY](../external/rk3588-usbdp-phy/README.md)（`EXT-UDPHY`） |
| DP 控制器 | [DesignWare DP 发送控制器](../external/dw-dp/README.md)（`EXT-DWDP`） |
| Windows 框架 | [Windows Type-C 连接器框架](../external/windows-typec/README.md)（`EXT-UCM`） |

## 术语

| 术语 | 定义 |
|---|---|
| 交替模式 | USB-C 口的高速线改作其他协议（这里是 DisplayPort）使用的工作方式，由 PD 消息协商进入 |
| 引脚分配 | DP 交替模式下高速线对的用法：C、E 为 DP 4 通道，D 为 DP 2 通道加 USB3 |
| 组合 PHY | RK3588 的 USB3 与 DP 共用的物理层，按通道分配给 USB 或 DP |
| 目标 2 | GPU 内核驱动报告给系统的第三个显示目标，即 DP 输出 |
