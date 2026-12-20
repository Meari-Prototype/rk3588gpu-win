# FUSB302 Type-C 端口控制器

本文件记录 FUSB302 的寄存器、CC 检测、PD 收发与中断，以及 Linux 与 UEFI 固件两份现有驱动的做法。Type-C 连接器驱动按这些事实把 FUSB302 映射为 Windows 的端口控制器接口。

- 文档号：`EXT-FUSB`。
- 使用这些事实的模块：[Type-C 连接器驱动](../../usbc-dp/typec/connector/README.md)（`DPA-TC-CONN`）。本项目的做法写在该模块的文档里，本文件不写。
- 本文件的外部参考源码路径以工作区上级目录为根。参考源码均为只读副本。
- 本板上的连接（I2C 总线、地址、中断脚、5V 开关）见连接器驱动的 [platform.md](../../usbc-dp/typec/connector/platform.md)。

## 芯片概况

- FUSB302 是 Type-C 与 USB PD 的物理层芯片：提供 CC 上拉（Rp）、下拉（Rd）、CC 电压比较、硬件轮询（toggle）、PD 的 BMC 收发、自动回复 GoodCRC 与自动重发。它没有 PD 协议层与策略引擎，PD 状态机由主机软件实现 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:395-424][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:964-1011]。
- 它的寄存器布局不是 USB-IF 的 TCPCI（Type-C 端口控制器接口规范）布局。Linux 为它写了独立的驱动 `fusb302.c`，不使用 TCPCI 通用驱动 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302_reg.h:11-161]。
- 主机经 I2C 访问它。寄存器 `0x43` 是收发共用的 FIFO 口，连续读写同一地址即可收发多个字节 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:251-266][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:281-304]。
- 中断脚 `INT_N` 低电平有效，电平触发。Linux 在中断里先关中断，读完并清除中断寄存器之后再开 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1484-1500]。
- 开发板实测：本板 FUSB302 的 Device ID 寄存器读数为 `0x81`（UEFI 固件串口日志 `Fusb302: Device ID 0x81`）。

## 寄存器

全部取自 Linux 的寄存器定义 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302_reg.h:11-161]。

