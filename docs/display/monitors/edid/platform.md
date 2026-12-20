# EDID 读取的硬件与系统事实

本文件记 DDC（I2C）主机的寄存器、E-EDID 的寻址办法与时间约束。VOP2 的寄存器见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，HDMI 控制器的其余部分见 [HDMI 控制器](../../hdmi/controller/README.md)。显示器的 SCDC 也在同一个 I2CM 主机上访问，它的寄存器事实见[HDMI 2.0 高码率 › platform.md](../../hdmi/hdmi20-tmds/platform.md)。

## I2CM 窗口

- I2CM 与 MAINUNIT_1 中断寄存器在 HDMI 控制器窗口的 `0x0000-0x3FFF` 内，读写映射一段就够。
- 端口 1 的 HDMI 基址是 `0xFDEA0000`，取自端口描述表；新表的 `GPU0` `_CRS` 包含显示窗口时，驱动用资源地址覆盖表里的基址。

| 寄存器 | 偏移 | 方向 | 说明 |
|---|---|---|---|
| `I2CM_CONTROL0` | `0x0EC` | 写 | 写 1 = I2CM 软复位 |
| `I2CM_INTERFACE_CONTROL0` | `0x0F4` | 读改写 | 使能 `FM_EN` bit0、读写掩码 `WR_MASK` bit 4～1、`FM_READ` bit2、`EXT_READ` bit4、`FM_WRITE` bit1、从机地址 bit 11～5、字节地址 bit 19～12 |
| `I2CM_INTERFACE_CONTROL1` | `0x0F8` | 读改写 | 段指针：`SEG_ADDR` bit 6～0、`SEG_PTR` bit 14～7 |
| `I2CM_INTERFACE_WRDATA_0_3` | `0x0FC` | 写 | 要写出的第一个字节在 bit 7～0；本项目只写不读 |
| `I2CM_INTERFACE_RDDATA_0_3` | `0x10C` | 读 | 读到的第一个字节在 bit 7～0 |
| `MAINUNIT_1_INT_STATUS` | `0x3020` | 读 | `OP_DONE` bit0、`READ_REQUEST` bit1、`NACK` bit2 |
| `MAINUNIT_1_INT_MASK_N` | `0x3024` | 读改写 | 同上三位，低有效 |
| `MAINUNIT_1_INT_CLEAR` | `0x3028` | 写 | 写 1 清对应位 |

- 这三位的 `MASK_N` 在读的期间放开、读完恢复原值。端口的控制器中断线不在 ACPI 资源里，Windows 不接它，放开不会有中断进来。

### I2CM_INTERFACE_CONTROL0 的三段

一次传输只改 `0xF4` 的三段：从机地址 bit 11～5（7 位）、字节地址 bit 19～12（8 位）、操作位 bit 4～1。其余位（bit0 的 `FM_EN` 与 bit 31～20）保持原值，因此驱动先读这一笔、按三段合入、再整字写回。

| 操作位 | 值 | 用在哪 |
|---|---|---|
| `FM_WRITE` | bit1 = `0x2` | 写显示器的 SCDC（一次一个字节） |
| `FM_READ` | bit2 = `0x4` | 段 0 里读一个字节：EDID 与 SCDC 都用它 |
| `EXT_READ` | bit4 = `0x10` | 段号非 0 的读，只用 E-EDID 的 EDID 读 |

- EDK2 的写用三笔：`0xFC` 放值、`0xF4` 的 bit 19～12 放字节地址、`0xF4` 的 bit 4～1 置 `FM_WRITE` 触发；从机地址在传输开始时写好。驱动把从机地址与字节地址合在一笔，触发仍然单独一笔，最终落进寄存器的值相同。
- 传输结束把操作位清 0，从机地址与字节地址留着。板上读 EDID 前记下的原值 `0x0007FA00` 就是这个形状：从机 `0x50`、字节地址 `0x7F`、操作位全 0、`FM_EN` = 0。
- 从机地址超出 7 位、字节地址超出 8 位时只取低位：多出来的位不会串到相邻的段里。
- `0xFC` 与 `0xF4` 在端口 0 上的待遇不同：`0xF4` 在 hdmi0 的访问白名单里可读可写，`0xFC` 不在名单里，端口 0 写它会被访问检查拒掉。

## E-EDID 寻址

