# Type-C 连接器驱动的测试

本文件写连接器驱动的单元测试与开发板测试。接口与日志行见 [reference.md](reference.md)。

## 单元测试

主机单测在 `test/hosttest_usbc.c`，与驱动共用 `usbc/usbc_calc.h`、`usbc/tcpci_calc.h`、`usbc/phy_calc.h`、`usbc/usbc_ioctl.h` 与 `usbc/usbc_dpif.h`（都不含内核头），在电脑上以 MSVC x64 用户态编译运行。

| 组 | 覆盖 | 输入依据 |
|---|---|---|
| `DPA-TC-CONN-DEV` | 资源分类、缺项判定、诊断契约的布局、日志环的去重 | `design.md` 的"ACPI 节点"一节里 `USBC` 的资源顺序与种类 |
| `DPA-TC-CONN-MAP` | FUSB302 快照的寄存器表、七个寄存器的解码、`TOGSS` 的方向、阈值写进 `MEASURE` 的原值、退到定时轮询的启停判定；角色控制到 CC 开关、轮询方式、Rp 档与阈值；收发通道、中断屏蔽、CC 状态与电源状态、开 5V 的判定；PD 发送令牌序列与接收 FIFO 的解析；发送结果按起始序列的计数、失败的日志只写第一次；`POWER_CONTROL` 的放电位 | [FUSB302 Type-C 端口控制器](../../../external/fusb302/README.md#寄存器)的位定义；`DEVICE_ID` = `0x81`、`STATUS0` = `0x01` 与 `0x23`、`SWITCHES0` = `0x44` 与 `0x88`、中断读数 `0x40` 与 `0x21` 为开发板实测；端口控制器接口一侧的取值按 `UcmTcpciSpec.h` 把每个枚举的全部取值各输入一遍（PD 的收发尚未在开发板上运行，没有实测的消息） |
| `DPA-TC-CONN-ALERT` | 三个中断寄存器的每一位到告警事项的对应；比较器变化时不写寄存器的判定；已打开与已屏蔽的位 | 同上；开发板实测的 `INTERRUPT` = `0x20`、`STATUS0` = `0x93` 与 `0xB3`、`MASK` = `0x5D` |
| `DPA-TC-CONN-ALT` | 设方向要不要跳过的判定：有对端、记下的方向与这一次要设的方向相同、组合 PHY 已按这个方向设成功，三者都成立才跳过 | 四组取值组合；开发板实测的两个方向（`cc2` → `orientation=flip`、`cc1` → `orientation=normal`）各按 PHY 的结果为成功、失败输入一遍 |
| `DPA-TC-CONN-MAP`（拔出计数） | 一次拔出只计一次；CC 开路关 PD 投递；随后回到轮询只做连接清理、不重复计数 | 开发板实测序列 `CC_STATUS` `0x09` → `0x01` → `0x20`、`RECEIVE_DETECT` = `0x21` |
| `DPA-TC-CONN-MAP`（空闲写入） | 拔出后回到空闲轮询的寄存器写入计划与次序 | 开发板实测 `ROLE_CONTROL` = `0x6A`、VBUS 检测打开；开机空闲实测 `SWITCHES1` `0x00`、`MEASURE` `0x31`、`CONTROL3` `0x06`、`MASK/MASKA/MASKB` = `0x7F/0x3F/0xFF` |
| `DPA-TC-CONN-MAP`（角色重测） | 固定角色切换时 `ACTIVITY` 为 1：沿用上一次有效 CC，只更新 `ConnectResult`，不计拔出；活动停止后的真实开路才计数 | 已接 `CC_STATUS` = `0x09`（CC1 为 Ra、CC2 为 Rd）；`RECEIVE_DETECT` = `0x21`；`0x00/0x01/0x20/0x21` 四组接收检测输入 |
| `DPA-TC-CONN-DIAG` | 轨迹环的写入、回绕与读出顺序 | 写入 300 项后保留最新 256 项；`usbcdiag.ps1 trace` 的请求与布局 |
| `DPA-TC-PHY-PROBE`、`DPA-TC-PHY-ORIEN`、`DPA-TC-CONN-IF` | 组合 PHY0 的只读探测；通道映射、VO0 GRF 的取值与 DP 参数；DP 许可的两类取值 | PHY 部分见 [USB 与 DP 组合 PHY 的测试](../usbdp-phy/testing.md)；许可输入为配置完成后的 1 与拔出/退出后在 `PhyLock` 内清成的 0 |

`DPA-TC-CONN-DEV` 的各项：

| 项 | 输入 | 判据 |
|---|---|---|
| 布局 | — | `USBC_STATE` 604 字节、`Counts` 在偏移 24、`SpbOpen` 在偏移 44、`FusbDeviceId` 在偏移 88、`CcPolling` 在偏移 108、`CcLastStatus0` 在偏移 184、`PhyMapped` 在偏移 188、`PhySuperSpeedPort` 在偏移 232、`TcpcCreated` 在偏移 236、`GpioVbusOpen` 在偏移 352、`PhyCurMode` 在偏移 380、`AltAttached` 在偏移 444、`AltEvents` 在偏移 488、`TcpcTxSopSuccess` 在偏移 492、`TcpcTxSopPrimeSuccess` 在偏移 500、`TcpcTxSopDoublePrimeSuccess` 在偏移 508、`TcpcTxHardResetSuccess` 在偏移 516、`TcpcTxCableResetSuccess` 在偏移 524、`TcpcTraceCount` 在偏移 532、`TcpcTraceDropped` 在偏移 536、`ConnectOutcome` 在偏移 540、`ConnectPdValid` 在偏移 572、`ConnectTimeMs` 在偏移 596、`ConnectCount` 在偏移 600、`RK3588USBC_DP_STATE` 64 字节、`USBC_LOG_LINE` 172 字节、`USBC_LOG_REPLY` 5520 字节、`USBC_TRACE_ENTRY` 32 字节、`USBC_TRACE_REPLY` 8208 字节（`Entries` 在偏移 16）、`USBC_FUSB_SNAPSHOT` 172 字节（`Raw` 在偏移 40、`Decoded` 在偏移 64）、`USBC_FUSB_DECODED` 108 字节、`USBC_PHY_SNAPSHOT` 172 字节（`Raw` 在偏移 24、`Decoded` 在偏移 96）、`USBC_PHY_DECODED` 76 字节、契约版本 7、驱动版本 `0x00010000` |
| 开发板资源表 | I2C 连接、中断、两条 GPIO 连接、内存 | 计数 1 / 1 / 2 / 1 / 0，无缺项，五条描述符各自分类正确 |
| 缺 I2C | 去掉 I2C 连接 | 计数 0 / 1 / 2 / 1 / 0，缺项位为 `USBC_MISSING_I2C` |
| 缺中断 | 去掉中断 | 计数 1 / 0 / 2 / 1 / 0，缺项位为 `USBC_MISSING_GPIOINT` |
| 少一条 GPIO 连接 | 只有一条 GPIO 输出连接 | 计数 1 / 1 / 1 / 1 / 0，缺项位为 `USBC_MISSING_GPIOOUT` |
| 多一块内存 | 两条内存描述符 | 计数 1 / 1 / 2 / 2 / 0，无缺项 |
| 其余描述符 | 设备私有描述符、SPI 连接、GPIO 的第三种连接类型 | 计进 `other`；后两种不误判为 I2C 或 GPIO 输出 |
| 日志去重 | 同一条打开失败写 5 次，第 3 次之前夹一条别的行；再写一条状态码不同的失败 | 失败行只有一行、`Repeat` 为 4，夹进来的行不打断计数；状态码不同另占一行 |

`DPA-TC-CONN-MAP` 的各项：

| 项 | 输入 | 判据 |
|---|---|---|
| 地址表 | — | 22 项：前 15 项 `0x01`～`0x0F`，后 7 项 `0x3C`～`0x42`；互不相同，不含 FIFO 口 `0x43`；越界返回 0 |
| 读后清零 | 地址表 | `0x3E`、`0x3F`、`0x42` 三项标记，其余不标记 |
| `DEVICE_ID` | `0x81`（开发板实测）、`0x11` | 前者 `version` 为 8、`IdOk` 为 1；后者 `version` 为 1、`IdOk` 为 0 |
| `SWITCHES0` | `0x00`、`0xFF`、`0x54` | 八个位全清、全置；`0x54` 只有 `CC1_PU`、`VCONN_CC1`、`MEAS_CC1` 为 1 |
| `SWITCHES1` | `0xB4`、`0xFF` | `POWERROLE`、`SPECREV`（两位的两个取值）、`DATAROLE`、`AUTO_GCRC`、两个 `TXCC` |
| `CONTROL0` | `HOST_CUR` 的 0～3 各一遍、`0x6D` | 四个电流档各自取到；`0x6D` 为 `host-cur` 3、`int-mask`、`tx-flush`、`tx-start` |
| `CONTROL2` | `MODE` 的 0～3 各一遍、`0x07` | 四个轮询方式各自取到；`0x07` 为 DFP 且 `TOGGLE` 为 1 |
| `STATUS0` | `BC_LVL` 的 0～3 各一遍、`0xA5` | 四个电压档各自取到；`0xA5` 的 `COMP` 与 `VBUSOK` 为 1 |
| `STATUS1A` | `TOGSS` 的 0～7 各一遍 | 八种轮询结果各自取到，未定义的 3、4 也各一遍 |
| 不解码的寄存器 | `MEASURE`、`POWER` | 返回 0，快照的解码位不置 |
| `TOGSS` 到方向 | `TOGSS` 的 0～7 各一遍 | 1、2 为 CC1、CC2 且判为"供电端发现对端"；5、6 为 CC1、CC2（受电端发现对端）；0、3、4、7 没有方向 |
| 阈值写进 `MEASURE` | `MDAC` 38、4；开发板实测：按 bit7:2 左移两位写 `0x98` 读回 `0x18`、`STATUS0` = `0x01` | 原值为 `0x26`、`0x04`，两者 bit7 为 0（芯片不保存这一位，写入 `0x98` 与读回 `0x18` 仅相差 bit7）；`0x18` 不是 38 的档位；`0x01` 解出 `BC_LVL` 1、`COMP` 0，按它判出的对端是 Ra |
| 测一根 CC 的 `SWITCHES0` | 方向 CC1、CC2、无 | `0x44`（`CC1_PU_EN` 与 `MEAS_CC1`）、`0x88`、`0`；另一根方向互换 |
| 快照读到的中断位 | 三个中断寄存器的非零值、`ValidMask` 无位 | 三个寄存器各占一位、合计 7；没读到的不计入；三个下标为 17、18、21 |
| 退到轮询（中断建不起来时） | 退到轮询的判定（中断对象在、不在）；一次到期要不要读的三条件组合；读完要不要继续的两种取值；告警处理依次见到的读数——空载（开发板实测：中断寄存器全 0、`TOGSS` 0、`STATUS0` = `0x23`）、插上（`INTERRUPTA` = `0x40`、`TOGSS` 1，CC1 两次比较 `(0, 1)`、CC2 `(1, 0)`）、拔出（`INTERRUPT` = `0x20` 加 `COMP` 1）、复核不通过的三种结果 | 中断对象在手不退到轮询，没有就退；三条件缺一不读；退到轮询期间一直自装、离开 D0 停；间隔不超过 1 s；空载没有事项；插上判为 CC1 上的 Rd，报告的 `CC_STATUS` `0x02` 算有对端；拔出后报告的 `0x00` 不算；通信用的 CC 开路、只有一根 Ra、`TOGSS` 7 都不算有对端；`TOGSS` 5、6 给出 CC 但不是供电端发现 |
| Rp 档与阈值 | `ROLE_CONTROL` 的 Rp 值 0～3（3 未定义） | `HOST_CUR` 为 `0x04`、`0x08`、`0x0C`、`0x04`；Rd 与 Ra 阈值为 38/4、38/9、61/18、38/4 |
| 轮询方式 | DRP 位为 1 的两种起始取值；DRP 位为 0 的 Rp/Rp（两档）、Rd/Rd、开路/开路、Ra/Ra、Rp/开路、Rp/Rd | 依次为 DRP、DRP、DFP、DFP、UFP、不轮询四种 |
| 不轮询时的 `SWITCHES0` | 两根 CC 各四种取值的十六种组合 | Rp 置上拉位、Rd 置下拉位、开路与 Ra 不置位；比较器与 VCONN 不接 |
| 有对端时的 `SWITCHES0` | 本端出 Rp 或 Rd、通信用 CC1 或 CC2、VCONN 开或关、没有通信用的 CC | `0x44`、`0x88`、`0x64`、`0x98`、`0x07`、`0x0B`、`0`；出 Rp 测一根 CC 的取值与有对端时相同 |
| 有对端时写 `SWITCHES0` 保留 VCONN | 本端出 Rp、通信用 CC1、VCONN 开（开发板实测 `0x64`） | 测量与角色改变引起的任何写入，`VCONN_CC2` 位不变 |
| `SWITCHES1`、`CONTROL1`、`CONTROL3` | 电源角色、数据角色、PD 版本、接收开关、有无对端、通信用的 CC；SOP'、SOP'' 的接收位；重发次数 0～3 | `0xB5`、`0xB6`、`0x25`、`0xB4`、`0xB1` 等；`ENSOP1`、`ENSOP2`；`0x00`、`0x03`、`0x05`、`0x07` |
| 中断屏蔽 | 轮询中；有对端出 Rp；有对端出 Rd 加 VBUS 检测；出 Rp 加 PD 接收与 VBUS 检测；轮询中且有对端；空闲 | `MASK`、`MASKA`、`MASKB` 为 `FF 3F FF`、`DF 7F FF`、`7E 7F FF`、`5D 62 FE`、`FF …`、`FF 7F FF` |
| CC 状态与电源状态 | 两次比较的四种组合；`CC_STATUS` 的若干取值；`STATUS0` = `0x01`（开发板实测）、`0x80`、`0xA3` | 开路、开路、Rd、Ra；有对端的判定（Rd 在任一根、两根 Ra、受电端任一档为有；一根 Ra、开路、正在找为无）；`POWER_STATUS` 的五个位；`VBUSOK` 为 1 时不开 5V |
| PD 发送 | `Source_Capabilities`（消息头 `0x11A1`、PDO `0x0401912C`）、`Accept`、最长的 30 字节消息、消息类型 0～7 | SOP 的序列为 `12 12 12 13 86 <消息> FF 14 FE A1` 共 15 字节；SOP' 以 `12 12 1B 1B` 开头，SOP'' 以 `12 1B 12 1B` 开头；线缆复位为 `15 12 15 1B FE A1`；最长 39 字节；字节数与消息头不一致、长度越界被拒绝；八种类型里四种不经 FIFO 发送 |
| 发送结果按起始序列计数 | 起始序列取 `TRANSMIT` 的每个枚举值各一遍（含线缆复位与两种调试序列）；结果取成功、失败、丢弃 | 各起始序列的成功、失败与丢弃分别计数；调试序列与 BIST 被拒绝并写出起始序列；失败的消息头与重发次数写进日志，同一 (起始序列, 消息类型) 只写一次 |
| `POWER_CONTROL` | `0x73`（开发板实测）、`0x40`、`0x50`、`0x04`、`0x08`、`0x10` | `0x40` 与 `0x73` 的 bit6、bit5 不警告；含 bit2、bit3、bit4 的各警告一次，写出置位的位名 |
| PD 接收 | 首字节 bit7:5 的八个取值；GoodCRC、`Accept`、`Source_Capabilities`、扩展消息的消息头 | 五种起始序列与三种无效取值；消息头之后还要读 4、8、32 字节；`RECEIVE_BYTE_COUNT` 为 3、7、31；仅第一种是 GoodCRC |

`DPA-TC-CONN-ALERT` 的各项：

| 项 | 输入 | 判据 |
|---|---|---|
| 中断位到告警事项 | `INTERRUPTA`、`INTERRUPTB`、`INTERRUPT` 的每一位各输入一遍；开发板实测的 `0x40` 加 `0x01`、`0x21` | 十一种事项都能由某一位得到；驱动不处理的位（`INTERRUPTA` 的 bit1、bit5，`INTERRUPT` 的 bit2、bit3、bit4、bit6，`INTERRUPTB` 的 bit7:1）不产生事项；`TX_SUCCESS` 同时要求读接收 FIFO |
| 比较器变化，`COMP` 为 0（开发板实测） | 有对端、本端出 Rp、`INTERRUPT` = `0x20`、`STATUS0` = `0x93` | 不产生 CC 事项；判定函数返回"不写寄存器"；`CC_STATUS` 保持 `0x06` |
| 比较器变化，真实拔出 | 同上，`STATUS0` = `0xB3`（`COMP` 为 1） | 通信用的 CC 记为开路；产生一次 `CCStatus` |
| 已打开的位 | `INTERRUPT` = `0x7F`、`MASK` = `0x5D` | 已打开的位为 `0x22`（`COMP_CHNG`、`COLLISION`）；`CcUnhandled` 不增加 |
| 已屏蔽的位只置位 | `INTERRUPT` = `0x5C`（`ACTIVITY`、`CRC_CHK`、`ALERT`、`WAKE`）、`MASK` = `0x5D` | 已打开的位为 0；不产生事项；`CcUnhandled` 不增加 |

`DPA-TC-CONN-ALT` 的各项：

| 项 | 输入 | 判据 |
|---|---|---|
| 设方向的跳过判定 | 四组 (Attached, Recorded, Want, Applied)：`(1, normal, normal, 1)`、`(1, normal, normal, 0)`、`(1, flip, normal, 1)`、`(0, none, normal, 0)`；开发板实测的两个方向（`cc2` → `orientation=flip`、`cc1` → `orientation=normal`）各按 `Applied` 为 1、0 输入一遍；另有 `(1, none, flip, 1)` 与 `(0, flip, flip, 1)` | 只有三个条件都成立时跳过；方向记下了而 PHY 没成功（`Applied` 为 0）时重做；方向不同、没有对端、方向没记过时重做 |

`DPA-TC-CONN-MAP` 的拔出计数、空闲写入、角色重测与保留中断位、`DPA-TC-CONN-IF` 的 DP 许可各项：

| 项 | 输入 | 判据 |
|---|---|---|
| 断开计数 | 开发板实测 `0x09` → `0x01`（第一次）、`0x01` → `0x20`（随后回到轮询）；另输入未看到第一次中断时的 `0x09` → `0x20` | 第一次含 `GONE`、`PD_OFF`、`COUNT`；第二次只含 `ALT`；未看到第一次时回到轮询仍只计一次；`Counted` 只抑制重复计数，不抑制 PD 清理 |
| 空闲写入计划 | 开发板实测 `ROLE_CONTROL` = `0x6A`、VBUS 检测打开 | 共 9 写：`CONTROL2` `0x02`、`SWITCHES0` `0x00`、`SWITCHES1` `0x00`、`MEASURE` `0x31`、`CONTROL3` `0x06`、`MASK` `0x7F`、`MASKA` `0x3F`、`MASKB` `0xFF`、`CONTROL2` `0x03`；仅最后一写开始轮询 |
| DP 许可 | 配置完成后的许可 1；拔出、退出 DP 模式、换引脚分配或许可清理后的 0 | 1 放行、0 拒绝；许可只在 `PhyLock` → `StateLock` 内复核当前配置后置 1；驱动在 `PhyLock` 内复核，拒绝日志带接口名与当时状态（接线在 `phy_usbdp.c` 与 `altmode.c`，主机侧核对纯函数） |

`DPA-TC-CONN-DIAG` 的各项：

| 项 | 输入 | 判据 |
|---|---|---|
| 轨迹环 | 写入 300 项 | 保留最新的 256 项，序号连续；回绕后最旧的一项序号为 45；读出的时间单调不减 |

接入结论（`DPA-TC-CONN-ALT` 与诊断的补充）的各组：

| 项 | 输入 | 判据 |
|---|---|---|
| 用时 | 开发板实测一次接入：检测 205408 ms、方向 205571 ms、DP 进入 206005 ms、配置 206037 ms、输出 206358 ms；翻转后第二次接入 690539 ms → 690735 ms | 检测到输出打开 950 ms；第二次检测到方向 196 ms；时间戳颠倒按 0；期限 2000 ms 不超过产品指标的 3000 ms |
| 判定 | 已配置；没有进入 DP 交替模式；进入但没有配置；设方向失败；结论之前拔出 | ready 只在设方向没失败且 DP 已配置时；步骤分别是无、进入交替模式、DP 配置、设方向、拔出 |
| PD 合约 | 开发板实测消息头 `0x1042`、`0x1561`、`0x0763`、`0x0966`；数据对象为设想值：固定电压档 5000 mV、3000 mA，请求 `0x1004B000`（序号 1、执行电流 3000 mA） | 消息类型分别为 2、1、3、6；合约解出 5000 mV、3000 mA；序号越界、没有源能力、序号 0、电池档、可变电压档、APDO 都不解出 |

运行：

```
pwsh -NoProfile -File test\run-usbc.ps1
```

判据：`compile: ok (0 warnings)`、`0 FAIL`、最后一行 `SELFTEST-USBC: PASS`，退出码 0。逐条输出在 `test\out\usbc\hosttest_usbc.txt`。

另外一项不得跳过：

- `pwsh -NoProfile -File tools\build-usbc.ps1`：0 错误 0 警告，签名与 `inf2cat` 通过，最后一行打印包目录。

I2C 读失败的处置没有主机单测，也没有轻量的开发板做法：它取决于 KMDF 冲刷中断对象的实现，主机上没有替身；这一段只能按代码与 WDF 源码核对。

## 开发板测试

前提：测试 ACPI 表里有 `\_SB.USBC`（`ACPI\RKCP3007`）与子设备 `CON0`（含能力表），开发板已装社区驱动包里的 `rk3xi2c` 与 `rk3xgpio`。外设：USB-C 转 HDMI 或 DP 的转接头；核对反插时的 SuperSpeed 另要一个 USB3 U 盘。插拔要有人在场进行，全程共三次插入。

下面的步骤对应接入 UcmTcpciCx 之后的驱动。第 3～5、7 步已在开发板上执行过，结论见验证记录；第 1 步是其余各步的前提，不满足时停下。

1. 核对系统带 UcmTcpciCx：

   ```
   Get-Item C:\Windows\System32\drivers\UcmCx.sys, C:\Windows\System32\drivers\UcmTcpciCx.sys
   ```

   判据：两个文件都在。驱动链接了 UcmTcpciCx 的存根库、INF 的服务依赖 `UcmTcpciCx`：缺这两个文件时驱动装不上，继续安装会使现有的插入检测一并失效。缺文件时不安装，停在这一步。

2. 把 `tools\usbcdiag.ps1` 与 `out\usbc-<时间>\` 里的安装件拷到开发板，安装：

   ```
   pnputil /add-driver <目录>\rk3588usbc.inf /install
   ```

   判据：`Get-PnpDevice -InstanceId 'ACPI\RKCP3007\0'` 的状态为 `OK`。状态不是 `OK` 时取 `Get-PnpDeviceProperty` 的问题码与 `usbcdiag.ps1 log`（设备对象建起来时才有日志），不继续。

3. 不接任何设备，运行 `usbcdiag.ps1 state` 与 `usbcdiag.ps1 log`。

   判据：
   - `state: started, resources ok`、`spb: open`、`gpio: vbus-5v open, sbu-bias open, failures=0`、`5v off`。
   - `tcpc: created 1, started 1, chip ready 1`，`tcpc counters:` 的 `requests` 大于 0、`rejected` 为 0。
   - `cc: polling, not attached`，`cc status: 0x20`（正在找对端，`Looking4Connection` 为 1）；`tcpc control:` 的 `role` 里 `drp 1`。
   - 相隔 30 s 读两次 `state`，`interrupts` 的增量不超过 2：没有设备时中断只来自偶然置位，不该有稳定的增量。
   - 日志有 `I tcpc: chip ready (device id 0x81, …)`、`I tcpc: port controller started`、`I init: dp interface …`；没有 `E tcpc:` 行。
   - `rejected` 不为 0 时，日志里的 `E tcpc:` 行给出被拒绝的请求、字段与取值：这是系统发了本驱动没有预料的请求，逐行记下。
   - 另运行 `usbcdiag.ps1 fusb`，记下空闲值作为第 5 步的对照。开发板实测：`SWITCHES1` `0x00`、`MEASURE` `0x31`、`CONTROL2` `0x03`、`CONTROL3` `0x06`、`MASK` `0x7F`、`MASKA` `0x3F`、`MASKB` `0xFF`；`tcpc control:` 的 `rx-detect=0x00`。

4. 第一次插入：把转接头插进 USB-C 口（任一方向），HDMI 或 DP 一侧接显示器。等 10 s 后运行 `usbcdiag.ps1 state`、`usbcdiag.ps1 log` 与 `usbcdiag.ps1 trace`；之后每 10 s 各读一次 `state`，共 6 次（60 s）。

   判据：
   - `cc: not polling, attached as source on cc1`（或 `cc2`），`cc status:` 里通信用的那根为 `rd`。
   - `gpio:` 一行 `5v on`；`tcpc power:` 的 `sourcing=1`。转接头得电，它的 USB 部分在设备管理器里出现。
   - `pd:` 的 `rx` 与 `tx-ok` 大于 0，PD 合约已建立；失败按起始序列分开后，SOP 的失败只出现在合约建立之前的 `Source_Capabilities`，合约建立之后 SOP 的失败为 0；SOP' 的失败不超过接上的次数。对端在 VBUS 刚上电时不应答属正常，系统隔约 160 ms 重发，开发板实测每次接上失败 2 次，`trace` 里第三条成功后紧跟对端的 `Request`。有失败时日志的 `W pd: transmit failed (sop …, message …, header 0x…, retries …)` 写出起始序列、消息类型、消息头与重发次数，同一 (起始序列, 消息类型) 只出现一次。
   - 从第 2 次读数起，相邻两次（间隔 10 s）的 `interrupts` 增量不超过 30（修改前每 30 s 约 3 900）。`alt hpd: high`；`changes` 的每次变化在 `trace` 里都跟在对端的一条通知（`rx`）之后。DP 没有出图时显示器会自己发短的低脉冲（开发板实测的显示器在接上 35 s 后发一次 2 s 的低脉冲），`changes` 随之增加，不算不通过。
   - `alt:` 一行 `dp-entered=1 dp-configured=1`，`pin-assignment` 为 `C`、`D` 或 `E`。日志有 `I alt: dp mode entered`、`I alt: dp configured (pin assignment …, phy ok)`、`I alt: hpd high`。
   - 这一次接入的结论：`state` 的 `connect: ready in <毫秒> ms (cc…, orientation …, pd … mV … mA, dp pin assignment …, … lanes)` 一行，毫秒数不超过 3000（产品指标：接上 3 秒内判断出连接是否正常）；日志里同一组字段的 `I connector 1: ready in …` 一行；两行的 CC、方向、PD 合约与引脚分配一致。`connect counters:` 的 `conclusions` 为 1。没有结论或写成 `not ready` 时，按结论给出的步骤记下当时的 `pd:`、`alt:`、`phy failure:` 与 `usbcdiag log`。
   - `trace` 里没有 `alt` 的退出项、`switch` 的 5V 关断项与 `cc` 的断开项。
   - `phy now:` 的方向与 `alt:` 的 `orientation` 一致；引脚分配为 C 或 E 时 `mode=dp4`、`superspeed-port closed by driver`，为 D 时 `mode=usbdp2`。`phy failure: no`。
   - `dp-entered` 为 0 时：系统没有进入 DP 交替模式。记下 `pd:`、`tcpc control:` 与全部日志，这是"UcmTcpciCx 是否按能力表主动进入 DP 交替模式"一项的结论。
   - 接收 FIFO 的起始令牌没有本地依据：日志出现 `W pd: rx fifo out of step (token …)` 时记下令牌的取值。

5. 拔出，翻转后第二次插入。

   判据：拔出后 `cc: polling, not attached`、`5v off`、`alt:` 各项为 0、日志有 `I alt: detached`；`cc counters:` 的 `detach` 比拔出前加 1；`tcpc control:` 的 `rx-detect=0x00`，`tcpc power:` 的 `vconn=0`；`usbcdiag.ps1 fusb` 的 `SWITCHES1`、`MEASURE`、`CONTROL2`、`CONTROL3`、`MASK`、`MASKA`、`MASKB` 与第 3 步的空闲值相同。再插入后 `attached as source on` 的 CC 与第 4 步不同，`alt:` 的 `orientation` 随之改变，`phy counters:` 的 `reinits` 增加，`state` 的 `connect:` 一行换成这一次接入的结论（CC 与方向与第 4 步相反），`connect counters:` 的 `conclusions` 为 2，其余判据同第 4 步（含中断增量与 `trace` 的两项与结论一行）。

6. 拔出，第三次插入 USB3 U 盘（经 USB-C 转 A 的转接头，或 USB-C 接口的 U 盘），正反各一次不作要求，任一方向即可。

   判据：`phy now: mode=usbdp2`，U 盘在设备管理器里枚举为 SuperSpeed；`phy counters:` 的 `failures` 为 0。方向与固件初始化的正插不同时 `reinits` 增加一次。接入结论在期限（2000 ms）之后写出，为 `connect: not ready: dp alt mode not entered (cc…, orientation …, pd …, dp not entered, … ms)`：U 盘不进入 DP 交替模式，这不是失败；`connect counters:` 的 `conclusions` 再加 1。

7. 重启设备，并核对旧实例的停止两行：

   ```
   $log = 'C:\rock5t\usbc\logs\usbc-kernel.log'
   if (Test-Path -LiteralPath $log) {
     try { Remove-Item -LiteralPath $log -ErrorAction Stop }
     catch { throw "cannot delete $log ($($_.Exception.Message)); the old instance's lines are still in it, stop here" }
   }
   pnputil /restart-device "ACPI\RKCP3007\0"
   Get-Content -LiteralPath $log
   ```

   删除失败时停止这一步，不读文件：文件被占用时旧行仍在，读到的会是旧实例的停止行。`throw` 的报错里带删除失败的原因。

   停用、启用不适用于这台设备：系统把 `ACPI\RKCP3007\0` 判为关键设备，`pnputil /disable-device` 拒绝停用，退出码 -536870351，原文 `This may affect your ability to boot Windows or access vital hardware resources.`；随后的 `pnputil /enable-device` 报 `This command is not supported on this OS product.`（退出码 50），设备没有停，日志文件也不会写下这两行。所以本步只用 `pnputil /restart-device`，不要加 `/force` 强停：拒绝时返回的原文说明停用可能影响 Windows 启动或对关键硬件资源的访问。重启之后等 `Get-PnpDevice` 的状态回到 `OK`、问题码回到 0 再读文件。

   判据：状态仍为 `OK`；`tcpc: created 1, started 1, chip ready 1`；日志有新一轮的 `I tcpc: port controller started` 与 `I init:` 行；`usbcdiag state` 的 `cc counters:` 与 `pd:` 从 0 开始（`interrupts`、`attach`、`detach`、`unhandled`、`failures`、`tx-ok`、`tx-failed` 都归零）；重启期间与重启后没有设备时为 `5v off`。
   文件里有旧实例在 D0 退出时写下的 `I tcpc: port controller stopped` 与 `I tcpc: chip stopped (d0 exit)` 两行（行首带距驱动加载的秒与微秒）。日志环与轨迹环都在设备上下文里，设备重启后随设备对象重建，`usbcdiag log` 读到的是新实例的环，这两行从文件读。
   `usbcdiag log` 读到的新实例的环里另有重建设备时的一行 `I cc: interrupt created (gpio-int, passive)`，没有 `W cc: the fusb interrupt registers could not be read …`。

8. 任何一步开发板停止响应时：手动断电重启；取回 `usbcdiag.ps1 log`（或 Armbian 下的系统日志）；不再运行后续步骤。组合 PHY 的重新初始化与 PD 的收发都是第一次在开发板上写寄存器。

中断对象建不起来时，告警由定时轮询驱动（每 200 ms 读一次三个中断寄存器），日志有 `W cc: no interrupt object, alerts are polled …`。PD 的应答时限短于 200 ms，这种情况下 PD 协商不能指望成功，只用于判断插入检测。

`spb: closed` 只在驱动停止或卸载时出现。

## 开发板切片

`board-checks.psd1` 的切片由 `tools\ci\board-run.ps1` 运行，判据的文字说明在这里。插拔由操作者在场配合完成。

- `stop-lines`：驱动在 D0 退出时写下的两行停止行，判据同上面"开发板测试"第 7 步。第 1 步删掉日志文件；第 2 步用 `pnputil /restart-device` 重启设备，判 `Device restarted successfully.`、pnputil 的退出码为 0、设备回到 `OK` 且问题码为 0；第 3 步读日志文件里的两行。设备没有重启时日志文件不存在，第 3 步的两项判 FAIL，空输出不会判成通过。
- `flip-detect`：正反各插一次的方向判定与接入结论，加诊断快照与告警处理的交接。共两次插入、一次拔出，约 6 分钟。判据框架目前没有操作窗口（`window` 与 `each`），这是用三个普通步骤读结论的切片；判据框架的操作窗口（`window` 与 `each`）合入之后改为操作窗口切片。由测试者在场按步骤插拔。不写开关、不重启，从缺省状态验证：
  1. 第 1 步先读运行前的 `attach` 计数，等计数增加且判到对端（120 s 内），再等 20 s 让 PD 合约与 DP 配置完成，输出 `PLUG1-BIND attach-delta=…`、`usbcdiag state`、`usbcdiag fusb` 与 `usbcdiag log`。判据：`PLUG1-BIND attach-delta=1`，这一次接入因此是本次插入写下的；`cc: not polling, attached as source on cc…`；`alt: attached=1 orientation=…`；`phy now: mode=… direction=…`；`pd:` 的 `rx` 与 `tx-ok` 都大于 0；这一次接入的结论 `connect: ready in … ms (cc…, orientation …, pd …, dp pin assignment …, … lanes)`，毫秒数不超过 3000，与日志的 `I connector 1: ready in …` 同一组字段。
  2. 第 2 步记下拔出前的 `attach`、`detach` 计数与通信用的 CC，等拔出、等翻转插入判到另一根 CC，再等 20 s，输出两边的取值与差。判据：`cc: not polling, attached as source on cc…`；`attach` 与 `detach` 各加 1；通信用的 CC 与 `alt:` 的 `orientation` 都换到另一边；`connect:` 一行换成这一次接入的结论。
  3. 第 3 步合约建立之后连续运行 `usbcdiag fusb` 20 次。判据：日志里 `I fusb: snapshot read pending interrupt bits, handed to the alert handler` 的次数（该行的 `+N` 重复计数加 1）与 `usbcdiag state` 的 `alerts-swallowed` 相等；这 20 次期间没有新的 `W pd: transmit failed` 行；`attach` 计数不变——诊断请求不能当成一次插入。
  4. 仍没有判到接入时只记 `cc last:` 的 `togss`、`usbcdiag fusb` 的 `CONTROL2` 与 `MASKA`、`cc counters:` 的 `interrupts`，不加插拔次数；第 1 步的 INFO 判据把这几行留在证据里。排障见 [troubleshooting.md](troubleshooting.md)。
- `hdmi-adapter`：USB-C 转 HDMI 的转接头接显示器，判进入 DP 交替模式之后 60 秒之内不退出、没有 `tx-failed`（已知缺陷）。测试者把转接头插进 USB-C 口，HDMI 一侧接显示器，插上之后留在上面。接着那 60 秒之前先等 10 秒让 PD 合约与 DP 配置完成（第 4 步的等法），再每 10 秒读一次 `usbcdiag state`，共 6 次：判 6 次都还在 DP 上（`cc: not polling, attached as source on cc…` 且 `alt:` 的 `dp-entered=1 dp-configured=1`）；`attach` 与 `detach` 的增量都是 0；`tx-failed` 的增量是 0——基线取接上并进入 DP 之后的读数，合约建立之前的`Source_Capabilities` 与线缆侧 SOP' 的应答失败是协议允许的（见 troubleshooting.md 末两行），不算这一段里的发送失败；这 60 秒里 `usbcdiag log` 与 `usbcdiag trace` 没有新的 `I alt: dp mode exited`、`I alt: detached`、`W pd: transmit failed`、`alt event=exited` 与 `switch item=5v … after=0`。进不去 DP 交替模式（`alt:` 的 `dp-entered` 为 0）判不通过。这一次接入的结论行（`connect: ready in … ms`）与按起始序列分开的 `pd tx:` 只记录，作读数留档。

## 验证记录

下表前两条记录验证的是接入 UcmTcpciCx 之前的驱动（驱动自己出 Rp 检测插入与方向）。其中 FUSB302 的访问、中断对象、`MEASURE` 的写法与两次比较沿用至今。第三条是接入 UcmTcpciCx 之后第一次上板（USB-C 转 HDMI 转接头接显示器），端口控制器接口的映射、PD 收发、5V、SBU 偏置、交替模式与给 GPU 内核驱动的接口从此有了上板记录。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-04 | 0.0.1104.1829，连接器驱动 0.1.0.0 | 开发板，安卓平板：中断对象建起；两次插入、翻转与拔出都判到，方向为 CC1、CC2，拔出后 30 秒没有新的接上；重启设备后 `DEVICE_ID` 为 `0x81`；USB-A 口的键盘与鼠标可用。不通过一项：对端判成 Ra，应为 Rd；`MEASURE` 写 `0x98` 读回 `0x18`，芯片不保存 bit7 |
| 2026-11-05 | 0.0.1105.158，连接器驱动 0.2.0.52 | 通过，开发板，安卓平板插拔一次：`attached cc2 rd`，`MEASURE` 读回 `0x26`，`SWITCHES0` `0x88`，`unhandled=0`；拔出记一次 `detach (cc2)`，之后 30 秒 `attach` 仍为 1。不删旧驱动包直接安装，新文件生效，`usbcdiag` 与 `init:` 行都报 0.2.0.52 |
| 2026-11-15 | 连接器驱动 0.22.23.21 | 不通过，开发板实测，USB-C 转 HDMI 转接头接显示器：第一次插入后 `attach=6`，每一轮都是"进入 DP 交替模式 → 约 11 s 后退出 → 关 5V → 断开"，共 5 轮；稳定期间中断每秒约 130 次（`INTERRUPT` = `0x20`、`MASK` = `0x5D`、`SWITCHES0` = `0x64`）；每次接上 `tx-failed` 加 1（`attach=6`、`tx-failed=6`），日志不写失败的消息；翻转插入时 `poll-restarts=216`、`audio=216` |
| 2026-11-30 | 30.0.1130.2029，连接器驱动 0.23.42.58 | 不通过，开发板实测，显示器的 USB-C 线直连（带电子标记的线，另一根 CC 读到 `ra`；DPCD 报转接头、后面 1 台显示器）：不接设备时相隔 30 s 的 `interrupts` 都是 0；反插接上 60 ms 内判到（CC2 上 Rd、CC1 上 Ra，`attached as source on cc2`），正插 `attached as source on cc1`，两个方向都是 `dp-entered=1 dp-configured=1 pin-assignment=C`、`mode=dp4`，HPD 高，`attach=1`、`detach=0`，60 s 内 `interrupts` 增量不超过 3，`trace` 没有退出 DP 模式与关 5V 的项；每次接上 `sop` 失败 2 次，都是合约建立之前的 `Source_Capabilities`，日志写出 `W pd: transmit failed (sop sop, message 1, header 0x1161, retries 3)`。不符两处：一次拔出后 `detach=2`，计了两次；回到轮询时 `SWITCHES1` `0xB4`、`MEASURE` `0x3D`、`CONTROL3` `0x07`、`MASK` `0x7D`、`MASKA` `0x22`、`MASKB` `0xFE`、`rx-detect=0x21`，与空闲值（`MASK`、`MASKA`、`MASKB` 为 `7F 3F FF`，`SWITCHES1` 为 `0x00`）不同。另有一次翻转后的插入没有判到：之后 1500 s 内的插入都没有判到；重启设备后寄存器回到空闲值，同一次插入仍没有判到（`STATUS1A` `0x00`、三个中断寄存器为 0，60 s 内 `interrupts=0`），原因未查明；之后同一朝向再插入时接上，没有复现 |
| 2026-12-03 | 30.0.1203.1212，连接器驱动 0.12.9.36 | 停止两行满足（"开发板测试"第 7 步）：`pnputil /restart-device "ACPI\RKCP3007\0"` 之后日志有 `I tcpc: port controller stopped` 与 `I tcpc: chip stopped (d0 exit)`。停用、启用不适用：`pnputil /disable-device` 拒绝停用这台设备，退出码 -536870351，原文 `This may affect your ability to boot Windows or access vital hardware resources.` |
| 2026-12-03 | 30.0.1203.1332，连接器驱动 0.13.35.47 | 中断工作项与重建设备满足（"开发板测试"第 7 步的补充）：新包装上后 `USBC-STATE status=OK version=0.13.35.47`，重启设备一次后状态 `OK`；`usbcdiag log` 新实例的环里有 `I cc: interrupt created (gpio-int, passive)`、`I tcpc: port controller started (drp, pd, 5 V source, vconn)`、`I init: rk3588usbc 0.13.35.47`，没有 `W cc: the fusb interrupt registers could not be read` 与 `I cc: interrupt enabled again`；`usbcdiag state` 为 `cc: polling, not attached`、`tcpc: created 1, started 1, chip ready 1`、`gpio: … failures=0`。没有接设备，插拔一项不在本次 |
| 2026-12-08 | 30.0.1208.2132 | 切片 `DPA-TC-CONN:flip-detect` 满足，显示器的 USB-C 线直连，正反各插一次：`cc: not polling, attached as source on cc1` 与 `… on cc2`，`alt: attached=1 orientation=normal` 与 `orientation=flip`；同一包上目视确认 Pixio 经 USB-C 显示扩展桌面 |
| 2026-12-09 | 30.0.1209.1931 | 同一切片再次满足，两个方向的读数与上一行相同。DP 交替模式下出图、换模式与拔出的整段读数见[显示目标接入的测试](../../output/target/testing.md)的验证记录 |
| 2026-12-18 | 30.26.1217.1818，连接器驱动 0.22.19.28 | 切片 `DPA-TC-CONN:hdmi-adapter` 判据满足（Pixio 经 USB-C 转 HDMI 线，`DPCD branch 1`）：`connect: ready in 1086 ms (cc2, orientation flip, pd 5000 mV 3000 mA, dp pin assignment C, 4 lanes)`，60 s 6 次 × 10 s 采样得 `in_dp=6/6`、`attach_delta=0`、`detach_delta=0`、`tx_failed_delta=0`、`new_log=0`、`new_trace=0`（随后累计稳挂约 30 分钟无掉链）。拔出核验同步满足：`usbcdiag state` 回 `cc: polling, not attached`、`attach=1 detach=1`、`5v off, sbu1=0 sbu2=0`、`alt: attached=0 dp-entered=0 dp-configured=0`；`usbcdiag fusb` 寄存器全部回到空闲值（`SWITCHES1 0x00`、`CONTROL2 0x03 (mode=drp toggle=1)`、`MASK 0x7F`、`POWER 0x0F`、`MASKA 0x3F`、`MASKB 0xFF`） |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DPA-TC-CONN[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:usbc/device.c`、`gpu-win:usbc/tcpci.c`、`gpu-win:usbc/tcpci_calc.h`、`gpu-win:usbc/alert.c`、`gpu-win:usbc/vbus.c`、`gpu-win:usbc/altmode.c`、`gpu-win:usbc/dpif.c`、`gpu-win:usbc/diag.c`、`gpu-win:usbc/fusb302.c`、`gpu-win:usbc/usbc.h`、`gpu-win:usbc/usbc_calc.h`、`gpu-win:usbc/usbc_ioctl.h`、`gpu-win:usbc/rk3588usbc.inf`、`gpu-win:tools/usbcdiag.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-usbc.ps1` | `^SELFTEST-USBC: PASS$` |
| `stop-lines` | 切片 | `DPA-TC-CONN:stop-lines` | — |
| `flip-detect` | 切片 | `DPA-TC-CONN:flip-detect` | — |
| `hdmi-adapter` | 切片 | `DPA-TC-CONN:hdmi-adapter` | — |

- `code` 取 [README.md](README.md)"代码位置"表里连接器驱动的源文件与 INF，另加读数工具 `usbcdiag.ps1`（`flip-detect` 的三步用它取状态与快照）。组合 PHY 的 `phy_usbdp.c`、`phy_calc.h` 归 [USB 与 DP 组合 PHY](../usbdp-phy/README.md)（`DPA-TC-PHY`）；`usbc_dpif.h` 是与 GPU 内核驱动共用的接口契约；`.rc`、`.vcxproj`、`Directory.Build.*`、`usbcversion.h` 与 `tools/build-usbc.ps1` 是构建与版本文件；`test/` 下是主机单测；这些都不写进来。
- `unit` 运行整份 `hosttest_usbc`（连接器各组与组合 PHY 的两组在同一个程序里），任何一组失败时这一项都不通过。
- `stop-lines` 无人值守：用 `pnputil /restart-device` 重启连接器设备一次，判旧实例写进 `usbc-kernel.log` 的两行停止行。
- `flip-detect` 带 `Attended`，需要操作者在场插拔：切片运行时正插、拔出、反插 Type-C 线各一次（约 6 分钟），不进入无人值守批次。
- `hdmi-adapter` 带 `Attended`，需要操作者把 USB-C 转 HDMI 的转接头插上并留着（约 3 分钟），不进入无人值守批次；前提在切片自己的 `Preflight` 里：连接器设备状态 `OK`、`usbcdiag.ps1` 在最新装上的连接器驱动包里、开始之前 USB-C 口上没有设备。