| 地址 | 名称 | 本项目用到的位 |
|---|---|---|
| `0x01` | `DEVICE_ID` | 版本与型号，只读 |
| `0x02` | `SWITCHES0` | bit7/6 `CC2_PU_EN`/`CC1_PU_EN`（Rp）；bit5/4 `VCONN_CC2`/`VCONN_CC1`；bit3/2 `MEAS_CC2`/`MEAS_CC1`（比较器接哪根 CC）；bit1/0 `CC2_PD_EN`/`CC1_PD_EN`（Rd） |
| `0x03` | `SWITCHES1` | bit7 `POWERROLE`；bit6:5 `SPECREV`；bit4 `DATAROLE`；bit2 `AUTO_GCRC`；bit1/0 `TXCC2_EN`/`TXCC1_EN`（BMC 发在哪根 CC） |
| `0x04` | `MEASURE` | 比较器阈值 `MDAC` 的原值（本板用到 38、4）；bit7 不被芯片保存 |
| `0x06` | `CONTROL0` | bit6 `TX_FLUSH`；bit5 `INT_MASK`（总中断屏蔽）；bit3:2 `HOST_CUR`（Rp 电流档：`01` 缺省 USB、`10` 1.5 A、`11` 3.0 A）；bit0 `TX_START` |
| `0x07` | `CONTROL1` | bit2 `RX_FLUSH`；bit1/0 `ENSOP2`/`ENSOP1`（接收 SOP''、SOP'） |
| `0x08` | `CONTROL2` | bit2:1 `MODE`（轮询方式：`01` DRP、`10` UFP、`11` DFP）；bit0 `TOGGLE`（开始硬件轮询） |
| `0x09` | `CONTROL3` | bit6 `SEND_HARDRESET`；bit4 `AUTO_HARDRESET`；bit3 `AUTO_SOFTRESET`；bit2:1 `N_RETRIES`；bit0 `AUTO_RETRY` |
| `0x0A` | `MASK` | 与 `INTERRUPT` 同位，1 = 屏蔽 |
| `0x0B` | `POWER` | bit3:0 各块的电源，`0xF` 全开 |
| `0x0C` | `RESET` | bit1 `PD_RESET`（复位 PD 逻辑）；bit0 `SW_RESET`（整片复位到缺省值） |
| `0x0E` | `MASKA` | 与 `INTERRUPTA` 同位，1 = 屏蔽 |
| `0x0F` | `MASKB` | bit0 屏蔽 `GCRCSENT` |
| `0x3C` | `STATUS0A` | bit4 `RETRYFAIL`；bit1 `RX_SOFT_RESET`；bit0 `RX_HARD_RESET` |
| `0x3D` | `STATUS1A` | bit5:3 `TOGSS`（硬件轮询的结果，见下表） |
| `0x3E` | `INTERRUPTA` | bit6 `TOGDONE`；bit4 `RETRYFAIL`；bit3 `HARDSENT`；bit2 `TX_SUCCESS`；bit1 `SOFTRESET`；bit0 `HARDRESET`（收到硬复位） |
| `0x3F` | `INTERRUPTB` | bit0 `GCRCSENT`（已收到一包并自动回复 GoodCRC） |
| `0x40` | `STATUS0` | bit7 `VBUSOK`；bit5 `COMP`（CC 电压高于 `MDAC` 阈值）；bit4 `CRC_CHK`；bit1:0 `BC_LVL`（作受电端时 CC 电压所在档） |
| `0x41` | `STATUS1` | bit5 `RX_EMPTY`；bit4 `RX_FULL`；bit3 `TX_EMPTY`；bit2 `TX_FULL` |
| `0x42` | `INTERRUPT` | bit7 `VBUSOK`；bit6 `ACTIVITY`；bit5 `COMP_CHNG`；bit4 `CRC_CHK`；bit3 `ALERT`；bit1 `COLLISION`；bit0 `BC_LVL` |
| `0x43` | `FIFOS` | 发送令牌与接收数据 |

- `MEASURE` 的比较器阈值是一个计数值 `MDAC`，阈值电压 `V = (MDAC + 1) × 42 mV`。三份参考实现都把这个计数值原样写进寄存器：Linux 主线与瑞芯微的 `fusb302.c` 写 `MEASURE` 的两处用的就是阈值表里的 38、4、9、18、61 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1273][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1289][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1274][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1290]；UEFI 的 `Fusb302Dxe` 把 `FUSB302_MDAC_OPEN_RD`（38）与 `FUSB302_MDAC_RD_RA`（4）原样传入 `Fusb302Write`（EDK2 源码未在本地检出，无法就地核实；可比对的本地依据是 Linux 主线 fusb302.c 写 `MEASURE` 的同一做法）[推断]。`fusb302_reg.h` 把 `MDAC` 标在 bit7:2、bit1 标 `MEAS_VBUS` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302_reg.h:29-37]，但那些写入不按这个位置排。开发板实测：写 `0x98` 读回 `0x18`，芯片不保存 bit7；插上安卓平板时对端被判成 Ra，同一时刻 `STATUS0` 读回 `0x01`（`COMP` 为 0、`BC_LVL` 为 1）。按上式，`0x18` 是 `MDAC` 24 的 1050 mV、`0x10` 是 `MDAC` 16 的 714 mV，都高于 Rd 的 408 mV，两次比较的 `COMP` 因此都是 0 [推断]。
- `INTERRUPT`、`INTERRUPTA`、`INTERRUPTB` 读后清零。Linux 在中断工作项里依次读这三个寄存器，再按位处理 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1502-1635]。
- `TOGSS` 的取值：`0` 正在轮询；`1` 作为供电端在 CC1 上发现对端；`2` 作为供电端在 CC2 上发现对端；`5` 作为受电端在 CC1 上发现对端；`6` 作为受电端在 CC2 上发现对端；`7` 发现音频附件 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302_reg.h:107-116]。

