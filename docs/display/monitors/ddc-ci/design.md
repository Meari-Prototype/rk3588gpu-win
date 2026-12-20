# DDC/CI 经 GPIO 位操作收发的设计

本文件写把 DDC 两根线临时切成 GPIO、以位操作完成一笔 DDC/CI 写或读、再切回 HDMI 功能的序列，以及切换期间的互斥、超时与错误码。外部规则与寄存器见 [platform.md](platform.md)。同一台 I2CM 主机上 EDID、SCDC 与 HDCP 的加锁口径见 [EDID 读取与解析的设计](../edid/design.md)。

## 结论

DDC/CI 用 GPIO 位操作收发可行，传输实现与 I2C 接口接入按本设计实施。依据：

1. 四个 DDC 引脚都是 4 位宽的 IOMUX，功能 0 是 GPIO、功能 5 是 HDMI，寄存器可运行时改写，写使能在高 16 位 [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:5664-5675、:1532-1535]。
2. GPIO 控制器有独立的数据、方向与引脚电平寄存器，支持逐位带写使能改写与电平读回 [参考: ext-src/linux-gpio-rockchip/gpio-rockchip.c:53-68、:107-127、:186-195]。
3. START、STOP、逐字节收发、应答与时钟拉伸都能由上述寄存器表达。
4. 切换期间用 `Disp->DdcLock[Port]` 与 EDID、SCDC、HDCP 事务串行，切回后复位 I2CM。

GPIO 位操作不可行是跳过传输实现与接口接入两张单的条件；本结论为可行，不跳过。

可行性的两项前提由开发板确认：四个引脚片上不上拉，高电平须由 DDC 总线的外部上拉提供；切换与切回不得干扰 EDID、SCDC、HDCP 事务。读数见下节。

## 适用条件

- 目标号只取 0 或 1，其余按"错误码与日志"返回，不切引脚。
- 地址参数只受理 MCCS 的 `0x6E`、`0x6F` 与 `0x37`，总线上一律发七位地址 `0x37`；HDCP 地址（七位 `0x3A`，八位 `0x74`/`0x75`）必须拒绝。见"地址参数"一节。
- 写长度取 1～64；读缓冲长度由调用方给出，本项目以 64 为上限。
- 全程 `PASSIVE_LEVEL`。
- 第一个口的开关 `FirstPortModeset` 为 0 时不切换。

## 切换序列

一次事务按下列顺序执行。每步的寄存器取值按第一个口与第二个口分别列出。

1. 核对目标号、地址参数与长度，把地址参数换成总线上的七位地址。不合格时按"错误码与日志"返回，不改任何寄存器。
2. 取本口的 `Disp->DdcLock[Port]`。锁序与读 EDID 相同：持 `Disp->Lock` 时可以取 DDC 锁，持 DDC 锁时不许取 `Disp->Lock`。
3. 读本口四个 IOMUX 字段所在寄存器，保存原值。第一个口读 `0xFD5F808C` 与 `0xFD5F8090`；第二个口读 `0xFD5F8074`。
4. 把 SCL、SDA 两个 4 位字段改为功能 0。写入值为 `(0xF << (bit + 16)) | (0 << bit)`，即对应 4 位的写使能置 1、功能值清 0。第二个口的两个字段在同一寄存器，合成一次写入。
5. 把 SCL、SDA 的数据寄存器对应位写 0，方向寄存器对应位置为输入。引脚位号：第一个口 SCL 为 15、SDA 为 16；第二个口 SCL 为 22、SDA 为 21。按 V2 位写法，数据清 0 写 `BIT(bit % 16 + 16)`，方向置输入同样清 0；位号不小于 16 时改写寄存器 `+0x4` 的半个字。此后两根线都为高阻，由外部上拉拉高。
6. 按"位操作收发"完成一笔写或读。
7. 把四个 IOMUX 字段写回功能 5，写入值为 `(0xF << (bit + 16)) | (5 << bit)`，并读回核对四位字段等于 5。
8. 调 `dispout_ddc.c` 的 I2CM 软复位入口，写 `I2CM_CONTROL0`（偏移 `0x0EC`）的软复位位。端口 0 的时钟守卫与访问白名单由该入口按现有规则处理。
9. 放掉 `Disp->DdcLock[Port]`。

