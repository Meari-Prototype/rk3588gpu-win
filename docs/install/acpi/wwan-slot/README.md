---
id: INS-ACPI-WWAN
title: M.2 B 键槽控制线
paths:
  - acpi/gpu0-ssdt.asl
  - tools/build-ssdt.ps1
---
# M.2 B 键槽控制线

测试 ACPI 表在 `\_SB` 下声明节点 `\_SB.WWS0`。开机时，它的 `_INI` 把 M.2 B 键槽的三根控制线设为输出高，槽上的 LTE 模块随之开机并离开复位，以 USB 设备 `1199:9077` 稳定在位。

## 职责

- 开机时按 power、airplane、reset 的次序把三根线设为输出高，相邻两根之间等 500 毫秒。
- 每笔写入只改一根线的一位，同一 GPIO 控制器里的其它脚不变。
- 节点由 Windows 自带的空驱动接管，设备管理器里不出现没有驱动的设备。

| 线 | SoC 脚 | 插槽脚 | 高电平的含义 |
|---|---|---|---|
| power | `GPIO2_B1` | 6 `FULL_CARD_POWER_OFF#` | 模块开机 |
| airplane | `GPIO3_A6` | 8 `W_DISABLE1#` | 允许射频 |
| reset | `GPIO2_B3` | 67 `RESET#` | 解除复位 |

三根线从 SoC 直接接到插槽，中间没有反相与电平转换，板上无外接上下拉电阻；SoC 复位后 `GPIO2_B1` 缺省上拉，`GPIO2_B3` 与 `GPIO3_A6` 缺省下拉。插槽的 3.3 V 由独立降压芯片经 `GPIO2_C0` 使能供电，三根控制线不控制插槽电源。写法、并发安全性与关机时的处理见 [design.md](design.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 插槽的 3.3 V 电源（`GPIO2_C0` 控制的降压芯片，与无线网卡共用） | 固件；本节点不写 `GPIO2_C0` |
| 三根脚的 IOMUX 与上下拉 | 不写。三根脚复位后即为 GPIO 功能（开发板实测） |
| 模块的 USB 枚举与 MBIM 接口的驱动 | Windows 自带的 `netwmbclass.inf` |
| GPIO2、GPIO3 控制器的驱动 | 社区驱动 `rk3xgpio`，见 [Rockchip Windows 社区驱动与固件 ACPI](../../../external/rockchip-windows-drivers/README.md) |
| 放表、换表与开机失败时的恢复 | [ACPI 表](../README.md)、[恢复脚本](../../setup/recovery/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `acpi/gpu0-ssdt.asl` | `Scope (\_SB)` 内的 `Device (WWS0)` 整块，在 `#ifdef RKG_SSDT_AUDIO` 段之外，两张表都含它 |
| `tools/build-ssdt.ps1` | WWS0 的逐项核对：节点标识、三个内存域、`_INI` 的方法体，见 [testing.md](testing.md) |

## 依赖与被依赖

- 依赖：固件 DSDT 把 GPIO2、GPIO3 声明为 `\_SB.GPI2`、`\_SB.GPI3`，由 `rk3xgpio` 驱动。本节点不引用这两个对象，直接写寄存器。
- 依赖：Windows 自带的 `machine.inf` 以空驱动接管 `PNP0C02`。
- 被依赖：无。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 三根线的寄存器与六笔写入、开机时序、节点的写法与理由、与 GPIO 控制器驱动同时访问时的安全性、关机与重启时的处理 |
| [testing.md](testing.md) | 电脑上的编译与核对；开发板验证表 |