### 中断屏蔽

- `MASK`、`MASKA`、`MASKB` 与三个中断寄存器同位，1 表示屏蔽。数据手册对各位只写"Mask I_xxx interrupt bit"，没有写屏蔽之后中断寄存器里的状态位是否仍会置位；未查到 [参考: ext-src/fusb302b-datasheet/fusb302b-d.pdf:第 23～24 页 Table 26～30]。
- Linux 读出三个中断寄存器的全部位，再按自己记的"这一位是否打开"决定处理哪些；它不把读到但屏蔽的位视为异常 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1502-1530]。
- 开发板实测支持"屏蔽的位仍会置位"：接入 UcmTcpciCx 之后，`W cc: interrupt bits not handled` 在屏蔽位全为 1 的阶段出现 34 次（驱动当时把 `INTERRUPTA` 的 bit1、bit5 与 `INTERRUPT` 的 bit2、bit3、bit4、bit6 直接视为未处理）[推断]。读到的位因此要与当前屏蔽值取交，再决定处理哪些；剩下的位既不能按"读到即处理"上报，也不该计为异常。

### 比较器

- 芯片的固定阈值比较器与可编程 DAC 共用 `MEASURE.MDAC`。比较器输出（`STATUS0.COMP`）越过阈值时，芯片产生一次 `COMP_CHNG`：手册原文 "These comparators automatically cause BC_LVL and COMP interrupts to occur when there is a change of state" [参考: ext-src/fusb302b-datasheet/fusb302b-d.pdf:第 6 页]。因此接上对端期间反复改写 `MEASURE` 会自激：写一次阈值产生一次 `COMP_CHNG`，处理它又写阈值。
- Linux 只在 `COMP` 为 1 时按拔出处理（两根 CC 都记为开路并通知 TCPM），`COMP` 为 0 时什么也不写 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1571-1581]。发现对端时它测两根 CC，最后把阈值留在 Rd 判别值上并打开 `COMP_CHNG` 中断，此后这个阈值不再变 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1373-1385]。
- 自动轮询的配置要求 `TOGGLE` 置 1 时两个 VCONN 位为 0 [参考: ext-src/fusb302b-datasheet/fusb302b-d.pdf:第 7 页 Table 4]，Linux 在开始轮询时对"VCONN 开着"告警 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:556-561]。有对端期间写 `SWITCHES0` 时 Linux 保留 VCONN 位 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1160-1175]。

## CC 检测

### 硬件轮询

- 写 `CONTROL2` 的 `MODE` 与 `TOGGLE` 后，芯片自行在 Rp 与 Rd 之间轮换（`MODE` = DRP），或仅出 Rp（DFP）、仅出 Rd（UFP）。发现对端后置 `INTERRUPTA.TOGDONE`，结果在 `STATUS1A.TOGSS` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:500-598][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1393-1423]。
- 轮询期间 Linux 屏蔽 `BC_LVL` 与 `COMP_CHNG` 中断，仅等 `TOGDONE` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:500-520]。
- `TOGDONE` 之后，Linux 关掉轮询，按 `TOGSS` 指示的那根 CC 重新接上 Rp 或 Rd 并复核，复核通过才报告接入 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1189-1250][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1307-1391]。

### 作为供电端判别对端

当本端出 Rp 时，对端的 CC 电阻按比较器两次判别 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1252-1305]：

1. `SWITCHES0` 仅打开被测 CC 的上拉与比较器输入。
2. `MEASURE` 写 Rd 判别阈值 `MDAC` = 38（原值 `0x26`），等 50～100 µs，读 `STATUS0.COMP`。为 1 表示开路（没有对端）。
3. `MEASURE` 改写 Ra 判别阈值 `MDAC` = 4（原值 `0x04`），等 50～100 µs，再读 `COMP`。为 1 表示 Rd（受电设备），为 0 表示 Ra（有源线缆的 VCONN 负载）。

