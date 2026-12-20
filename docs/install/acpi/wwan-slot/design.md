# M.2 B 键槽控制线的设计

本文件说明节点 `\_SB.WWS0` 怎样在开机时拉高三根控制线、为什么这样写，以及它与 GPIO 控制器驱动共用寄存器、关机与重启时的处理。

## 寄存器与六笔写入

- GPIO2 控制器的基址是 `0xFEC30000`，GPIO3 是 `0xFEC40000`。每组 32 根脚，脚号 0～31 依次为 A0～A7、B0～B7、C0～C7、D0～D7：`GPIO2_B1` 是 9，`GPIO2_B3` 是 11，`GPIO3_A6` 是 6。
- `SWPORT_DR_L`（`+0x00`）是脚 0～15 的输出值，`SWPORT_DDR_L`（`+0x08`）是脚 0～15 的方向，1 为输出。
- 写掩码：这两个寄存器的高 16 位是低 16 位的逐位写使能。控制器只改掩码为 1 的位，其余位保持原值。Linux 的驱动按同样的规则逐位写 [参考: ext-src/linux-gpio-rockchip/gpio-rockchip.c:107-127]。
- 写入值 = `(1 << (16 + 位号)) | (1 << 位号)`：掩码与数据都只含本线的一位。

| 次序 | 线 | 寄存器 | 地址 | 写入值 |
|---|---|---|---|---|
| 1 | power | GPIO2 `SWPORT_DR_L` | `0xFEC30000` | `0x02000200` |
| 2 | power | GPIO2 `SWPORT_DDR_L` | `0xFEC30008` | `0x02000200` |
| 3 | airplane | GPIO3 `SWPORT_DR_L` | `0xFEC40000` | `0x00400040` |
| 4 | airplane | GPIO3 `SWPORT_DDR_L` | `0xFEC40008` | `0x00400040` |
| 5 | reset | GPIO2 `SWPORT_DR_L` | `0xFEC30000` | `0x08000800` |
| 6 | reset | GPIO2 `SWPORT_DDR_L` | `0xFEC30008` | `0x08000800` |

- 每根线先写输出值，再改方向。当方向先改为输出时，脚会按旧的输出值 0 输出一段低电平。因此先写输出值，方向切换的一刻脚上已是高电平。Linux 的 `rockchip_gpio_direction_output` 也是先写值、后改方向 [参考: ext-src/linux-gpio-rockchip/gpio-rockchip.c:265-270]。
- 同组里另有别的功能脚：`GPIO2_B6`（第 14 位）是 Type-C 的 VBUS 使能，`GPIO2_C0`（`SWPORT_DR_H` 第 0 位）是插槽与无线网卡的 3.3 V 使能。六笔写入的掩码都不含这两位，也不写 `_H` 寄存器。

## 开机时序

1. Windows 加载测试表，在枚举 `\_SB` 下的设备时执行 `WWS0` 的 `_INI`。执行与节点有没有驱动无关 [推断]。开发板实测：本表 HDMI 音频节点的 `_INI` 写入的三个 CRU 寄存器，开机后读回为写入值。
2. `_INI` 读 CRU `GATE_CON17`（`0xFD7C0844`）。bit0 是 `PCLK_GPIO2`，bit2 是 `PCLK_GPIO3`，1 为门关 [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1100-1106]。两位都为 0 时才写；有一位为 1 时一笔都不写，模块保持现状。
3. 写 power 的两笔，等 500 毫秒（`Sleep (500)`）。
4. 写 airplane 的两笔，等 500 毫秒。
5. 写 reset 的两笔。模块离开复位，随后在 USB 上以 `1199:9077` 枚举。

- 次序与间隔取自诊断驱动的实测：按这一次序与间隔写入后，模块稳定以 `1199:9077` 枚举，`MI_0C` 由 `netwmbclass.inf` 接管；不写时模块以 `1199:9076` 约每 14 秒出现一次、1～2 秒后断开（开发板实测）。
- 复位最后解除，模块在开机与射频信号稳定之后才离开复位。power 一线在 SoC 缺省上拉下已是高电平，写入只把弱上拉换成推挽输出，脚上不产生跳变。
- 代价：`_INI` 内共等待约 1 秒。

