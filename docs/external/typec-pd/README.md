# Type-C、PD 与 DisplayPort 交替模式

本文件记录本项目用到的 Type-C、USB PD 与 DisplayPort 交替模式的协议事实：DP 交替模式的消息顺序、状态与配置字段、引脚分配、热插拔与 IRQ_HPD 的传递方式，以及 Linux 的实现。

- 文档号：`EXT-TCPD`。
- 使用这些事实的模块：[Type-C 连接器驱动](../../usbc-dp/typec/connector/README.md)（`DPA-TC-CONN`）、[USB 与 DP 组合 PHY](../../usbc-dp/typec/usbdp-phy/README.md)（`DPA-TC-PHY`）、[DP 控制器与链路训练](../../usbc-dp/output/controller/README.md)（`DPA-OUT-CTRL`）。
- 本文件的外部参考源码路径以工作区上级目录为根。规范正文（VESA DisplayPort Alt Mode、USB PD）不在工作区；本文件的字段定义取自 Linux 的头文件与驱动。

## DP 交替模式的消息顺序

DP 交替模式由数据角色为 DFP 的一端（本板作为主机时）发起。顺序如下，命令号取自 Linux 的定义 [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/pd_vdo.h:55-60][参考: ext-src/linux-mainline-typec-dp/include/linux/usb/typec_dp.h:64-65]：

1. Discover Identity（命令 1）：读对端的身份。
2. Discover SVIDs（命令 2）：读对端支持的标准或厂商 ID。DisplayPort 的 SVID 是 `0xFF01` [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/typec_dp.h:8]。
3. Discover Modes（命令 3）：读 SVID `0xFF01` 下的模式，返回一个 DP 能力 VDO。
4. Enter Mode（命令 4）：进入该模式。
5. DP Status Update（DP 命令 0x10）：交换双方的 DP 状态 VDO。
6. DP Configure（DP 命令 0x11）：选定引脚分配与信号方式。
7. Attention（命令 6）：对端在热插拔状态变化或产生 IRQ_HPD 时主动发送，携带一个 DP 状态 VDO。
8. Exit Mode（命令 5）：退出模式。

Linux 的 DP 交替模式驱动按以下状态推进：进入 → 状态更新 → 配置 → 空闲；收到 Attention 时从状态更新重新开始 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/altmodes/displayport.c:51-58][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/altmodes/displayport.c:265-335][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/altmodes/displayport.c:346-370]。

## DP 能力 VDO

Discover Modes 返回的 VDO [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/typec_dp.h:68-91]：

| 位 | 含义 |
|---|---|
| 1:0 | 能力：`01` UFP_D（显示器侧）、`10` DFP_D（信号源侧）、`11` 两者皆可 |
| 5:2 | 信号方式，bit2 为 DP 1.3 信号 |
| 6 | 1 = 插座（receptacle），0 = 插头（plug） |
| 7 | 1 = 不支持 USB 2.0 信号 |
| 15:8 | 作为 DFP_D 时支持的引脚分配（插座时）|
| 23:16 | 作为 UFP_D 时支持的引脚分配（插座时）|

- 对端是插头（例如线缆一端固定的转接头）时，两组引脚分配字段的含义对调，Linux 用 `DP_CAP_PIN_ASSIGN_UFP_D` 与 `DP_CAP_PIN_ASSIGN_DFP_D` 两个宏按 bit6 取正确的一组 [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/typec_dp.h:81-84]。

## DP 状态 VDO

DP Status Update 与 Attention 携带的 VDO [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/typec_dp.h:94-105]：

| 位 | 含义 |
|---|---|
| 1:0 | 连接：`00` 未连接、`01` 已连接 DFP_D、`10` 已连接 UFP_D、`11` 两者 |
| 2 | 低功耗 |
| 3 | 已启用 |
| 4 | 多功能优先：对端希望同时保留 USB 3 数据 |
| 5 | 请求切到 USB |
| 6 | 请求退出 DP 模式 |
| 7 | HPD 状态：0 = 低，1 = 高 |
| 8 | IRQ_HPD：对端产生了一次 HPD 短脉冲 |

## DP 配置 VDO

DP Configure 携带的 VDO [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/typec_dp.h:108-129]：

| 位 | 含义 |
|---|---|
| 1:0 | 选择配置：`00` USB、`01` 对端作 DFP_D、`10` 对端作 UFP_D |
| 5:2 | 信号方式 |
| 15:8 | 选定的引脚分配，一位一种 |

