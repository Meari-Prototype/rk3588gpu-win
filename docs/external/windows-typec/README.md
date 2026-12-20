# Windows Type-C 连接器框架

本文件记录 Windows 管理 USB Type-C 连接器的框架：驱动模型的选择、UcmTcpciCx 对客户端驱动的要求与请求、交替模式的通知、ACPI 里的能力表、USB 双角色（URS），以及社区 RK3588 Windows 驱动在 Type-C 上的现状。

- 文档号：`EXT-UCM`。
- 使用这些事实的模块：[Type-C 连接器驱动](../../usbc-dp/typec/connector/README.md)（`DPA-TC-CONN`）。本项目的做法写在该模块的文档里，本文件不写。
- 头文件的行号对应 WDK 10.0.26100.6584（`%RK3588GPU_NUGET_ROOT%/Microsoft.Windows.WDK.ARM64.10.0.26100.6584/c/Include/10.0.26100.0/`），路径写到 `km/` 之下。参考源码的路径以工作区上级目录为根。

## 驱动模型的选择

| 硬件与固件 | 板载（不可拆）的做法 | 依据 |
|---|---|---|
| 连接器没有 PD 状态机 | 写 UcmTcpciCx 的客户端驱动，从微软的 `UcmTcpciCxClientSample` 起步 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/developing-windows-drivers-for-usb-type-c-connectors] |
| 连接器符合 UCSI 且经 ACPI | 使用系统自带的 `UcmUcsiCx.sys` 与 `UcmUcsiAcpiClient` | 同上 |
| 符合 UCSI 但不经 ACPI | 写 UcmUcsiCx 的客户端驱动 | 同上 |
| 有 PD 状态机但不符合 UCSI | 写 UcmCx 的客户端驱动 | 同上 |

- UcmTcpciCx（USB Connector Manager Type-C Port Controller Interface Class Extension）自 Windows 10 1703 起提供，实现软件的 PD 策略引擎与设备策略管理器。它本身是 UcmCx 的客户端：电源合约、数据角色等策略由 UcmCx 决定，转给 UcmTcpciCx 执行 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/write-a-usb-type-c-port-controller-driver]。
- 端口控制器不必符合 TCPCI。微软的说明原文："Your port controller isn't required to be TCPCI-compliant. … Writing a UcmTcpciCx client driver for hardware that isn't TCPCI-compliant involves mapping the meanings of registers and commands in the TCPCI specification to those of the hardware." [网页: 同上]
- 客户端驱动运行在内核模式，绑定 KMDF 1.15，链接 `UcmTcpciCxStub.lib` [网页: 同上]。WDK 里有 ARM64 的存根库 `Lib/10.0.26100.0/km/ARM64/UcmTcpci/1.0/UcmTcpciCxStub.lib`。
- 微软示例的 INF：设备类为 `System`，按 ACPI 硬件 ID 匹配，服务的 `Dependencies` 写 `UcmTcpciCx` [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/UcmTcpciCxClientSample.inf:17-18][参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/UcmTcpciCxClientSample.inf:38][参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/UcmTcpciCxClientSample.inf:49-55]。该文件为 UTF-16 编码。

## UcmTcpciCx 对客户端驱动的要求

[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/write-a-usb-type-c-port-controller-driver]