第 7～9 步在任何返回路径上都执行：事务失败、地址无应答、超时或长度不合格时，都先切回功能 5、复位 I2CM、再放锁。

| 步 | 第一个口 | 第二个口 |
|---|---|---|
| 保存 IOMUX 原值 | `0xFD5F808C` 位 15～12、`0xFD5F8090` 位 3～0 | `0xFD5F8074` 位 11～8 与位 7～4 |
| 切为 GPIO 的写入值 | `0xFD5F808C` 写 `0xF0000000`；`0xFD5F8090` 写 `0x000F0000` | `0xFD5F8074` 写 `0x0FF00000` |
| GPIO 数据/方向 | GPIO4 基址 `0xFEC50000`，位 15、16 | GPIO3 基址 `0xFEC40000`，位 22、21 |
| 切回 HDMI 的写入值 | `0xFD5F808C` 写 `0xF0005000`；`0xFD5F8090` 写 `0x000F0005` | `0xFD5F8074` 写 `0x0FF00550` |
| I2CM 软复位 | 本口 HDMI 控制器 `0x0EC` 写 1 | 同左 |

- 切为 GPIO 的写入值把两个字段的写使能置 1、功能值清 0；切回 HDMI 的写入值把功能值置 5。第二个口两个字段的位段是位 11～8 与位 7～4，写使能分别在高 16 位的位 27～24 与位 23～20，合起来的写使能与功能值写在同一个 32 位字里。

## 地址参数

两个 DDI 的地址参数名为 `SevenBitI2CAddress`，但 WDK 文档规定写 DDI 必须服务 `0x6E`、读 DDI 必须服务 `0x6F`，系统实际在写 DDI 上送 `0x6E`（见 [platform.md](platform.md) 的"I2C 接口与地址"）。驱动按下表把地址参数换成总线上的七位地址，再按所调的 DDI 加方向位：

| 地址参数 | 含义 | 总线上的七位地址 | 写 DDI 的地址字节 | 读 DDI 的地址字节 |
|---|---|---|---|---|
| `0x6E` | MCCS 的八位写法（写） | `0x37` | `0x6E` | `0x6F` |
| `0x6F` | MCCS 的八位写法（读） | `0x37` | `0x6E` | `0x6F` |
| `0x37` | MCCS 的七位写法 | `0x37` | `0x6E` | `0x6F` |
| 其余 | 不是 MCCS | 拒绝，回 `STATUS_NOT_SUPPORTED` | 不发 | 不发 |

- 两种八位写法在两个 DDI 上都受理。文档只写了写 DDI 送 `0x6E`、读 DDI 送 `0x6F`；系统在读 DDI 上是否也送 `0x6E` 尚无开发板读数，两者都受理可避免因方向位不同而拒绝。总线上的方向位只由所调的 DDI 决定，与地址参数的最低位无关。
- 七位写法 `0x37` 按参数名受理。它若按八位写法理解，是七位 `0x1B` 的读地址；DDC 总线上没有该设备，不会误指其他设备。
- HDCP（七位 `0x3A`，八位 `0x74`、`0x75`）、EDID（七位 `0x50`，八位 `0xA0`、`0xA1`）、段指针（七位 `0x30`，八位 `0x60`）与 SCDC（七位 `0x54`，八位 `0xA8`）的两种写法都不在受理表里，一律拒绝。
- 换算是 `driver/dispout_ddcci.h` 的纯函数 `RkgDispCalcDdcciBusAddr`：受理时回 `0x37`，拒绝时回 `RKG_DISP_DDCCI_ADDR_NONE`。

## 位操作收发

