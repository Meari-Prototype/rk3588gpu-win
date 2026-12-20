---
id: DPA-TC-CONN
title: Type-C 连接器驱动
paths:
  - usbc/device.c
  - usbc/tcpci.c
  - usbc/tcpci_calc.h
  - usbc/alert.c
  - usbc/vbus.c
  - usbc/altmode.c
  - usbc/dpif.c
  - usbc/usbc_dpif.h
  - usbc/diag.c
  - usbc/fusb302.c
  - usbc/usbc.h
  - usbc/usbc_calc.h
  - usbc/usbc_ioctl.h
  - usbc/rk3588usbc.inf
  - usbc/rk3588usbc.rc
  - usbc/usbcversion.h
  - usbc/rk3588usbc.vcxproj
  - usbc/Directory.Build.props
  - usbc/Directory.Build.targets
  - tools/build-usbc.ps1
  - tools/usbcdiag.ps1
  - test/hosttest_usbc.c
  - test/run-usbc.ps1
---
# Type-C 连接器驱动

独立的连接器驱动：插入与方向检测，PD 协商进入 DP 交替模式，把热插拔与 IRQ_HPD 转交显示一侧。

- 文档状态：已实现，接入 UcmTcpciCx 之后在开发板上通过：插头两个方向的插入检测与 DP 交替模式，显示器经 USB-C 出图（开发板实测）。

## 职责

- 负责：驱动板上的 FUSB302，作为系统 UcmTcpciCx 的客户端，把 FUSB302 的寄存器语义映射为端口控制器接口（TCPCI），使 Windows 完成 Type-C 检测、PD 协商与 DP 交替模式。
- 负责：USB-C 口的 5V 供电开关，按对端决定开关，保证不与对端同时供电。
- 负责：插头方向确定时设置 SBU 直流偏置，并调用组合 PHY 切换通道；收到 DP 配置与 HPD 通知时调用组合 PHY 并生成 DP 事件。
- 负责：向 GPU 内核驱动提供内核接口：DP 状态、事件与组合 PHY 的 DP 侧操作。
- 负责：本驱动的 ACPI 节点与能力表的内容（写进测试 ACPI 表的工作归 ACPI 表模块）。
- 不负责：组合 PHY 的寄存器序列，归 [USB 与 DP 组合 PHY](../usbdp-phy/README.md)（`DPA-TC-PHY`）。
- 不负责：DP 控制器、链路训练与显示目标，归 [DP 控制器与链路训练](../../output/controller/README.md)（`DPA-OUT-CTRL`）与[显示目标接入](../../output/target/README.md)（`DPA-OUT-TGT`）。
- 不负责：Type-C 与 PD 的状态机，由系统的 UcmTcpciCx 实现。
- 不负责：I2C 与 GPIO 控制器，由社区驱动 `rk3xi2c`、`rk3xgpio` 驱动。
- 不负责：USB 主机控制器。USB3 OTG0 由系统的 xHCI 驱动按固件的 `\_SB.XHC0` 驱动，仅为主机。

## 组成