- 客户端驱动是端口控制器的电源策略所有者，UcmTcpciCx 不参与端口控制器的电源管理。
- 客户端驱动经 SpbCx 打开 I2C 连接，经 GPIO 中断接收告警。ISR 要读写 I2C，因此运行在 PASSIVE_LEVEL。
- 注册顺序：`EvtDriverDeviceAdd` 里调 `UcmTcpciDeviceInitInitialize`；建好 WDFDEVICE 后调 `UcmTcpciDeviceInitialize`；`EvtDeviceD0Entry` 里读出芯片的身份与能力，调 `UcmTcpciPortControllerCreate`；建一个硬件请求队列并以 `UcmTcpciPortControllerSetHardwareRequestQueue` 登记；最后调 `UcmTcpciPortControllerStart`。
- UcmTcpciCx 把硬件请求放进该队列，同一时刻最多一个。客户端把请求译成硬件读写，完成后调 `WdfRequestComplete`。请求必须异步完成，因为设备策略管理器不能阻塞等待硬件。
- 转给 SPB 的请求不能直接转发收到的请求对象，要另建请求对象；因为同一时刻仅有一个请求，可以在初始化时预先建好。
- 告警：客户端读出所有有效的告警及相关寄存器，填进 `UCMTCPCI_PORT_CONTROLLER_ALERT_DATA` 数组，调 `UcmTcpciPortControllerAlert` 上报，然后清除硬件告警。

### 硬件请求

[SDK: km/UcmTcpci/1.0/UcmTcpciPortControllerRequests.h:45-128]

| 请求 | 内容 |
|---|---|
| `GET_STATUS` | 返回 `CC_STATUS`、`POWER_STATUS`、`FAULT_STATUS` |
| `GET_CONTROL` | 返回各控制寄存器 |
| `SET_CONTROL` | 设一个控制寄存器：`TCPC_CONTROL`（含插头方向）、`ROLE_CONTROL`（Rp、Rd、DRP）、`FAULT_CONTROL`、`POWER_CONTROL`（含 VCONN） |
| `SET_TRANSMIT_BUFFER` | 设待发送的 PD 消息 |
| `SET_TRANSMIT` | 按 SOP 类型与重发次数发送 |
| `SET_RECEIVE_DETECT` | 设接收哪些 SOP 类型与硬复位 |
| `SET_CONFIG_STANDARD_OUTPUT` | 设标准输出（含 USB 与 DP 的复用、方向） |
| `SET_COMMAND` | 执行命令：开关 VBUS 检测、开关受电、开关供电（缺省电压与高电压）、`Look4Connection`、`RxOneMore` 等 |
| `SET_MESSAGE_HEADER_INFO` | 设 GoodCRC 消息头的电源角色、数据角色与 PD 版本 |
| `ALTERNATE_MODE_ENTERED`、`ALTERNATE_MODE_EXITED` | 通知已进入或退出某个交替模式，参数为 SVID 与 Mode |
| `DISPLAYPORT_CONFIGURED` | 通知 DP 交替模式已按某个引脚分配完成配置 |
| `DISPLAYPORT_HPD_STATUS_CHANGED` | 通知 DP 的 HPD 状态变化，取值仅"低"与"高" |
| `DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED` | 通知 DP 输出开或关，同时给出引脚分配 |

- `SET_COMMAND` 的命令值：`DisableVbusDetect` 0x22、`EnableVbusDetect` 0x33、`DisableSinkVbus` 0x44、`EnableSinkVbus` 0x55、`DisableSourceVbus` 0x66、`SourceVbusDefaultVoltage` 0x77、`SourceVbusHighVoltage` 0x88、`RxOneMore` 0xAA [SDK: km/UcmTcpci/1.0/UcmTcpciSpec.h:51-64]。
- 引脚分配的取值区分 DFP_D 的 A～F 与 UFP_D 的 A～E [SDK: km/UcmTcpci/1.0/UcmTcpciPortControllerRequests.h:156-169]。
- HPD 状态仅有 `Low`、`High` 两个取值，结构里没有 IRQ_HPD 字段 [SDK: km/UcmTcpci/1.0/UcmTcpciPortControllerRequests.h:171-174][SDK: km/UcmTcpci/1.0/UcmTcpciPortControllerRequests.h:368-377]。UcmTcpciCx 收到带 IRQ_HPD 的 Attention 时如何通知客户端，文档没有写，未确认。
- 微软的说明把交替模式的四个通知列为可选："Perform some extra processing after an alternate mode is entered/exited." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/write-a-usb-type-c-port-controller-driver]