## 节点的写法与理由

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `_HID` `PNP0C02`（主板资源），没有 `_CRS` | Windows 自带的 `machine.inf` 为 `*PNP0C02` 安装空服务，设备管理器里显示为"主板资源"、状态正常，不出现没有驱动的设备 | 项目自己的 `RKCPxxxx` 硬件 ID：没有 INF 匹配，成为带黄色感叹号的未知设备 | [参考: C:\Windows\INF\machine.inf:78]（电脑上的 x64 版；开发板的 ARM64 版同样含这一项为推断）；开发板实测：固件的 `\_SB.SCMI`（`_HID` `PNP0C02`）状态正常 |
| 不用"自己的硬件 ID 加 `_CID` `PNP0C02`" | 固件里同样写法的设备在开发板上状态为错误 | 自己的硬件 ID 加 `_CID` `PNP0C02` | 开发板实测：PCIe 的保留资源设备（`_HID` `AMZN0001`、`_CID` `PNP0C02`）状态为错误，原因未确认 |
| 不用 `_STA` 隐藏节点 | `_STA` 的"在界面中显示"位清 0 只是不显示，设备仍是没有驱动的问题设备 | `_STA` 返回 `0x0B` | [推断] |
| 用 `_INI` 写寄存器，不用 `_PS0` | `_INI` 在枚举时执行一次，与本表 HDMI 音频节点的写法相同。`_PS0` 只在设备进入 D0 时执行；空驱动的设备是否经过这一步未确认 | `_PS0` 做上电序列 | [推断] |
| `_UID` 9 | `_UID` 在 `_HID` 或 `_CID` 相同的设备之间须唯一。固件里 `\_SB.SCMI` 用 0，PCIe 各段的保留资源设备用段号 0～4 | `_UID` 0 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Scmi.asl:31-33][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Pcie.asl:69-71] |
| 节点名 `WWS0` | 当固件以后定义同名节点时，测试表加载失败，表里的全部设备一起消失。`WWAN` 是固件最可能使用的名字 | `WWAN` | [推断] |
| 字段为整 32 位，`Field` 用 `WriteAsZeros` | 每次赋值就是一次 32 位写入，解释器无需先读。未赋值的位写 0，即掩码为 0，不改任何脚 | `Preserve`：整 32 位字段下结果相同，但读改写的语义与写掩码不符 | [推断] |
| 写前查两个 GPIO 控制器的时钟门 | 当 APB 时钟门关闭时，访问控制器的寄存器可能使总线停止响应，开机停在该处。查到门关时不写，模块保持现状 | 不查门；或由本节点打开时钟门（时钟门归固件管理） | [推断]；开发板实测：运行中的 Windows 下 `GATE_CON17` 为 `0x00000000` |
| 不查、不写 IOMUX | 三根脚复位后即为 GPIO 功能，固件不改它们的 IOMUX：SPI 闪存的引脚配置编入的是 M2 一组（`GPIO3_A0`～`A3`、`A5` 与 `GPIO3_C` 的一脚），写 `GPIO2_B1`、`B3` 的 M1 一组没有编入 | 读 IOMUX 寄存器，不是 GPIO 功能时不写 | [参考: edk2-rock5t/port/ROCK5T/Library/RockchipPlatformLib/RockchipPlatformLib.c:129-145]；开发板实测：Windows 下三根脚的 IOMUX 选择值都是 0（GPIO） |
| 不按 Windows 的 WWAN 复位规则描述模块 | 那一规则把模块描述为它所在 USB 端口的子设备，用 `_PRR` 指向带 `_RST` 的电源资源。模块经板载集线器 `1A40:0101` 的第 4 口连接，固件 DSDT 没有描述集线器的端口；补这一层要改固件的对象 | 在 USB 端口节点下声明模块与 `_PRR` | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/network/mb-device-based-reset-and-recovery.md:216-260] |

## 与 GPIO 控制器驱动同时访问

固件 DSDT 把 GPIO2、GPIO3 声明为 `\_SB.GPI2`、`\_SB.GPI3`，社区驱动 `rk3xgpio` 映射并写同一组寄存器。