- 速率取 50 kHz 以下，一个半周期不小于 10 µs。时序用 `KeStallExecutionProcessor` 产生，不占用 DDC 锁以外的时间。
- START：SCL 置高阻并等半周期；SDA 置输出 0；SCL 置输出 0。
- 送一字节：从最高位起，先置 SDA（1 为高阻、0 为输出 0），再把 SCL 置高阻；若 `ext_port` 的 SCL 位读到 0，判为从机时钟拉伸，等待其释放；等半周期后把 SCL 置输出 0。
- 应答：第 9 个时钟把 SDA 放开为高阻，SCL 置高阻后读 SDA 电平；读到 0 为 ACK，读到 1 为 NACK。
- 收一字节：主设备把 SDA 放开，按同样的 8 个时钟逐位读 SDA；第 9 个时钟由主设备送 ACK，最后一字节送 NACK（`RkgDispCalcDdcciReadAck`）。I2C 规定主接收端在最后一字节送 NACK 再发 STOP：送了 ACK 的从机会接着驱动下一字节，它的位是 0 时主设备放开 SDA 产生不了 STOP，SDA 留在低电平。
- STOP：SCL 与 SDA 都置输出 0，SCL 置高阻并等半周期，SDA 置高阻。
- 一次能力串请求按写方向送入 `51 83 F3 00 00` 加校验和，再按读方向取回应答串；`I2C_DEVICE_TRANSMITS_DATA_LENGTH` 时按应答串第二字节低七位判断缓冲是否够用。缓冲不够时仍按自报的总长读完（多出的字节读进丢弃区），在最后一个字节送 NACK 再 STOP，然后回 `STATUS_BUFFER_TOO_SMALL`，输出缓冲一个字节都不写。
- 总线清除：收尾切回功能 5 之前读 SDA。为低时（读到一半超时、从机仍拉着总线）发至多 9 个 SCL 脉冲，SDA 放开后发 STOP（`RkgDispCalcDdcciBusClearStep`）；发满 9 个仍为低时写一行 E（端口、脉冲数、两根线的电平）。清除不受整笔 500 ms 预算限制。依据是 I2C 规范的总线清除规则，见 [EDID 的 platform.md](../edid/platform.md)；I2CM 在 SDA 为低时只会超时，不清除时之后读 EDID 与 SCDC 的每笔事务都失败。

## 实现

### 文件与函数

| 文件 | 内容 |
|---|---|
| `driver/dispout_ddcci.h` | 纯函数：目标号与长度的核对，地址参数换成总线地址；地址字节与数据字节的 SDA 位序列；应答判读；设备自报长度的换算。不包含 `ntddk.h`、`rk3588gpu.h`，可被主机单测直接包含。 |
| `driver/dispout_ddcci.c` | `RkgDispDdcciTransmit`、`RkgDispDdcciReceive`：核对、映射、HPD、锁、切引脚、位操作、切回、清"已初始化"标记、放锁、解映射。 |
| `driver/dispout_ddc.c` | `RkgDispDdcI2cmInvalidate`：切回 HDMI 功能后把本口 I2CM 记为要重新初始化，不访问寄存器。 |
| `test/hosttest_ddcci.c` | 纯函数的主机单测，由 `test/run-disp.ps1` 编译运行。 |

### 传输流程

`RkgDispDdcciTransmit` 与 `RkgDispDdcciReceive` 共用一个静态入口。顺序如下：