### 告警与状态寄存器

- 告警类型：`CCStatus`、`PowerStatus`、`ReceiveSOPMessageStatus`、`ReceivedHardReset`、`TransmitSOPMessageFailed`、`TransmitSOPMessageDiscarded`、`TransmitSOPMessageSuccessful`、`VbusVoltageAlarmHi`、`VbusVoltageAlarmLo`、`Fault`、`RxBufferOverflow`、`VbusSinkDisconnectDetected` [SDK: km/UcmTcpci/1.0/UcmTcpciPortController.h:46-60]。
- `CC_STATUS`：bit1:0 CC1 状态、bit3:2 CC2 状态、bit4 `ConnectResult`、bit5 `Looking4Connection` [SDK: km/UcmTcpci/1.0/UcmTcpciSpec.h:390-401]。
- `POWER_STATUS`：bit0 `SinkingVbus`、bit1 `VconnPresent`、bit2 `VbusPresent`、bit3 `VbusPresentDetectionEnabled`、bit4 `SourcingVbus`、bit5 `SourcingHighVoltage`、bit6 `TCPCInitializationStatus`、bit7 `DebugAccessoryConnected` [SDK: km/UcmTcpci/1.0/UcmTcpciSpec.h:407-421]。
- 端口控制器的身份结构含 Type-C 版本、PD 版本与 PD 接口版本；能力结构含"是否支持 PD"与 TCPCI 的四个能力寄存器（`DEVICE_CAPABILITIES_1`、`_2`、`STANDARD_INPUT_CAPABILITIES`、`STANDARD_OUTPUT_CAPABILITIES`）[SDK: km/UcmTcpci/1.0/UcmTcpciPortController.h:64-94]。

## 本板上观察到的行为

以下为接入本项目的连接器驱动后在开发板上读到的 UcmTcpciCx 行为（`usbcdiag state` 与驱动日志）。

- 端口控制器开始运行时把 `ROLE_CONTROL` 写成 `0x6A`：两根 CC 都出 Rd、DRP 位为 1，由硬件按双角色轮询；`Look4Connection` 与 `ROLE_CONTROL` 的写入次序由它决定（开发板实测）。发现对端后写 `0x25`：两根 CC 都出 Rp、Rp 档 3.0 A、DRP 位为 0，此后不再轮换（开发板实测）。
- 接上时它请求 `POWER_CONTROL` = `0x73`（bit0 `EnableVconn`、bit1 `VconnPowerSupported`、bit4 `AutoDischargeDisconnect`、bit5 `Disable Voltage Alarms`、bit6 `VBUS_VOLTAGE Monitor`），bit5 与 bit6 为 TCPCI 缺省；`0x73` 由 `usbcdiag state` 的 `power=` 与驱动记录的请求得到（开发板实测）。日志里的 `bits 0x50` 是本板做不到的 bit4 与 bit6（驱动按 `Value & 0x5Cu` 打印），不是请求值本身。断开时出现 `bits 0x40`（只剩 bit6），在关 5V 之后、报 `detached` 之前（开发板实测）。bit4 与 bit6 都在 TCPCI 的语义内：bit6 为 1 表示关闭电压监测（缺省），bit4 要求断开时自动放电；本板没有电压监测与放电电路，只能按硬件限制处理 [参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 55 页 Table 4-19]。
- 插入后它发 `SourceVbusDefaultVoltage` 开 5V，再发 `ALTERNATE_MODE_ENTERED`、`DISPLAYPORT_CONFIGURED`（引脚分配 C）、`DISPLAYPORT_HPD_STATUS_CHANGED` 与 `DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED`；退出交替模式时发 `ALTERNATE_MODE_EXITED`，随后发 `DisableSourceVbus`。
- 对端离开后它重新开始检测：开发板实测第一次插入的 5 次断开之后 `attach` 仍增长到 6。本驱动自己不重启轮询，重启只能来自它发的请求（`Look4Connection` 或重写 `ROLE_CONTROL`）；现有日志分不出是哪一条，轨迹环可以。
- 它的系统事件不可读：`Microsoft-Windows-USB-UCMUCSICX/Operational` 通道与提供程序 `{569D11AA-5068-5EE5-DA22-CE541C0B1481}` 都存在，打开通道并用 `logman` 录制的 ETL 里没有事件（只有文件头），通道的 `RecordCount` 为 0。它发了什么请求、收到什么告警，只能由客户端驱动自己记录。