- EDID 的 I2C 从机地址是 `0x50`；段指针寄存器地址是 `0x30`。
- 一个 I2C 段装 256 字节，等于 2 个 EDID 块。块号 `B` 的段是 `B / 2`，块内起始字节是 `(B mod 2) × 128`。
- 段 0 用 `FM_READ`；段非 0 时先写段指针（`SEG_ADDR` = `0x30`、`SEG_PTR` = 段号），再用 `EXT_READ`。
- 每次尝试都重写从机地址与字节地址：软复位后不假设它们还在。
- 一次传输只能读一个字节：`I2CM_NBYTES` 非 0 时 I2CM 会在真正结束之前就报完成位，读到的是错值。EDK2 因此一字节一字节读，驱动读显示器的 SCDC 也照这个做法。

## SCL 时序与总线恢复

I2CM 的 SCL 高低电平时长由下表的寄存器决定。本驱动在每口一次的 I2CM 初始化里软复位、写 `I2CM_SM_SCL_CONFIG0`（只在第二个口）、清 `FM_EN`、清完成位与 NACK 位；之后的事务不再软复位。

| 寄存器 | 偏移 | 说明 |
|---|---|---|
| `TIMER_BASE_CONFIG0` | `0x080` | 参考时钟的频率（Hz）。两份 Linux 驱动初始化时写入，RK3588 上是 428571429 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:1254][参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:1304-1308][参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:5080-5084] |
| `I2CM_SM_SCL_CONFIG0` | `0x0E0` | 标准模式的 SCL 计数：`[31:16]` 高电平、`[15:0]` 低电平，单位是参考时钟的周期 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1102-1116] |
| `I2CM_FM_SCL_CONFIG0` | `0x0E4` | 快速模式的 SCL 计数，字段与单位同上 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:56-58] |
| `I2CM_CONFIG0` | `0x0E8` | 位含义未确认（两份 Linux 驱动的头文件只有偏移，没有字段定义，两份驱动都不写它） |

- 计数单位的依据：厂商驱动按 `计数 = 时长(ns) × 参考时钟频率 ÷ 10^9` 计算高低电平计数，缺省高低各 5000 ns；设备树属性 `ddc-i2c-scl-high-time-ns`、`ddc-i2c-scl-low-time-ns` 可以改，范围限制在 5000～50000 ns（10～100 kHz）[参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1102-1111][参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:5112-5132]。参考时钟 428571429 Hz 的周期是 2.3333 ns；5000 ns 对应 `5000 × 428571429 ÷ 10^9 = 2142.86`，取整 2143 = `0x085F`。
- 开发板实测（Armbian，厂商驱动，第一个口）：`0x080` = `0x198B7B25`（428571429），`0x0E0` = `0x085F085F`，`0x0E4` = `0x02170217`，`0x0E8` = `0x00000000`。标准模式的高低电平各 `2143 × 2.3333 ns = 5.000 µs`，SCL 频率 100.0 kHz；快速模式的计数 `0x0217` = 535，高低各 `535 × 2.3333 ns = 1.248 µs`，400.5 kHz。
- 模式由 `I2CM_INTERFACE_CONTROL0` 的 `FM_EN` 选：本驱动与两份 Linux 驱动初始化时都清 `FM_EN`，用标准模式 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:1256-1259][参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1113-1117]。主线驱动把 `0x085C085C`（2140，高低各 4.993 µs）写进快速模式的寄存器 `0x0E4`、同时清 `FM_EN`，标准模式的寄存器 `0x0E0` 它不写。
- 开发板实测（Armbian，厂商驱动，第二个口，基址 `0xFDEA0000`）：`0x080` = `0x198B7B25`，`0x0E0` = `0x085F085F`，`0x0E4` = `0x02170217`，`0x0E8` = `0x00000000`，四个值与第一个口相同。两个口在厂商驱动下的 SCL 都是高低各 5.000 µs。
- 本驱动在第二个口的 I2CM 初始化里写 `0x0E0` = `0x085F085F`（与厂商驱动相同的标准模式计数），不写 `0x0E4`。第一个口不写 `0x0E0`：这个偏移不在 hdmi0 的访问白名单里，沿用固件留下的时序；EDK2 的 I2CM 初始化同样不写它 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:525-541]。
- 采样时刻与时钟拉伸：I2CM 在 SCL 高电平的哪个时刻采样 SDA、是否等待从机拉长的 SCL，未确认；两份 Linux 驱动与本驱动都没有与时钟拉伸有关的设置。
- 多字节读：厂商驱动读 EDID 时一次传输读 16 个字节（`I2CM_NBYTES` 字段），读 SCDC 时一次 1 个字节；主线驱动与本驱动一次只读 1 个字节 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1137-1156][参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:545-582]。读 128 字节时，本驱动在总线上发 128 次 START、128 次重复 START 与 128 次 STOP，厂商驱动各 8 次。