- Linux 作为 DFP_D 时，取对端支持的引脚分配与本端支持的引脚分配的交集，再按下面的顺序选定一种 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/altmodes/displayport.c:99-160]：
  1. 对端的状态 VDO 带"多功能优先"、且交集里有带 USB 的分配（D）时，选带 USB 的分配。
  2. 否则交集里有纯 DP 的分配（C、E）时，有 C 选 C。
  3. 交集为空时不配置，返回错误。

## 引脚分配

DP Alt Mode 1.0b 起仅保留 C、D、E 三种引脚分配；A、B、F 不再支持 [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/typec_dp.h:29-34]。

| 引脚分配 | DP 通道数 | USB 3 | 用途 |
|---|---|---|---|
| C | 4 | 无 | Type-C 转 DP 或 HDMI 的转接头、显示器 |
| D | 2 | 有 | 带 USB 的扩展坞与转接头 |
| E | 4 | 无 | Type-C 插头接 DP 插座的线缆 |

Type-C 插座的四对高速差分线与 DP 通道的对应关系（插头正插为 Normal，反插为 Flip）见 [RK3588 USB 与 DP 组合 PHY](../rk3588-usbdp-phy/README.md#通道对应表)。

## 热插拔与 IRQ_HPD

- 交替模式下 DP 的 HPD 不经物理线传递。显示器侧把 HPD 电平放在 DP 状态 VDO 的 bit7，把 HPD 短脉冲（IRQ_HPD）放在 bit8，经 Attention 消息发给信号源 [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/typec_dp.h:104-105][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/altmodes/displayport.c:346-370]。
- 瑞芯微内核把收到的状态交给组合 PHY 与 DP 控制器两处：
  - 组合 PHY 驱动按 HPD 电平写 VO0 GRF 的 HPD 模拟位；收到 IRQ_HPD 时先写低，等 750～800 µs，再写高，在 DP 控制器的 HPD 输入上模拟一次短脉冲 [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:623-634][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1436-1455]。
  - DP 控制器驱动把 DP 控制器的 `FORCE_HPD` 置 1，按软件收到的状态决定长脉冲（插入或拔出）还是短脉冲；短脉冲时读 DPCD 的服务中断与链路状态，必要时重新训练链路 [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2888-2900][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5761-5794][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5060-5090]。
- 主线 Linux 的组合 PHY 驱动定义了同样的 HPD 模拟位，但不写它 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:36-37]。

## 角色

- Type-C 接上时，出 Rp 的一端是供电端，同时是数据 DFP；出 Rd 的一端是受电端，同时是数据 UFP。PD 协商之后可以用 `DR_Swap` 交换数据角色、`PR_Swap` 交换供电角色 [推断]。
- 发起交替模式的是数据 DFP。当本板作为受电端接上一台向外供电的显示器时，本板先是 UFP，要用 `DR_Swap` 成为 DFP 才能发起 DP 交替模式。瑞芯微内核为此加了自动 `DR_Swap`，见 [FUSB302 Type-C 端口控制器](../fusb302/README.md#现有驱动) [参考: rock5t-usb/README.md:41]。

## 现有实现

| 实现 | 位置 | 许可证 |
|---|---|---|
| Linux 主线 Type-C 端口管理 `tcpm.c` | `ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/tcpm.c` | GPL-2.0+ |
| Linux 主线 DP 交替模式 `displayport.c` | `ext-src/linux-mainline-typec-dp/drivers/usb/typec/altmodes/displayport.c` | GPL-2.0 |
| 瑞芯微内核的同名两份文件 | `ext-src/armbian-linux-rockchip-typec-dp/drivers/usb/typec/` | 同上 |
| Windows 的 Type-C 框架 | 系统自带，见 [Windows Type-C 连接器框架](../windows-typec/README.md) | 系统组件 |

- 本项目仅阅读 GPL 代码以核对事实，不复制代码。

## 术语

| 术语 | 定义 |
|---|---|
| DFP、UFP | 数据角色：下行端口（主机侧）与上行端口（设备侧） |
| DFP_D、UFP_D | DP 交替模式里的信号源侧与显示器侧 |
| SVID | PD 结构化 VDM 里标识标准或厂商的 16 位 ID |
| VDM、VDO | 厂商定义消息与其中的 32 位数据对象 |
| HPD、IRQ_HPD | DP 的热插拔检测电平；HPD 上 0.5～1 ms 的低脉冲，表示显示器请求信号源读取状态 |
| 引脚分配 | DP 交替模式下 Type-C 插座高速线对的用法，见"引脚分配"一节 |