## ACPI 里的能力表

系统级的连接器能力写在 ACPI 里，由 UcmCx 读取，覆盖客户端驱动报告的同类信息。微软的示例表 [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/Sample.asl:29-145]：

- 端口控制器设备：`_HID` 由厂商自定，INF 按它匹配；`_CRS` 写 `I2CSerialBus` 与 `GpioInt`。
- 连接器子设备：没有 `_HID`，`_ADR` 为 0；`_PLD` 的组号与组内位置生成"连接器 ID"，应与 xHCI 同一个口的 `_PLD` 对应；`_UPC` 的类型 `0x09` 表示"Type-C，USB2 与 SuperSpeed，带切换器"。
- 连接器子设备的 `_DSD` 以 UUID `6b856e62-40f4-4688-bd46-5e888a2260de` 开头，后接若干"能力 ID、取值"对：

| 能力 ID | 含义 | 示例值 |
|---|---|---|
| 1 | 支持的工作方式：`1` DFP、`2` UFP、`4` DRP | 4 |
| 2 | 作为供电端的 Type-C 电流：`1` 缺省 USB、`2` 1.5 A、`4` 3.0 A | 1 |
| 3 | 是否支持音频附件 | 0 |
| 4 | 是否支持 PD | 1 |
| 5 | 支持的电源角色：`1` 受电、`2` 供电，可相或 | 3 |
| 6 | PD 供电能力：PDO 列表 | `0x0001905A`（5 V、900 mA） |
| 7 | PD 受电能力：PDO 列表 | `0x00019096`（5 V、1.5 A） |
| 8 | 支持的交替模式：每项为 SVID 与 Mode | `0x1111, 0x22222222` |

- 取值的枚举定义见 [SDK: km/ucm/1.0/UcmTypes.h:44-78]。
- 示例注释原文："UcmTcpciCx will not enter an alternate mode if this package is not present."（指能力 ID 8）[参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/Sample.asl:129-141]。
- 示例表以 `ACPITABL.DAT` 的形式放进 `System32`，在测试签名模式下重启后加载 [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/Sample.asl:1-8]。

## UcmTcpciCx 与显示驱动

- 微软的文档与头文件里没有从 UCM 到显示驱动传递 DP 热插拔的标准接口。客户端在收到 `DISPLAYPORT_HPD_STATUS_CHANGED` 等请求后自行处理（"so that the driver can perform other tasks"）[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/write-a-usb-type-c-port-controller-driver][SDK: km/UcmTcpci/1.0/UcmTcpciPortControllerRequests.h:355-390]。

## USB 双角色

[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-dual-role-driver-stack-architecture]

- 微软的 URS（USB Role Switch）驱动按端口的角色加载主机栈或功能栈，二者不同时加载。Synopsys DWC3 控制器的系统自带 INF 为 `UrsSynopsys.inf`，功能栈为 `Ufxsynopsys.inf`。
- URS 要求控制器经 ACPI 枚举，ACPI 里写一个 URS 设备，下面 `_ADR` 0 的子设备是主机控制器、`_ADR` 1 的子设备是功能控制器。Type-C 平台上由连接器的客户端驱动把连接器状态告诉 URS。
- 原文："Function drivers are not available on Windows 10 for desktop editions."——桌面版 Windows 没有 USB 功能类驱动，开发板的 Windows 11 IoT 企业版属于桌面版 [推断]。
- UEFI 固件把 USB3 OTG0（`0xFC000000`）声明为仅主机的 xHCI 设备 `XHC0`（`PNP0D10`），没有 URS 设备 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Usb3Host0.asl:11-23]。