超时之后的恢复：

- 本驱动只在初始化与超时或 NACK 之后软复位，事务开头不软复位；`RkgDispDdcRecover` 写 `I2CM_CONTROL0` = 1 并清操作位，丢弃一笔之后重试。两份 Linux 驱动超时或收到 NACK 后同样只写软复位 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:558-578][参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1174-1191]。三者都不做 I2C 规范的总线清除（SDA 被从机拉住时，主机发至多 9 个 SCL 脉冲，SDA 放开后发 STOP）。
- 软复位不在 SCL 上产生脉冲 [推断]。依据是开发板实测：第二个口经线接本板 HDMI 输入口、SDA 被从机拉住之后，本驱动在 2 秒内软复位约 97 次，接收端在这期间的三次采样（每次 64 个点）里 SCL 没有一次为低，SDA 一直为低。
- SDA 被拉住时的表现：每个字节的第一次尝试等满 20 ms 没有完成位，软复位后的重试立即取得完成位、交出寄存器里的旧字节。开发板实测每个字节用时约 20.5 ms，2 秒的总时限内只走过约 97 个字节，0 次 NACK。I2CM 在 SDA 为低时不发出 START [推断]。
- Linux 厂商驱动超时后的行为与本驱动的对照如下。厂商驱动一栏取自源码 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1137-1199]；读 HPD 的函数读 `SYS_GRF` `+0x384` 的电平位，与本驱动读的是同一位 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:4482-4506]。

| 项 | 本驱动 | Linux 厂商驱动 |
|---|---|---|
| 一笔传输读的字节数 | 1 | 读 EDID 时 16，其余 1 |
| 一次尝试等完成位的时间 | 20 ms：前 2 ms 每 50 µs 忙等一次，之后每次睡 1 ms 再读 | 100 ms，睡着等中断 |
| 超时后 | 软复位 I2CM、清操作位，丢弃一笔，重试；每字节至多 3 次 | 软复位 I2CM、清操作位，重试；源码里一笔传输超时 10 次后放弃并写 `ddc read failed` |
| 整次读取的时限 | 2 s | 没有；每次尝试之前读一次 HPD，HPD 为低就中止 |
| 总线清除 | 不做 | 不做 |
| 第二个口经线接本板 HDMI 输入口时（开发板实测） | 2 秒内 97～98 次超时、0 次 NACK，每次约 20.5 ms | 每轮 42～45 次超时、0 次 NACK，相邻两次间隔 103 ms，一轮 4.45～4.56 s；10 轮共 438 次 |