1. 核对目标号、地址参数（按"地址参数"一节换成总线地址）、写长度 1～64、读长度 0～64、方向只有一个、缓冲非空；读方向由设备自报长度时缓冲至少 2 字节。不合格时一个寄存器都不访问，按"错误码与日志"写原因。
2. 第一个口 `FirstPortModeset` 为 0 时拒绝；没有显示源、端口表没有 HDMI 基址时拒绝。
3. 映射 IOC（`0xFD5F0000`，长 `0x10000`）、本口的 GPIO（第一个口 GPIO4 `0xFEC50000`，第二个口 GPIO3 `0xFEC40000`，长 `0x100`）与 SYS_GRF（`0xFD58C000`，长 `0x1000`）。HPD 低时回"没有显示器"，不切引脚。
4. 取本口的 `Disp->DdcLock[Port]`。之后到放锁之前，切引脚、收发、切回全程独占。
5. 读本口两个 IOMUX 寄存器的 4 位字段并保存原值，按"切换序列"第 4 步切成功能 0，读回核对两个字段都是 0。
6. 两根线的数据位写 0、方向置输入，由外部上拉拉高；按"位操作收发"完成 START、地址、数据、应答与 STOP。
7. 两根线已切成 GPIO 时先按"位操作收发"的总线清除检查 SDA。任何返回路径都先写回功能 5 并读回核对；读回不是 5 时重写一次，仍不是 5 时写一行 E 日志，事务原本成功也改回 `STATUS_DEVICE_HARDWARE_ERROR`。
8. 调 `RkgDispDdcI2cmInvalidate`：只把本口的"已初始化"标记清 0，不访问 hdmi 控制器。下一次 I2CM 事务过了时钟守卫之后做初始化（软复位、SCL 计数、清 `FM_EN`）。
9. 放锁、解映射。

### 位操作

- 每次操作 GPIO 都按 V2 位写法：置 1 写 `(1 << (bit % 16)) | (1 << (bit % 16 + 16))`，清 0 写 `1 << (bit % 16 + 16)`；位号不小于 16 时改写寄存器 `+0x4` 的半个字。
- 输出低为数据位写 0、方向置输出；放开为方向置输入。数据位始终不写 1。
- 半周期取 10 µs（50 kHz）。时钟拉伸累计超过 1 ms、单字节超过 20 ms、整笔事务超过 500 ms 判超时。
- 地址字节与数据字节的位序列由 `dispout_ddcci.h` 的纯函数生成，内核按生成的位序列翻转 SDA 与 SCL；应答位由从机驱动，主设备在第 9 个时钟采样。

### 错误码与日志

- 成功写一行 `disp.ddcci:` I 日志：端口、地址参数原值与总线地址、方向、长度、耗时、复用原值与切回值，例如 `port 1 addr 0x6e (bus address 0x37) write len 6 ok (<耗时> ms, iomux 5/5 -> 5/5)`。
- 失败写一行 E 日志：端口、地址参数原值、方向、长度、第几个字节（0 = 地址字节）、状态码、耗时与结果名；地址字节无应答时原因里另写总线上的地址字节与七位地址，例如 `the address byte 0x6e (bus address 0x37, write) was not acknowledged`。同一（端口，结果）只写第一次，之后只计数。目标号越界时没有本口的计数格，每次写一行。
- 返回码按"地址过滤、错误码与日志"的表：目标号越界或 HPD 低回 `STATUS_GRAPHICS_MONITOR_NOT_CONNECTED`，第一个口开关为 0 回 `STATUS_GRAPHICS_I2C_NOT_SUPPORTED`，地址参数不是 MCCS 回 `STATUS_NOT_SUPPORTED`，长度不合格回 `STATUS_INVALID_PARAMETER`，地址阶段无应答回 `STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST`，数据阶段无应答或超时按方向回发送/接收错误，设备自报长度超过缓冲回 `STATUS_BUFFER_TOO_SMALL`。

### 主机单测

`test/hosttest_ddcci.c` 的用例：

| 节 | 输入 | 核对 |
|---|---|---|
| D1 目标号 | 0、1、2、`0xFFFFFFFF` | 只有 0 与 1 放行 |
| D2 地址参数 | `0x6E`（开发板实测）、`0x6F`、`0x37`；EDID、段指针、HDCP、SCDC 的七位与八位写法；`0x1B`、`0x6D`、`0x70`、`0x00`、`0x7F`、`0x80`、`0xDC`、`0xFFFFFFFF` | 只有前三个受理，且都换成总线地址 `0x37` |
| D3 长度 | 0、1、32、64、65（写与读各一遍） | 写 1～64、读 0～64 |
| D4 位序列 | 能力串请求 `51 83 F3 00 00 21`；地址参数 `0x6E` 与 `0x6F` 经换算后的地址字节 | 56 位与逐位期望一致；校验和使全部字节异或为 0；缓冲不够回 0；总线上的地址字节是 `0x6E`（写）与 `0x6F`（读） |
| D5 应答判读 | 全应答、地址缺失、第一个数据字节缺失、末字节缺失、空指针 | 返回字节序号或全部应答 |
| D6 设备自报长度 | 第二字节 `0x80`、`0x85`、`0xFF` | 总字节数 = 低七位 + 3 |