## 社区现状

- 社区的 Rockchip Windows 驱动不含 Type-C 驱动。其说明页写明 [网页: https://raw.githubusercontent.com/worproject/Rockchip-Windows-Drivers/master/README.md]：
  - USB 3 端口 0/1 的主机模式可用，但接 Type-C 时 USB3 仅在一个插入方向上工作。
  - USB 3 端口 0/1 的双角色不可用："Host mode only, no dual role capability. Depends on USB/DP Alt Mode switching."
  - USB/DP 交替模式不可用。
  - DP 输出仅为 UEFI GOP 提供的单屏 1080p 60 Hz，且仅在 Type-C 的一个插入方向上工作。
- 同一仓库的 I2C 驱动 `rk3xi2c`（`ACPI\RKCP3001`）与 GPIO 驱动 `rk3xgpio`（`ACPI\RKCP3002`，支持 GPIO 中断）可用，许可证 Apache-2.0，见 [Rockchip Windows 社区驱动与固件 ACPI](../rockchip-windows-drivers/README.md#驱动一览) [参考: rwd-pr/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:248-263]。
- `rk3xi2c` 按 ACPI 资源里的 `ConnectionSpeed` 设 SCL 频率 [参考: rwd-pr/Rockchip-Windows-Drivers/drivers/i2c/rk3xi2c/rk3xi2c.c:367][参考: rwd-pr/Rockchip-Windows-Drivers/drivers/i2c/rk3xi2c/rockchipi2c.c:433]。
- 在网上搜索 "FUSB302 UcmTcpciCx" 未找到 Windows 的 FUSB302 驱动或基于 UcmTcpciCx 的开源客户端（搜索的是 GitHub 与通用搜索引擎）。

## 微软的示例

| 示例 | 本地副本 | 版本 | 许可证 |
|---|---|---|---|
| `UcmTcpciCxClientSample`：UcmTcpciCx 客户端的骨架（注册、I2C、告警、硬件请求、电源管理、平台级复位） | `ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/` | `microsoft/Windows-driver-samples` 主分支 | MS-PL [参考: ext-src/windows-driver-samples-typec/LICENSE:1-2] |
| `UcmCxUcsi`：UcmCx 客户端示例 | `ext-src/windows-driver-samples-typec/usb/UcmCxUcsi/` | 同上 | 同上 |

## 未确认的事项

以下各项文档没有写，需要在开发板上核对：

1. 开发板的 Windows 11 IoT 企业版是否带 `UcmCx.sys`、`UcmTcpciCx.sys`、`UrsSynopsys.inf`、`Ufxsynopsys.inf`。
2. UcmTcpciCx 作为 DFP 是否按能力 ID 8 主动进入 DP 交替模式，以及它选引脚分配的规则。
3. UcmTcpciCx 收到 IRQ_HPD 时是否通知客户端、以何种请求通知。
4. 本端作为受电端接上一台仅供电的显示器时，UcmTcpciCx 是否主动发 `DR_Swap` 成为 DFP。

## 术语

| 术语 | 定义 |
|---|---|
| UcmCx | USB 连接器管理器类扩展，系统自带，管理 Type-C 连接器的策略并向系统报告状态 |
| UcmTcpciCx | 端口控制器接口类扩展，系统自带，在软件里运行 Type-C 与 PD 状态机 |
| UCSI | USB Type-C 连接器系统软件接口，由嵌入式控制器实现 PD 状态机的一种规范 |
| SpbCx | 简单外设总线（I2C、SPI）类扩展 |
| PDO | PD 的电源数据对象，描述一档电压与电流 |
| URS | 微软的 USB 角色切换驱动 |