- Linux 下每一轮的长度不由发送端决定：接收端的厂商驱动等不到信号锁定，约 4.5 s 后撤销 HPD，发送端的读取随即中止并写一行 `failed to get edid`；约 1.2 s 后接收端重新置 HPD，发送端开始下一轮（开发板实测，10 轮的周期 5.66～5.81 s）。接收端一侧的过程见 [HDMI 接收控制器的设计](../../../hdmi-rx/capture/controller/design.md#DDC%20从机的时序与引脚)。
- 开发板实测的 438 次超时里只有 1 行 `ddc read failed`，而上述源码每 10 次超时就写一行：开发板内核里的驱动与工作区这份源码不是同一版本 [推断]，一笔传输重试几次不能按这份源码推算。超时等待 100 ms、超时后只软复位这两点与日志的 103 ms 间隔相符。
- 两种传输方式（每字节一笔与 16 字节一笔）、两种超时时间在这一接法下的结果相同：超时一旦开始就不再停止，没有 NACK，读不到 EDID。发送端的传输方式因此不是这一接法读不到 EDID 的必要条件；两个系统下发送端相同的只有 I2CM 本身与标准模式的 SCL 时序。
- 本驱动的 DDC/CI 传输（[DDC/CI 的设计](../ddc-ci/design.md)）把同一对 DDC 脚临时切成 GPIO、以开漏方式逐位翻转 SCL 与 SDA、读两根线的电平、发 STOP、切回 HDMI 功能，全程持本口的 DDC 锁；切回之后把本口 I2CM 记为要重新初始化，不访问控制器寄存器。每笔 DDC/CI 事务收尾时，SDA 为低就做总线清除。I2CM 读 EDID 与 SCDC 的路径不做总线清除。

## 时间约束

| 项 | 值 |
|---|---|
| 忙等段：轮询步长 | 50 µs |
| 忙等段的长度 | 2 ms（自触发起） |
| 睡眠段：每次请求的时长 | 1 ms（`KeDelayExecutionThread`） |
| 单字节一次尝试的超时 | 20 ms（自触发起，按 `KeQueryInterruptTimePrecise` 量） |
| 单字节最多尝试 | 3 次 |
| NACK 后等待 | 10 ms |
| 每块最多尝试 | 4 次（首读加至多 3 次重读） |
| 整次传输截止 | 2 s |

- 等完成位分两段，每一次读之前是忙等还是睡眠、何时判超时，由纯函数 `RkgDispCalcDdcWaitStep` 按自触发起实际过去的时间决定。正常的一笔在忙等段里结束：单字节读约 0.4 ms，EDID 128 字节 59～80 ms（每字节 0.46～0.63 ms，开发板实测）。超时的一笔与一直不出完成位的总线在睡眠段里等，不再占着 CPU 忙等满 20 ms；睡眠段每次实际按系统时钟中断的粒度醒来（常见 15.6 ms），只影响已经超出 2 ms 的那一笔：`KeDelayExecutionThread` 的到期精度受系统时钟粒度限制 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-kedelayexecutionthread.md:130]，到期只在系统时钟的下一个节拍检测，最多晚一个系统时钟周期 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/timer-accuracy.md:13、19]。忙等段的长度无参考：取正常一笔耗时的 3 倍以上 [推断]。单次 `KeStallExecutionProcessor` 通常应短于 50 µs，更长的等待应换别的同步手段 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-kestallexecutionprocessor.md:65]：忙等段每次只停 50 µs，正常的一笔（单字节约 0.4 ms）在这一段里结束，超时之前忙等的总时长上限是 2 ms，之后改为睡眠。厂商驱动睡着等中断 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1174]；本驱动不接控制器的中断线，只能轮询。
- 全部 DDC 入口都在 PASSIVE 调用，事务全程持本口的 DDC 锁（`KMUTEX`）；`KeDelayExecutionThread` 允许到 APC_LEVEL [SDK: km/wdm.h:23313-23317]。
- 旧路径的取值更宽（每字节 1 ms 步长轮询 20 次、重试预算 50），这里收紧并加总时限，为的是不把调用方（热插拔线程、描述符查询、点亮序列）拖住。
- 读写一个字节之前各查一次 HPD：端口 1 在 `SYS_GRF` 的 `+0x384`（`0xFD58C000` 页）bit24。HPD 掉了立刻中止，不再白等超时。
- 端口 0 的 HPD 是同页 bit16。SCDC 的两个入口在传输开始前查一次，低就放掉 DDC 锁、直接回“显示器没接”。

## 开发板实测值

| 项目 | 值 |
|---|---|
| 第二个口（丝印 HDMI 2）的显示器 | Pixio PX27U Wave，EDID 3 块 384 字节，第 3 块是 DisplayID |
| 第一个口（丝印 HDMI 1）的显示器 | Linkr 采集端，产品名 `Linkr 1080P60`、厂商 RDX、最高像素时钟 170 MHz，EDID 2 块 256 字节 |
| 第二个口的一次读取 | 3 块都读到，块 0 第 2 次重读才过校验，整次 237 ms，0 次超时、0 次 NACK，收尾后 `0xF4` 是 `0x0007FA00` |
| 第一个口的一次读取 | 2 块 256 字节，160 ms，时钟守卫过了（`cmu_status 0x00000255`），访问白名单一笔没拒，收尾后 `0xF4` 是 `0x000FFA00` |

- 上面的 EDID 是在 Armbian 下按 Linux 的接口读到的，不是本驱动读的。
- `test/edid_test.c` 的 `g_EdidLinkr` 名字是旧称，内容是另一台 SAMZHE 显示器（EDK2 从 HDMI1 读到），不是第一个口上的 Linkr。
- 新路径的 DDC 读取已经上过板：两个口各读到自己的 EDID 并写进目标缓存。写一个字节与 SCDC 的读写只在守护与链路序列上用过，判据见[热插拔的测试](../hotplug/testing.md)。

## 术语

| 术语 | 定义 |
|---|---|
| DDC | Display Data Channel。本项目的 DDC 读取只经 HDMI 控制器里的 I2CM 主机 |
| I2CM | HDMI 控制器内的 I2C 主机。经读写掩码触发一次传输，靠 MAINUNIT_1 中断状态判完成 |
| E-EDID | 分段的 EDID：一个 I2C 段 256 字节，第 2 块起要切段指针 |
| SVD | CTA-861 视频数据块里的短视频描述符，低 7 位是 VIC |
