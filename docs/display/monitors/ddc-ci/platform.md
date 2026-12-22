# DDC/CI 的硬件与系统事实

本文件记显示器 DDC/CI 所经的 I2C 接口、系统对两个 I2C DDI 的要求、HDMI 控制器内部 I2C 主控为何不能用于 DDC/CI，以及把 DDC 两根线切成 GPIO 后所用的寄存器。切换序列与时序见 [design.md](design.md)。EDID、SCDC 与 HDCP 探测使用的同一台 I2CM 主机见 [EDID 读取 › platform.md](../edid/platform.md)。

## I2C 接口与地址

- 两个 DDI 不在显示 DDI 表里，而是 I2C 接口的成员。系统经 `DxgkDdiQueryInterface` 以 `GUID_DEVINTERFACE_I2C`（{2564AA4F-DDDB-4495-B497-6AD4A84163D7}）取第 1 版 `DXGK_I2C_INTERFACE`，或以 `GUID_DEVINTERFACE_I2C_VERSION_2`（{15CCA904-0671-4876-9413-E302D87D887A}）取第 2 版 [SDK: km/dispmprt.h:362-368、:460-535]。
- `DXGK_I2C_INTERFACE` 依次含 `Size`、`Version`、`Context`、`InterfaceReference`、`InterfaceDereference`，以及两个函数指针 `DxgkDdiI2CTransmitDataToDisplay`、`DxgkDdiI2CReceiveDataFromDisplay`；版本常量形如 `DXGK_I2C_INTERFACE_VERSION_1`，定义在 `dispmprt.h` [参考: ext-src/ms-learn-i2c/ns-dispmprt-_dxgk_i2c_interface.html:800-830]。
- 第 2 版另有 `DxgkDdiI2CTransmitAndReceiveDataFromDisplay`，把一次写与一次读合成一笔事务 [SDK: km/dispmprt.h:460-535]。该回调的公共 learn 页面未查到：按 `DXGKDDI_I2C_TRANSMIT_AND_RECEIVE_DATA_FROM_DISPLAY` 与 `nc-dispmprt-dxgkddi_i2c_transmit_and_receive_data_from_display` 在 learn 站内搜索、在 `ext-src\windows-driver-docs\` 全文检索，只找到 IddCx 1.11 的同类 DDI。其语义可参照 IddCx 的说明：把一次 I2C 操作放进单个调用，避免驱动自己的 I2C 操作与系统操作交错 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/iddcx1-dot-11-updates.md:68-73]。
- 系统取哪一版、怎样核对，见[系统取哪一版接口](#系统取哪一版接口)。
- DDC/CI 的八位从机地址 `DXGK_I2C_ADDRESS_MCCS` = `0x6E`，对应七位 `0x37`；读方向的八位写法是 `0x6F` [SDK: km/dispmprt.h:4697-4703]。
- 两个 DDI 的地址参数名为 `SevenBitI2CAddress`，参数说明只写"I2C 设备的地址" [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:818][参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_receive_data_from_display.html:819]。备注一节规定：写 DDI 必须向地址 `0x6E` 的设备发送，读 DDI 必须从地址 `0x6F` 的设备接收，其余地址允许拒绝 [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:854][参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_receive_data_from_display.html:880]。即该参数收的是带方向位的八位写法，不是参数名所说的七位地址。
- 开发板实测：系统经 `DxgkDdiI2CTransmitDataToDisplay` 送来的地址是 `0x6E`，两个口相同，每笔写 6 字节。读 DDI 送来的取值尚无读数（写被拒绝后系统没有再调读 DDI）。
- 因此驱动受理 `0x6E`、`0x6F` 与七位写法 `0x37`，三者在总线上都发七位地址 `0x37`，方向位由所调的 DDI 决定。受理规则与理由见 [design.md](design.md) 的"地址参数"。
- 本驱动仅提供第 1 版：`RkgDxgkQueryInterface` 核对第 1 版 GUID 的 `Size` 与 `Version` 后提供接口，对第 2 版 GUID 返回 `STATUS_NOT_SUPPORTED`。`driver/qiname.h` 名表登记两个 GUID，第 1 版标为"已提供"，第 2 版写不提供的原因。开发板实测（26300.10251）：系统先查询 {15CCA904-…}，得到 `0xC00000BB`，随后查询 {2564AA4F-…}，得到 `0x00000000`。原因见[系统取哪一版接口](#系统取哪一版接口)。

## 系统对两个 DDI 的要求

| 项 | 写 `DxgkDdiI2CTransmitDataToDisplay` | 读 `DxgkDdiI2CReceiveDataFromDisplay` |
|---|---|---|
| 入参 | `MiniportDeviceContext`、`VidPnTargetId`、`SevenBitI2CAddress`、`DataLength`、`Data` | 同上，另加 `Flags`；`DataLength` 是输出缓冲长度，`Data` 是出参 |
| 长度 | `DataLength` 取 1～64 | `DataLength` 由调用方给出；`I2C_DEVICE_TRANSMITS_DATA_LENGTH` 时缓冲不足返回 `STATUS_BUFFER_TOO_SMALL` |
| `Flags` | 无 | `I2C_NO_FLAGS`：长度由 `DataLength` 给出；`I2C_DEVICE_TRANSMITS_DATA_LENGTH`：设备先送至少两字节，第二字节低七位是后续字节数 |
| 必须服务（地址参数的取值） | `0x6E` | `0x6F` |
| 允许拒绝 | 除 `0x6E` 外的地址 | 除 `0x6F` 外的地址 |

- 长度上限、`Flags` 两个取值与返回码见 [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:820-848]、[参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_receive_data_from_display.html:830-875]。
- 两个 DDI 都由驱动产生 START 条件、发送从机地址、发送或接收数据、判应答、产生 STOP 条件 [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:856][参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_receive_data_from_display.html:878]。
- 返回值：成功为 `STATUS_SUCCESS`；目标未接显示器为 `STATUS_GRAPHICS_MONITOR_NOT_CONNECTED`，该输出无 I2C 总线为 `STATUS_GRAPHICS_I2C_NOT_SUPPORTED`，地址无应答为 `STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST`，地址送出后数据阶段出错为 `STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA` 或 `STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA` [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:832-848][参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_receive_data_from_display.html:853-875]。
- 驱动必须拒绝 HDCP 使用的 I2C 地址；不得访问显示适配器自身的 I2C 设备；当总线上另有驱动部分或 HDCP 事务时允许阻塞等待 [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:856-860][参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_receive_data_from_display.html:878-882]。HDCP 接收端的七位地址是 `0x3A`，见 [HDCP 端口的硬件事实](../../protected/hdcp-sink-probe/platform.md)。
- 两个 DDI 在 `PASSIVE_LEVEL` 调用，函数应置于可分页代码 [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:868-872][参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_receive_data_from_display.html:892-896]。

## 内部 I2C 主控为何不能用于 DDC/CI

- 主线与厂商的 dw-hdmi-qp 驱动都对七位地址 `0x37` 返回 `-EOPNOTSUPP`，注释写明内部 I2C 主控不支持 DDC/CI 所需的多字节读写 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:638-647][参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1291-1305]。
- 该主控的写把第一个字节当寄存器偏移，其后每个字节各成一笔事务，无法组成 DDC/CI 的多字节帧 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1226-1290]。
- 因此 DDC/CI 只能把 DDC 两根线临时切成 GPIO，以位操作收发 [推断]。

## 四个 DDC 引脚

| 口 | 网络名 | 引脚 | 复用号 | 上拉 |
|---|---|---|---|---|
| 第一个口 SCL | `hdmim0_tx0_scl` | GPIO4_B7 | 5 | 无 |
| 第一个口 SDA | `hdmim0_tx0_sda` | GPIO4_C0 | 5 | 无 |
| 第二个口 SCL | `hdmim1_tx1_scl` | GPIO3_C6 | 5 | 无 |
| 第二个口 SDA | `hdmim1_tx1_sda` | GPIO3_C5 | 5 | 无 |

- 四个引脚的 HDMI 功能都是复用号 5，配置用 `pcfg_pull_none_drv_level_*_smt`，片上不上拉 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base-pinctrl.dtsi:578-590、:667-679]。高电平由 DDC 总线的外部上拉提供 [推断]。

## IOMUX 与 GPIO 寄存器

- IOC 寄存器窗口基址是 `0xFD5F0000`，长 `0x10000` [参考: ext-src/armbian-linux-rockchip-typec-dp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:3050-3053]。
- `BUS_IOC` 是 IOC 窗口内 `+0x8000` 的一段，即 `0xFD5F8000` 起。bank 1～4 的 IOMUX 寄存器都落在这一段 [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3238、:1387-1389、:1538-1540]。
- RK3588 的五个 GPIO bank 都用 4 位宽的 IOMUX（`IOMUX_WIDTH_4BIT`）：每引脚占 4 位、掩码 `0xF`，功能 0 是 GPIO，功能 5 是 HDMI [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:5664-5675、:1348-1352]。
- 写使能在寄存器的高 16 位。改写某引脚的功能时，把该 4 位字段的写使能连同新值一起写入，形如 `(0xF << (bit + 16)) | (mux << bit)` [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:1532-1535、:1567-1569]。
- 每 8 个引脚占两个 32 位寄存器，每 bank 的四组按 8 字节递增；各 bank 的起始偏移从 0 起按 0x20 递增 [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:4547-4595]。

四个引脚的 IOMUX 寄存器如下（地址相对 IOC 基址）：

| 引脚 | bank/脚号 | 寄存器地址 | 位段 |
|---|---|---|---|
| GPIO4_B7 | 4 / 15 | `0xFD5F808C` | 位 15～12 |
| GPIO4_C0 | 4 / 16 | `0xFD5F8090` | 位 3～0 |
| GPIO3_C6 | 3 / 22 | `0xFD5F8074` | 位 11～8 |
| GPIO3_C5 | 3 / 21 | `0xFD5F8074` | 位 7～4 |

- GPIO3 控制器基址 `0xFEC40000`，GPIO4 控制器基址 `0xFEC50000`，各长 `0x100` [参考: ext-src/armbian-linux-rockchip-typec-dp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:6997-7000、:7013-7016]。
- RK3588 的 GPIO 控制器是 V2 布局：数据寄存器 `port_dr` = `0x00`，方向寄存器 `port_ddr` = `0x08`（1 为输出、0 为输入），引脚电平寄存器 `ext_port` = `0x70`（只读） [参考: ext-src/linux-gpio-rockchip/gpio-rockchip.c:53-68、:660-672]。
- V2 的位写入带写使能：置 1 写 `BIT(bit % 16) | BIT(bit % 16 + 16)`，清 0 写 `BIT(bit % 16 + 16)`；位号不小于 16 时改写寄存器 `+0x4` 的那半个字 [参考: ext-src/linux-gpio-rockchip/gpio-rockchip.c:107-127]。
- 读引脚电平时直接读 `ext_port`，再按位号取值 [参考: ext-src/linux-gpio-rockchip/gpio-rockchip.c:186-195]。

## 开漏、时钟拉伸与速率

- 四个引脚都没有片上上拉。模拟 I2C 开漏时，输出低电平为方向置输出且数据写 0，输出高电平为方向置输入、由外部上拉拉高；不把数据位写成 1 去驱动总线 [推断]。
- 时钟拉伸：把 SCL 置为高阻后读 `ext_port` 的 SCL 位，读到 0 时等待从机释放，超过上限判超时 [推断]。
- 位操作的速率取 50 kHz 以下，一个半周期不小于 10 µs [推断]。

## 系统取哪一版接口

`DxgkDdiAddDevice` 返回成功之后，系统在同一次设备添加里取 I2C 接口（`DpiAddDevice` 的 `DpiFdoInitializeFdo`）。以下来自 `dxgkrnl.sys` 10.0.26100.9444 与 10.0.26100.10248 的反汇编，两版的规则相同：

1. `Feature_I2CInterface_V2` 打开时，先以第 2 版 GUID 查询，`Version` 为 2、`Size` 为 56。
2. 查询成功时核对返回的 `Size`（56）、`Version`（2）与三个函数指针。大小或版本不符，或任一指针为空（含 `DxgkDdiI2CTransmitAndReceiveDataFromDisplay`），设备添加以 `0xC000000D` 失败，系统随后调用 `DxgkDdiRemoveDevice`。
3. 特性未打开，或第 2 版查询失败时，以第 1 版 GUID 查询。第 1 版的返回码不影响设备添加。

- 特性是否打开随系统而定，与 `dxgkrnl.sys` 的版本没有固定对应。开发板实测：Windows 11 IoT 企业版 LTSC 2024（26100，`dxgkrnl.sys` 10.0.26100.9444）仅取第 1 版；Windows 11 26300.10251（`dxgkrnl.sys` 10.0.26100.10248）先取第 2 版。
- 开发板实测：驱动包 30.26.1221.132 对第 2 版返回成功而合并收发 DDI 为空，在 26300.10251 上设备停在问题码 31（`CM_PROB_FAILED_ADD`）、状态 `0xC000000D`。内核日志中 `I2C v2` 查询一行之后紧接 `remove device`，没有 display mux、OPM 等后续查询。

## 未查到的事实与开发板要取的读数

- `Feature_I2CInterface_AtomicTransactions` 的作用、一次能力串查询发出几笔事务及每笔长度，均未查明，由开发板采集。
- 开发板要取的读数见 [design.md 的"开发板要取的读数"](design.md#开发板要取的读数)。

## 术语

| 术语 | 定义 |
|---|---|
| DDC/CI | Display Data Channel Command Interface，显示器经 DDC 总线接受主机命令的接口 |
| MCCS | Monitor Control Command Set，DDC/CI 的命令集，主机经七位地址 `0x37` 访问 |
| I2CM | HDMI 控制器内的 I2C 主机，用于读 EDID、读写 SCDC 与探测 HDCP |
| IOMUX | 引脚复用选择器，决定一个物理引脚接 GPIO 控制器还是 HDMI 等功能 |
| 开漏 | 只把总线拉低、不主动驱动高电平的输出方式，高电平由上拉电阻提供 |