| Rp 电流档 | Rd 判别阈值（`MDAC`） | Ra 判别阈值（`MDAC`） |
|---|---|---|
| 缺省 USB | 38（1638 mV） | 4（210 mV） |
| 1.5 A | 38（1638 mV） | 9（420 mV） |
| 3.0 A | 61（2604 mV） | 18（798 mV） |

依据：[参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:60-70]。

### 作为受电端判别对端

当本端出 Rd 时，`STATUS0.BC_LVL` 给出 CC 电压档：`0` 低于 200 mV（开路）、`1` 200～600 mV（缺省 USB 电流）、`2` 600～1230 mV（1.5 A）、`3` 高于 1230 mV（3.0 A）[参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302_reg.h:138-142][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1068-1077]。

### VBUS

- `STATUS0.VBUSOK` 表示 VBUS 高于芯片的判别电平；变化时置 `INTERRUPT.VBUSOK` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:426-437]。判别电平的具体电压未查到（搜索过工作区的 `fusb302`、`VBUSOK`、`vSafe0V`）。
- 芯片不控制 VBUS 的开关。供电端的 5V 由板上的开关芯片提供，Linux 经设备树里的稳压器开关它 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:759-790]。
- 芯片没有 VBUS 电压的数字读数。Linux 不读 VBUS 电压，仅用 `VBUSOK` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:426-437]。

## PD 收发

### 发送

主机按令牌序列写 `FIFOS`，芯片按令牌生成 BMC 波形 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:964-1011][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302_reg.h:164-175]：

| 顺序 | 令牌 | 值 |
|---|---|---|
| 1～4 | SOP 起始序列：`SYNC1`、`SYNC1`、`SYNC1`、`SYNC2` | `0x12`、`0x12`、`0x12`、`0x13` |
| 5 | `PACKSYM` 或上字节数（消息头 2 字节加数据对象，最多 30） | `0x80 \| 长度` |
| 6 | 消息头与数据对象，小端 | — |
| 7 | `JAMCRC`（芯片计算并插入 CRC） | `0xFF` |
| 8 | `EOP` | `0x14` |
| 9 | `TXOFF` | `0xFE` |
| 10 | `TXON`（开始发送） | `0xA1` |

- Linux 的 `fusb302.c` 仅发送 SOP 消息与硬复位，其余类型（SOP'、SOP''、线缆复位、BIST）返回 `-EINVAL` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1030-1066]。
- 硬复位：置 `CONTROL3.SEND_HARDRESET`；发完置 `INTERRUPTA.HARDSENT` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1013-1018]。
- 自动重发：`CONTROL3.AUTO_RETRY` 置 1，`N_RETRIES` 在 PD 2.0 下为 3、PD 3.0 下为 2。没有收到对端的 GoodCRC 时芯片自行重发；重发用尽置 `INTERRUPTA.RETRYFAIL`；对端回复 GoodCRC 时置 `INTERRUPTA.TX_SUCCESS` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:350-362][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1041-1046]。

### 接收

- 收到一包并回复 GoodCRC 后置 `INTERRUPTB.GCRCSENT`。`SWITCHES1.AUTO_GCRC` 为 1 时芯片自动回复 GoodCRC，消息头里的角色位取 `SWITCHES1` 的 `POWERROLE`、`DATAROLE` 与 `SPECREV` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:804-811][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:892-921]。
- 读 `FIFOS` 的顺序：1 字节 SOP 令牌，2 字节消息头，消息头里"数据对象个数"× 4 字节，最后 4 字节 CRC [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1431-1482]。
- FIFO 里可能是本端发出的消息所收到的 GoodCRC。Linux 按读出的消息类型判断：没有数据对象且类型为 GoodCRC 时视为发送完成，其余交给协议层。原因：`TX_SUCCESS` 与 `GCRCSENT` 两个中断的先后偶尔颠倒 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1466-1480]。
- 收到对端的硬复位时置 `INTERRUPTA.HARDRESET`，Linux 随即复位 PD 逻辑（`RESET.PD_RESET`）[参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1425-1429][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1613-1616]。

### VCONN