## 互斥与切回

- 从取 `Disp->DdcLock[Port]` 到放锁，切换、收发、切回全程独占。EDID 读取、显示器 SCDC 读写与 HDCP 探测都取同一把锁，因此与这笔事务串行，不会交错。
- 引脚从 GPIO 切回 HDMI 功能后，I2CM 可能停在切换前的中间态，因此每次事务收尾都把本口记为要重新初始化。这一步不访问控制器：本口时钟没开时访问 `0xB0` 以上的偏移会 SError，DDC/CI 事务只查 HPD、不查时钟。
- 第一个口 `FirstPortModeset` 为 0 时不切换。该开关为 0 时 hdmi0 的部分寄存器读一下会使总线停止响应，且三路时钟未全开时读改写会蓝屏 [参考: ../edid/design.md]。DDC/CI 事务本身不访问 hdmi 控制器的寄存器；切回之后的 I2CM 初始化由下一次 DDC 事务在时钟守卫之后做。
- 两个口各用自己的寄存器窗口与 DDC 锁，互不干扰。

## 地址过滤、错误码与日志

| 情形 | 返回码 |
|---|---|
| 成功 | `STATUS_SUCCESS` |
| 目标号越界、目标未接显示器 | `STATUS_GRAPHICS_MONITOR_NOT_CONNECTED` |
| 该输出无 I2C 总线、第一个口 `FirstPortModeset` 为 0 | `STATUS_GRAPHICS_I2C_NOT_SUPPORTED` |
| 地址参数不是 `0x6E`、`0x6F` 或 `0x37` | `STATUS_NOT_SUPPORTED` |
| 写长度为 0 或超过 64、读长度超过 64 | `STATUS_INVALID_PARAMETER` |
| 地址阶段无应答 | `STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST` |
| 数据阶段无应答或超时（写） | `STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA` |
| 数据阶段无应答或超时（读） | `STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA` |
| `I2C_DEVICE_TRANSMITS_DATA_LENGTH` 且缓冲不足 | `STATUS_BUFFER_TOO_SMALL` |