- 本节点的每笔写入只改掩码里的一位，由硬件完成，不读寄存器。无论 `rk3xgpio` 何时访问，本节点的写入都不改它管的脚。
- `rk3xgpio` 写 `SWPORT_DR` 与 `SWPORT_DDR` 时先读整个寄存器，改位后以全掩码 `0xFFFF` 写回 [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:195-198]。连接输出脚、使能中断、写输出值都是这样 [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:2048-2072][参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:1267-1269][参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:2322-2336]。
- 当它的读与写之间夹着本节点的一笔写入时，写回的旧值会撤销本节点那一位。在其它时刻，它读到的是本节点已写的 1，写回仍为 1。
- `rk3xgpio` 启动控制器时只写中断屏蔽、中断清除与中断使能三个寄存器，不写 `SWPORT_DR` 与 `SWPORT_DDR` [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:1066-1072]。读改写只在使用者连接脚或写脚时发生。GPIO2 与 GPIO3 的使用者是本表的 `USBC`（5V 开关、`INT_N`）与 `HRX0`（5V 检测），它们在 GPIO 控制器启动之后才启动。
- `_INI` 在 ACPI 枚举设备时执行，早于 GPIO 控制器与这些使用者的启动，开机时两者不重叠 [推断]。
- 保存与恢复：`rk3xgpio` 不支持设备级的空闲断电，组级空闲状态的驻留时间设为 8 小时，运行中不进入 [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:37][参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:56-57][参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:879]。即使进入，保存的值也已含本节点写的位 [推断]。
- 开发板实测：`rk3xgpio` 运行时由诊断驱动按同样的六笔写入后，三根线读回 `dir=output level=1`，三根线以外的位不变。
- 限制：当 `_INI` 晚于使用者启动、并与一次读改写重叠时，被撤销的那根线不再被拉高，模块回到反复复位的状态。开发板验证表的第 1 项能查出这种情况。

## 关机与重启

决定：关机与重启时不把三根线放回。

- 重启时 SoC 复位，GPIO 寄存器回到复位值，三根脚都变为输入：`RESET#` 回到 SoC 缺省的下拉，模块进入复位，USB 随之断开；`FULL_CARD_POWER_OFF#` 回到缺省的上拉 [推断]。关机时插槽电源随整机切断。
- 开发板实测：诊断驱动拉高三根线后不放回、直接重启，重启后三根线回到输入，读数与写入前相同，模块回到约每 14 秒出现一次的状态。
- Linux 设备树为 ROCK 5B+ 的 M.2 B 键槽使用同样三根 SoC 脚：`GPIO2_B1` 描述为常开的固定电源（`regulator-always-on`），`GPIO2_B3` 是一直输出解除复位电平的 `RESET#`，`GPIO3_A6` 由 `rfkill-gpio` 控制。三者都没有描述关机时的下电次序 [参考: edk2-rock5t/reference/linux/rk3588-rock-5b-plus.dts:11-16][参考: edk2-rock5t/reference/linux/rk3588-rock-5b-plus.dts:32-44][参考: edk2-rock5t/reference/linux/rk3588-rock-5b-plus.dts:56-62]。ROCK 5B+ 板上这三根脚之后的电路是否与 ROCK 5T 相同，未确认。
- 厂商内核为 ROCK 5T 用 `lte-em05-modem-platdata` 驱动这三根线 [参考: ext-src/armbian-linux-rockchip-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5t.dts:206-214]。该驱动的源码未查到：在 `ext-src/armbian-linux-rockchip-typec-dp`、`ext-src/rockchip-kernel-*`、`edk2-rock5t/reference/linux` 中搜索 `em05`、`lte-em05-modem-platdata`、`pwrseq`，均无命中。
- M.2 规范对主机下电次序（先拉低 `FULL_CARD_POWER_OFF#`、等模块完成关机、再切断 3.3 V）的要求未查到：工作区没有 M.2 规范的副本；在 `ext-src/windows-driver-docs` 的网络部分搜索 `FULL_CARD_POWER_OFF`、`W_DISABLE`、`M.2`，无命中。
- 本节点没有功能驱动，关机时没有驱动请求它进入 D3，`_PS3` 不会被执行 [推断]。`\_PTS` 是根作用域的方法，测试表定义它会与固件的定义冲突。
- 限制：下电前没有拉低 `FULL_CARD_POWER_OFF#`，模块没有机会有序关机（脱离网络、写完闪存）[推断]。
- 限制：开启快速启动时，"关机"保存内核会话，下一次开机从中恢复。这时是否再次执行 `_INI` 未确认。重启不经过快速启动。