七个微模块都已有代码。接入 UcmTcpciCx 之后的部分（端口控制器接口的映射、PD 收发、5V、交替模式与接口）只在电脑上编译并通过主机单测，尚未在开发板上运行，见 [testing.md](testing.md#验证记录)。

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 设备与资源 | `DPA-TC-CONN-DEV` | 驱动入口、向 UcmTcpciCx 登记、资源解析、I2C 目标的打开与重试、中断对象的建立、电源回调 | `usbc/device.c`、`usbc/usbc_calc.h` |
| FUSB302 与 TCPCI 映射 | `DPA-TC-CONN-MAP` | 端口控制器对象与硬件请求队列；每个硬件请求在 FUSB302 上的读写 | `usbc/tcpci.c`、`usbc/tcpci_calc.h`、`usbc/fusb302.c` |
| 中断与告警 | `DPA-TC-CONN-ALERT` | 中断回调、硬件轮询结果的复核、PD 消息的接收、告警的组装与上报 | `usbc/alert.c` |
| 供电 | `DPA-TC-CONN-VBUS` | 5V 开关与开 5V 的规则、VBUS 检测、VCONN | `usbc/vbus.c`、`usbc/tcpci.c` |
| 交替模式 | `DPA-TC-CONN-ALT` | 插头方向、交替模式通知、SBU 偏置、DP 状态与事件 | `usbc/altmode.c`、`usbc/vbus.c` |
| 与 GPU 内核驱动的接口 | `DPA-TC-CONN-IF` | 设备接口、接口表、事件登记、状态快照 | `usbc/dpif.c`、`usbc/usbc_dpif.h` |
| 日志与诊断 | `DPA-TC-CONN-DIAG` | 日志环、轨迹环、诊断请求、诊断工具 | `usbc/diag.c`、`usbc/usbc_ioctl.h`、`tools/usbcdiag.ps1` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `usbc/device.c` | `DriverEntry`、`EvtDriverDeviceAdd`、资源分类、I2C 目标的打开与重试、中断对象的建立、进入与离开 D0、释放硬件资源 |
| `usbc/tcpci.c` | 向 UcmTcpciCx 登记、端口控制器对象、硬件请求队列与工作项、FUSB302 的初始化与停止、每个硬件请求的处理、开 5V 的规则 |
| `usbc/tcpci_calc.h` | 纯函数：角色控制到 CC 开关与轮询方式、CC 状态与电源状态、中断屏蔽、PD 发送令牌序列、接收 FIFO 的解析、中断位到告警事项（驱动与主机单测共用） |
| `usbc/alert.c` | 中断回调（`PassiveHandling`）与退到轮询的定时器；硬件轮询结果的复核、有对端期间 CC 的变化、接收 FIFO、硬复位、告警的上报 |
| `usbc/vbus.c` | 两条 GPIO 输出连接的打开与写入：5V 开关、SBU 偏置 |
| `usbc/altmode.c` | 插头方向与拔出、交替模式的五个通知、DP 状态、事件的发出 |
| `usbc/dpif.c` | 给 GPU 内核驱动的设备接口与接口表：事件登记、状态查询、组合 PHY 的 DP 侧入口 |
| `usbc/usbc_dpif.h` | 两个驱动共用的接口契约：GUID、接口表、状态快照、取得接口的步骤 |
| `usbc/diag.c` | 诊断设备接口、日志环、轨迹环、取状态、取日志、取轨迹、取 FUSB302 快照与取组合 PHY0 读数五个请求 |
| `usbc/fusb302.c` | FUSB302 的寄存器读（写 1 字节地址、再读 N 字节）、写（地址加值）与 FIFO 写；22 个寄存器的快照 |
| `usbc/usbc.h` | 设备上下文、锁的划分与内部函数声明 |
| `usbc/usbc_calc.h` | 纯函数：资源分类、缺项判定、FUSB302 寄存器的解码、TOGSS 的解码、日志环的去重、轨迹环的写入与回绕（驱动与主机单测共用） |
| `usbc/usbc_ioctl.h` | 诊断接口契约：设备接口 GUID、五个 IOCTL 号、状态、日志、轨迹与两个快照的布局 |
| `usbc/rk3588usbc.inf` | 安装件：设备类 `System`，按 `ACPI\RKCP3007` 匹配，服务依赖 `UcmTcpciCx`，安全描述符只允许 SYSTEM 与 Administrators |
| `usbc/rk3588usbc.rc` | 版本资源；`FILEVERSION` 与 `FileVersion` 取 `usbc/usbcversion.h` 的四个数与版本串，与包内 INF 的 `DriverVer` 相同 |
| `usbc/rk3588usbc.vcxproj`、`usbc/Directory.Build.props`、`usbc/Directory.Build.targets` | KMDF 1.15 工程，ARM64 Release，`/W4 /WX`；WDK 与 SDK 取 `..\if_re\packages` 里的 NuGet 包 |
| `tools/build-usbc.ps1` | 构建、测试签名与打包到 `out\usbc-<时间>\` |
| `tools/usbcdiag.ps1` | 诊断工具：`state`、`log`、`trace`、`fusb`、`phy` |
| `test/hosttest_usbc.c`、`test/run-usbc.ps1` | 主机单测与运行脚本 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[DP 输出](../../output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：ACPI 节点、TCPCI 映射、中断与告警、供电规则、交替模式、与 GPU 内核驱动的接口、设计选择。
- [platform.md](platform.md)：USB-C 口的硬件连接、设备树与固件 ACPI、固件交给系统时的状态、Windows 规则。
- [reference.md](reference.md)：诊断设备接口、五个诊断请求、状态、日志、轨迹与两个快照的布局、日志行、`usbcdiag` 命令。
- [testing.md](testing.md)：单测组与开发板步骤。
- [troubleshooting.md](troubleshooting.md)：上板出现过的现象、原因与处理。