- 拒绝一律写出对象、字段与取值：端口号、地址参数原值、方向、长度、在第几个字节未收到应答或超时、耗时。同一对（端口，结果）只写第一行，之后仅计数，避免重复行占满日志。
- 去重状态是驱动内的静态变量，只用于日志，不是设备状态。GPU 设备重启（禁用再启用适配器）不重新加载驱动时保留：同一失败在重启前已在同一份系统日志里写过一行，重启后只计数可避免重复行；整机重启或重新加载驱动时归零。
- 目标号、地址参数与长度的拒绝在取 `DdcLock[Port]` 之前写日志，去重计数可能少记或重复，允许这一竞态；返回码与寄存器访问不受影响。
- 超时取值：时钟拉伸累计 1 ms、单字节 20 ms、整笔事务 500 ms。超时按上表对应的数据阶段错误码返回，并执行切换序列第 7～9 步。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用 GPIO 位操作，不扩展 I2CM | 内部 I2C 主控对 `0x37` 返回 `-EOPNOTSUPP`，且写事务按字节拆分 | 给 dw-hdmi-qp 的内部主控加多字节读写 | [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1291-1305] |
| 只受理 MCCS，拒绝 HDCP 地址 | DDI 合同只要求服务 MCCS；支持 HDCP 的驱动必须拒绝 HDCP 地址 | 放行所有地址 | [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:854-860] |
| MCCS 的地址参数受理 `0x6E`、`0x6F` 与 `0x37` | 文档规定写 DDI 服务 `0x6E`、读 DDI 服务 `0x6F`，系统实际送 `0x6E`；参数名又写七位 | 按参数名只受理 `0x37`：系统送来的 `0x6E` 会被拒绝，总线上不发任何事务 | [参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_transmit_data_to_display.html:854][参考: ext-src/ms-learn-i2c/nc-dispmprt-dxgkddi_i2c_receive_data_from_display.html:880] |
| 数据位恒为 0，只切方向模拟开漏 | 引脚片上不上拉，推高电平会与外部上拉冲突 | 数据位写 1 输出高电平 | [参考: ext-src/linux-gpio-rockchip/gpio-rockchip.c:107-127] |
| 同一寄存器的两个字段合成一次写入 | 第二个口两个引脚在同一 IOMUX 字，分两次读改写会丢失前一字段 | 逐引脚各写一次 | [推断] |
| 任何返回路径都切回功能 5、复位、放锁 | 引脚停在 GPIO 时系统读 EDID 会失败 | 只在成功路径切回 | [推断] |
| 速率取 50 kHz 以下 | 位操作的半周期由处理器停顿产生，精度有限 | I2C 标准模式的 100 kHz | [推断] |
| 全程持 `Disp->DdcLock[Port]` | EDID、SCDC、HDCP 与 DDC/CI 共用一对引脚与一台 I2CM | 另设一把锁或用 `Disp->Lock` 代替 | [参考: ../edid/design.md] |
| 第一个口 `FirstPortModeset` 为 0 时不切换 | 时钟未全开时读改写 hdmi0 寄存器会蓝屏 | 两个口采用同一套访问 | [参考: ../edid/design.md] |

## 开发板要取的读数

1. 接口版本：系统 `DxgkDdiQueryInterface` 实际查询的 GUID（第 1 版还是第 2 版）、入参 `Size` 与 `Version`；`Feature_I2CInterface_V2` 与 `Feature_I2CInterface_AtomicTransactions` 是否启用。这决定要不要提供 `DxgkDdiI2CTransmitAndReceiveDataFromDisplay`。
2. 能力串事务：一次能力串查询发出几笔事务，每笔的方向、地址参数、`DataLength` 与 `Flags`，以及相邻两笔的间隔。
3. IOMUX 原值与写回值：四个引脚在空闲（HDMI 功能）与事务中（GPIO 功能）时，四个 IOMUX 寄存器字段的原值，以及切回后读回的值。每次事务的 `disp.ddcci:` I 日志写出 `iomux <原值>/<原值> -> <切回值>/<切回值>`；切回核对失败另有一行 E 日志。
4. 高电平：GPIO 模式下 SCL、SDA 放开为高阻时 `ext_port` 读到的电平，确认外部上拉把总线拉到有效高电平。
5. 切回后的 EDID：一次 DDC/CI 事务前后两个口的 EDID 校验结果与 `I2CM_INTERFACE_CONTROL0`（偏移 `0xF4`）收尾值，判软复位是否必要、切回是否影响 EDID、SCDC 与 HDCP。
6. 时钟拉伸与耗时：能力串事务中是否出现 SCL 长时间为低，以及整笔事务耗时。
7. 失败样本：不支持 DDC/CI 的显示器上，地址无应答发生在第几个字节，以及驱动返回的码值。

## 未决事项

- 系统实际查询哪一版 GUID、`Feature_I2CInterface_V2` 与 `Feature_I2CInterface_AtomicTransactions` 是否启用，仍以上板读数为准（接口接入已同时受理两个 GUID）。
- 第 2 版的 `DxgkDdiI2CTransmitAndReceiveDataFromDisplay` 按本设计的结论不提供：接口接入只填第 1 版的两个 DDI，合并收发指针留空；系统仍可经两个 DDI 完成查询。若上板读数表明系统只在合并收发 DDI 存在时才用第 2 版，再补这一项。