`SWITCHES0` 的 `VCONN_CC1` 或 `VCONN_CC2` 把芯片的 VCONN 输入接到不用于通信的那根 CC：插头方向为 CC1 时开 `VCONN_CC2`，反之开 `VCONN_CC1` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:728-757]。

## 现有驱动

| 驱动 | 位置 | 版本 | 做法 | 许可证 |
|---|---|---|---|---|
| Linux 主线 `fusb302.c` | `ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c` | Linux 7.4-rc1 | 实现 `tcpc_dev` 回调，由通用的 `tcpm.c` 运行 Type-C 与 PD 状态机 | GPL-2.0+ [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302_reg.h:1] |
| 瑞芯微内核 `fusb302.c` | `ext-src/armbian-linux-rockchip-typec-dp/drivers/usb/typec/tcpm/fusb302.c` | Armbian `rk-6.1-rkr5.1`，与开发板 Armbian 的内核 6.1.115 同版 | 与主线相同的结构 | GPL-2.0+ |
| UEFI 固件 `Fusb302Dxe` | `edk2-rk3588-pr/edk2-rk3588` 分支 `fusb302` 的 `edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/Fusb302Dxe/Fusb302Dxe.c` | 本地分支，未合入上游 | 开机时检测一次对端类型，决定 Type-C 口的 5V 开不开，见下一节 | BSD-2-Clause-Patent |

- 瑞芯微内核的 `tcpm.c` 有一处主线没有的改动：当本端是 UFP、端口支持双数据角色且注册了交替模式时，发现对端的模式之后主动发 `DR_Swap` 要求成为主机。开发板实测：iPad 接在这个口上时，该逻辑使数据角色每 1～3 秒翻转一次 [参考: rock5t-usb/README.md:37-45]。
- Windows 下没有 FUSB302 的驱动。社区的 Rockchip Windows 驱动不含 Type-C 驱动，其说明页把 "USB/DP Alt Mode" 标为不工作 [网页: https://raw.githubusercontent.com/worproject/Rockchip-Windows-Drivers/master/README.md]。在网上搜索 "FUSB302 UcmTcpciCx" 未找到 Windows 驱动。

## UEFI 固件的检测

固件驱动在 I2C4 初始化后运行一次 [参考: fusb302/README-zh.md:13-23]：

1. 软复位，`POWER` 全开；先关本端的 5V。
2. `STATUS0.VBUSOK` 为 1：对端在供电，不开 5V。
3. 本端出 Rd（复位后的缺省），逐根 CC 读 `BC_LVL`：非 0 表示对端出 Rp（对端是供电端），不开 5V。
4. 本端出 Rp（缺省电流），逐根 CC 比较：`MDAC` = 38 时 `COMP` 为 1 表示开路；否则 `MDAC` = 4 时 `COMP` 为 1 表示 Rd。发现 Rd 时开 5V，芯片保持 Rp。
5. 其余情况软复位回缺省（Rd），5V 关。

- 开发板实测：不接设备时判为 none；集线器接充电器时 5V 关；集线器（受电）时判为 sink、5V 开、设备可用 [参考: fusb302/README-zh.md:42-45]。
- 限制：检测仅在开机时进行一次。Windows 运行中才接上的受电设备没有 5V [参考: fusb302/README-zh.md:23]。

## 术语

| 术语 | 定义 |
|---|---|
| CC | Type-C 插座的两根配置线 CC1、CC2。插头方向由对端的电阻接在哪根 CC 上决定 |
| Rp、Rd、Ra | CC 上的上拉（供电端）、下拉（受电端）与有源线缆的 VCONN 负载电阻 |
| VCONN | 供电端经不用于通信的那根 CC 向有源线缆或附件提供的电源 |
| BMC | PD 在 CC 线上使用的双相标记编码 |
| SOP、SOP'、SOP'' | PD 消息的起始序列，分别发往对端、线缆近端与线缆远端 |
| GoodCRC | 收到一包 PD 消息后的确认消息 |
| TCPCI | USB-IF 的 Type-C 端口控制器接口规范，规定端口控制器的寄存器布局 |
