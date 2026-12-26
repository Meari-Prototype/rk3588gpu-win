# HDMI 接收控制器的设计

本文件写 `HRX0` 节点、只读快照与两项判定、上电与下电、EDID、5V 与热插拔、PHY 初始化、信号状态机，以及并发规则、失败与回退和设计选择。寄存器的含义与 Linux 驱动的序列见 [RK3588 HDMI 接收控制器](../../../external/rk3588-hdmirx/README.md) 与它的 [registers.md](../../../external/rk3588-hdmirx/registers.md)；本模块用到的取值汇总在 [platform.md](platform.md)。

## 概述

接收控制器的状态由本模块独占管理，状态如下：

| 状态 | 含义 | 进入 | 离开 |
|---|---|---|---|
| `OFF` | 未上电：本模块写过的时钟、复位、引脚与 GRF 位都是上电前快照的值 | 启动设备；下电完成 | 上电 |
| `IDLE` | 已上电，接收控制器可以访问；EDID 已写，HPD 已置；没有 5V | 上电并写好 EDID；拔出 | 5V 有效；下电 |
| `WAIT` | 5V 有效，PHY 已配置，等待锁定 | 5V 有效；信号变化 | 锁定；超时；5V 消失 |
| `LOCKED` | 已锁定，信号描述有效 | 锁定并识别出合理的时序 | 信号变化；5V 消失 |
| `FAILED` | 上电或下电的回退失败，寄存器状态未知 | 回退失败 | 停止设备 |

- 开关 `HdmiRxEnable` 缺省为 1：启动设备时建信号线程，线程先上电、写 EDID，再运行状态机。为 0 时，启动设备后停在 `OFF`；只有诊断请求可以上电，诊断请求可以把状态带到 `IDLE`，不运行信号状态机。
- 启动设备与回到 D0 的派遣只建线程，不做寄存器序列；从启动到就绪的各段用时与预算见"启动到就绪"，整条链路的结论见"就绪结论"。

## HRX-CAP-CTRL-ACPI ACPI 节点

测试 ACPI 表在 `\_SB` 下增加接收控制器的设备，与 `GPU0` 写在同一个文件里：

```
Device (HRX0)
{
  Name (_HID, "RKCP3008")
  Name (_UID, 0)
  Name (_CCA, 0)
  Method (_STA) { Return (0xF) }
  Name (_CRS, ResourceTemplate ()
  {
    Memory32Fixed (ReadWrite, 0xFDEE0000, 0x00006000)
    Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 211 }
    GpioInt (Edge, ActiveBoth, Exclusive, PullNone, 0, "\\_SB.GPI2") { 15 }
  })
}
```

| 资源 | 值 | 用途 |
|---|---|---|
| 寄存器窗口 | `0xFDEE0000`，长 `0x6000` | 接收控制器 |
| 中断 | GSIV 211（SPI 179），电平、高有效 | `dma` 中断：帧 DMA |
| GPIO 中断 | `\_SB.GPI2` 第 15 脚（`GPIO2_B7`），双沿 | 5V 检测的变化 |

- 硬件 ID `RKCP3008`：`RKCP3001`～`RKCP3006` 已用，`RKCP3007` 由 USB-C 连接器设备的设计占用，`RKCP3009` 留给 I2S7 的节点，见 [输入音频](../audio/design.md)。
- `_CCA` 为 0：接收控制器的 DMA 不经缓存一致的互连，设备树没有 `dma-coherent`。
- 不声明 `hdmi` 中断与 `cec` 中断。`hdmi` 中断在开发板的固件下由 BL31 处理，Windows 收不到；本模块用轮询代替，见"设计选择"一节。CEC 不实施。
- 不写 `_DEP` 与 `External`：GPIO 中断的资源源是字符串，不需要引用固件的对象；测试 ACPI 表的规则禁止 `External`，见 [GPU 设备节点](../../../install/acpi/gpu-node/README.md)。
- 驱动按描述符顺序取资源：第 1 块内存、第 1 个中断（`dma`）、第 2 个中断（5V 的 GPIO 中断）。

## HRX-CAP-CTRL-REG 寄存器与快照

### 快照

快照是 29 个 32 位寄存器，顺序固定：

| 组 | 块与基址 | 偏移 |
|---|---|---|
| PMU（2 个） | PMU1 `0xFD8D8000` | `0x150`、`0x290` |
| CRU 选源与分频（6 个） | CRU `0xFD7C0000` | `CLKSEL_CON(128)` `0x500`、`(129)` `0x504`、`(138)` `0x528`、`(139)` `0x52C`、`(140)` `0x530`、`(157)` `0x574` |
| CRU 门控（5 个） | 同上 | `CLKGATE_CON(17)` `0x844`、`(59)` `0x8EC`、`(60)` `0x8F0`、`(61)` `0x8F4`、`(65)` `0x904` |
| CRU 复位（4 个） | 同上 | `SOFTRST_CON(59)` `0xAEC`、`(60)` `0xAF0`、`(61)` `0xAF4`、`(65)` `0xB04` |
| PMU1CRU（2 个） | `0xFD7F0000` | `PMU_CLKSEL_CON(15)` `0x33C`、`PMU_CLKGATE_CON(4)` `0x810` |
| SYS_GRF（2 个） | `0xFD58C000` | `0x304`、`0x384` |
| VO1_GRF（2 个） | `0xFD5A8000` | `0x004`、`0x008` |
| IOC（5 个） | BUS_IOC `0xFD5F8000`；VCCIO3_5_IOC `0xFD5FA000` | BUS_IOC `0x04C`、`0x078`、`0x07C`；VCCIO3_5_IOC `0x124`、`0x13C` |
| GPIO2（1 个） | `0xFEC30000` | `0x070`（`EXT_PORT`） |

- 读的顺序与条件：先读 PMU、CRU、PMU1CRU、SYS_GRF、IOC，这些块在常开的域里。`VO1_GRF` 仅在 `PD_VO1` 已上电且 `CLKGATE_CON(59)` bit12（`PCLK_VO1GRF`）为 0 时读；`GPIO2` 仅在 `CLKGATE_CON(17)` bit0（`PCLK_GPIO2`）为 0 时读。条件不满足时该项标为"未读"，不访问。原因：时钟关闭时读外设寄存器，总线不应答，整机停止响应。
- 快照只读，不为读 `VO1_GRF` 而打开 `PCLK_VO1GRF`。开发板实测（Armbian）：接收控制器在用时 `PCLK_VO1GRF` 是关闭的；Linux 的 `VO1_GRF` 节点带这个时钟，每次访问时才打开 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:608-612]。
- 某个块没有映射时，该块的项标为"未读"，快照的"有效"位为 0。
- 解码由纯函数完成：`PD_VO1` 的状态；`aclk_hdmirx_root`、`aclk_hdcp1_root`、`clk_hdmitrx_refsrc`、`CLK_CR_PARA`、`CLK_HDMIRX_AUD` 的源、分频与按开发板读数计算的频率（GPLL 1188 MHz、CPLL 1500 MHz、AUPLL 786.432 MHz、晶振 24 MHz）；各门控与复位位；四个脚的复用值与上下拉；5V 电平。频率只用于日志与参考时钟的写入，不作为判定条件。
- 启动设备成功之后读一次快照，写两行 `I` 级日志：`hdmirx: snapshot …`。

### 能否上电

以下各项全部满足时才执行上电序列。任一项不满足时不写任何寄存器，写一行原因，写出寄存器名与读数（寄存器未读时写 unread，不打印位号的占位值 0xFFFFFFFF），诊断请求返回 `STATUS_DEVICE_NOT_READY`：

1. 快照有效，PMU、CRU、PMU1CRU、IOC 四块都已读。
2. `PD_VO1` 已上电：PMU `0x150` bit3 为 0，且 `0x290` bit18 为 1。
3. 显示输出共用的父时钟已打开：`CLKGATE_CON(59)` 的 bit0（`aclk_hdcp1_root`）、bit2（`hclk_vo1_root`）、bit4（`pclk_vo1_root`）、bit5（`pclk_vo1_s_root`）、bit9（`HCLK_VO1`）都为 0；`CLKGATE_CON(65)` bit9（`clk_hdmitrx_refsrc`）为 0。`PCLK_VO1GRF`（bit12）不在此列，见上电第 16 步。
4. 状态不是 `FAILED`。

### 能否访问

上电序列完成后、读写接收控制器的任何寄存器之前，重读快照，以下各项全部满足时才访问：

1. "能否上电"的第 2、3 项仍满足。
2. 接收控制器的门控已打开：`CLKGATE_CON(61)` 的 bit9、bit10、bit11 为 0；`CLKGATE_CON(65)` bit8 为 0；`PMU_CLKGATE_CON(4)` bit11 为 0。
3. 复位已撤销：`SOFTRST_CON(61)` 的 bit9、bit10、bit11 为 0；`SOFTRST_CON(59)` bit7 为 0；`SOFTRST_CON(65)` bit8 为 0。

不满足时不访问，按"失败与回退"处理。

## HRX-CAP-CTRL-PWR 上电与下电

### 上电步骤表

CRU、IOC 与 GRF 的每一步整字写入，高 16 位为写使能，只改动表中的位；第 20 步访问接收控制器自身的寄存器，它没有写使能（[registers.md](../../../external/rk3588-hdmirx/registers.md#访问规则)），用读改写只清表中的两位。每一步写后立即回读，核对表中的位。第 21 步与第 13～15 步同是引脚配置，排在表尾是为了不改动已有的步号。

| 步 | 块 | 偏移 | 写入值 | 回读核对 | 作用 |
|---|---|---|---|---|---|
| 1 | CRU | `0x500` | `0x1F801100` | `[12:7]` = `0x22` | `aclk_hdmirx_root` 选 CPLL、÷3，500 MHz |
| 2 | PMU1CRU | `0x33C` | `0x007F0000` | `[6:0]` = 0 | `CLK_CR_PARA` 选晶振、÷1，24 MHz |
| 3 | CRU | `0x8EC` | `0x00020000` | bit1 = 0 | 打开 `aclk_hdmirx_root` |
| 4 | CRU | `0x8F4` | `0x0E000000` | bit9～11 = 0 | 打开 `ACLK_HDMIRX`、`PCLK_HDMIRX`、`CLK_HDMIRX_REF` |
| 5 | CRU | `0x904` | `0x01000000` | bit8 = 0 | 打开 `PCLK_S_HDMIRX` |
| 6 | PMU1CRU | `0x810` | `0x08000000` | bit11 = 0 | 打开 `CLK_CR_PARA` |
| 7 | CRU | `0xAF4` | `0x0E000E00` | bit9～11 = 1 | 置位 `axi`、`apb`、`ref` 复位 |
| 8 | CRU | `0xAEC` | `0x00800080` | bit7 = 1 | 置位 `biu` 复位 |
| 9 | — | — | 等 150 µs | — | — |
| 10 | CRU | `0xAF4` | `0x0E000000` | bit9～11 = 0 | 撤销三根复位 |
| 11 | CRU | `0xAEC` | `0x00800000` | bit7 = 0 | 撤销 `biu` 复位 |
| 12 | — | — | 等 150 µs | — | — |
| 13 | BUS_IOC | `0x078` | `0xFFF05550` | `[15:4]` = `0x555` | `GPIO3_D1`～`D3` 选功能 5：CEC、SCL、SDA |
| 14 | BUS_IOC | `0x07C` | `0x000F0005` | `[3:0]` = 5 | `GPIO3_D4` 选功能 5：HPD 输出 |
| 15 | VCCIO3_5_IOC | `0x13C` | `0x03FC0000` | `[9:2]` = 0 | 四个脚不上拉不下拉 |
| 16 | CRU | `0x8EC` | `0x10000000` | bit12 = 0 | 打开 `PCLK_VO1GRF`；快照中它已打开时跳过本步 |
| 17 | VO1_GRF | `0x008` | `0x00060006` | bit1、bit2 = 1 | `HDMIRX_SCLIN_MSK`、`HDMIRX_SDAIN_MSK` 置 1 |
| 18 | CRU | `0x8EC` | `0x10001000` | bit12 = 1 | 恢复 `PCLK_VO1GRF` 的关闭状态；第 16 步跳过时跳过本步 |
| 19 | — | — | 重读快照 | "能否访问"通过 | — |
| 20 | 接收控制器 | `0x00C0` | 读改写：清 bit0、bit1 | bit0 = 0、bit1 = 0 | `PHY_CONFIG` 的 `PHY_RESET`、`PHY_PDDQ` 清 0：PHY 出复位与上电，DDC 从机才在线上应答 EDID 读取；bit8 `HDMI_DISABLE` 不动 |
| 21 | VCCIO3_5_IOC | `0x23C` | `0x000C000C` | bit2、bit3 = 1 | `GPIO3_D2`（SCL）、`GPIO3_D3`（SDA）打开施密特输入，见"DDC 从机的时序与引脚" |

- 第 1、2 步改的两个时钟只供接收控制器使用（开发板实测时钟树中它们的使用者只有接收控制器）。`aclk_hdcp1_root` 与 `clk_hdmitrx_refsrc` 也供 HDMI 输出使用，本模块不改它们。
- 5V 检测脚的复用与上下拉不在这张表里，由启动设备时的 `HrxFiveVPinSetup` 写一次（"5V 检测"一节）；它不随上电与下电变化。
- `CLK_HDMIRX_AUD` 的三个门控（`CLKGATE_CON(61)` bit12～14）由输入音频打开，本表不动。
- 第 19 步核对"能否访问"之后，第 20 步才访问接收控制器自身的寄存器。两份 Linux 驱动都在时钟与复位之后清 `PHY_CONFIG` 的这两位，清位相对写缺省 EDID 的先后不同：主线在 `hdmirx_init` 先清位，探测时再写缺省 EDID [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2396][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:3053]；厂商在 `hdmirx_power_on` 里先 `pm_runtime_get_sync`（其中的 `hdmirx_runtime_resume` 写缺省 EDID），返回后才清位 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4254][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4158-4164]。
- `0x00000103` 是上电第 7、8 步复位后的 `PHY_CONFIG` 读数（两位都是 1，见 [platform.md](platform.md)）；本模块第 20 步清后是 `0x00000100`，不要把它当作本序列上电后的读数。
- 上电第 7、8 步的复位把 `PHY_CONFIG` 复位为缺省 `0x103`；清位排在第 19 步之后（两次复位都在它之前）。EDID 序列第 1 项（"HRX-CAP-CTRL-EDID"的"写入与回读"）是防御性的冗余，保证从任何入口写 EDID 之前 PHY 都已出复位，读改写幂等。
- PHY 与中断屏蔽的其余设置在"PHY 与子模块"一节，属于状态机。
- 第 21 步的施密特位不在 29 项快照里。开发板实测上电前 `0x23C` 读 `0x00000000`（两个脚都关）；写使能只含 bit18、bit19，同一寄存器里 `GPIO3_D` 组其余六个脚的位不动。
- 每一步之前把日志落盘（第 1 步之前另写一行 `hdmirx: power on: start`；成功后另写一行 `power on: PHY_CONFIG 0x…`，记下 `PHY_RESET` 与 `PHY_PDDQ` 的读数，再写一行 `power on: ddc slave …`，记下 `I2C_SLAVE_CONFIG1`、第 21 步的写入值与 `0x23C` 的读回、两个脚的驱动强度，供上板核对 DDC 应答条件）。

### 下电步骤表

下电把上电写过的每个字段恢复为上电前快照中的值，按上电的相反顺序：先第 21 步的施密特两位（清回 0），再第 20 步的 PHY 两位（置回 1），再第 17 步的字段（恢复 `VO1_GRF` 时同样按第 16、18 步临时打开 `PCLK_VO1GRF`），最后第 1 步的字段。复位字段先置位（相当于第 7、8 步），等 150 µs，再恢复为快照的值。

- 当前为 `IDLE`、`WAIT`、`LOCKED` 时，先撤销 HPD（写 `SCDC_CONFIG` 与 `CORE_CONFIG`），再执行下电步骤表。撤销被"能否访问"拒绝（门控意外关闭一类）时不写接收控制器，写一行原因，继续执行恢复步骤表——恢复的是 CRU、IOC、GRF，不依赖接收控制器的门控。
- 恢复表是否含第 20 步的 `PHY_CONFIG` 由接收控制器窗口已映射、下电前重读一次快照核对的"能否访问"共同决定：都满足（`IDLE` 时上电走过第 20 步且门控仍开）时把这一步放进恢复表；否则不写接收控制器——时钟关闭时读写它的寄存器可能让整机停止响应；窗口未映射时读改写的回读核对也必然失败——跳过这一步并写一行原因（对象 `PHY_CONFIG`、窗口或寄存器名、判定的项与读数），只恢复第 1～18 步与第 21 步（CRU、IOC、GRF）。撤销 HPD 用同一份新快照判定，不用上电成功时的快照。
- 状态为 `FAILED` 时按上一次上电前快照尽力恢复，恢复范围同上：核对通过时恢复第 1～21 步（含 `PHY_CONFIG`），不通过时只恢复第 1～18 步与第 21 步、不写 `PHY_CONFIG`。
- 第 21 步的两位恢复为上电前的开发板实测值 0（与 `PHY_CONFIG` 一样不在快照里）。它在 IOC 里，恢复不依赖接收控制器能否访问。
- 上电前快照中 `VO1_GRF 0x008` 未读（上电前 `PCLK_VO1GRF` 关着，读不到）时，第 17 步的字段按 0 恢复（快照未读项的值为 0）。
- `PHY_CONFIG` 不在 29 项快照里：上电前读 `0x00000103`（两位都是 1，开发板实测）；第 20 步清两位，恢复时把 bit0、bit1 置回 1（`HDMI_DISABLE` 与其余位不动）。
- 只执行到第 16 步就中止的（第 17 步的字段未写），恢复不含 `VO1_GRF 0x008`，但要把第 16 步打开的 `PCLK_VO1GRF` 关回去。
- 下电后状态为 `OFF`。

### 失败与回退

| 情况 | 处理 | 返回 |
|---|---|---|
| "能否上电"不通过 | 不写寄存器；写原因（寄存器名、读数） | `STATUS_DEVICE_NOT_READY` |
| 上电第 N 步回读不符 | 停止；对第 1～N 步按下电步骤表恢复；写步号、偏移、期望值与读数 | `STATUS_IO_DEVICE_ERROR` |
| 第 19 步"能否访问"不通过 | 同上，对全部步骤恢复 | `STATUS_IO_DEVICE_ERROR` |
| 恢复时某一步回读不符 | 继续恢复其余步骤；状态记为 `FAILED`；之后的上电请求不执行 | `STATUS_INVALID_DEVICE_STATE` |

- 回退与下电只在接收控制器窗口已映射且"能否访问"通过时才把第 20 步的 `PHY_CONFIG` 放进恢复表（两条路径共用 `hrx_calc_pwr.h` 的 `HrxPhyRestoreAllowed`）：上电第 20 步失败时第 19 步已通过、窗口已映射；下电与 `FAILED` 状态下电前重读快照核对"能否访问"并核对窗口映射。其余情况恢复表只含第 1～18 步与第 21 步（CRU、IOC、GRF），跳过 `PHY_CONFIG` 并写一行原因（对象、窗口或寄存器名、判定的项与读数）。上电第 21 步失败时第 19 步已通过、第 20 步已写，恢复表含 `PHY_CONFIG`。
- 执行器由纯函数实现：输入步骤表与四个回调（读、写、延时、每一步之前的通知——驱动侧用它把日志落盘），输出完成的步数、失败的步号、偏移、期望值与读数。上电的第 19 步（重读快照核对"能否访问"）由执行器重读判定涉及的 9 个寄存器（PMU1、CRU、PMU1CRU，常开的块）完成；第 20 步的读改写由执行器读出旧值、清两位、写回并核对。完整快照的重读与落日志在判定通过之后由 `HrxPowerOn` 做。主机单测用模拟寄存器运行同一个执行器，覆盖每一步回读不符（含第 20、21 步）与恢复失败的分支，并在计划层核对不可访问时不生成 `PHY_CONFIG` 恢复步。

### 调用者

| 调用者 | 何时 | 条件 |
|---|---|---|
| 诊断请求 `power on`、`power off` | 测试者按需 | 任何时候；经单飞闸互斥，共享字段拷入拷出持 `CtlLock` |
| 诊断请求 `probe` | 同上 | 原为 `OFF` 时，探测完成后下电 |
| 启动设备 | `HdmiRxEnable` 为 1（缺省） | 启动设备成功后只建信号线程；线程先上电 → 写 EDID（档位取 `EdidProfile`，每次 bring-up 重读注册表）→ 运行状态机（`hdmirx/hrx_driver.c` 的 `HrxSignalBringUp`）。上电或写 EDID 失败时线程按恢复表下电回到 `OFF`，不运行状态机、只等退出 |
| 进入 D0 | `HdmiRxEnable` 为 1 | 同启动设备；`EdidProfile` 重新从注册表读一次，运行中不改变 `HdmiRxEnable` |
| 进入 D3、停止设备、意外移除、移除 | 当前不是 `OFF` | 先停止帧 DMA，再走收尾序列：停信号线程（最多等 2 秒）→ 撤销 HPD → 下电；线程不在时限内退出时见下文"线程不退出时的收尾" |
| 关机通知（`IRP_MJ_SHUTDOWN`） | 系统关机或重启 | 先停止帧 DMA，再停信号线程 → 断开 5V 中断 → 撤销 HPD → 下电 → 落盘并关日志文件；每一步有时限，见下文"关机路径"；此后回到 D0 不再启动信号线程 |

- 已上电（`IDLE`）时再上电是幂等请求：直接成功，不再次运行上电步骤表，也不用当前这份已上电态的快照覆盖上电前快照——上电前快照是下电与回退的恢复基准，覆盖后下电会把寄存器恢复为已上电值而不是上电前值。诊断请求之间互斥（上电、下电与探测不同时进行），由采集驱动的单飞闸保证。
- 开关为 1 时，诊断请求 `power on`、`power off`、`probe`、写 EDID、改 HPD、PHY 与 `ddc reset` 一律拒绝，出参的结果为 `STATUS_DEVICE_BUSY`：接收控制器由驱动管理，这些请求与它冲突。`REPLUG` 是例外：它本来就由信号线程执行（诊断 handler 只登记参数并等完成/退出事件，不取单飞闸）。只读的属性仍然放行。其中 `probe` 的理由是：它在控制器为 `OFF` 时会替它上电、读完再下电，而开关为 1 时电源状态只由驱动管理，这条路径与该不变式冲突，故一并拒绝。
- 开关为 0 时，进入 D3、停止设备与移除也在收尾序列里：控制器当前不是 `OFF` 时（例如此前用诊断请求 `power on` 上过电）驱动会把它下电。开关为 0 只表示启动设备时不上电，不表示设备不受驱动管理。
- 收尾序列的次序：先停信号线程，线程结束、不再有硬件访问之后才撤销 HPD 与下电。停止设备、意外移除、移除、进入 D3 与关机通知五条路径经过同一条序列（`hdmirx/hrx_driver.c` 的 `HrxSignalPathFinish`），撤销 HPD、下电、单飞闸、映射与设备上下文的处置由 `hdmirx/hrx_calc_sigfsm.h` 的 `HrxTeardownPlan` 给出。
- 收尾序列里的等待都有时限，不依赖信号、5V 中断或诊断请求等外部事件：
  - 等信号线程结束最多 2 秒（`HRX_TEARDOWN_THREAD_WAIT_MS`），自第一次退出请求起算；同一次禁用里再次等待（移除紧跟在停止设备之后）只查一次线程是否已结束，不再等 2 秒。
  - 等单飞闸空闲最多 2 秒（`HRX_TEARDOWN_GATE_WAIT_MS`）。
  - 每条路径的收尾因此最多等约 4 秒，另加下电本身的时间，远小于系统等即插即用锁的 300 秒（开发板实测：重启时 0x9F 蓝屏的参数 2 为 `0x12C`）。
  - `PathMutex` 的持有者只有启动序列、收尾序列与关机通知，其中的每一处等待都有时限，最长约为等信号线程与等单飞闸之和（4 秒）。启动与收尾序列取它时不放弃（放弃就会在另一条序列还在运行时上电、下电或释放设备上下文）：等待超过 4 秒（`HRX_PATH_MUTEX_NOTE_MS`）时写一行 `signal path start|stop: the start/stop sequence mutex is still held after 4000 ms …; waiting on` 并同步落盘，取到时再写一行用时。关机通知仍是最多等 2 秒、等不到不访问硬件。
- 线程在时限内结束（正常情况）：控制器为 `OFF` 时不取闸、不撤销 HPD、不下电；否则持闸撤销 HPD、下电，做完放闸。停止设备随后解除映射，移除随后释放设备上下文。
- 线程不退出时的收尾：
  - `hdmirx/hrx_signal.c` 的 `HrxSignalStop` 写一行 `signal: the thread … has not exited N ms after the exit request (limit 2000 ms, …; state S, L loops during the wait, single-flight gate busy|free)`。`L` 是等待期间主循环的圈数：一直在涨说明线程在主循环里空转，为 0 说明线程卡在一次等待或一个寄存器序列里。
  - 仍取单飞闸。信号线程只在持闸时访问寄存器，每次等待之后重新取闸、取不到就不再执行余下的动作（"并发与加锁"）；因此闸在收尾方手里时，线程不会与撤销 HPD、下电同时访问寄存器，收尾仍然撤销 HPD、下电。闸此后一直不放（设备上下文的 `SigFenced`）：放了，线程又能取到闸，访问已下电的控制器。线程结束之后，下一次收尾、回到 D0 或启动设备、或释放设备上下文时放闸。
  - 闸取不到（线程或诊断请求卡在一次寄存器访问里）时不访问硬件，HPD 与电源保持原样，写一行 `signal path: the signal thread has not exited; single-flight gate still busy …`。卡在寄存器访问里的执行体多半已使总线停住，此时下电不能保证安全，保持原样是可取的做法 [推断]。
  - 停止设备：闸在手里才解除映射；否则保留映射，写一行 `stop device: mappings kept, …`，映射随设备上下文一起释放。
  - 移除：撤销关机通知、断开 5V 中断、释放日志的工作项仍然做，设备上下文（连同映射与留着的闸）交给线程，写一行 `remove device: the signal thread has not exited; the device context … is left to the thread …`，移除请求正常返回，即插即用走完禁用。线程结束时释放上下文（`HrxSignalHandOver` 与 `HrxDeviceRelease`：两边各做一次比较交换，只有一边释放）。线程由 `IoCreateSystemThread` 建立，它对驱动对象持一个引用、线程结束后才放，驱动在线程结束之前不会卸载 [SDK: km/wdm.h:35796][网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/nf-wdm-iocreatesystemthread]。
  - 回到 D0 或启动设备时，上一个线程已经结束才启动新线程；未结束时写一行 `signal path: the previous signal thread has not exited; …`，不上电、不建线程——两个线程不能同时管控制器。
- 启动序列与收尾序列持设备上下文里的一把互斥体（`PathMutex`，`KMUTEX`）执行：PnP 与电源回调在 `ks.sys` 的线程上进入，关机通知在关机线程上进入，两者可能同时到达。启动序列只建线程；上电与写 EDID 在信号线程上、`PathMutex` 之外进行，持单飞闸（等闸期间收到退出请求即放弃）。收尾序列先停线程：线程正在上电或写 EDID 时做完当前这一段（两段寄存器序列本身不等外部事件）再看退出请求，上电之后、写 EDID 之前收到退出请求时不再写，退出后由收尾序列按 `CtrlState` 撤销 HPD 并下电；这一段超过等线程的 2 秒时按上文"线程不退出时的收尾"处置。
- 禁用设备时 PnP 依次发查询移除与移除；`ks.sys` 在移除请求（`IRP_MN_REMOVE_DEVICE`）里先调本驱动的停止回调、再调移除回调，日志依次是 `stop device` 与 `remove device` 两行（开发板实测：转储里移除线程的栈是 `IopRemoveDevice` → `ks.sys` → `HrxStopDevice`）。本驱动的查询停止与查询移除一律同意，各写一行 `query stop device: allowed`、`query remove device: allowed`；本驱动没有拒绝移除的条件。取消停止与取消移除（栈里另一层或某个应用拒绝了移除）各写一行，设备仍正常工作。日志里没有 `query remove device` 一行而设备仍是 `OK`，说明请求没有到达本驱动的回调。设备节点没有可禁用位时 PnP 不发这些请求；驱动在 `IRP_MN_QUERY_PNP_DEVICE_STATE` 里清 `PNP_DEVICE_NOT_DISABLEABLE`，见 [采集驱动](../README.md#禁用设备)。
- 关机路径：
  - 登记：启动设备时用 `IoRegisterShutdownNotification` 登记关机通知，移除设备时撤销。登记失败只写原因，关机时由进入 D3 收尾。
  - 时机：系统关机或重启时，I/O 管理器在文件系统关闭与各设备进入 D3 之前发出 `IRP_MJ_SHUTDOWN`（按 `IoRegisterShutdownNotification` 与在文件系统关闭之后才通知的 `IoRegisterLastChanceShutdownNotification` 两者的区别推断，未在开发板上取证）[推断]。
  - 原则：关机时停下本驱动的线程与中断，不等外部事件。`PathMutex`、信号线程的退出与单飞闸各最多等 2 秒；等不到就写一行原因（`shutdown: a start or stop sequence still runs after 2000 ms; …`、`shutdown: the signal thread still runs 2000 ms after the exit request; …`），接着做其后的步骤。等不到 `PathMutex` 时不访问硬件。
  - 信号线程不在 2 秒内退出时，第 3 步按"线程不退出时的收尾"：取到单飞闸就撤销 HPD 与下电，闸一直不放；取不到不访问硬件，HPD 与电源保持原样。
  - 次序：停止帧 DMA → 停信号线程 → 断开 5V 的 GPIO 中断 → 撤销 HPD → 下电（下电步骤表：先 `PHY_CONFIG` 的两位使 PHY 复位并断电，再恢复 GRF、IOC 与时钟）→ 落盘并关日志文件。帧 DMA 最先停，与停止设备、意外移除、移除、进入 D3 同一次序：下电关闭接收控制器的时钟并置复位，DMA 开着时控制器仍在向内存写帧；停止帧 DMA 在等 `PathMutex` 之前，取闸与等最后一次中断各有自己的时限（[帧 DMA](../frame-dma/design.md) 的"停止"）。信号线程先于其余步骤停，是因为它是唯一在轮询中访问接收控制器的执行体；PHY 在时钟之前关。断开 5V 中断不访问接收控制器，线程没有退出时也做。
  - 日志：开始时写 `shutdown: start (control state N, signal thread …, 5V interrupt …)` 并同步落盘；停止帧 DMA 之前写 `shutdown: stop the frame DMA first (open N)`（N 为 1 时随后有帧 DMA 的 `dma: stop done …`）；第 1 步写 `shutdown: step 1 of 3: …` 后直接等线程，第 2、3 步之前写 `shutdown: step K of 3: …` 并同步落盘；最后写 `shutdown notification done (control state N, T ms in total)` 与 `shutdown: log file closed; later lines stay in the memory ring`。日志文件跨开机追加，下一次开机后读 `C:\rock5t\hdmirx\logs\hdmirx-kernel.log` 中上一次开机的最后几行，即可知道关机停在哪一步；最后一行是 `log file closed` 说明本驱动的关机通知已做完。
  - 第 1 步之前不落盘：等线程的 2 秒自退出请求起算，同步落盘（写穿的写入与 `ZwFlushBuffersFile`）不计在这一步里；第 1 步只等待、不访问硬件，不会使整机停住。开发板实测：落盘排在等待之前时，第 1 步从开始到超时用了 4.8 秒；等待的时限是 2 秒，其余约 2.8 秒花在落盘上 [推断]。
  - 关日志文件之后，驱动不再打开、写入文件，也不再排落盘的工作项，日志行只进内存环与内核调试输出。原因：此后到达的进入 D3 在文件系统关闭之后，对已关闭的文件系统发起写入的后果未知 [推断]。
  - 系统关机的进入 D3（目标系统状态为 S5，或关机类型为关机、重启、断电）到达而此前没有收到关机通知时，驱动先停文件 I/O（写一行 `set power: D3 for a system shutdown without the shutdown notification; …`，此后的行只进内存环），再走收尾序列。
  - 收到关机通知之后，系统发来的进入 D3 通常不再有事可做（线程已停、控制器已下电）。关机通知时线程没有退出的，进入 D3 再查一次线程（不再等 2 秒），已结束就放掉留着的闸。回到 D0 时不启动信号线程。
- 收尾时若另一个诊断请求正在运行，驱动等它结束（上限 2 秒）再撤销 HPD 与下电；等不到就写一行原因，不下电，停止设备也不解除映射——上电、下电与探测始终经同一个单飞闸互斥。启动设备与回到 D0 时同样等它结束（同一个上限 2 秒）：等不到就写一行原因，不上电、不建线程，设备仍然启动。

## HRX-CAP-CTRL-EDID EDID

### 内容

EDID 由纯函数按档位生成，共 2 块、256 字节，不复制 Linux 驱动的 EDID 字节：

| 项 | 第 0 档（缺省） | 第 1 档 |
|---|---|---|
| 制造商 ID | `RKP`，与瑞芯微厂商驱动缺省 EDID 的制造商 ID 相同 | 同左 |
| 产品名（显示器名称描述符） | `ROCK 5T HDMI` | 同左 |
| EDID 版本 | 1.3，数字输入 | 同左 |
| 首选时序（第 1 个详细时序描述符） | 1920×1080 60 Hz，148.5 MHz | 同左 |
| 第 2 个详细时序描述符 | 1280×720 60 Hz，74.25 MHz | 同左 |
| 范围限制描述符 | 场频 24～60 Hz，行频 15～68 kHz，像素时钟上限 300 MHz | 场频 24～60 Hz，行频 15～136 kHz，像素时钟上限 600 MHz |
| 既定时序与标准时序 | 640×480、800×600、1024×768、1280×1024、1600×900 的 60 Hz | 同左 |
| CTA 扩展块头 | 基本音频、YCbCr 4:4:4、YCbCr 4:2:2 三位置 1，1 个原生详细时序 | 同左 |
| 视频数据块（VIC） | 16（原生）、31、34、33、32、4、19、2、3、17、18、1、95、94、93 | 另加 97、96 |
| 音频数据块 | 1 个短音频描述符：LPCM，2 声道，32、44.1、48 kHz，16、20、24 位 | 同左 |
| 扬声器分配数据块 | 左前、右前 | 同左 |
| HDMI 厂商数据块（OUI `0x000C03`） | 物理地址 1.0.0.0；不声明深色；TMDS 上限 300 MHz | 物理地址 1.0.0.0；不声明深色；TMDS 上限 340 MHz（该块能表示的上限） |
| HDMI 论坛厂商数据块（OUI `0xC45DD8`） | 无 | 版本 1，TMDS 字符率上限 600 MHz，`SCDC_Present` = 1 |
| 视频能力数据块 | RGB 与 YCC 的量化范围可选（`QS` = 1、`QY` = 1） | 同左 |

- 另有五种诊断用变体（`hrx_edid.h` 的 `HrxBuildEdidVariant`）：首选 720p、不声明 YCbCr、没有 CTA 扩展块、SAD 只声明 44.1 kHz、QS=0。变体只经诊断请求 `REPLUG` 生效，不写入注册表；设备重启（每次 bring-up）写回 `EdidProfile` 的缺省档位。
- 不声明深色（每分量 10 位以上）与 HDR：接收控制器把 RGB 与 4:4:4 按 8 位存储，见 [platform.md](platform.md)。
- 不声明 4:2:0 能力映射。信号源按 RGB、4:4:4 或 4:2:2 发送 4K 60 Hz（594 MHz，在第 1 档上限内）。信号源仍发送 4:2:0 时，接收与存储仍然正常进行。
- 每块的最后一个字节是校验和：该块 128 字节之和为 0 模 256。

### 写入与回读

1. 当前为 `IDLE` 或诊断请求的 `power on` 之后，且"能否访问"通过。
2. 撤销 HPD，记下时刻。
3. 按下面的十项设好 DDC 从机一侧、把 256 字节写进存储，并把 `EDID_WRITE_EN` 与 `EDID_READ_EN` 清 0。
4. 每遍读之前等待 10 ms：读第一遍（仅记录），再读第二遍，以第二遍与生成的字节逐个比较。相同则保存"已写入"标记与档位；不同则写出第二遍第一个不同的偏移与两个值，HPD 保持撤销，返回 `STATUS_DEVICE_DATA_ERROR`。判定之后两个使能位都是 0，无论成败。

寄存器序列是 `hdmirx/hrx_calc_phy.h` 的纯函数 `HrxBuildEdidWritePlan` 生成的十项，驱动按它逐项执行；主机单测按这十项核对寄存器、掩码、写值与次序：

| 项 | 寄存器 | 改动的位（掩码） | 写入值 | 作用 |
|---|---|---|---|---|
| 1 | `PHY_CONFIG` | `0x3` | 0 | 清 `PHY_RESET` 与 `PHY_PDDQ`（读改写，`HDMI_DISABLE` 不动）：PHY 出复位与上电后 DDC 从机才应答线上读取 [推断]（候选原因，待确认） |
| 2 | `HDCP2_CONFIG` | `0x6` | `0x2` | HDCP 2.x 开关的覆盖使能 1、覆盖值 0（主线的写法；bit0 `HDCP2_SWITCH_LCK`、bit12 `HDCP2_CONNECTED` 不动） |
| 3 | `I2C_SLAVE_CONFIG1` | `0xFFFF` | `0x8015` | DDC 从机的 SDA 输出保持 `0x80`（`[15:8]`）与输入保持 `0x15`（`[7:0]`），其余位不动 |
| 4 | `SCDC_REGBANK_CONFIG0` | `0xFF` | `0x01` | SCDC 寄存器组的接收端版本 1 |
| 5 | `MAINUNIT_0_INT_CLEAR` | — | `0x04000000` | 先读 `MAINUNIT_0_INT_STATUS`，再清其中的 bit26 `TIMER_BASE_LOCKED`；组里其余事件位不动 |
| 6 | `GLOBAL_TIMER_REF_BASE` | 整字 | `428571429`（`0x198B7B25`） | 写参考时钟的频率；不回读 |
| 7 | `MAINUNIT_0_INT_STATUS` | 读 bit26 | — | 每 1 ms 读一次，至多 20 ms，等 `TIMER_BASE_LOCKED` 为 1；等不到只写一行 W 级日志，序列继续 |
| 8 | `DMA_CONFIG11` | `0x1FF` | `0x0D0` | 从地址 `0x50`、`EDID_WRITE_EN` = 1、`EDID_READ_EN` = 0 |
| 9 | `DMA_CONFIG10` | — | 256 个字节 | 每写一次存一个字节，写入位置从第 0 字节起 |
| 10 | `DMA_CONFIG11` | `0x180` | 0 | `EDID_WRITE_EN` 与 `EDID_READ_EN` 都清 0 |

- 第 2～7 项是两份 Linux 驱动在信号源读 EDID 之前对 DDC 从机一侧做的设置，次序照主线的子模块初始化（`hdmirx_submodule_init`：`HDCP2_CONFIG`、`hdmirx_scdc_init`、`hdmirx_controller_init` 里的定时器基准）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1197-1206][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:803-813][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:993-1008]；逐项依据见"DDC 从机的时序与引脚"一节。它们放在写 EDID 的序列里，不放进上电步骤表：置 HPD 的前提是本序列已执行并校验一致，因此每一次置 HPD 之前它们都已写好，与厂商驱动在接上处理里"先做这几项、后置 HPD"的次序相同；写时 HPD 已撤销，信号源不在读。它们都是接收控制器自身的寄存器，下电恢复表里的复位把它们恢复为复位后的值，与 EDID 存储一样不需要单独的恢复步。
- 第 5 项不可省：开发板实测上电之后 `MAINUNIT_0_INT_STATUS` 已是 `0xC40000C3`，bit26 已为 1。不先清这一位，第 7 项会把复位后留下的锁定当成本次写入的锁定。
- 第 6 项不回读：两份 Linux 驱动对 `GLOBAL_TIMER_REF_BASE` 只写不读，接收控制器没有读过的偏移不读（[registers.md](../../../external/rk3588-hdmirx/registers.md#访问规则) 的警告）。写入是否生效看第 7 项的锁定位。
- 第 7 项不打开 `MAINUNIT_0_INT_MASK_N` 的 bit26（本模块不用 `hdmi` 中断）。屏蔽关闭时状态位是否记录事件未验证 [推断]；等不到锁定时日志写出状态与屏蔽寄存器的读数，供上板判断。两份 Linux 驱动等不到锁定时同样只写错误日志 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1006-1008][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1664-1671]。锁定位留在状态寄存器里，`hrxdiag ddc` 可以再读到。
- 第 8 项的读回：开发板实测写入 `0x600100D0` 后读回 `0x60010050`，bit7 `EDID_WRITE_EN` 读回为 0，而随后写的 256 个字节都进了存储、两遍回读一致。因此写使能读回恒为 0，读回与写入不符是正常现象，不能据读回判断写使能是否置起 [推断]；第 10 项照样把它写 0。`[31:9]` 的 `0x60010000` 含义未查到，两份 Linux 驱动与本模块都用读改写保留它。
- 第 1 项与上电第 20 步相同：上电已清过这两位时这项是幂等的读改写（回读仍是 `0x100`），保证从任何入口写 EDID 之前 PHY 都已出复位、不在掉电态。它是防御性的冗余：上电第 7、8 步的复位把 `PHY_CONFIG` 复位为缺省 `0x103`，清位必须排在第 19 步之后。两份驱动的次序不同：主线在 `hdmirx_init` 先清这两位，探测时再写缺省 EDID [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2396][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:3053]；厂商在 `hdmirx_power_on` 里先 `pm_runtime_get_sync`（其中的 `hdmirx_runtime_resume` 写缺省 EDID），返回后才清位 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4254][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4158-4164]。

- 写完之后的校验是 `hdmirx/hrx_calc_phy.h` 的纯函数 `HrxVerifyEdidWrite`，带"等待若干毫秒"与"读出 256 个字节"两个回调：等待 `HRX_EDID_SETTLE_MS`（10 ms）、读第一遍、等待 `HRX_EDID_SETTLE_MS`、读第二遍，以第二遍判定。驱动侧"读出 256 个字节"用 `HrxHwEdidReadback`，与 `hrxdiag edid read` 同一条读路径（从两个使能位都是 0 开始、读完再清 0）；"等待"用上电步骤表已在用的延时。主机单测在模拟存储上核对四种读起点组合。
- 开发板实测：写完之后紧接着的那一遍读从第 1 字节起，与写入的字节错开一位；再读一遍时从第 0 字节起。第一遍错开一个字节是开发板现象，原因未查明 [推断]。候选只有两种：与上一次写的间隔过短（写序列里约 8 µs，`hrxdiag edid read` 至少 1 秒）；此前没有经过一次读使能周期（`EDID_READ_EN` 0→1→0）。以第二遍判定对两种原因都成立，两遍的相等数与前 8 字节也写进日志，供上板区分。
- 掩码是位在寄存器里的取值，不是位号：两个使能位是 bit7、bit8，掩码 `0x180`，与从地址字段合起来是 `0x1FF`。写或清使能位时只改 `0x180` 这一段，从地址 `0x50` 一直留着，与两份 Linux 驱动的读改写相同。两笔 `DMA_CONFIG11` 从 0 起算时，掩码以内的值依次是 `0x0D0`、`0x050`。掩码以外的位保持原值。
- 每一项写一行日志。读改写的六项（第 1～4、8、10 项）执行后回读该寄存器，写 I 级 `edid: step N <寄存器> wrote 0x… (mask 0x…, bits 0x…) read 0x… (was 0x…)`，`was` 是写之前的原值（上电后第一次写 EDID 时即复位后的取值）；第 5 项写 `edid: step 5 MAINUNIT_0_INT_CLEAR wrote 0x04000000 (status +0x5010 before 0x…, after 0x…)`；第 6 项写 `edid: step 6 GLOBAL_TIMER_REF_BASE wrote 0x198B7B25 (428571429), not read back …`；第 7 项等到时写 I 级 `edid: step 7 MAINUNIT_0_INT_STATUS bits 0x04000000 set after N ms (read 0x…)`，等不到时写 W 级 `… not set within 20 ms (read 0x…, MAINUNIT_0_INT_MASK_N 0x…: …) -> continuing`；写 256 字节的一项写 `edid: step 9 DMA_CONFIG10 wrote 256 bytes`。两遍读各写一行 I 级日志：`edid: readback pass 1: N of 256 bytes equal, first 8 bytes …`、`edid: readback pass 2: …`。判定一致时写一行 `edid: profile N written, 256 bytes verified`；判定不一致时写一行 E 级 `edid: readback mismatch at byte … wrote 0x… read 0x… (pass 2: N of 256 bytes equal, K distinct values)`，偏移、两个值、相等数与第二遍读出的不同取值个数都取第二遍。
- 每一次回读（写入后的两遍、`hrxdiag edid read`、下一节的存储核对）另写一行 I 级 `edid: read 256 bytes back (hpd N; DMA_CONFIG11 before 0x… after 0x…; DMA_STATUS14 first words 0x… 0x… 0x… 0x…)`：读使能之前与清使能之后的 `DMA_CONFIG11`、头 4 次读 `DMA_STATUS14` 的整字（高 24 位的含义未查到，整字记下供判断读位置是否前进）与当时的 HPD 电平。读使能为 1 期间不读别的寄存器：两份 Linux 驱动的注释写明使能位不清 0 会影响其他寄存器的读写 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:590-597]，读使能期间读 `DMA_CONFIG11` 可能占掉一个字节 [推断]。
- 比较是 `hdmirx/hrx_calc_phy.h` 的纯函数 `HrxEdidCompare`：相等的字节数、第一个不同的偏移与两个值、读出的字节里不同取值的个数。不同取值只有 1 个，说明每次读都取得同一个字节（读位置没有前进或读数据没有更新）；读起点错开或个别字节不对时，读出的仍是 EDID 的字节，取值有几十个。
- 撤销 HPD 之后依次执行十项序列，序列之外不插其它寄存器访问；写入之前落盘（`HrxLogPersist`），由守卫完成。

### 存储核对与线电平

写入时的校验只证明置 HPD 之前存储读得出写入的字节。信号源读 EDID 失败之后，要分清是存储的内容变了、存储一侧读不出，还是 DDC 从机拉住了总线，因此在下列时刻把存储读回、与写入的档位比较，并采样一次 DDC 两根线与 HPD 脚的电平。核对只写日志，不改 EDID 的已写入标记，也不改变是否置 HPD——置 HPD 的前提仍是写入时的校验一致。

| 时刻 | 调用者 | 标签 |
|---|---|---|
| `hrxdiag edid read` 读出之后 | EDID 属性（只比较已读出的字节，不再读一遍） | `edid read` |
| `hrxdiag hpd on` 置位之前（补足 143 ms 之后） | HPD 属性 | `before hpd on` |
| `hrxdiag hpd off` 撤销之后 10 ms | HPD 属性 | `10 ms after hpd off` |
| `hrxdiag hpd off` 撤销之后 1000 ms | HPD 属性 | `1000 ms after hpd off` |

- 撤销之后核对两次：10 ms 时信号源可能还在输出 TMDS；1000 ms 时信号源已关掉输出（开发板实测：本板的显示驱动看到 HPD 撤销之后约 120 ms 关掉第二个口的输出）。两次结果不同，说明读不出与信号源是否在输出有关；两次一样坏，说明存储一侧停住了。撤销因此多用约 1 秒。
- 回读走 `HrxHwEdidReadback`（与写入后的校验同一条路径，守卫与落盘相同）；每次核对之前重读快照交给守卫。比较用 `HrxEdidCompare`，档位取最近一次写入的档位（`EdidActiveProfile`）。没有写过 EDID 时，`edid read` 写一行 `edid: check edid read: not compared, no EDID written since the driver started`，HPD 的三次核对不做（置位本来就要求已写入）。
- 日志：一致时 I 级 `edid: check <标签> (hpd N): 256 of 256 bytes equal profile P; <线电平>`；不一致时 W 级 `edid: check <标签> (hpd N): profile P mismatch, M of 256 bytes equal, first at byte X: want 0x… read 0x…; all 256 bytes read 0x…`（只有一个取值时）或 `…; K distinct values`，末尾同样是线电平。回读被守卫拒绝时写 `edid: check <标签>: not read back (status 0x…), not compared`。

线电平采样（`hrx_calc_pwr.h` 的 `HrxGpio3Readable`、`HrxDdcBusCount`，`hrx_hw.c` 的 `HrxHwDdcBusText`）：

- 读 GPIO3（`0xFEC40000`）的 `EXT_PORT`（`+0x70`）：`GPIO3_D2`（SCL）是 bit26，`GPIO3_D3`（SDA）是 bit27，`GPIO3_D4`（HPD 输出）是 bit28。只读，不写 GPIO3 的任何寄存器。
- 读之前查 `CLKGATE_CON(17)` bit2（`PCLK_GPIO3`）为 0；时钟关闭时读 GPIO3 会让整机停止响应。GPIO3 不在自映射块表里：采样时临时映射一页，读完解除，块表与 STATE 出参的布局不变。
- 一次采样读 64 次、间隔 10 µs（共约 0.64 ms，长于标准模式下一个单字节读的约 0.4 ms），记三个脚各自为低的次数：`ddc lines low in 64 samples: scl N sda N, hpd pin N (gpio3 EXT_PORT first 0x…)`。不能采样时写原因：`ddc lines not sampled (PCLK_GPIO3 gated off: CLKGATE_CON(17) reads 0x…)` 或映射失败。
- 四个脚复用为接收控制器的功能 5 之后，GPIO 的 `EXT_PORT` 仍反映脚上的电平（开发板实测，依据见下文"Linux 下同一接法的对照"中线电平一条：SDA 被拉住与放开时，线两端的两个位随总线一起变）。HPD 脚另作自校：置位时应读高（`hpd pin 0`）、撤销时应读低（`hpd pin 64`）；不随 HPD 变化时，SCL 与 SDA 的读数不能用。
- `hrxdiag ddc` 另写一行 `ddc: hpd N, ddc lines low in 64 samples: …`，出参另带 `SYS_GRF 0x384`，工具解码 bit10 `HDMIRXPHY_SRAM_INIT_DONE`。
- HPD 置位后的分时采样见"HPD"一节：PHY 前后各一次，另在 50、150、300、600、1200、2500 ms 各一次。先用 `before phy` 与 `after phy` 判断 SDA 是否由 PHY 序列改变，再用 50/150 ms 两点对照发送端约 100 ms 开始读 EDID，后续各点判断它是否一直为低。

DDC 从机与 EDID 读口的解锁复位（针对 SDA 一直为低、撤销 HPD 后读回同一个字节）：

- 检索了两份驱动的 `hdmirx_reset_dma`、`hdmirx_reset_all`、`GLOBAL_SWRESET_REQUEST`、`GLOBAL_SWENABLE`、`DMA_CONFIG11`、`EDID_READ_EN`、`EDID_WRITE_EN`、`I2C_SLAVE_CONFIG1`、`PHY_RESET`、`PHY_PDDQ`、`HDMI_DISABLE`，以及 [registers.md](../../../external/rk3588-hdmirx/registers.md) 的"访问规则""控制与状态寄存器""帧 DMA 与 EDID 寄存器""EDID 与热插拔""信号变化与拔出"。没有专门的 DDC 从机复位位。`hdmirx_reset_dma` 只复位 `axi`，用于帧 DMA；`GLOBAL_SWRESET_REQUEST` bit12 是数据通路复位，`GLOBAL_SWENABLE` 是子模块使能，都不作为 DDC 解锁手段 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:201-206][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:555-563]。
- 最小的有依据的整体软复位是脉冲 `axi`、`apb`、`ref`、`biu` 四根接收控制器复位，不关 `PD_VO1`，不关时钟，也不恢复引脚复用或 GRF。主线 `hdmirx_enable` 在时钟打开后脉冲这四根线，厂商 `hdmirx_reset_all` 做同样的四次置位与撤销；厂商的 `RK_HDMIRX_CMD_SOFT_RESET` 直接调用它，不是整段下电 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2490-2513][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:565-578][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:2638-2650]。四根线分别映射到 `SOFTRST_CON(61)` bit9～11 与 `SOFTRST_CON(59)` bit7，名称均为 HDMI RX 专用；相邻的 HDCP1、VO1 与显示输出复位位不动 [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:580-584][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:602-604]。`SRST_P_S_HDMIRX` 不在两份设备树的四根复位列表里，只在复位后核对它已撤销，见 [registers.md](../../../external/rk3588-hdmirx/registers.md#访问规则)。

`hrxdiag ddc reset` 执行 `HrxBuildDdcResetPlan` 的 13 步；它是"下电步骤表"中与本故障有关的最小字段集合，不执行整段下电与上电：

| 步 | 动作 | 恢复或核对的内容 |
|---|---|---|
| 1～2 | `SOFTRST_CON(61)` bit9～11、`SOFTRST_CON(59)` bit7 置 1 | 断言 `axi`、`apb`、`ref`、`biu`；高 16 位写使能只覆盖这些位 |
| 3 | 等 150 µs | 与两份 Linux 驱动相同 |
| 4～5 | 上述两组位清 0 | 撤销四根复位 |
| 6 | 再等 150 µs | 与两份 Linux 驱动相同 |
| 7 | 重读访问判定寄存器 | `PD_VO1`、全部需要的时钟与 `P_S_HDMIRX` 仍可访问 |
| 8 | `PHY_CONFIG` 的 bit0、bit1 清 0 | 从复位后的 `0x103` 恢复到上电后的 `0x100`；`HDMI_DISABLE` 保持 1，不在此处重做 PHY |
| 9 | `VCCIO3_5_IOC 0x23C` bit2、bit3 置 1 | SCL、SDA 的施密特输入保持并核对为打开 |
| 10 | `HDCP2_CONFIG` 掩码 `0x6` 写 `0x2` | 恢复开关覆盖使能 1、覆盖值 0 |
| 11 | `I2C_SLAVE_CONFIG1` 低 16 位写 `0x8015` | 恢复 SDA 输出/输入保持值 |
| 12 | `SCDC_REGBANK_CONFIG0` 低 8 位写 1 | 恢复 SCDC 接收端版本 |
| 13 | `DMA_CONFIG11` 掩码 `0x1FF` 写 `0x50` | 从地址恢复为 `0x50`，空闲时 `EDID_READ_EN`、`EDID_WRITE_EN` 都为 0 |

- 前后各采一次 64 次线电平，并经同一条 `HrxHwEdidReadback` 路径各读一次 256 字节；读使能只在一遍回读期间置 1，读完再清 0。两次都与最近写入的档位比较，不重写 EDID。结果一行写 `ddc reset: …`，含步骤、失败步、前后 SCL/SDA 低电平次数、前后相等字节数与读状态、恢复后的寄存器。复位后 256 字节一致且已知采样中 SDA 不再持续为低才成功；否则返回 `STATUS_DEVICE_DATA_ERROR` 或实际失败状态。
- HPD 已置位时先撤销，复位后保持撤销。四根复位同时使中断设置回到复位值，因此 `PhyInterruptsClosed` 清 0；下一次 `hpd on` 或 `hrxdiag phy` 重做 22 步中断初始化和完整 PHY 配置。
- `hpd off` 在 1000 ms 存储核对之后再采一次线电平。只有 SDA 在 64 次采样中全部为低才自动执行一次上述复位，并先写原因行 `hpd off: SDA still low in 64 of 64 samples after 1000 ms …, running ddc reset once`。采样失败不猜故障、不写复位；自动复位失败时 HPD 属性返回该错误。每次撤销至多自动执行一次。
- 不选择更小的 `axi` 单线复位或数据通路复位：两份驱动只把它们用于帧 DMA 或视频数据通路，没有依据证明它们能放开 DDC 从机。四根线整体软复位是目前查到的比"下电、上电、核对存储"更小且有 Linux 用法依据的做法；能否放开本次故障由开发板前后采样与存储比较判定，不预先当成已证实结论。

判读（开发板上按标签逐行看）：

| 读回 | 线电平 | 判断 |
|---|---|---|
| `before hpd on` 一致，`10 ms after hpd off` 或 `edid read`（HPD 置位、信号源读过之后）不一致且只有一个取值，`1000 ms after hpd off` 一致 | — | 存储内容没变，信号源输出时存储一侧读不出；与信号源输出 TMDS 时 PHY 未配置（`HDMI_DISABLE` 为 1）有关的可能最大 [推断] |
| 三次 HPD 核对都不一致且只有一个取值 | SCL 或 SDA 一直为低 | DDC 从机停在一次传输中间、拉住总线，存储一侧随之停住；撤销 HPD 解不开 |
| 三次 HPD 核对都不一致且只有一个取值 | 两根线都为高 | 存储一侧停住，总线空闲；与 Armbian 下同一接法的寄存器读数对照，读哪些寄存器见 [testing.md](testing.md) |
| 不一致且有几十个取值 | — | 存储内容变了或读起点错开：按第一个不同的偏移、相等的字节数与回读一行的 `DMA_STATUS14` 整字查 |
| 全部一致 | — | 存储一直读得出；信号源读不到的原因在 DDC 线上的时序，与存储无关 |

### DDC 从机应答 EDID 读取的条件

信号源经线上 DDC（I2C，从地址 `0x50`）读 EDID 时，接收控制器要同时满足下表各项。前十项由本模块的寄存器写入设置；后两项由 EDID 与 HPD 的次序以及 5V 状态保证。哪几项是线上应答的必要条件，开发板上尚未确认；表中各项按两份 Linux 驱动在信号源读 EDID 之前的设置补齐。

| 条件 | 本模块在哪一步满足 | 说明与依据 |
|---|---|---|
| DDC 的 SCL 与 SDA 引脚复用与上下拉 | 上电第 13、15 步 | `GPIO3_D2`、`GPIO3_D3` 选功能 5，四个脚不上拉不下拉；插头侧的 DDC 由信号源的 5V 供电 |
| DDC 两脚的施密特输入 | 上电第 21 步 | 厂商设备树给这两个脚设 `pcfg_pull_none_smt`，见下一节 |
| 接收控制器的时钟与复位 | 上电第 1～11 步，第 19 步核对"能否访问" | `ACLK_HDMIRX`、`PCLK_HDMIRX`、`CLK_HDMIRX_REF` 与复位都已就位才访问 |
| PHY 状态：`PHY_CONFIG` 的 `PHY_RESET` 与 `PHY_PDDQ` 清 0 | 上电第 20 步，EDID 序列第 1 项 | 该寄存器复位后的读数是 `0x00000103`（两位都是 1）；清位与写缺省 EDID 的先后按驱动分开：主线先清位、探测时再写缺省 EDID [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2396][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:3053]；厂商先经 `pm_runtime_get_sync` 写缺省 EDID、返回后才清位 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4254][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4158-4164] |
| HDCP 2.x 开关的覆盖：`HDCP2_CONFIG` 覆盖使能 1、覆盖值 0 | EDID 序列第 2 项 | 主线在子模块初始化里写，注释写明不写会出错 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1197-1206]；厂商在接上处理里、置 HPD 之前的 `hdcp_start` 中置覆盖使能 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx_hdcp.c:171-185][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3433-3438] |
| DDC 从机的 SDA 保持值：`I2C_SLAVE_CONFIG1` 输出保持 `0x80`、输入保持 `0x15` | EDID 序列第 3 项 | 两份 Linux 驱动在置 HPD 之前都写这两个值 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:803-813][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1462-1472]；开发板实测复位后已是 `0x00008015`。写与不写没有差别；这组值配信号源的 SCL 时序是否合适未定，见下一节"保持值的计数时钟" |
| SCDC 接收端版本：`SCDC_REGBANK_CONFIG0` = 1 | EDID 序列第 4 项 | 与上一项在同一个函数里写；只影响 SCDC（从地址 `0x54`）的内容 |
| 定时器基准：`GLOBAL_TIMER_REF_BASE` = 428571429，等 `TIMER_BASE_LOCKED` | EDID 序列第 5～7 项 | 两份驱动在子模块初始化里写 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:993-1008][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1652-1671]；厂商在置 HPD 之前 |
| DDC 从机地址 `0x50` 与 EDID 存储的两个使能位 | EDID 序列第 8～10 项 | `DMA_CONFIG11` 的 `[6:0]` 写 `0x50`，第 10 项只清 `0x180`，从地址保留；读写完之后两个使能位都是 0 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:562-597] |
| 信号源供电的指示：`SCDC_CONFIG` 的 `POWERPROVIDED` | HPD 置位后的 PHY 步骤表第 11 步；状态机进入 `WAIT` 时复用同一函数 | 两份驱动在接上处理里置 1，厂商在置 HPD 之前 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2203-2215][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3433-3438]；本模块只在 5V 去抖为有时执行该步 |
| HPD 的先后 | HPD 表 | 写 EDID 之前撤销 HPD；第二遍校验通过之后才置 HPD，信号源看到 HPD 才读 EDID |
| 5V 有效 | 状态机（`IDLE` 去抖后有 5V 才进入 `WAIT`）与 HPD 表 | 插头没有信号源时 DDC 与 HPD 都没有电 |

两份 Linux 驱动在置 HPD 之前打开的时钟与解除的复位，逐项与"上电步骤表"对照如下。主线在 `hdmirx_probe` 调 `hdmirx_enable`，先 `clk_bulk_prepare_enable`，再同时脉冲四根复位，然后才 `hdmirx_init`；厂商在探测的 `hdmirx_power_on` 经 `pm_runtime_get_sync` 进入 `hdmirx_runtime_resume`，按同一次序打开时钟、脉冲复位、写 EDID [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2944-3003][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2490-2513][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4952-5026][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4226-4254]。

| 资源 | 主线设备树与使能次序 | 厂商设备树与使能次序 | 本模块上电步骤 | 判断 |
|---|---|---|---|---|
| `aclk`（`ACLK_HDMIRX` 及根时钟） | 七路 bulk 时钟之一，在复位前打开 | 同左 | 第 1 步选 CPLL、÷3，第 3 步打开根时钟，第 4 步打开 `ACLK_HDMIRX` | 相同，不补 |
| `cr_para`（`CLK_CR_PARA`） | 同上 | 同上 | 第 2 步选 24 MHz 晶振，第 6 步打开门控 | 相同，不补 |
| `pclk`（`PCLK_HDMIRX`） | 同上 | 同上 | 第 4 步打开 | 相同，不补 |
| `ref`（`CLK_HDMIRX_REF`） | 同上 | 同上 | 第 4 步打开；父时钟 `aclk_hdcp1_root`、`clk_hdmitrx_refsrc` 只检查不改 | 相同，不补；父时钟还供 HDMI 输出，不能由本模块改频率 |
| `hclk_s_hdmirx`（`PCLK_S_HDMIRX`） | 同上 | 同上 | 第 5 步打开 | 相同，不补 |
| `hclk_vo1`（`HCLK_VO1`） | bulk 打开 | bulk 打开 | "能否上电"第 3 项检查 `CLKGATE_CON(59)` bit9 已打开，不替显示输出开关它 | 读 EDID 前的有效状态相同；取只检查的做法，避免影响显示输出 |
| `audio`（`CLK_HDMIRX_AUD`） | bulk 打开 | bulk 打开 | 本表不打开；由输入音频按 `CLKGATE_CON(61)` bit12～14 独立管理 | 两份 Linux 彼此相同；本模块不让 DDC 上电序列拥有音频时钟。DDC 从机与 EDID 读口不使用音频数据通路，没有依据把首遍超时归到这一项 |
| `axi`、`apb`、`ref`、`biu` 复位 | 四根同时置位，等 150 µs，同时撤销，再等 150 µs | `rst_a/rst_p/rst_ref/rst_biu` 按同一次序脉冲 | 第 7～12 步置位 `SOFTRST_CON(61)` bit9～11 与 `SOFTRST_CON(59)` bit7，使用同样的两次 150 µs | 相同，不补；`0x0E00` 已包含 bit10 的 `apb`，不是只做 `axi` 与 `ref` |
| `P_S_HDMIRX` 复位 | 不在设备树 `resets` 列表 | 同左 | 第 19 步与每次访问前检查 `SOFTRST_CON(65)` bit8 已撤销，不额外脉冲 | 两份 Linux 相同；本模块的访问前检查是额外守卫，不缺上电项 |

- 时钟与复位设备树列表的依据：主线七路时钟与四根复位 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:313-338]；厂商同名七路时钟与 `rst_a/rst_p/rst_ref/rst_biu` [参考: ext-src/rockchip-kernel-6.1-hdmirx/arch/arm64/boot/dts/rockchip/rk3588.dtsi:424-451]。寄存器映射见 [外部组件文档](../../../external/rk3588-hdmirx/README.md#时钟) 与它的"复位"一节，以及 [registers.md](../../../external/rk3588-hdmirx/registers.md#访问规则) 对 `PCLK_HDMIRX`、`PCLK_S_HDMIRX`、`SRST_P_HDMIRX` 的访问警告。两份 Linux 在时钟与复位上没有相互冲突的做法，因此不触发"停下来"；本模块也没有可确定补进上电表的缺项。
- 首遍 EDID 约 1.3 秒的已形成过程：发送端 `RkgDispDdcReadByte` 每次尝试最多等 20 ms、每字节最多三次，整次读取预算 2 秒；超时后的 `RkgDispDdcRecover` 软复位 I2CM，软复位后的第一笔可能提前报完成并交出上一笔的旧字节。连续超时因此既拉长首遍，又使首遍头或校验和错误；第二遍继续在每个字节上付超时与重试代价。开发板实测的约 1.3 秒、约 97 次字节重试和第二遍在几十字节处用完 2 秒与这条路径一致。`driver/dispout_ddc.c` 只读核对，发送端预算与重试不在本模块修改。
- PHY 的逐步同步落盘曾把置 HPD 后的配置推迟并延长到约 737 ms，与首遍重叠；去掉逐步日志与落盘后这段独立延迟应缩短到固定等待和实际 MMIO 时间。可是没有 PHY 配置的开发板实测也出现首遍错误与 SDA 持续为低，PHY 配置不是首超时的唯一原因。时钟与复位对照也未给出缺项；目前能把"慢"归因于逐字节超时与重试，不能把"第一个超时"归因于某个时钟或复位。
- 去掉逐步日志之后的开发板实测（两份日志按 `hpd: asserted` 一行的同基准时间对齐）：PHY 配置在置位后约 340 ms 开始（先等 5V 去抖），62～77 ms 做完，约 494 ms 结束；信号源在置位后约 440～460 ms 看到 HPD，约 535～553 ms 开始读 EDID。SDA 在 300 ms 的采样为高，在 600 ms 的采样已一直为低。PHY 配置因此在信号源开始读之前已经结束，与首遍重叠的解释不成立；SDA 在信号源第一遍读开始后不到 50～80 ms 就被从机拉住。按信号源的超时计数推算，第一遍里先有 41～71 个字节没有超时，之后每个字节都超时一次，见下一节"信号源读 EDID 的过程"。13 步复位能放开 SDA、存储读回一致，但下一次置位后信号源一开始读又同样被拉住。
- 两份驱动在信号源读 EDID 之前还做 PHY 的其余配置（`PHYCREG_CONFIG0`、SRAM 加载、PHY 寄存器、清 `HDMI_DISABLE`）与控制器初始化里的 `CMU_CONFIG0`、`DESCRAND_EN_CONTROL`、`CED_CONFIG`、`DEFRAMER_CONFIG0`（厂商另有 `VIDEO_CONFIG2`、`VMON_CONTROL`）。本模块由 HPD 置位后的"PHY 与子模块"步骤表补齐前五项及 `DEFRAMER_CONFIG0`，不取厂商另有的两项视频时序设置，理由见该节对照表。厂商驱动也在置 HPD 之后才做 PHY 配置 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3438-3439]。关闭全部中断与 `VO1_GRF` 的 HDCP1 两项见"与 Linux 驱动的次序差别"。
- 线上应答发生在清位之后。依据：本模块清位之前，信号源经线读 EDID 全部超时、0 字节（开发板实测）；主线驱动在清位之后才写缺省 EDID（`hdmirx_init` 与 `hdmirx_load_default_edid`）；厂商驱动先写缺省 EDID，其 `hdmirx_runtime_resume` 里的 `schedule_delayed_work_on` 由 `pm_runtime_get_sync` 调起，早于 `hdmirx_power_on` 的清位，该工作调度时延迟 2000 ms，在清位之后才运行（其中的 `hdmirx_plugin` 置 HPD）[参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4158-4164][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4254][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4270-4277][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3422-3438]。
- 上电第 20 步与 EDID 序列第 1 项不清这两位时，信号源仍能检测到连接并点亮，但经线读 EDID 全部超时、0 字节。候选原因是 DDC 从机在 PHY 复位与掉电态下不应答 [推断]，待确认；依据是清位前读 EDID 全部超时，以及主线在清位之后才写缺省 EDID。
- 上表各项都满足不等于信号源读得到 EDID。开发板实测：本板第二个 HDMI 输出口经线接 HDMI 输入口，开发板运行 Armbian，两端都由厂商驱动控制，上表各项由厂商驱动按它自己的次序设置，信号源同样读不到 EDID（10 轮读取共 438 次超时、0 次 NACK）。这一接法读不到 EDID 的原因因此不在本模块与 Linux 驱动的设置差别里；对照的过程、它排除了什么、没有检验什么，见下一节"Linux 下同一接法的对照"与"成因"。

### DDC 从机的时序与引脚

开发板实测：本板第二个 HDMI 输出口经线接 HDMI IN，`power on`、`edid write 0`、`hpd on` 之后，信号源（本板 GPU 的 I2CM）检测到连接并点亮 1080p60，读 EDID 时 0 次 NACK，但 2 秒内 97 次字节超时、96 次字节重试；块 0 第一遍读完 128 字节，头或校验和不对，第二遍读到第 67 字节（另一轮第 98、第 5 字节）时用完 2 秒；`hpd off` 再 `hpd on` 一轮同样。同一个信号源接显示器时 0 次超时。写 `I2C_SLAVE_CONFIG1` 前后结果相同：上电复位后它已是 `0x00008015`，写入前后不变。这一组读数是在不开施密特输入、不写 `HDCP2_CONFIG`、`SCDC_REGBANK_CONFIG0`、定时器基准与 `POWERPROVIDED` 时取得的。

信号源读 EDID 之前，两份 Linux 驱动与本模块对 DDC 从机所做的设置逐项对照如下。"开发板读数"一列取自上面那组条件：

| 项 | 主线 `snps_hdmirx` | 厂商 `rk_hdmirx` | 本模块 | 开发板读数 | 判断 |
|---|---|---|---|---|---|
| 引脚复用 | 功能 5 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base-pinctrl.dtsi:612-623] | 功能 5 [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s-pinctrl.dtsi:626-637] | 上电第 13 步 | `BUS_IOC 0x078` = `0x00005550` | 相同 |
| 上下拉 | 不上拉不下拉 | 不上拉不下拉 | 上电第 15 步 | `VCCIO3_5_IOC 0x13C` = `0x00000403`（`GPIO3_D1`～`D4` 为 0） | 相同 |
| 施密特输入 | 不设（`pcfg_pull_none`） | SCL、SDA 打开（`pcfg_pull_none_smt`）[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rockchip-pinconf.dtsi:323-326] | 上电第 21 步打开 | `VCCIO3_5_IOC 0x23C` = `0x00000000`（两脚都关） | 与厂商相同（读数取自不开时），理由见表下 |
| 驱动强度 | 不设 | 不设 | 不写 | `VCCIO3_5_IOC 0x078` = `0x00006666`（两脚都是 `0x6`） | 相同 |
| IO 电压域 | 不设 | 不设：厂商的 IO 电压域驱动没有 RK3588 的表 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/soc/rockchip/io-domain.c:553-640] | 不设 | — | 相同 |
| 控制器时钟 | 按设备树打开 | 同左 | 上电第 1～6 步 | `aclk_hdmirx` 500 MHz、`clk_hdmirx_ref` 428.571429 MHz、`clk_cr_para` 24 MHz | 与 Armbian 实测相同 |
| `VO1_GRF 0x008` 的 SCL、SDA 输入屏蔽位 | bit1、bit2 置 1 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2398-2400] | 同左，另置 bit10 与 `0x004` 的 bit8（HDCP1 两项）[参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4165-4169] | 上电第 17 步写 bit1、bit2 | `0x008` = `0x00000006`、`0x004` = `0x00000000` | 与主线相同 |
| `PHY_CONFIG` 的两位 | 清 0 | 清 0 | 上电第 20 步 | `0x00000100` | 相同 |
| `HDCP2_CONFIG` 的开关覆盖 | 覆盖使能 1、覆盖值 0 | 覆盖使能 1 | EDID 序列第 2 项 | 没有读过（第 2 项日志的 `was` 记下复位值） | 与两份驱动相同（读数取自不写时） |
| `I2C_SLAVE_CONFIG1` | `0x80`、`0x15` | 同左 | EDID 序列第 3 项 | 复位后 `0x00008015` | 相同，写与不写没有差别；这组值配信号源的 SCL 时序是否合适未定，见表下"保持值的计数时钟" |
| `SCDC_REGBANK_CONFIG0` | 1 | 1 | EDID 序列第 4 项 | 没有读过 | 与两份驱动相同；只影响 SCDC |
| 定时器基准 | 写 428571429，20 ms 内等锁定 | 同值，10 ms 内等锁定 | EDID 序列第 5～7 项 | `MAINUNIT_0_INT_STATUS` 上电后 `0xC40000C3`（bit26 已为 1）；`GLOBAL_TIMER_REF_BASE` 的复位值没有读过 | 与两份驱动相同（读数取自不写时） |
| `POWERPROVIDED` | 接上处理里置 1 | 置 HPD 之前置 1 | HPD 置位后的 PHY 步骤表第 11 步，5V 去抖为有才执行 | 上电后 `SCDC_CONFIG` = `0x00001000`（bit0 为 0；旧路径读数） | 取值相同，调用次序按诊断路径要求放在 HPD 之后 |
| `HDMI_DISABLE` 与 PHY 配置 | 接上处理里 | 置 HPD 之后紧接着 | HPD 置位后的 PHY 步骤表第 12～41 步 | 旧路径 `PHY_CONFIG` bit8 = 1；新序列要求读回 0 | 已按两份驱动共同的 PHY 序列补齐，开发板结果待复测 |
| EDID 读口与存储 | `DMA_CONFIG11` 置从地址与写使能，写完清两个使能位 | 同左 | EDID 序列第 8～10 项 | 写 `0x600100D0` 读回 `0x60010050` | 相同 |
| SCL 时钟拉伸 | 没有寄存器 | 同左 | — | SDA 被拉住期间 SCL 的 64 次采样没有一次为低 | 从机没有拉住 SCL；信号源一侧是否等待拉长的 SCL 未查到 |

- 上表的开发板读数取得时，与两份驱动或与开发板上 Armbian 所用的厂商设备树不同的有四项：施密特输入、`HDCP2_CONFIG`、定时器基准与 `POWERPROVIDED`（`SCDC_REGBANK_CONFIG0` 只影响 SCDC）。本模块四项都按 Linux 的值写之后，开发板实测：`hrxdiag ddc` 读出两脚 `mux 5 pull 0 drive 0x6 schmitt 1`，`HDCP2_CONFIG` = `0x00001002`（覆盖使能 1、覆盖值 0），`SCDC_REGBANK_CONFIG0` = 1，第 7 项 `set after 0 ms`，`SCDC_CONFIG` = `0x00001001`（`POWERPROVIDED` 1、`HPDLOW` 0），信号源经线读 EDID 仍是 2 秒内 97 次字节超时、0 次 NACK，块 0 第一遍头或校验和不对。四项都不是逐字节超时的原因。
- 同一轮写入时的校验两遍都 256 字节一致；HPD 置位、信号源读过两轮之后，`hrxdiag edid read` 读回 256 字节全是 `0x71`（开发板实测）。分析见"写 EDID 与两份 Linux 驱动的逐寄存器对照"，判读见"存储核对与线电平"。
- 施密特输入：两份设备树给全部 I2C 脚与 HDMI 输出口的 DDC 脚都设施密特输入，例如 `i2c0m0_xfer` 的 `pcfg_pull_none_smt` 与 `hdmim1_tx1_scl` 的 `pcfg_pull_none_drv_level_5_smt` [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base-pinctrl.dtsi:795-801][参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base-pinctrl.dtsi:668-672]；只有主线设备树的 HDMI 输入两脚是 `pcfg_pull_none`，厂商设备树给这两脚另设了施密特输入。板上 DDC 经自动换向的电平转换器 RS0102 接到这两个脚（[RK3588 HDMI 接收控制器](../../../external/rk3588-hdmirx/README.md#板上的连接)）；边沿上的振铃没有输入滞回时，可能被从机当成多一个时钟沿，从机的位计数错开后会占住 SDA 或 SCL，信号源一侧表现为 0 次 NACK、逐字节超时 [推断]。
- `HDCP2_CONFIG`：这一开关决定 DDC 上 HDCP 端口由哪个 HDCP 引擎应答（厂商驱动实施 HDCP 2.x 时改写它与 `HDCP2_ESM_P0_GPIO_IN`）[参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx_hdcp.c:130-154]。复位值与它对 EDID 从机（`0x50`）的影响未查到 [推断]。
- 定时器基准：接收控制器内部的计时以 `GLOBAL_TIMER_REF_BASE` 为基准；DDC 从机是否用它未查到 [推断]。上电后 bit26 已为 1，说明复位后的基准值已经锁定过一次，该值是否等于参考时钟频率未查到。
- 信号源一侧的放大：本板 GPU 的 I2CM 每字节一次尝试 20 ms、最多 3 次、整次 2 s（[EDID 读取的硬件与系统事实](../../../display/monitors/edid/platform.md#时间约束)）。一次超时之后它软复位 I2CM，软复位之后的第一笔传输提前报完成、读到的是上一个字节，这一笔还在总线上时下一笔的触发把它截断（`driver/dispout_ddc.c` 的文件头）。按这一机制，块 0 第一遍"读完"却头或校验和不对，是超时后重试交出的旧字节所致；第二遍每个字节都先超时一次、再以旧字节"成功" [推断]。超时连成一串发生在 SDA 被从机拉住之后：信号源在 SDA 为低时发不出 START，每个字节的第一次尝试都等满 20 ms。同一个信号源接显示器时 0 次超时。信号源超时后只软复位 I2CM，不做总线清除，SDA 因此一直不放开，见下文"SDA 被拉住之后的恢复"。
- 本节末尾依次写：保持值的计数时钟、信号源读 EDID 的过程、SDA 被拉住之后的恢复、Linux 下同一接法的对照、两端的板上电路、成因、板内自环作为判据的限制。
- 上电成功后另写一行只读的核对日志：`power on: ddc slave I2C_SLAVE_CONFIG1 0x… (sda out hold 0x…, in hold 0x…; edid write sets 0x80/0x15); pins schmitt scl N sda N (VCCIO3_5_IOC 0x23C step 21 wrote 0x000C000C read 0x…), drive scl 0x… sda 0x… (VCCIO3_5_IOC 0x078 0x…, not written)`。施密特输入在 `VCCIO3_5_IOC` 0x23C（`GPIO3_D0`～`D7` 每脚 1 位，SCL 是 bit2、SDA 是 bit3，写入时高 16 位为写使能），驱动强度在 0x078（`GPIO3_D0`～`D3` 每脚 4 位，SCL 是 `[11:8]`、SDA 是 `[15:12]`）[参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3276][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3333][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3366-3412][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3920-3950]；解码是 `hrx_calc_pwr.h` 的纯函数 `HrxDecodeDdcPins`。`I2C_SLAVE_CONFIG1` 是两份 Linux 驱动在上电之后同一阶段读改写的偏移；IOC 在常开的域里。
- 任何时候可以用 `hrxdiag ddc` 一次读出上表的引脚与接收控制器寄存器（[avstream/design.md](../avstream/design.md#私有诊断属性集) 的 `DDC` 属性）：两脚的复用、上下拉、驱动强度、施密特输入随时可读；`GLOBAL_SWENABLE`、`PHY_CONFIG`、`I2C_SLAVE_CONFIG1`、`HDCP2_CONFIG`、`SCDC_CONFIG`、`SCDC_REGBANK_CONFIG0`、`DMA_CONFIG11`、`MAINUNIT_0` 的状态与屏蔽、`SCDC_INT_STATUS` 要求已上电。读出表只含两份 Linux 驱动在没有信号时读过的偏移，不含只写不读的 `GLOBAL_TIMER_REF_BASE` 与 `CORE_CONFIG`，也不含读一次推进一个字节的 `DMA_STATUS14`。

保持值的计数时钟：

- `I2C_SLAVE_CONFIG1` 两个字段按哪个时钟计数、从 SCL 的哪个沿起算，未查到。两份 Linux 驱动只有字段名 `I2C_SDA_OUT_HOLD_VALUE_QST`、`I2C_SDA_IN_HOLD_VALUE_QST` 与取值 `0x80`、`0x15`，没有注释；两份设备树没有与它有关的属性 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:147-151][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:153-157]。下表按四个候选时钟各算一遍（值 ÷ 频率；频率是开发板实测，`pclk` 取 [外部组件文档](../../../external/rk3588-hdmirx/README.md#时钟) 的 150 MHz）：

| 候选时钟 | 频率 | 输出保持 `0x80`（128） | 输入保持 `0x15`（21） | 与 100 kHz 信号源（SCL 低电平 5.0 µs）的关系 |
|---|---|---|---|---|
| `clk_hdmirx_ref` | 428.571429 MHz | 299 ns | 49 ns | SDA 在 SCL 低电平的前 6% 内改完 |
| `aclk_hdmirx` | 500 MHz | 256 ns | 42 ns | 同上 |
| `pclk` | 150 MHz | 853 ns | 140 ns | SDA 在 SCL 低电平的前 17% 内改完 |
| `clk_cr_para` | 24 MHz | 5.33 µs | 875 ns | 输出保持比 SCL 低电平长 0.33 µs：SCL 已经升高之后从机才改 SDA |

- 支持参考时钟的旁证：299 ns 与 49 ns 接近 I2C 规范要求从机内部提供的 SDA 保持（不少于 300 ns）与尖峰抑制宽度（50 ns）[推断]，规范原文不在工作区，这两个数未核对；同一家的 HDMI 输出控制器里，I2C 主机的 SCL 高低电平计数以参考时钟的周期为单位（[EDID 读取的硬件与系统事实](../../../display/monitors/edid/platform.md#SCL%20时序与总线恢复)），本控制器的定时器基准也按同一个 428571429 Hz 设置；两份驱动对所有信号源用同一组值，24 MHz 下的 5.33 µs 超过标准模式 SCL 低电平的下限 4.7 µs，不会是适用于所有信号源的缺省值 [推断]。
- 支持 24 MHz 的旁证：下文计数表里，没有超时的字节平均只用 0.1～0.25 ms，短于一次完整单字节读的约 0.38 ms，接近 START、从机地址、字节地址与两个应答位共 19 个 SCL 周期的 190 µs 加一个 50 µs 的轮询步长。保持为 5.33 µs 时，字节地址之后的应答位（从机拉低 SDA）要到下一个 SCL 高电平开始后 0.33 µs 才放开；SCL 为高时 SDA 由低变高，在总线上等同于 STOP，出现在信号源要发的重复 START 之前，信号源的传输可能就在这里结束并报完成位 [推断]。
- 两组旁证相互矛盾，计数时钟未定。把从机输出保持与信号源的 SCL 放在同一时间轴上（以 SCL 下降沿为 0，信号源高低电平各 5.0 µs；起算沿按下降沿 [推断]）：

| 时刻 | 事件 |
|---|---|
| 0 | SCL 下降 |
| 0.26～0.85 µs（`ref`、`aclk`、`pclk`） | 从机改 SDA：输出下一个数据位，或放开应答位。距 SCL 上升还有 4 µs 以上 |
| 5.0 µs | SCL 上升；信号源在此后的高电平期间采样 SDA（采样时刻未查到） |
| 5.33 µs（`clk_cr_para`） | 从机改 SDA。此时 SCL 已为高：相邻两位不同时，总线上出现 START（高变低）或 STOP（低变高） |
| 10.0 µs | 下一个 SCL 下降沿 |

- "输出保持长于 SCL 低电平"对三个现象的解释力：第一遍字节不对，能解释（数据位晚于采样或传输提前结束）；SDA 一直为低，能解释（传输被总线上多出的 START、STOP 打乱后，从机停在输出 0 的一位上等下一个 SCL）；逐字节超时，不能直接解释——超时来自 SDA 被拉住之后信号源发不出 START，与保持值无关。显示器一侧的 EDID 存储器输出保持接近 0，没有这个问题 [推断]。
- 判别计数时钟的办法是只改输出保持再读一次 EDID：改为 `0x20` 与 `0xFF` 各一次。按 24 MHz 计它们是 1.33 µs 与 10.6 µs，前者应读通，后者应在更早的字节上失败；按另三个时钟计它们不超过 0.21 µs 与 1.7 µs，两次的结果都应与 `0x80` 相同。这个办法只在读取开始时 SDA 为高的条件下有效：SDA 已被拉住时，任何取值下每次传输都超时。在 Linux 下做过的两次都不满足这个条件，见下文"Linux 下同一接法的对照"；计数时钟仍未定。
- 信号源一侧的 SCL 低电平是 5.0 µs：开发板实测（Armbian）第二个口的标准模式 SCL 计数寄存器读 `0x085F085F`，见 [EDID 读取的硬件与系统事实](../../../display/monitors/edid/platform.md#SCL%20时序与总线恢复)。

信号源读 EDID 的过程（按信号源日志的超时计数推算）：

- 信号源每次读 EDID 记下超时次数、字节重试次数与预算用完时所在的字节。第二遍停在第 N 个字节时，第二遍的超时是 N + 1 次（前 N 个字节各超时一次后重试取得完成位，第 N 个字节超时一次后预算用完），其余超时属于第一遍。四轮开发板实测：

| 轮 | 超时共计 | 第二遍停在 | 第二遍超时 | 第二遍每次超时用时 | 第一遍用时 | 第一遍超时 | 第一遍没有超时的字节 | 这些字节平均用时 |
|---|---|---|---|---|---|---|---|---|
| 有 PHY 配置，第一轮 | 97 | 第 39 字节 | 40 | 822 ÷ 40 = 20.6 ms | 1181 ms | 57 | 71 | (1181 − 57 × 20.5) ÷ 71 = 0.18 ms |
| 有 PHY 配置，复位后再置 HPD | 98 | 第 33 字节 | 34 | 698 ÷ 34 = 20.5 ms | 1328 ms | 64 | 64 | (1328 − 64 × 20.5) ÷ 64 = 0.25 ms |
| 有 PHY 配置，另一次上电 | 98 | 第 34 字节 | 35 | 719 ÷ 35 = 20.5 ms | 1305 ms | 63 | 65 | (1305 − 63 × 20.5) ÷ 65 = 0.21 ms |
| 没有 PHY 配置 | 97 | 第 9 字节 | 10 | 205 ÷ 10 = 20.5 ms | 1808 ms | 87 | 41 | (1808 − 87 × 20.5) ÷ 41 = 0.60 ms |

- 第一遍用时从信号源"读前状态"一行日志算到"第一遍头或校验和不对"一行，其中含一次日志落盘（约 3 ms），平均用时因此偏大；最后一轮的超时次数多，20.5 ms 取值的误差放大后平均用时不可靠。
- 另有一轮在 SDA 已被拉住时开始（上一轮撤销 HPD 没有放开它）：97 次超时、停在第一遍的第 97 字节，从第 0 个字节起每个字节都超时一次（97 × 20.5 = 1989 ms，实测 2006 ms）。它证实 SDA 为低时每个字节必超时一次。
- 由此推出的过程 [推断]：读开始时 SDA 为高，第一遍先有几十个字节没有超时，但每个只用 0.1～0.25 ms，短于一次完整的单字节读，这些传输没有在总线上走完；其中一次把从机留在输出 0 的状态，SDA 被拉住；此后每个字节都是超时一次、软复位后的重试立即取得完成位并交出旧字节。没有超时的字节数在各轮不同（41、64、65、71），SDA 被拉住的位置不固定在某一个 EDID 字节上。信号源的日志不记读到的字节，这几十个字节里有没有读对的，不能确定。

SDA 被拉住之后的恢复：

- SDA 被拉住时的状态（开发板实测）：SCL 的 64 次采样都为高，SDA 的 64 次采样都为低，持续到撤销 HPD 之后至少 1000 ms。这是 I2C 从机停在一次读传输中间的状态：从机正在输出一个为 0 的位（数据位或应答位），等信号源的下一个 SCL 下降沿才放开 SDA。
- 信号源一侧不给这个时钟：本板的显示驱动超时后只软复位 I2C 主机，软复位不在 SCL 上产生脉冲，也不做 I2C 规范的总线清除（至多 9 个 SCL 脉冲，SDA 放开后发 STOP）；两份 Linux 的 HDMI 输出驱动同样只软复位。依据与信号源一侧可用的办法见 [EDID 读取的硬件与系统事实](../../../display/monitors/edid/platform.md#SCL%20时序与总线恢复)。
- 接收端一侧能放开 SDA 的只有上文的 13 步复位或整段下电再上电；撤销 HPD、重做 PHY 配置都不行。复位只恢复总线，下一次信号源读 EDID 时同样被拉住，成因不在复位能改变的状态里。
- 接收控制器没有查到"从机传输超时后自行放开 SDA"的设置：在两份驱动的源文件与头文件里检索 `I2C_SLAVE`、`I2C_SDA`、`HOLD_VALUE`，只有 `I2C_SLAVE_CONFIG1` 一个寄存器。

Linux 下同一接法的对照：

- 条件：接法不变（本板第二个 HDMI 输出口经线接 HDMI 输入口），开发板运行 Armbian（厂商内核 6.1.115）。信号源是厂商的 HDMI 输出驱动，接收端是厂商的 `rk_hdmirx`。`I2C_SLAVE_CONFIG1` 读 `0x00008015`，信号源的标准模式 SCL 计数读 `0x085F085F`（高低各 5.0 µs），都与 Windows 下相同。
- 结果（开发板实测）：信号源读不到 EDID。第二个口的 EDID 是 0 字节，连接状态在已连接与未连接之间反复变化；内核日志里 10 轮读取共 438 次 `i2c read time out`、0 次 NACK，每轮以一行 `failed to get edid` 结束。`v4l2-ctl --query-dv-timings` 返回没有锁定。
- 每一轮的形态（开发板实测）：

| 量 | 值 | 来源 |
|---|---|---|
| 相邻两次超时的间隔 | 103 ms（少数 107～223 ms） | 信号源每次尝试等 100 ms |
| 每轮的超时次数 | 42～45 | — |
| 每轮从第一次超时到 `failed to get edid` | 4.45～4.56 s | 接收端等信号锁定的时间 |
| 上一轮结束到下一轮第一次超时 | 1.17～1.34 s | 接收端 1000 ms 后重做接上处理，加信号源的第一个 100 ms |
| 相邻两轮结束时刻之差 | 5.66～5.81 s | 上两项之和 |

- 轮由接收端的厂商驱动决定 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3422-3448][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1770-1811][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:82-84]：接上处理做子模块初始化、置 `POWERPROVIDED`、置 HPD、做 PHY 配置，然后等信号锁定，至多 600 次，每次先做一遍 5V 去抖（7 个采样，各等 1.0～1.1 ms），合计 `600 × 7.0～7.7 ms = 4.2～4.6 s`；没有锁定就做拔出处理，1000 ms 后重做接上处理。信号源的驱动在每次尝试之前读 HPD，HPD 为低即中止读取（[EDID 读取的硬件与系统事实](../../../display/monitors/edid/platform.md#SCL%20时序与总线恢复)）。信号源没有读到 EDID，换线之后的内核日志里没有它再打开这个口输出的行，接收端因此等不到信号。Linux 下这一接法形成循环：接收端等信号，信号源等 EDID，HPD 每 5.7 s 撤销一次。第二个口的连接状态反复变化就是 HPD 的置起与撤销。
- 拔出处理撤销 HPD、清 `POWERPROVIDED`、置 `HDMI_DISABLE` 并清 `PHY_RESET` 与 `PHY_PDDQ`，复位只脉冲 `axi` 一根，不做四根复位 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3455-3484][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:555-563]。
- 只读寄存器取在 HPD 撤销的那 1 秒里 [推断]。依据是时刻与取值：查询时序的那行日志在一轮结束之后 0.13 s，下一轮的第一次超时在其后 1.1 s；`SCDC_CONFIG` = `0x00001002`（`HPDLOW` 1、`POWERPROVIDED` 0），`PHY_CONFIG` = `0x00008100`（`HDMI_DISABLE` 1，`RXDATA_WIDTH` 1），`PHY_STATUS` = `0x00000002`，`SYS_GRF 0x384` = `0x005D2650`（bit24 第二个口的 HPD 为 0，bit10 `HDMIRXPHY_SRAM_INIT_DONE` 为 1）。这是拔出处理之后的状态，不是信号源读 EDID 期间的状态。`RXDATA_WIDTH` 由 PHY 配置置 1 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1598]，PHY 配置只在接上处理里做，说明接上处理确实做过：接收端检测到了 5V，也置过 HPD。
- 内核日志里没有接收端检测到 5V 或置 HPD 的行，是因为这些行在调试级别才打印，调试级别缺省为 0 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:57-58][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:663][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1260-1262][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3504]。工作区这份源码在等锁定失败时无条件打印 `signal not lock`，日志里没有这一行：开发板内核里的驱动与这份源码不是同一版本 [推断]。上面的轮结构以源码的次序与日志的时间相符为依据。
- 线电平（开发板实测）：GPIO3 的 `EXT_PORT` 读 `0x275039CF`，三处采样都是这个值。接收端的 SCL（`GPIO3_D2`，bit26）为 1、SDA（`GPIO3_D3`，bit27）为 0；信号源一侧第二个口的 SCL（`GPIO3_C6`，bit22）为 1、SDA（`GPIO3_C5`，bit21）为 0；HPD 输出（`GPIO3_D4`，bit28）为 0。信号源两个脚的位置见原理图第 14 页（`HDMITX1_SCL_M1`、`HDMITX1_SDA_M1`）与厂商设备树 [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s-pinctrl.dtsi:682-692]。三处采样按脚本的次序都落在 HPD 撤销的那 1 秒里 [推断]，bit28 读 0 与撤销相符，没有取到 HPD 置起时的读数。
- `EXT_PORT` 在脚复用给接收控制器或 HDMI 输出控制器（功能 5）时仍反映脚上的电平。依据：Windows 下 SDA 被拉住时它读 `0x2750398F`（bit27 与 bit21 都是 0），整段下电再上电放开 SDA 之后读 `0x2F70398F`（bit27 与 bit21 都是 1），线两端的两个位随总线一起变化（开发板实测）；Linux 的 GPIO 驱动取脚电平时直接读 `EXT_PORT`，不看脚的复用 [参考: ext-src/linux-gpio-rockchip/gpio-rockchip.c:185-193]。这一依据只覆盖两端的 SDA 两个位；HPD 脚（bit28）的自校办法见"存储核对与线电平"。
- 由线电平得出：Linux 下 SDA 同样被拉住，线两端都读低，SCL 为高；它在拔出处理（撤销 HPD、`axi` 复位）之后仍为低。信号源的厂商驱动超时后同样只软复位 I2C 主机。"SDA 被拉住之后没有任何一方恢复总线"在 Linux 下同样成立。从第二轮起每一轮都在 SDA 已被拉住时开始，整轮每次尝试都超时与此相符。
- 第一轮是换线之后的第一次接上，此前接收控制器没有被读过。它也是 43 次超时、4.54 s，与后面各轮相同。按各轮时长的离散（约 0.1 s），第一轮里没有超时的时间至多约 0.1 s [推断]；信号源的日志不记成功的传输，SDA 在第一轮的哪一个字节上被拉住不能确定。这与 Windows 下"先有几十个字节没有超时（共十几毫秒），然后被拉住"不矛盾。
- 改输出保持值做过两次（开发板实测），都在 SDA 已被拉住之后：
  1. 把 `I2C_SLAVE_CONFIG1` 依次写成 `0x00002015`、`0x0000FF15`、`0x00008015`，每次写后等一轮读取。三次的结果相同，写后读回的都已是 `0x00008015`。写入落在 HPD 撤销的那 1 秒里，随后的接上处理在置 HPD 之前把它写回 `0x8015` [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3433][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1867-1871][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1462-1472]。三个取值没有一次在信号源读取期间生效，这一次没有检验任何取值。
  2. 以约 2 ms 一次的循环把它保持为 `0x00002015` 共 15 s：7208 次读里 3 次读到驱动写回的 `0x00008015`（每轮一次），随即改回。其间三轮读取各 45 次超时。这三轮的读取期间输出保持是 `0x20`。
- 第 2 次证明了：SDA 被拉住之后，超时与输出保持值无关。它没有证明输出保持值与 SDA 第一次被拉住无关：三轮开始之前 SDA 已经为低，任何取值下每次尝试都必然超时。它也不能判定计数时钟。输出保持 `0xFF` 没有被检验。要检验输出保持值，读取开始之前必须先放开 SDA（接收控制器四根复位），并在复位之后、置 HPD 之前写好要试的值。

两端的板上电路（原理图第 14、16、17 页）：

| 位置 | 器件与连接 | 电源 |
|---|---|---|
| HDMI 输入口的 SCL、SDA | 电平转换器 U4302（RS0102）：A 侧接 `GPIO3_D2`、`GPIO3_D3`，B 侧接插头第 15、16 脚；`OE` 接 `VCC_3V3_S0`。两根线上没有外接的上拉电阻，插头侧各有一个 ESD 器件（ED12、ED9） | A 侧 `VCC_3V3_S0`；B 侧取自插头第 18 脚的 5V（`VCC5V_HDMIRX_PORT`） |
| 第二个输出口的 SCL | N 沟道 MOS 管 Q9529（2SK3018）串在线上，栅极接 `VCC_3V3_S0`；SoC 一侧（`GPIO3_C6`）经 R95094 10 kΩ 上拉到 `VCC_3V3_S0`，插头一侧经 R95095 1.8 kΩ 上拉到 `VCC5V_HDMI_TX1` | `VCC5V_HDMI_TX1` 由 `VCC5V0_SYS` 经肖特基二极管 D12（1N5819WT）得到，同时接插头的 5V 脚，没有开关 |
| 第二个输出口的 SDA | Q9530（2SK3018）串在线上，栅极经 R95097 1 kΩ 接 `VCC_3V3_S0`，栅极与 SoC 一侧的 SDA 之间有 C90472 100 pF；SoC 一侧（`GPIO3_C5`）经 R95096 10 kΩ 上拉到 `VCC_3V3_S0`，插头一侧经 R95098 1.8 kΩ 上拉到 `VCC5V_HDMI_TX1` | 同上 |
| 第二个输出口的 HPD 输入 | 插头的 HPD 脚经 R95105 1.2 kΩ 与 R95110 47 kΩ（到地）接 Q9532 的栅极，Q9532 与 Q9531 两级反相后接 `GPIO1_A6`（`HDMITX1_HPDIN_M1`），上拉到 `VCC_1V8_S0` | — |
| SoC 的电压域 | `GPIO3`（两端的四个 DDC 脚与 HPD 输出脚）属 VCCIO5，接 `VCC_3V3_S0`；`GPIO1_A6` 属 VCCIO4，接 `VCC_1V8_S0` | 原理图第 14 页 |

- HDMI 输入口的 5V 检测与 HPD 输出电路见 [RK3588 HDMI 接收控制器](../../../external/rk3588-hdmirx/README.md#板上的连接)。
- 板内自环时，同一根 SDA 上依次是：信号源的 SoC 脚、Q9530、1.8 kΩ 上拉、线、RS0102、接收端的 SoC 脚。两端共地，5V 由第二个输出口常供，RS0102 的 B 侧因此一直有电，`OE` 一直有效。
- 原理图上没有哪个器件会在没有 5V 或没有使能时把 SDA 拉低：两个 MOS 管与 RS0102 都只在两侧之间传递电平。SDA 为低时，驱动它的只能是某一端的 SoC 脚 [推断]。Windows 下接收控制器的四根复位能放开 SDA，驱动者是接收端的从机。
- 接收端的从机拉低 SDA 时，电流从 1.8 kΩ 上拉经线流过 RS0102 的通道进入接收端的 SoC 脚，不计二极管压降时至多 `5 V ÷ 1.8 kΩ = 2.8 mA`。信号源脚上看到的低电平等于接收端脚的低电平加上这个电流在 RS0102 通道上的压降。
- RS0102 的结构（数据手册 REV A.6）：A、B 两侧之间是一个 N 沟道传输管；每侧各有一个 10 kΩ 的内部上拉（A 侧到 VCCA，B 侧到 VCCB）和一个只在上升沿动作的单稳加速电路，加速电路每次导通约 30 ns；`OE` 为低时两侧高阻、内部上拉断开 [参考: ext-src/runic-rs0102-datasheet/RS0102.pdf 第 21～22 页，10.1、10.2、10.4～10.6 节]。本板的 `OE` 接 `VCC_3V3_S0`，器件一直使能。
- 静态低电平不构成问题。数据手册的典型曲线（VCCA 3.3 V、VCCB 5.0 V、A 侧输入 0.15 V）上，B 侧低电平在 0 mA 时约 160 mV、20 mA 时约 640 mV，斜率约 `(640 − 160) ÷ 20 = 24 mV/mA`；2.8 mA 时约 `160 + 2.8 × 24 = 227 mV`，即传输管上的压降约 77 mV [参考: ext-src/runic-rs0102-datasheet/RS0102.pdf 第 16 页，图 3]。A 侧输入为 0.5 V 时同一组电源下 B 侧在 2.8 mA 约 0.6 V [参考: ext-src/runic-rs0102-datasheet/RS0102.pdf 第 18 页，图 15]。接收端从机拉低 SDA 时，信号源一侧看到的低电平比接收端脚上的低电平高不到 0.1 V，远低于 3.3 V 电压域的一半。这些曲线是典型值，数据手册注明仅供参考。
- 数据手册建议的输入低电平上限是 0.15 V（A、B 两侧相同），并注明输出低电平等于输入低电平加传输管压降 [参考: ext-src/runic-rs0102-datasheet/RS0102.pdf 第 9 页，8.3 节与注 2]。两端 SoC 脚带 2.8 mA（信号源一端）或 0.33 mA（接收端一端，`3.3 V ÷ 10 kΩ`）时的输出低电平没有读数，是否低于 0.15 V 未查到。
- 动态特性定不了。数据手册要求点对点连接、走线短，线上的集总电容要小到加速电路能在约 30 ns 内把电平拉到电源，并写明电容过大时会出现加速电路重复触发、总线争用或输出振荡 [参考: ext-src/runic-rs0102-datasheet/RS0102.pdf 第 22 页，10.4 节][参考: ext-src/runic-rs0102-datasheet/RS0102.pdf 第 23 页，11.1 节]，没有给出电容的上限。本板的 B 侧接的是插头、线、对端的 ESD 器件与 MOS 管，任何信号源接进来都是这种负载；上升沿上有没有多出来的边沿，要用示波器在插头侧看波形才能定。

成因：

- 已确定：SDA 被接收端的从机拉住之后，线上没有任何一方恢复总线。信号源一侧（本板的显示驱动与 Linux 的两份驱动）超时后只软复位 I2C 主机，不给 SCL 脉冲；接收端一侧撤销 HPD、`axi` 复位都放不开，只有四根复位或整段下电再上电能放开。两个系统下相同。其后的逐字节超时、读不到 EDID 都是它的后果。
- 只在本板第二个输出口作信号源时发生（开发板实测）：外接信号源（一台 Steam Deck）接 HDMI 输入口时，两个系统下 SDA 都不被拉住，信号源读到了本模块写入的 EDID，识别出显示器 `ROCK 5T HDMI`。读数见下文"外接信号源的实测"。
- 未确定：本板第二个输出口作信号源时，SDA 第一次为什么被拉住。两个系统下它都发生在第一轮读取开始后的 0.1 s 之内，下一轮同样发生。
- Linux 下的对照排除了下列各项：

| 排除的项 | 依据 |
|---|---|
| 本板显示驱动的传输方式（每字节一笔、软复位后第一笔提前报完成）是必要条件 | Linux 的信号源驱动 16 字节一笔、等中断、超时 100 ms，同样读不到 |
| 本模块的寄存器设置或次序与 Linux 驱动的差别 | 接收端换成厂商驱动，同样读不到 |
| 信号源输出 TMDS 时的干扰，或 PHY 配置与读取重叠 | Windows 下信号源读之前已点亮输出，Linux 下换线之后没有打开输出，两种情况都读不到 |
| 接收端没有检测到 5V 或没有置 HPD | 两个系统下接上处理都做过，信号源都看到了 HPD |

- 外接信号源的实测排除了下列各项：接收控制器的从机本身（与信号源无关的缺陷，或这块板的硬件故障）；HDMI 输入口一侧的板上 DDC 通路（RS0102 与插头）对普通信号源的负载；输出保持 `0x8015` 对普通信号源的配合。
- 余下的候选是本板第二个输出口作信号源时与接收端从机的配合 [推断]，两项没有分开：

| 候选 | 支持与反对 | 怎样检验 |
|---|---|---|
| 第二个输出口的 I2C 主机的 SCL 时序或波形与从机输出保持的配合（保持按约 24 MHz 计数时是 5.33 µs，长于 5.0 µs） | 两个系统的保持值与 SCL 计数都相同，Linux 对照对它没有鉴别力；外接信号源在同一保持值下读得到，它的 SCL 时序与本板的不同 | 在读取开始时 SDA 为高的条件下改输出保持，用自环再读一次 |
| 自环特有的电路条件：两端共地、5V 由第二个输出口常供，同一根 SDA 上串着信号源一侧的 Q9530 与 1.8 kΩ 上拉和接收端一侧的 RS0102 | SDA 被拉住的位置各轮不同（第 41～71 个字节），像偶发的误判而不像固定的协议错误；外接信号源时 SDA 只经过接收端一侧的电路 | 用示波器看自环时插头侧的 SCL 与 SDA |

- 这两项都不妨碍接收端的实现：接收端的判据用外接信号源（见下一节"板内自环作为判据的限制"）。发送端加总线清除（超时后给 SCL 脉冲）能让自环与会拉住 SDA 的显示器恢复，属于两个 HDMI 输出口共用的 DDC 超时分支。

外接信号源的实测：

- 接法：一台 Steam Deck 接 HDMI 输入口，第二个输出口留在原来的显示器上。
- Armbian 下厂商驱动：`signal lock ok, i:340`，`New format: 1920x1080p59.94 (2200x1125)`，像素时钟 148356000 Hz；`GPIO3_EXT_PORT` `0x3D7039CF`（接收端 SCL、SDA 两个位都是 1）；内核日志里没有接收端的错误行。从场同步中断到锁定用了 340 次循环；信号状态机等待锁定的上限要按这个读数复核。
- Windows 下本模块经诊断请求：上电、5V 检测、写 EDID（256 字节回读一致）、置 HPD、PHY 配置 41 步都成功；置 HPD 之后 50 ms 到约 60 s 的各次线电平采样（每次 64 个）SCL 与 SDA 都没有一次为低；撤销再置位 HPD 一轮结果相同。信号源识别出显示器 `ROCK 5T HDMI`。

板内自环作为判据的限制：

- 自环读得到 EDID 并采到画面，可以作为通过的证据。自环读不到时，不能作为接收端不通过的证据，原因有三条。
  1. 外接信号源读得到、自环读不到：自环的两端是同一块板上的输出口与输入口，自环失败反映的是输出口一侧或两者的配合，不是接收端单独的问题。
  2. 信号源一侧的缺陷会被算到接收端头上：本板的显示驱动与 Linux 驱动都不做总线清除，一次偶发的位错就使整次读取失败。普通信号源遇到同样的位错时会怎样，自环看不出来。
  3. Linux 下自环会形成"接收端等信号、信号源等 EDID"的循环，HPD 每 5.7 s 撤销一次，采集一侧不可能得到锁定；这是两个驱动的配合造成的，与接收端能否采集无关。
- 替代的判据是外接信号源：一台带 HDMI 输出的电脑（或其他能显示所接显示器名称的信号源）接 HDMI 输入口，第二个输出口留在原来的显示器上。判据：信号源一侧识别出显示器名称 `ROCK 5T HDMI`（Linux 下是厂商驱动自带的 EDID 的名称）；接收端一侧的线电平采样 SDA 不持续为低；信号源输出画面后接收端报告锁定与时序。准备一台电脑与一根 HDMI 线，接线一次，做完拔掉一次。

### 与 Linux 驱动的次序差别

写 EDID 与置 HPD 前后，两份 Linux 驱动还做过下表列出的初始化。逐项对比与判断如下：

| 初始化 | 主线 `snps_hdmirx` | 厂商 `rk_hdmirx` | 本模块 | 判断 |
|---|---|---|---|---|
| 清 `PHY_CONFIG` 的 `PHY_RESET` 与 `PHY_PDDQ` | 探测时（`hdmirx_init`）在写缺省 EDID 之前 | `hdmirx_power_on` 里，写缺省 EDID 之后 | 上电第 20 步与 EDID 序列第 1 项 | DDC 从机在线上应答 EDID 读取需要 PHY 出复位与上电 [推断]。该寄存器复位后的读数是 `0x103`，本模块第 20 步清后为 `0x100`（`HDMI_DISABLE` 仍为 1） |
| 关闭全部中断（十组屏蔽写 0、十二组清除写 `0xFFFFFFFF`） | 在写缺省 EDID 之前 | 在写缺省 EDID 之前，另关闭 HDCP 两组屏蔽 | 每次上电后的第一次 PHY 配置前 22 步 | 本模块不用 `hdmi` 中断，按主线关闭十组；存储写入不依赖它，置 HPD 后的 PHY 配置统一从这里开始 |
| `PHYCREG_CONFIG0` = 3 并读一次 PHY 寄存器 | 在写缺省 EDID 之前（`hdmi` 中断自检） | 不发 | 不做 | 只为判断 `hdmi` 中断能否使用；本模块不用该中断，不写 |
| `VO1_GRF` `0x008` 的 bit1、bit2 | 写 | 写，另置 bit10 与 `0x004` 的 bit8（HDCP1 的两项） | 上电第 17 步写 bit1、bit2 | 本模块不走 HDCP1，主线也不写另两项，不写 |
| EDID 字节写几遍 | 一遍，块数上限 4（512 字节） | 两遍（源码注释 `write block3_4`） | 一遍 | 厂商的第二遍把同一份字节再写一遍，写满块 3～4。本模块的 EDID 是 2 块、声明 1 个扩展块，一遍足够，不改 |
| 从地址与两个使能位的写法 | 先整段置 `0x50` 与写使能，再改读使能 | 同左 | EDID 序列第 8～10 项 | 写完之后的校验经 `HrxHwEdidReadback` 读两遍，以第二遍判定；第一遍读在开发板上错开一个字节，原因未查明 [推断]。 |
| `HDCP2_CONFIG`、`I2C_SLAVE_CONFIG1`、`SCDC_REGBANK_CONFIG0`、定时器基准 | 接上处理的子模块初始化里写；用户写 EDID 时已写好，探测时自带的缺省 EDID 则在置 HPD 之后约 110 ms 才写 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2527-2538] | 探测时写一次（不含 `HDCP2_CONFIG`），接上处理里再写，都在置 HPD 之前 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:5068][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3432-3438] | EDID 序列第 2～7 项在置 HPD 之前写，HPD 后的 PHY 表第 1～10 步再按同一序列初始化 | 保留写入前的冗余设置，置 HPD 后的执行点与厂商 PHY 配置次序相同 |
| `POWERPROVIDED` | 接上处理里置 1 | 接上处理里、置 HPD 之前置 1 | HPD 置位后的 PHY 表第 11 步，5V 去抖为有才置 1 | 取值与两份驱动相同，调用点按诊断路径放在 HPD 之后 |

- 依据：清 `PHY_CONFIG` 的两位与写缺省 EDID 的次序 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2396][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:3053][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4254][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4158-4164]；主线探测的次序（时钟与复位 → `hdmirx_init` → 写缺省 EDID）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:3000-3055]；关闭全部中断 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2347-2372][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4127-4157]；`PHYCREG_CONFIG0` = 3 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2381]；EDID 字节写两遍 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1325-1331]；块数上限 4 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:49-50]。
- 主线驱动不带缺省 EDID 时（内核选项 `CONFIG_VIDEO_SYNOPSYS_HDMIRX_LOAD_DEFAULT_EDID` 不选），探测后 HPD 保持撤销，用户经 `v4l2-ctl` 写 EDID 时才置 HPD；这时接上处理已在 5V 有效后执行过 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/Kconfig:19-36][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:692-739]。因此两份驱动通常的用法里，信号源读 EDID 时上表各项都已写好。
- 写入要进入存储，`DMA_CONFIG11` 的写使能（bit7）必须置位；回读要 `DMA_CONFIG11` 的读使能（bit8）置位。两位不置位时，写进 `DMA_CONFIG10` 的字节不进入存储，`DMA_STATUS14` 为 0、读出全 0。写入与回读的掩码见上表第 8～10 项。

### 写 EDID 与两份 Linux 驱动的逐寄存器对照

| 步 | 主线 `hdmirx_write_edid_data` | 厂商 `hdmirx_write_edid` | 本模块 | 开发板读数 |
|---|---|---|---|---|
| 写之前的时钟与复位 | 探测时打开时钟、复位脉冲之后才写 | `hdmirx_runtime_resume` 里打开时钟、复位脉冲之后写 | 上电第 1～12 步，第 19 步"能否访问"通过 | 守卫通过，十项都执行 |
| 撤销 HPD | 写之前（`hdmirx_set_edid` 与 `hdmirx_load_default_edid`） | 写函数开头 | 写之前（`HrxHwHpdSet` 撤销） | `hpd: revoked` 在第 1 项之前 |
| `DMA_CONFIG11` 从地址 `0x50`、写使能 1、读使能 0（掩码 `0x1FF`） | 有 | 有 | 第 8 项 | 写 `0x600100D0` 读回 `0x60010050` |
| 逐字节写 `DMA_CONFIG10` | 块数 × 128 字节一遍（缺省 EDID 256 字节） | 256 字节写两遍（注释 `write block3_4`） | 256 字节一遍（第 9 项） | — |
| 读回 | 只在调试级别：从写状态直接改为读使能 1、写使能 0，读同样多的字节 | 同左 | 先清两个使能位，等 10 ms 再置读使能，读两遍，以第二遍判定 | 两遍都 256 字节一致 |
| 两个使能位清 0（掩码 `0x180`） | 有 | 有 | 第 10 项 | 读回 `0x60010050` |
| 置 HPD 之后读存储 | 不读：`get_edid` 返回驱动里的副本 | 不读：同左 | `hrxdiag edid read` 与存储核对读存储 | 置 HPD、信号源读过之后 256 字节全是 `0x71` |

- 依据：[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:555-598][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:741-766][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2458-2473][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1291-1366][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1394-1421][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4226-4254]。
- 写入的寄存器序列与两份驱动相同；不同的只有厂商的第二遍与读回的时机。开发板实测：写入时十项都执行、两遍读回都与第 0 档逐字节一致（`edid: profile 0 written, 256 bytes verified`），写入本身没有问题。
- 全是 `0x71` 不是存储内容被改写：改成全 `0x71` 要 256 次写入，信号源两轮只做单字节读（带字节地址的读，没有写数据）。也不是读起点错开：错开时读出的仍是 EDID 的字节，取值有几十个（写完紧接着那一遍错开一个字节时相等 107）。第 0 档 EDID 里 `0x71` 只在第 58、131、171 字节（第 1 个详细时序的第 4 字节、CTA 块第 3 字节、原生详细时序的第 4 字节）。因此读出的是同一个字节反复出现：`DMA_STATUS14` 的读数没有随读前进 [推断]。
- 两份驱动置 HPD 之后都不读存储，寄存器一侧的读在 DDC 从机工作期间是否有效没有依据可查 [推断]。DDC 从机给信号源的字节也从这块存储取：存储一侧停住时，从机等不到数据、延展时钟，信号源一侧就是 0 次 NACK、逐字节超时 [推断]。存储核对的四个时刻与线电平用来判断这一点，判读见"存储核对与线电平"。
- `PHY_CONFIG` 的 `HDMI_DISABLE`：写 EDID 时两份驱动里都是 1（复位值 `0x103`，`hdmirx_init` 与 `hdmirx_power_on` 只清 bit0、bit1），与本模块相同。信号源读 EDID 时两份驱动里都已是 0：厂商在接上处理里置 HPD 之后紧接着做 PHY 配置、清 `HDMI_DISABLE` 并等应答 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3438-3439][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1644-1647]；主线探测时置 HPD，约 110 ms 后热插拔工作见到 5V 进入接上处理，同样清它 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2472][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2527-2538][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2203-2215][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:985-988]。开发板实测：本板的显示驱动看到 HPD 约 210 ms 后才开始读 EDID，且读之前已点亮输出（TMDS 已在线上）。此前本模块在诊断路径上不做 PHY 配置，信号源读 EDID 时 `HDMI_DISABLE` 仍为 1、PHY 的 SRAM 没有加载（`SYS_GRF 0x384` 读 `0x00DF2270`，bit10 `HDMIRXPHY_SRAM_INIT_DONE` 为 0）。现在 HPD 置位后的步骤表已经补上这段配置，并要求 `HDMI_DISABLE` 与两个 ACK 都读回 0、SRAM bit10 为 1；能否消除超时由下一次开发板复测判定。

## HRX-CAP-CTRL-HPD 热插拔与 5V

### 5V 检测

- 引脚与极性：`GPIO2_B7`（`RK_PB7`），低电平表示信号源供 5V。引脚、极性与板上检测电路见 [platform.md](platform.md) 的"板上连接"一节。
- 引脚配置：启动设备时把 `BUS_IOC` 0x04C 的 `[15:12]`（复用）写 0（GPIO）、`VCCIO3_5_IOC` 0x124 的 `[15:14]`（上下拉）写 0（不上拉不下拉），每笔写后回读核对，写一行 `fivev: pin setup:` 日志记下写入前后的值。原因：板上 100 kΩ 把脚上拉到 1.8 V，没有 5V 时靠这个上拉保持高电平；SoC 复位缺省是下拉，内部下拉与外部上拉分压后脚一直读低，插拔也不产生中断。主线设备树为这个脚写的是 `RK_FUNC_GPIO` 与 `pcfg_pull_none`，Windows 下没有 pinctrl，`rk3xgpio` 也不实现引脚配置，由本驱动写。依据与读数见 [platform.md](platform.md)。
- 这两笔写不在"上电步骤表"里：5V 检测在设备启动后的任何状态都要用（中断在启动设备时连接，`5v` 诊断在上电后读），与接收控制器的上电、下电无关；放进上电步骤表会让"下电步骤表"把它恢复为下拉，下电后脚又读低。IOC 在常开的域里，启动设备后写是安全的（不访问 CRU 与接收控制器）。写值与次序由纯函数 `HrxBuildFiveVPinPlan` 生成，执行在 `hrx_driver.c` 的 `HrxFiveVPinSetup`；判"配置是否就位"的纯函数是 `HrxFiveVPinConfigured`，`5v` 采样前用它读一次，配置不对时写一行原因。
- 电平：直接读 `GPIO2` 的 `EXT_PORT` bit15，0 表示信号源供 5V。只读 GPIO2，不写 GPIO2 的任何寄存器；读之前检查 `PCLK_GPIO2` 门控已打开。
- 去抖：间隔 1 ms 采样 10 次，至少 7 次为 0 才判为"有 5V"，与主线驱动相同。纯函数输入 10 个采样，输出判定。
- 变化通知：连接 `HRX0` 的第 2 个中断资源（`rk3xgpio` 提供的 GPIO 中断，双沿）。ISR 仅计数并排 DPC；DPC 唤醒信号线程。信号线程收到通知后 10 ms 再去抖。信号线程进入代码前（第一批），DPC 只写一行日志——同一事件只写第一次，其后只计数。
- 中断资源不存在或连接失败时，写一行原因，信号线程每 200 ms 去抖一次。
- 采样失败（`GPIO2` 或 `CRU` 的窗口未映射、`PCLK_GPIO2` 被门控）与"没有 5V"是两件事：采样失败时保留已有的 5V 值、跳过这一次的判定（状态与两个计数不变，下一次再采样）并按拒绝原因写一次；按"没有 5V"处理会误做拔出。
- 诊断请求 `5v` 返回：去抖结果、10 个采样、GPIO 中断计数、是否在轮询。
- 就绪结论（"就绪结论"一节）为代码 5（没有 5V）时，结论原文之后接 ` (…)` 写同一组读数：信号线程最近一次去抖的 10 个采样（`L` 为低电平，即有 5V；`H` 为高电平）、其中低电平的个数、判"有 5V"的下限 7、采样距今多少毫秒，以及 GPIO 中断计数与是否在轮询（`polling yes` 表示中断不可用）。线程第一次采样之前写 `5V not sampled yet`；结论先于第一次采样写出时，采到之后再写一行带读数的结论日志。采样写成文字由纯函数 `HrxFiveVSampleText` 完成。判据只读这一行就能区分"信号源没供 5V"与"检测脚或中断没接好"，不必另跑 `hrxdiag 5v`。

### HPD

| 动作 | 条件 | 寄存器与后续动作 |
|---|---|---|
| 置 HPD | 已写入并核对过 EDID；距最近一次撤销至少 143 ms，不足则等到满 143 ms | `SCDC_CONFIG` 的 `HPDLOW` 清 0；`CORE_CONFIG` 写 1。成功后立即做 5V 去抖，有 5V 才执行"PHY 与子模块"的步骤表，其中的第 11 步置 `POWERPROVIDED` |
| 撤销 HPD | 任何时候 | `HPDLOW` 置 1；`CORE_CONFIG` 写 0；记下时刻 |

- 开发板的 HPD 电路高有效，见 [platform.md](platform.md)。
- `hpd: asserted` 一行同时写 `interrupt time [秒.微秒]`，取自置位完成时的 `KeQueryInterruptTimePrecise`（100 ns）。GPU 内核日志在 `driver/rk3588gpu.h` 的 `GpuNow100ns` 用同一函数生成行首时间戳，接收端日志行首本来也用这一函数，因此两份日志的时间基准相同；正文中的数值供按 HPD 时刻直接对齐，不再按发送端轮询间隔猜偏差。
- `SCDC_CONFIG` 的读改写只改 `HPDLOW`（bit1，掩码 `0x2`）。`POWERPROVIDED`（bit0，掩码 `0x1`）不在 `HrxHwHpdSet` 里写，避免把 HPD 本身与 PHY 配置耦合成一次不可拆分的寄存器序列。没有 5V 或采样失败时只跳过 PHY，HPD 仍算置位成功；PHY 已执行但轮询超时或回读失败时，HPD 出参返回 `STATUS_IO_DEVICE_ERROR`，`Level` 仍为 1。
- 厂商驱动在 `hdmirx_plugin` 中先置 HPD、后做 PHY 配置 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3422-3439]，诊断路径采用同一次序。主线的缺省 EDID 路径先置 HPD，约 110 ms 后的热插拔工作见到 5V 再做子模块与 PHY 配置 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2203-2215][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2527-2538]。诊断路径与信号线程都复用 `HrxHwPhyConfigure`，不另写一份 PHY 序列。
- 自动路径（`HdmiRxEnable` 为 1 时的信号线程）也会置与撤销 HPD：去抖后有 5V 时在子模块初始化与 PHY 配置之前置 HPD；去抖后没有 5V（`WAIT` 与 `LOCKED` 两处）与等待锁定失败（4620 ms 超时、合理性检查 20 次重读仍不通过）时撤销 HPD；子模块初始化与 PHY 配置失败时同样按一次失败处理并撤销 HPD；读到信号变化时不撤销 HPD（"状态转换"表的各行）。次序与诊断路径一致：置位前补足 143 ms，置 HPD 的前提是已写入并核对过 EDID——没有就不写寄存器，按接上失败处理，状态与两个计数不变，下一个周期重新判定。信号线程只在开关为 1 时存在；开关为 0 时 HPD 只由诊断路径置与撤销。
- `HrxHwHpdSet` 也被写 EDID 与下电里的撤销调用，这些路径不运行 PHY。撤销 HPD 不在本函数清 `POWERPROVIDED`；状态机的拔出处理按 [registers.md](../../../external/rk3588-hdmirx/registers.md#信号变化与拔出) 清它。
- HPD 属性在置位之前、撤销之后 10 ms 与 1000 ms 各做一次存储核对（"存储核对与线电平"），只写日志；`HrxHwHpdSet` 本身不做核对。1000 ms 核对后若 SDA 在全部 64 次采样中均为低，属性自动执行一次"存储核对与线电平"中的 13 步 `ddc reset`，并写触发原因与复位结果。
- 每次置位成功后，以 `HrxHwHpdSet` 在寄存器置位完成时记下的 `HpdAssertTime` 为起点，在 50、150、300、600、1200、2500 ms 各做一次 64 次线电平采样。`HrxHwHpdDdcSamplesRun` 负责时刻表：PHY 的每一步、每次 1 ms 轮询等待与两次 100 µs 等待之前，先执行全部已经到期的采样；配置结束后再补足余下目标时刻。PHY 与采样因此按时间先后交错，不会把前三个采样推迟到整段 PHY 之后。目标时刻已经到了就立即采样，日志同时写标定时刻与实际经过的毫秒数：`ddc: <N> ms after hpd on (actual <T> ms): ddc lines low in 64 samples: …`。50 与 150 ms 两点夹住开发板发送端在置 HPD 后约 100 ms 开始读 EDID 的时刻。PHY 实际执行时，另在它前后各写一行 `ddc: before phy: …`、`ddc: after phy: …`。
- HPD 的置位与 5V 无关：没有信号源时，插头的 HPD 电路没有电，置位没有效果。
- `REPLUG` 把上面的一轮做成一次诊断脉冲：信号线程持单飞闸撤销 HPD、按请求的低电平（不少于 143 ms）等待、写入 `EdidProfile` 或一个 EDID 变体（复用两遍回读校验）、置 HPD；随后各轮状态机记录撤销、置位、失锁、重锁与就绪各时刻（相对请求被接受的毫秒数）。撤销到置位不短于 143 ms，置位到就绪的判据为 3000 ms；信号源没有反应或没重锁时判 SKIP 并写 `source ignored <项>`，重锁后驱动没有就绪或代号没前进判 FAIL。
- 用软件撤销再置 HPD，信号源会重新读 EDID，相当于一次插拔。上板测试用它代替插拔线缆。

## HRX-CAP-CTRL-PHY PHY 与子模块

`HrxBuildPhyPlan` 生成步骤表，`HrxRunPhyPlan` 只经回调读写寄存器与等待，`HrxHwPhyConfigure` 提供 MMIO、1 ms 睡眠、微秒等待和同基准计时。每步结果只写进内存里的 `HRX_PHY_RESULT.Step`，不逐步写日志，也不逐步同步落盘；进入配置前的访问守卫已同步落盘一次。执行完写一行汇总，包含完成步数、计划步数、实际毫秒数、最后的 `PHY_CONFIG` 与 `SYS_GRF 0x384`、第一个失败步及其偏移、期望值和读数。逐步记录只由 `hrxdiag phy` 从出参读出打印。调用点有两个：`hpd on` 置位成功后，以及单独执行一次的 `hrxdiag phy`。两者都要求已上电、"能否访问"通过、10 次 5V 去抖为有；没有 5V 时不写寄存器并返回 `STATUS_DEVICE_NOT_READY`。`hpd on` 把这种情况按"未执行 PHY、HPD 已置位"处理，单独 `phy` 把它作为失败结果显示。

每次上电后的第一次配置先执行 22 步一次性初始化：第 1～10 步按主线顺序把 `MAINUNIT_0/1/2`、`AVPUNIT_0/1`、`PKT_0/1/2`、`SCDC`、`CEC` 的 `MASK_N` 整字写 0；第 11～22 步先读状态，再按同样顺序加 `HDCP`、`HDCP_1` 清十二组状态，写值都是 `0xFFFFFFFF` [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2347-2372]。`PhyInterruptsClosed` 记下这 22 步是否已完成，后续配置不重复；每次上电把它清 0。厂商还关闭 HDCP 两组屏蔽，本模块不使用这些中断，按主线的十组写 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4128-4156]。

此后固定为下表 41 步。UPDATE 是读、改、写并回读核对掩码内的位；WRITE 是整字写并回读；CLEAR 先读 `偏移-8` 的状态再写清除寄存器；WRITE_NR 只写不读，用于两份 Linux 驱动也只写不读的偏移。子模块部分依据 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:993-1030][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1197-1206]，PHY 部分依据 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:928-991][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1588-1650]。

| 步 | 类型 | 寄存器、掩码与写值 | 完成判定或作用 |
|---|---|---|---|
| 1 | UPDATE | `HDCP2_CONFIG`，`0x6` ← `0x2` | 覆盖使能 1、覆盖值 0 |
| 2 | UPDATE | `I2C_SLAVE_CONFIG1`，`0xFFFF` ← `0x8015` | SDA 输出/输入保持 `0x80`/`0x15` |
| 3 | UPDATE | `SCDC_REGBANK_CONFIG0`，`0xFF` ← `0x01` | 接收端版本 1 |
| 4 | CLEAR | `MAINUNIT_0_INT_CLEAR` ← `0xFFFFFFFF` | 清本次定时器锁定前的旧事件 |
| 5 | WRITE_NR | `GLOBAL_TIMER_REF_BASE` ← 根据快照计算的 `clk_hdmirx_ref`；无法计算时 `428571429` | 不读这个只写偏移 |
| 6 | POLL | `MAINUNIT_0_INT_STATUS` bit26 = 1，20 ms | `TIMER_BASE_LOCKED` |
| 7 | UPDATE | `CMU_CONFIG0`，`0x7FFF0E00` ← `0x00020200` | TMDS/音频稳定余量 2/1 |
| 8 | UPDATE | `DESCRAND_EN_CONTROL`，`0x3` ← `0x1` | 解扰选择 1 |
| 9 | UPDATE | `CED_CONFIG`，`0x0F007FFF` ← `0x0B000010` | 三项检查与最大误码 `0x10` |
| 10 | UPDATE | `DEFRAMER_CONFIG0`，`0x103` ← `0x103` | 取主线的场同步重映射滤波与阶数 3 |
| 11 | UPDATE | `SCDC_CONFIG`，`0x1` ← `0x1` | `POWERPROVIDED` = 1 |
| 12 | CLEAR | `SCDC_INT_CLEAR` ← `0xFFFFFFFF` | 清 TMDS 配置变化等旧事件 |
| 13 | UPDATE | `PHY_CONFIG`，`0xE00` ← 0 | `REFFREQ_SEL` = 0（24 MHz） |
| 14 | UPDATE | `PHY_CONFIG`，`0x8000` ← `0x8000` | `RXDATA_WIDTH` = 1 |
| 15 | UPDATE | `PHY_CONFIG`，`0x1` ← `0x1` | `PHY_RESET` = 1 |
| 16 | DELAY_US | 100 µs | 复位脉冲高电平 |
| 17 | UPDATE | `PHY_CONFIG`，`0x1` ← 0 | `PHY_RESET` = 0 |
| 18 | DELAY_US | 100 µs | 复位后等待 |
| 19 | WRITE_NR | `PHYCREG_CONFIG0` ← `0x3` | 选 CR 并行接口 |
| 20 | POLL | `SYS_GRF 0x384` bit10 = 1，10 ms | `HDMIRXPHY_SRAM_INIT_DONE` |
| 21 | WRITE | `SYS_GRF 0x304` ← `0x00020002` | bit1 写使能并置 `HDMIRXPHY_SRAM_EXT_LD_DONE`，回读 bit1 |
| 22～31 | PHY_WRITE | PHY `0x004F` 依次写 2、3、2、2、3、2、0、1、0、0 | 每次等写完成，20 ms 超时 |
| 32 | PHY_WRITE | PHY `0x20E9` ← `0x52DA` | `CDR_SETTING_BOUNDARY_3_DEFAULT` |
| 33 | PHY_WRITE | PHY `0x20EA` ← `0x43CD` | `CDR_SETTING_BOUNDARY_4_DEFAULT` |
| 34 | PHY_WRITE | PHY `0x20EB` ← `0x35B3` | `CDR_SETTING_BOUNDARY_5_DEFAULT` |
| 35 | PHY_WRITE | PHY `0x20FB` ← `0x2799` | `CDR_SETTING_BOUNDARY_6_DEFAULT` |
| 36 | PHY_WRITE | PHY `0x20FC` ← `0x1B65` | `CDR_SETTING_BOUNDARY_7_DEFAULT` |
| 37 | UPDATE | `PHY_CONFIG`，`0x2` ← 0 | `PHY_PDDQ` = 0 |
| 38 | POLL | `PHY_STATUS` bit0 = 0，10 ms | `PDDQ_ACK` = 0 |
| 39 | UPDATE | `PHY_CONFIG`，`0x100` ← 0 | `HDMI_DISABLE` = 0 |
| 40 | POLL | `PHY_STATUS` bit1 = 0，50 ms | `HDMI_DISABLE_ACK` = 0 |
| 41 | 特殊 UPDATE | 读 `SCDC_REGBANK_STATUS1`，把 bit1 写入 `PHY_CONFIG` bit16 | `TMDS_CLOCK_RATIO`，回读核对 |

每个 PHY_WRITE 是一次完整的间接写：先读 `MAINUNIT_2_INT_STATUS` 并写 `MAINUNIT_2_INT_CLEAR = 0xFFFFFFFF`，再依次写 `PHYCREG_CONFIG1` = PHY 地址、`PHYCREG_CONFIG2` = 16 位数据、`PHYCREG_CONTROL` = `0x2`；每 1 ms 轮询 `MAINUNIT_2_INT_STATUS` bit10，20 ms 超时，成功或超时都再清一次完成位。成功时另读 `PHYCREG_STATUS` 写入日志。本路径只写 PHY，不发 PHY 读请求；Linux 的读完成位是 bit11，本表不使用 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:842-906][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1501-1566]。

与两份 Linux 驱动的取舍：

| 项 | 主线 | 厂商 | 本模块的选择 |
|---|---|---|---|
| `HDCP2_CONFIG` | 子模块初始化写覆盖使能 1、覆盖值 0 | `hdcp_start` 在置 HPD 前置覆盖使能 | 保留第 1 步，和 EDID 写序列里的冗余初始化一致 |
| `DEFRAMER_CONFIG0` | 写 `0x103` | 控制器初始化不写 | 取主线；保留现有寄存器序列文档中的值 |
| `VIDEO_CONFIG2`、`VMON_CONTROL` | 不写 | 控制器初始化另写 | PHY 配置里不写：这两项属于视频时序识别，不是 PHY 配置或 DDC 应答所缺的一步，主线也不需要；同步极性的翻转另写 `VIDEO_CONFIG2` 的两个使能位，见本节末尾 |
| 完成事件 | 等 `hdmi` 中断并打开对应屏蔽 | 同左 | 不打开屏蔽，直接轮询状态；PHY 写、定时器、SRAM 与两个 ACK 超时就停止，不继续后续写 |
| 定时器基准 | 常数 `428571429`，20 ms | 同值，轮询实现的总等待约 10 ms | 频率取快照，20 ms 超时，取主线 |
| 超时后的处理 | 写错误日志后继续 | 同左 | 按本次未锁定返回 `STATUS_IO_DEVICE_ERROR`，日志写出步号、地址、期望值与读数；不把未完成的 PHY 当作已配置 |
| `POWERPROVIDED` 与 HPD | 热插拔工作中置 `POWERPROVIDED`，缺省 EDID 的 HPD 已在约 110 ms 前置位 | 先子模块与 `POWERPROVIDED`，再置 HPD、做 PHY | 按本诊断路径要求：先置 HPD，去抖后执行同一张表，第 11 步置 `POWERPROVIDED` |

- 同步极性的翻转（合理性检查的第 10 次重读，见"状态转换"一节）会写 `VIDEO_CONFIG2`：本模块只改它的两个使能位（bit18、bit16，`hdmirx/hrx_regs.h` 的 `HRX_CTRL_VPROC_POL_OVR_EN_MASK`），与 `DMA_CONFIG6` 的两个翻转使能位（bit4、bit5）一起置或一起清，两个覆盖值位不动。主线的 `hdmirx_toggle_polarity` 在使能时还把两个覆盖值位清 0 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:363-389]，本模块不改覆盖值位。
- 每步的写值、读回、附加读数、实际等待毫秒数与结果留在 `HRX_PHY_RESULT.Step`，整表实际用时留在 `ElapsedMs`。成功或失败都只写一行 I/W 级 `phy: D of N steps done in T ms, PHY_CONFIG 0x…, SYS_GRF 0x384 0x…, first failed step F (offset 0x…, want 0x…, read 0x…)`；成功时 `F` 为 0，其余失败字段也为 0。执行前后各采样一次 DDC 线电平。`PHY_RESET`、`PHY_PDDQ`、`HDMI_DISABLE` 成功时应都为 0，SRAM bit10 应为 1。固定等待只有两次 100 µs；各轮询立即成功时不等 1 ms。所有轮询都超时时的等待预算为 390 ms（20 + 10 + 15×20 + 10 + 50 ms），超时时在失败步停止，不会付完这张总预算。
- UPDATE/WRITE 的回读不符与轮询超时一样立即停止；WRITE_NR 不为了记录新读未验证的偏移。CLEAR 不把状态读回 0 当成硬判据，因为清除期间还可能有新事件。
- `hrxdiag phy` 的属性出参带整张表及执行结果；工具只打印已执行步，失败步之后的占位项不显示为成功。HPD 路径只把结果写进出参和驱动的一行汇总，不重复打印到用户态。

## HRX-CAP-CTRL-SIG 信号状态机

### 线程

- 信号线程是一个系统线程（`hdmirx/hrx_signal.c`，由 `IoCreateSystemThread` 建立），`HdmiRxEnable` 为 1 时启动设备后创建，停止设备时退出。它等待三个事件之一：退出、5V 变化（GPIO 中断的 DPC）、诊断请求。退出事件能打断每一次等待，因此停止设备与进入 D3 时线程在一个轮询周期之内退出。
- 三个事件的复位方式：退出是手动复位的事件，置位后一直有效；5V 变化与诊断请求是自动复位的事件（`SynchronizationEvent`），一次等待满足即复位。5V 变化事件若是手动复位的，5V 中断来过一次之后它就一直置位，每次等待都立即返回它。开发板上见过这一后果：退出请求之后线程在主循环里空转，停止设备一直等不到线程结束（转储里退出请求为 1，退出事件与 5V 变化事件都置位，5V 中断计数为 1，线程的内核态时间与禁用开始以来的时长相同）。
- 退出事件排在等待数组的第一个：`KeWaitForMultipleObjects` 的 `WaitAny` 在多个对象同时置位时报告的是下标最小的那一个（开发板实测：5V 变化排第一、退出排第三时，两者都置位，等待总是报告 5V 变化）[推断]。线程每次醒来先看退出请求（`hdmirx/hrx_calc_sigfsm.h` 的 `HrxSignalWake`），已置位就退出，不论等待报告的是哪一个对象。
- 线程的每一次等待都能被退出事件打断，但 5V 采样（`hdmirx/hrx_hw.c` 的 `HrxHwFiveVSample`）内部用 `KeDelayExecutionThread` 每 1 ms 采一次、共 10 次，这段等待不能被退出事件打断。停止设备或进入 D3 时，线程最坏再多等约 9 ms（10 次采样之间的 9 个 1 ms 间隔），仍在"一个轮询周期之内退出"的判据之内。
- 每一轮的处理：读 5V 与原始读数 → 判定状态机（`hdmirx/hrx_calc_sigfsm.h` 的 `HrxSignalTransition`）→ 按动作列表逐条执行 → 持 `SigLock` 更新信号描述、代号加 1 → 放单飞闸 → 代号加了 1 时通知运行中的采集引脚 → 按返回的毫秒数等待。
- 代号变化的通知：一轮处理发布了新的信号描述（进入锁定或置为"无信号"）时，放闸之后调用 `hdmirx/hrx_pin.c` 的 `HrxPinSignalNotify`。它只排队设备上下文的 `PinNotifyDpc` 就返回，不持 `RingLock` 与 `DmaBufferMutex`；DPC 持 `RingLock` 读运行引脚指针、放锁之后调用 `KsPinAttemptProcessing(pin, TRUE)` [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/nf-ks-kspinattemptprocessing.md:62-64]，引脚处理函数随后按新信号停、建、开帧 DMA（[Windows 采集接口](../avstream/design.md#拔插与改分辨率)的"拔插与改分辨率"）。通知排在放闸之后，处理函数调用"停止""开始"取闸时不必等本线程。没有运行引脚时 DPC 无事可做；设备上下文释放之前 `HrxDeviceRelease` 调用 `KeFlushQueuedDpcs` 等这个 DPC 执行完。
- 每个动作组之前重读快照：读写接收控制器的任何寄存器之前重读快照（"能否访问"一节），动作的守卫按这一份快照判定"能否访问"。
- 5V 去抖的间隔按 5V 的 GPIO 中断是否连接分档：中断已连接时每 100 ms 一次，中断资源不存在或连接失败时每 200 ms 一次（见"5V 检测"）；收到 5V 变化的通知后 10 ms 再去抖。
- 每次处理在 `PASSIVE_LEVEL` 进行；共享字段的拷入拷出持 `SigLock`，硬件访问与落盘在锁外进行——`CtlLock` 是自旋锁，会把 IRQL 抬到 `DISPATCH_LEVEL`，硬件访问与等待都不持它；与诊断操作经同一个单飞闸互斥。
- 动作的寄存器序列都在 `hdmirx/hrx_hw.c`，线程只调用它们：线程里没有上电与写 EDID 的序列。HPD 的置位与撤销走 `HrxHwHpdSet`（置位前补足 143 ms，置位的前提是已写入并核对过 EDID），子模块初始化与 PHY 配置走 `HrxHwPhyConfigure`（它一次做完 22 步一次性初始化与 41 步 PHY 配置，其中第 11 步置 `POWERPROVIDED`）；数据通路的复位、TMDS 时钟比、拔出处理、同步极性的翻转与 `axi` 的复位各有 `hrx_hw.c` 里的一个入口。
- 单飞闸是 try-lock，不等待：诊断请求遇闸被占时拒绝并写一次原因；信号线程遇闸被占时跳过每轮的动作，状态与两个计数不变，下一个周期重新判定。等待期间不持闸。驱动自己的启动与收尾按"调用者"一节等闸空闲（上限 2 秒）。
- 退出：主循环醒来见到退出请求就跳出，写一行 `signal: thread exits (N loops)`。收尾方等到线程结束时写 `signal: thread stopped N ms after the exit request`。移除设备时线程未结束的，线程结束时释放设备上下文，另写一行 `signal: the device was removed before the thread exited; the thread frees the device context`（"调用者"的"线程不退出时的收尾"）。

### 状态转换

| 当前 | 事件 | 动作 | 下一状态 |
|---|---|---|---|
| `IDLE` | 去抖后有 5V | 置 HPD（补足 143 ms，在 PHY 配置之前）、子模块初始化、`POWERPROVIDED` 置 1、PHY 配置 | `WAIT` |
| `WAIT` | 每 10 ms 判定三个锁定条件 | 全部满足：写 `DATAPATH_SWRESETREQ`，等 AVI 信息帧，等 50 ms，识别时序与色彩格式 | 合理：`LOCKED`；不合理：每 10 ms 重读，最多 20 次，第 10 次重读时翻转同步极性的覆盖，仍不通过按未锁定处理（按拔出处理并撤销 HPD） |
| `WAIT` | 4620 ms 内未锁定 | 按拔出处理（`POWERPROVIDED` 清 0，PHY 进入关闭）并撤销 HPD；200 ms 后重试；连续 5 次失败后改为每 1 秒重试，只写第一次的原因 | `IDLE` |
| `WAIT`、`LOCKED` | 去抖后没有 5V | 按拔出处理；撤销 HPD；信号描述置为"无信号"，代号加 1 | `IDLE` |
| `LOCKED` | 每 20 ms 读信号变化的状态位 | 任一置位，或三个锁定条件之一消失：调 `hdmirx/hrx_dma.c` 的 `HrxDmaAbort` 停止帧 DMA（本线程已持单飞闸：中断同步下关 DMA 并把缓冲环置"已中止"，不等中断，见[帧写入与缓冲](../frame-dma/design.md#信号线程的中止)），复位 `axi`，信号描述置为"无信号"，代号加 1；50 ms 后重新初始化。HPD 不动——信号源还接着 | `WAIT` |
| `LOCKED` | `SCDC_INT_STATUS` bit2 置位 | 按 `SCDC_REGBANK_STATUS1` 重设 `TMDS_CLOCK_RATIO` | `LOCKED` |
| `IDLE`、`LOCKED` | 子模块初始化与 PHY 配置失败 | 动作同等待锁定失败：按拔出处理、撤销 HPD，只在第一次写原因（原因 14 `phy configuration failed`）；失败次数加 1，200 ms 后重试（第 5 次起每 1 秒）。已执行的动作不撤回 | `IDLE` |

- 信号变化的状态位：`MAINUNIT_0_INT_STATUS` 的 bit4、bit5，`MAINUNIT_2_INT_STATUS` 的 bit1，`AVPUNIT_0_INT_STATUS` 的 bit20～22。读后写对应的清除寄存器。这些状态位在屏蔽时是否仍然记录事件未验证；因此每 20 ms 另比较一次三个锁定条件与本次解码的信号描述，与锁定时发布的信号描述不同即按信号变化处理（`hdmirx/hrx_calc_sigfsm.h` 的 `HrxSignalTimingDiff`）。
- 锁定后比较的字段与容差：
  - 比较的次序：有效宽、有效高、隔行、行总长、场总长、色彩格式、位深、DVI 或 HDMI，最后是像素时钟。
  - 有效宽、有效高、隔行、色彩格式、位深、DVI 或 HDMI 按相等比较。
  - 行总长与场总长相差超过锁定值的 1% 才算不同（`HRX_SIG_TOTAL_TOLERANCE_PCT`）。
  - 像素时钟相差超过锁定值的 1% 才算不同（`HRX_SIG_PIXEL_CLOCK_TOLERANCE_PCT`）。
  - 不参与比较：同步宽、前沿与后沿、量化范围、VIC、代号，以及寄存器字里未解码的位。
  - 依据（开发板实测，同一路 1920x1080 信号源先后三份读数）：`DMA_STATUS11` 为 `0x01111020` 与 `0x00222220`，只有 `[31:9]` 不同，低 9 位（扫描类型、位深、色彩格式）相同；`DMA_STATUS4` 的行同步为 48 与 44，行前沿随之为 84 与 88，行总长都是 2200；`CMU_TMDSQPCLK_FREQ` 为 37126 与 37088（约 0.1%），帧率在 60.00 与 59.94 Hz 之间跳动。按整个寄存器字比较时，稳定信号锁定后 0.4～7 秒就被判为信号变化。
  - 1% 的取法：标准帧率之间除 1000/1001 之外最小的差是 24 与 25 Hz（约 4%），1% 能判出；1000/1001（约 0.1%）与读数的抖动同量级，判不出——60 与 59.94 Hz 之间的切换不按信号变化处理。
  - 行总长与场总长的容差，依据（开发板实测，1280x720p60 信号源）：`DMA_STATUS3` 的行总长在 1648 与 1652 之间交替（CEA-861 的标准值是 1650），行前沿随之为 104 与 108，场总长都是 750，像素时钟约 74.25 MHz 不变，由此计算的帧率在 60.07 与 59.93 Hz 之间交替。按相等比较时，锁定后每 1.5～3 秒丢锁、重锁一次。
  - 行总长与场总长取 1% 的理由：读数的抖动约 0.25%（±2 / 1650）；有效宽高相同的标准时序之间行总长最小的差是 1080p24 与 1080p25 的 2750 与 2640（约 4%），720p50 与 720p60 是 1980 与 1650（约 20%），1% 都能判出。有效宽高变化（例如 1080p 与 720p 互换）按相等比较，不受容差影响。场总长取同一容差：开发板上尚未见到场总长抖动，取同一容差是为了两个总长按同一规则比较；场总长变化而有效高与扫描方式不变的标准时序未查到 [推断]。
  - 判为不同时，日志写第一个不同的字段与两个值，例如 `signal: changed: the timing read differs from the locked one: width locked 1920, now 1280`（像素时钟以 Hz 计）。
- 状态与信号描述的更新规则：动作执行时只记下结果（识别出的时序、"置为无信号"），一轮的动作全部执行完之后，状态、两个计数与信号描述在同一次持 `SigLock` 里写入（`hdmirx/hrx_calc_sigfsm.h` 的 `HrxSignalCommit`）。诊断读 `SIGNAL` 时在同一把锁里复制状态与信号描述，因此两者总是同一轮的结果：
  - 状态为 `LOCKED` 时，信号描述是已锁定的读数；发布进入 `LOCKED` 的同一把 `SigLock` 内同时记录 64 位精确中断时刻 `SignalLockedSince`（`KeQueryInterruptTimePrecise`，100 ns 单位），清空为无信号时同步清零，供采集引脚判定信号连续锁定是否已满 1 秒而不必在开流时重置起点。
  - 进入 `LOCKED` 的条件是复位数据通路、等 AVI 信息帧与 50 ms 之后重读的那一份读数三个锁定条件都满足、合理性检查通过。转换函数按复位之前的读数判定；复位之后的那一份不通过时留在 `WAIT`，两个计数与进入 `WAIT` 的时刻不变，下一轮重新判定，等待锁定的上限仍然计时；这一情况第一次出现时写一行 `signal: the reading after the datapath reset is not usable (...)`。开发板上见过不这样做的后果：状态 `LOCKED` 而信号描述为空。
  - 合理性重读那一行里识别时序那一步通过时同样进入 `LOCKED` 并发布，其后的重读与同步极性翻转两个动作不再执行。
  - 一轮中途没有执行完（退出请求、闸被占或守卫拒绝）时什么都不写入，状态与信号描述都保持上一轮的值。
- HPD 在各行的取舍照厂商驱动：它的信号变化处理先判 5V 在不在——在就重新置 HPD（`hdmirx_plugin`：子模块初始化、`POWERPROVIDED` 置 1、`hdmirx_hpd_ctrl` 置 HPD、`hdmirx_phy_config`、等锁定），不在才撤销（`hdmirx_plugout`：`POWERPROVIDED` 清 0、关中断、`hdmirx_hpd_ctrl` 撤销 HPD、关 DMA、复位 `axi`、关 PHY）[参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3498-3509][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3422-3439][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3455-3474]。因此本模块在信号变化时不动 HPD——源还接着，厂商是重新置位而不是拔下；源拔掉的情形由"去抖后没有 5V"那一行处理。厂商的 `hdmirx_plugin` 等锁定失败时调 `hdmirx_plugout` 并 1000 ms 后重试[参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3441-3448]，本模块的"按拔出处理"与 `hdmirx_plugout` 对应，因此等待锁定失败（4620 ms 超时、合理性检查 20 次重读仍不通过）时同样撤销 HPD。
- 锁定条件：`MAINUNIT_STATUS` bit1、`DMA_STATUS10` bit3、`CMU_STATUS` bit4 同时为 1。
- 另做一次 5V 去抖，间隔按 5V 的 GPIO 中断是否连接分档：中断已连接时每 100 ms 一次，中断未连接时每 200 ms 一次。
- 三个状态的轮询周期：`IDLE` 每 100 ms 做一次 5V 去抖（5V 的 GPIO 中断未连接时每 200 ms 一次），`WAIT` 每 10 ms 判定三个锁定条件，`LOCKED` 每 20 ms 读信号变化的状态位。
- 等待锁定的上限是 4620 ms，按厂商驱动一次循环的实际耗时算：
  - 一次循环的实际耗时由 5V 采样决定：最多 10 次 `usleep_range(1000, 1100)`，计数到 7 次即提前退出，5V 在时是 7 次采样即 7.0～7.7 ms（厂商在常量的注释里写 "if 5V present: 7ms each time"，那是标称下界）[参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:647-666]。
  - 厂商的循环上限是 600 次。算式：340 次 × 7.0 ms = 2380 ms；600 次 × 7.0 ms = 4200 ms，600 次 × 7.7 ms = 4620 ms。每次循环的实际耗时是一个区间，"不短于厂商的 600 次"要覆盖整个区间，因此取上界 4620 ms：按每次 7.0 ms 算，4200 ms 内只完成约 545 次，比 600 次少约 9%。[参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:82][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1776]
  - 开发板上那次读数 "i:340" 是稳定计数达到阈值时 break 的 i，实际运行了 340 次，约 2380 ms，在上限之内。
  - 厂商另有两项固定开销：每 300 次重做一次 PHY 配置，锁定需连续 21 次读到三个条件同时满足[参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:83][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:84][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1789]。两项都不改变每次循环 7.0～7.7 ms 的量级，厂商真正放弃的时刻晚于 4620 ms；本模块的等待锁定不重做 PHY 配置，三个锁定条件一次判定满足即可。
- 失败后的重试间隔：前 4 次失败 200 ms，第 5 次起每 1 秒。连续失败里只写第一次的原因，之后只计数。锁定成功或 5V 消失时失败次数清零。子模块初始化与 PHY 配置失败同样计入失败次数、按同一间隔重试，因此它与等待锁定失败共用一条计数线。
- 合理性检查不通过时每 10 ms 重读，最多 20 次，第 10 次重读时翻转同步极性的覆盖；20 次仍不通过按未锁定处理（按拔出处理、撤销 HPD 并计入失败次数）。重读次数属于一次锁定尝试：进入等待（`IDLE` 去抖后有 5V、`LOCKED` 信号变化后重新初始化）、锁定成功、5V 消失与一次尝试失败时清零，下一次尝试重新从 0 计，第 10 次翻转极性的机会每次尝试都有。
- 转换函数（`hdmirx/hrx_calc_sigfsm.h` 的 `HrxSignalTransition`）的输出带一个未锁定原因字段，取值是合理性检查的各条规则（宽、高、行同步、场同步、行后沿、场后沿、行前沿、场前沿）与锁定条件未同时满足、等待超时、5V 消失、信号变化。`HrxSignalTimingValid` 只返回 0 或 1，看不出是哪一条规则不通过；线程靠这个字段写出是哪一条不合格与对应的读数。第 14 项（`HRX_SIG_REASON_PHY`）不由转换函数给出：子模块初始化与 PHY 配置失败时由 `HrxSignalPhyFailed` 写进同一个字段，表示状态机没有走到等待锁定。
- 子模块初始化与 PHY 配置失败时整份换掉动作列表：`IDLE` 有 5V 那一行（置 HPD、子模块初始化、`POWERPROVIDED` 置 1、PHY 配置）与 `LOCKED` 信号变化那一行（停止 DMA、复位 `axi`、清信号描述、等 50 ms、子模块初始化、`POWERPROVIDED` 置 1、PHY 配置）执行到子模块初始化时失败，`hdmirx/hrx_signal.c` 把输出整份换成 `HrxSignalPhyFailed` 给出的"等待锁定失败"方案，再从新方案的第 0 个动作执行：已经执行过的动作不撤回，提交按失败方案（转 `IDLE`、失败次数加 1、200 ms 或 1 秒后重试；信号变化那一行此前已清信号描述，因此同时发布"无信号"）。

### 时序与色彩格式

由纯函数按 [registers.md](../../../external/rk3588-hdmirx/registers.md#等待锁定与时序识别) 计算信号描述（`hdmirx/hrx_calc_sig.h` 的 `HrxSignalLockCondition`、`HrxSignalDecode`、`HrxAviUsable`、`HrxSignalChroma`、`HrxSignalTimingValid`、`HrxSignalTimingReason`、`HrxSignalUnsupported`）：

- 宽、高、隔行；行与场的总长、同步宽、前沿、后沿；像素时钟；帧率以分子分母表示（像素时钟 ÷ 总像素数，约分）。有效宽高、行与场的总长、同步宽与后沿取自 `DMA_STATUS2`～`DMA_STATUS5`，前沿 = 总长 − 有效 − 同步 − 后沿；总长小于后三项之和时前沿按 0 计，不做无符号减法（否则下溢成约 42.9 亿的读数）；此时合理性检查的"前沿为 0"一条判它不合格，判定结果与无符号减法相同，只有读数不同。4:2:0 时行总长、行同步与行后沿乘 2（原始寄存器在 4:2:0 下记的是字符单位，乘 2 换回亮度样本单位；有效宽不乘 2）。像素时钟 = TMDS 时钟（`CMU_TMDSQPCLK_FREQ` × 4000 Hz）× 24 ÷ 位深，4:2:0 时再乘 2。帧率 = 像素时钟 ÷（行总长 × 场总长）；隔行时场总长是一个场的行数，此时的帧率是场率，与两份 Linux 驱动相同。
- 色彩格式（RGB、4:4:4、4:2:2、4:2:0）、位深。色彩格式取自 `DMA_STATUS11[2:0]`（0 RGB、1 4:2:2、2 4:4:4、3 4:2:0）；位深取自 `DMA_STATUS11[6:3]`，编码 4、5、6、7 分别是 24、30、36、48 位，其余按 24 位。
- 信息帧包体的字节按 CTA-861 的名字记：PB0 是校验和，PB1 起是数据字节；`PKTDEC_AVIIF_PB3_0` 的四个字节依次是 PB0～PB3，`PKTDEC_AVIIF_PB7_4` 是 PB4～PB7，以此类推到 `PKTDEC_AVIIF_PB27_24`。读包体之前先读 `PKTDEC_AVIIF_PH2_1`（`[7:0]` 版本、`[15:8]` 长度），包体的内容才更新。
- AVI 信息帧能用的条件（`HrxAviUsable`）：HDMI 模式，版本为 2、长度为 13，校验和为 0。校验和是类型码 0x82、版本、长度与 PB0～PB13 逐字节相加取模 256 [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:35-45]。三项缺一即按缺失处理，与主线驱动校验和不对时不用这一份相同 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1085-1098]。版本 3、4 的字节布局未查到（见"信号源属性与交叉核对"），这两个版本同样按缺失处理。信号描述另记 AVI 的版本（`AviVersion`，0 为没有收到）。
- 量化范围：RGB 的在 PB3 的 `[3:2]`（Q，`PKTDEC_AVIIF_PB3_0[27:26]`），YCbCr 的在 PB5 的 `[7:6]`（YQ，`PKTDEC_AVIIF_PB7_4[15:14]`），VIC 在 PB4 的 `[6:0]`。AVI 不能用或量化范围字段为缺省值时，RGB 按 VIC 决定（VIC 为 1 或 0 时全范围，其余有限范围），YCbCr 一律有限范围。
- 色度标准（`HrxSignalChroma`）：
  - RGB 输入按高判定：小于 720 为 BT.601，否则为 BT.709。这时它只决定转成 YCbCr 输出时用哪套系数，是本项目自定的规则。
  - YCbCr 输入按 AVI 的 C（PB2 的 `[7:6]`）与 EC（PB3 的 `[6:4]`）取：C 为 1 是 BT.601，C 为 2 是 BT.709；C 为 3 时看 EC，0（xvYCC601）、2（sYCC601）、3（opYCC601）是 BT.601，1（xvYCC709）是 BT.709，5（BT.2020 恒定亮度）与 6（BT.2020）是 BT.2020 [参考: ext-src/linux-drm-modes/hdmi.h:116-155]。
  - C 为 0（无数据）、EC 为 4（opRGB，只用于 RGB）或 7（保留）、AVI 不能用时，按高取缺省值。厂商驱动在 C 为 0 时取 BT.709 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:843-878]，本模块与 AVI 缺失同样按高取，两种"没有写明"按同一条规则处理。
- EOTF：取自 DRM 信息帧（`PKTDEC_DRMIF_PB3_0`）PB1 的 `[2:0]`：0 SDR、1 HDR 伽马、2 SMPTE ST 2084（PQ）、3 HLG [参考: ext-src/linux-drm-modes/hdmi.h:189-194]。版本为 1、长度为 26 时才取；DVI 模式或没有 DRM 信息帧时为 SDR。
- DVI 模式（`DEFRAMER_STATUS[6:4]` 为 0）时没有信息帧与音频，色彩格式按 RGB 全范围，EOTF 为 SDR。
- 合理性检查：宽与高在 100～5000；行同步与场同步不为 0，行同步不超过 200、场同步不超过 100；行与场的前沿与后沿不为 0 且不超过 3000。检查不通过时每 10 ms 重读，最多 20 次，第 10 次翻转同步极性的覆盖；仍不通过则按未锁定处理。不通过的是哪一条规则由 `HrxSignalTimingReason` 给出，状态机的转换函数把它写进未锁定原因。行前沿与场前沿不通过时，日志行除前沿读数之外还写出总长、有效、同步与后沿四项（`signal: timing rule failed: h front porch …`、`… v front porch …`），读者据此看出是总长偏小；隔行时的"有效"写一个场的行数（帧高 ÷ 2）。其余规则各写自己的读数。
- "不支持"的判定（`HrxSignalUnsupported`）与帧布局（[帧写入与缓冲](../frame-dma/design.md)的 `HrxFrameLayoutCompute`）共用一套原因码 `HRX_UNSUPPORTED_*`，按下表的次序判，前面的不满足才看后面。字段名与取值由 `HrxUnsupportedName`、`HrxUnsupportedValue` 给出，调用方据此写出对象、字段与取值。

  | 码 | 字段名 | 判定 |
  |---|---|---|
  | 1 | `width` | 宽大于 4096 |
  | 2 | `height` | 高大于 2160 |
  | 3 | `pixel_clock` | 像素时钟不在 20～600 MHz（取值以 Hz 计） |
  | 4 | `size_parity` | 宽或高为 0 或奇数（取值是不合格的那一边，宽不合格时给宽，否则给高） |
  | 5 | `bit_depth` | 位深不是 24（只按 8 位存储，见[能力上限](../../../external/rk3588-hdmirx/README.md#能力上限)） |
  | 6 | `color_format` | 色彩格式不是 RGB、4:4:4、4:2:2、4:2:0 之一 |
  | 7 | `eotf` | EOTF 不是 SDR：本模块不做色调映射 |
  | 8 | `colorimetry` | YCbCr 输入的色度是 BT.2020：转换只有 BT.601、BT.709 两套系数 |
  | 9 | `locked` | 信号未锁定（只由 `HrxFrameLayoutCompute` 返回） |

  - 1～3 是采集能力，4～6 是帧布局，7～8 是本模块不做的转换。`HrxFrameLayoutCompute` 判 9 与 1、2、4～6，`HrxSignalUnsupported` 判 1～8；除未锁定之外，前者的判定是后者的子集，`HrxSignalUnsupported` 为 0 的已锁定信号一定算得出帧布局。
  - 不支持时信号描述标为"不支持"，帧写入与缓冲不打开 DMA。锁定时日志写一行 `signal: locked <时序>, generation N, not supported (reason <码>: <字段名> <取值>; width …, height …, pixel clock … Hz, bit depth …, color format …, EOTF …)`。

### 信号源属性与交叉核对

驱动读出信号源在信息帧里写的属性（色彩格式、色度、VIC、HDR、音频编码）与 HDCP 状态，再与自己测得的读数逐项核对。信号源写错了哪一项，日志与诊断出参直接写出对象、字段、应有值与读到的值，不必上板复现。解码与核对是纯函数（`hdmirx/hrx_calc_sig.h` 的 `HrxSignalSourceDecode`、`HrxSignalCrossCheck`），输入是信号线程每轮读的那一份原始读数。

- 读的寄存器：下表 16 个，只读，与锁定条件、时序在同一轮读（`hdmirx/hrx_hw.c` 的 `HrxHwSignalRawRead`）。每种信息帧先读 `PH2_1` 再按偏移递增读包体。位的定义与出处见 [registers.md](../../../external/rk3588-hdmirx/registers.md#信号源属性)。

  | 寄存器 | 偏移 | 内容 |
  |---|---|---|
  | `PKTDEC_AVIIF_PB11_8`～`PKTDEC_AVIIF_PB27_24` | 0x120C～0x121C | AVI 信息帧的 PB8～PB27（校验和要加到 PB13） |
  | `PKTDEC_AUDIF_PH2_1`、`PB3_0`、`PB7_4` | 0x1240、0x1244、0x1248 | Audio 信息帧的版本、长度与 PB0～PB7 |
  | `PKTDEC_DRMIF_PH2_1`、`PB3_0` | 0x12A0、0x12A4 | DRM 信息帧的版本、长度与 PB0～PB3 |
  | `HDCP14_STATUS` | 0x02B8 | HDCP 1.4 认证状态机与解密 |
  | `HDCP2_STATUS` | 0x02F4 | HDCP 2 的选择与解密 |
  | `HDCP_INT_STATUS` | 0x50D0 | HDCP 中断状态：驱动不打开、不清除这组中断，读到的是复位以来置过的位，只记录不解码 |
  | `CED_DYN_STATUS1`、`CED_DYN_STATUS2` | 0x0770、0x0774 | 三个通道的字符误码计数 |
  | `DESCRAND_STATUS` | 0x0218 | 检测到加扰、解扰器已同步 |

- 解码（`HRX_SIGNAL_SOURCE`）：
  - 三种信息帧各有一个状态：没有收到（版本字节为 0）、已解码（版本与长度相符，AVI 另要校验和为 0）、版本或长度不认识（字段不解码）、校验和不对（只核 AVI 的校验和，字段不用）。字段不能用时一律置 0，诊断读者不会误用。
  - AVI（版本 2、长度 13）：Y（PB1 的 `[6:5]`，与 `DMA_STATUS11` 的色彩格式同编码）、C、EC、Q、VIC、YQ、CN（PB5 的 `[5:4]`，内容类型）与 PR（PB5 的 `[3:0]`，像素重复，0 为不重复）。
  - Audio（版本 1、长度 10）：编码类型（PB1 的 `[7:4]`：0 看码流、1 PCM、2 AC-3，2 起都是压缩格式）、声道数（PB1 的 `[2:0]` 加 1）、采样率（PB2 的 `[4:2]`：1～7 依次是 32、44.1、48、88.2、96、176.4、192 kHz）、样本位数（PB2 的 `[1:0]`）、声道分配（PB4）。声道数与采样率字段为 0 表示"看码流"，解码为 0 [参考: ext-src/linux-drm-modes/hdmi.h:287-322]。只读了 PB0～PB7，不核校验和。
  - DRM（版本 1、长度 26）：EOTF（PB1 的 `[2:0]`）与静态元数据类型（PB2 的 `[2:0]`）。只读了 PB0～PB3，不核校验和。
  - HDCP 1.4 照厂商驱动分四种状态：认证状态机（`[1:0]`）为 0 是关闭，为 1 是认证中，为 2 或 3 时解密位（bit8）为 1 是已认证、否则是认证失败 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx_hdcp.c:280-290]。HDCP 2 记"选中"与"已解密"两位。认证中、已认证或 HDCP 2 已解密时画面是加密的。
  - 字符误码计数在帧 DMA 打开时清零（[帧 DMA](../../../external/rk3588-hdmirx/registers.md#帧%20DMA) 的 `CED_DYN_CONTROL`），读数是那之后的累计。
- 交叉核对（`HRX_SIG_XCHK`）的各项按下表。未锁定时不核（时序没有意义）；DVI 模式没有信息帧，不核；信息帧里写"看码流"的字段不核。"应有"一列是参照值，"读到"一列是被核对的值。

  | 项（`obj.field`） | 应有 | 读到 | 何时核 |
  |---|---|---|---|
  | `avi.checksum` | 0 | 模 256 的和 | AVI 版本与长度相符 |
  | `avi.y` | `DMA_STATUS11` 的色彩格式 | AVI 的 Y | AVI 能用 |
  | `vic.width`、`vic.height`、`vic.interlaced` | VIC 的标准时序 | 测得的有效宽、高与扫描方式 | AVI 能用，VIC 不为 0、不重复像素、在表内 |
  | `vic.h_total` | VIC 的行总长 | 测得的行总长，相差超过 1% 才算不一致 | 同上 |
  | `vic.v_total` | VIC 的场总长 | 测得的场总长，容差同上 | 同上，只核逐行档 |
  | `vic.pixel_clock_khz` | VIC 的标称时钟 | 测得的像素时钟（kHz） | 同上，只核逐行档 |
  | `audio_if.coding_type` | 1（PCM） | Audio 信息帧的编码类型 | Audio 信息帧已解码 |
  | `audio_if.channels` | 2（EDID 只声明 2 声道） | 声道数，多于 2 才算不一致 | 同上 |
  | `audio_if.sample_rate` | ACR 求出的标准采样率 | Audio 信息帧的采样率 | 同上，两者都不为 0 |

  - VIC 的标准时序取自 `HrxVicTimings`，与 GPU 内核驱动 `driver/dispout_edid.c` 的 VIC 表逐档相同（主机单测逐档对照）。表里没有的 VIC（像素重复的 720(1440) 宽各档、VIC 117 起）不核。
  - 总长的 1% 容差：开发板实测 1280x720p60 信号源（VIC 4，标准行总长 1650）的行总长在 1648 与 1652 之间交替，约 0.12%；有效宽高相同的标准时序之间行总长最小的差约 4%（1080p24 与 1080p25 的 2750 与 2640），1% 能判出。与锁定后比较信号变化的容差相同（"状态转换"）。
  - 像素时钟不设容差：在有效宽高与总长都相同的各档里，测得的时钟离 AVI 写的那一档不是最近才算不一致，每档的距离取标称时钟与它的 1000/1001 变体中较近的一个 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4291-4308]。例如 1080p 的 148.5 MHz 写成 VIC 34（74.25 MHz，30 Hz）判为不一致，59.94 Hz 写成 60 Hz 的 VIC 不算。
  - VIC 核对的结论另记一个码（`vic_check`）：0 核对过、1 未锁定、2 没有 AVI（DVI 或 AVI 不能用）、3 VIC 为 0、4 像素重复（不核）、5 VIC 不在表内。
  - 编码类型既不是 PCM 也不是"看码流"时另置 `AudioNotPcm`：信号源送的是压缩音频，EDID 没有声明，输入音频驱动不采集。就绪结论的音频一项据它写 `NOT PCM`（"就绪结论"）。
- 日志：
  - 每次锁定写一行 I 级 `signal: source: AVI <状态> (version N, length N, checksum sum 0x…; Y … C … EC … Q … VIC … YQ … CN … PR …), audio IF <状态> (version N; coding N, N channel(s), N Hz, size N, allocation 0x…), DRM IF <状态> (version N; EOTF N, metadata N), HDCP 1.4 <状态>, HDCP 2 selected|not selected[, decrypted], CED errors a/b/c, scrambling detected N synced N`。
  - 不一致的项每项一行 W 级 `signal: cross-check <obj>.<field>: the source's info frame disagrees with the measured signal {obj=<obj> field=<field> want=<应有> got=<读到>}`。同一项每次锁定只写第一次（信号代号变了才重新写），一次锁定至多 11 行。
  - 写 W 不写 E：这是信号源一侧的属性与读数不符，不是驱动出错。与信号源无关的判据按"日志没有 E 行"判，接一台信息帧写错的信号源不应让它失败。
  - 不经"同一原因只写第一次"的去重表：那张表整个开机只写一次，换一台信号源之后的不一致就看不到了；交叉核对也不是驱动向系统返回的拒绝。
- 诊断出参：`SIGNAL` 版本 2 的尾部带信号源属性、交叉核对、"不支持"的原因码与 TMDS 时钟为 0 的毫秒数（[Windows 采集接口](../avstream/reference.md#SIGNAL%20的出参（结构版本%202）)）；`hrxdiag signal` 打印 `source info`、`cross-check`、`unsupported` 三段与一行 `signalcode …`。
- 未查到（以下各项不靠猜测决定，按"不核"或"不解码"处理，补齐参考后再定）：
  - AVI 版本 3、4 的字节布局：本机的 Linux `hdmi_avi_infoframe_unpack` 只接受版本 2、长度 13 [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1570-1573]，本机没有更新版本的规范。要补 CTA-861-G 或 CTA-861-H 第 6.4 节（AVI InfoFrame）原文。这两个版本只记版本与长度，字段不解码，按 AVI 缺失取缺省值。
  - DDC 被读次数（信号源读了几次 EDID）：TRM 第 25 章的寄存器表没有这样的计数寄存器（搜索过 `DDC`、`I2C_SLAVE`、`EDID`、`counter`、`cnt`）。要补 Synopsys DesignWare HDMI RX 控制器的数据手册。现有的诊断属性 `DDC` 只有线电平与 SYS_GRF 的已读标记。
  - 信号源停发信息帧之后包寄存器是否清零：TRM 与两份驱动都没有写。信号描述按每轮读到的值解码，不另判"过期"。
  - 隔行时 `DMA_STATUS3` 的场总长是一场还是一帧：未查到，隔行档不核场总长与像素时钟。
  - 像素重复（PR 不为 0）时测得的有效宽含不含重复：未查到，像素重复时不核 VIC。

### 启动到就绪

预算：信号源接入后约 3 秒内驱动给出"就绪"或"卡在哪一步"的结论（维护者的要求）。下表按代码列出每一段的用时与出处；起点是启动序列开始（启动设备或回到 D0）或去抖后的 5V 由无变有。

| 段 | 用时 | 出处 |
|---|---|---|
| 启动设备的派遣 | 只建线程，毫秒级 | 本节 |
| 上电（线程上） | 21 步，两次 150 µs，每步之前同步落盘：落盘每次的用时没有开发板读数，按 1～10 ms 估约 25～250 ms [推断] | "上电步骤表" |
| 写 EDID（线程上） | 等定时器基准锁定最多 20 ms，两遍回读各等 10 ms，另加落盘：约 40～80 ms [推断] | "写入与回读" |
| 5V 去抖 | 线程第一轮立即采样，10 次、间隔 1 ms；运行中插线时 GPIO 中断之后 10 ms 再去抖，约 20 ms；中断不可用时每 200 ms 一次 | "5V 检测"；主线驱动的 10 次去抖 |
| 置 HPD 前补足 | 距最近一次撤销至少 143 ms；写 EDID 时撤销过，开机后第一次置位约补 100 ms | [registers.md](../../../external/rk3588-hdmirx/registers.md#EDID%20与热插拔) 的撤销 HPD 一行 |
| 子模块与 PHY 配置 | 开发板实测 63 步 62 ms、41 步 62 ms | "验证记录" |
| 信号源看到 HPD、读 EDID、送出 TMDS | 由信号源决定；开发板实测本板第二个输出口作信号源时约 0.44～0.55 s 开始读 EDID | "DDC 从机的时序与引脚" |
| 等锁定 | 每 10 ms 判一次三个条件；失败的上限 4620 ms | "状态转换" |
| 复位数据通路、等 AVI 信息帧、再等 50 ms | AVI 最多 300 ms，加 50 ms | [registers.md](../../../external/rk3588-hdmirx/registers.md#等待锁定与时序识别) |
| 帧 DMA 自检 | 12 个帧间隔加 20 ms，夹在 50～600 ms：1080p60 为 220 ms（`hdmirx/hrx_calc.h` 的 `HrxDmaProbeWaitMs`）。缓冲状态机丢掉开头 6 次 DMA 空闲与行标志，第一个完成帧最坏在 7.5 个帧间隔处，开发板实测另有约 2 帧的生效延迟（1080p60 第一帧在开始后 139～158 ms 到）；取 3 个帧间隔时自检每次超时 | 本节"就绪结论" |
| 应用看到输入画面 | 自锁定起满 1 秒（防闪烁的稳定期） | [帧写入与缓冲](../frame-dma/design.md)的"无信号帧" |

- 合计：信号源在场时，从 5V 到结论"ready"约 20 + 143 + 62 ms，加信号源的 0.5～1.5 s，再加至多 350 + 70 ms，约 1.1～2.2 s；开机时另加上电与写 EDID 约 0.1～0.3 s [推断]。应用在此后 1 秒看到输入画面。
- 等锁定失败的上限 4620 ms 是重试的节奏，不是结论的时限：等锁定期间结论一直是"not ready"并写出卡在哪一步与读数（5V 多久、HPD 置位多久、TMDS 时钟、三个锁定条件）。
- 日志：启动序列写 `signal path: start sequence done in N ms`；线程写 `signal: bring-up done N ms after the start sequence began (power on N ms, EDID N ms)`；启动序列之后第一次锁定写 `signal: first lock N ms after the start sequence began (bring-up done at N ms, HPD asserted at N ms, 5V seen N ms before the lock)`。三行同一时间基准，开发板读数按它们填进上表。

### 就绪结论

驱动自己判断整条链路走到了哪一步，写成一行英文结论：就绪时写锁到的时序、画面与音频，不就绪时写卡在哪一步、原因与读数。判定是纯函数（`hdmirx/hrx_calc.h` 的 `HrxReadyVerdict`），成文在信号线程（`hdmirx/hrx_signal.c` 的 `HrxReadyUpdate`），每一轮末尾、上电与写 EDID 之后、收尾停线程之后各更新一次；代码、画面与音频三项任一变化时写一行 `signal: verdict: <结论>`（就绪为 I 级，其余为 W 级）。诊断属性 `READY`（`hdmirx/hrx_diag.h` 的 `HRX_DIAG_READY`）随时拷出最近一次的结论与引脚最近一秒的交帧读数，`hrxdiag ready` 一条命令打印三行：结论、交帧读数与结论的数值（`readycode code=<代码> video=<画面> audio=<音频> rate_age_ms=<毫秒或 ->`）；`hrxdiag state` 与 `signal` 的末尾也打印这三行。判据脚本只按第三行的数值分类，不解析结论的英文。

| 代码 | 判定（按次序，前面的不满足才看后面） | 结论 |
|---|---|---|
| 1 | 开关 `HdmiRxEnable` 为 0 | `not ready: HdmiRxEnable is 0 …` |
| 4 | 上电或写 EDID 失败 | `not ready: power on or the EDID write failed …` |
| 2 | 信号线程没有运行（收尾中、线程建不起来） | `not ready: the signal thread is not running …` |
| 3 | 正在上电与写 EDID | `not ready: powering on …` |
| 8 | 已锁定，信号不受支持（"时序与色彩格式"的原因码 1～8） | `not ready: locked, but the signal is beyond the capture limits (<时序>, reason N: <字段名> <取值>, pixel clock N Hz, EOTF N)` |
| 0 | 已锁定且受支持 | `ready: <时序>, generation N; path: …; video: …; audio: …` |
| 5 | 没有 5V | `not ready: no source on HDMI IN (no 5V); connect a powered source (5V samples HHHHHHHHHH, 0 of 10 low, 7 needed, sampled N ms ago; gpio interrupt count N, polling no)` |
| 6 | 有 5V，没有失败过 | `not ready: 5V present, HPD asserted, waiting … (5V for N ms, HPD asserted N ms ago, TMDS clock …, lock conditions a/b/c, …); <TMDS 一段>` |
| 7 | 有 5V，等锁定失败过 | `not ready: 5V present but lock failed … (同上，另写失败次数与最近的原因); <TMDS 一段>` |

- 代码 6、7 末尾的 TMDS 一段区分"信号源没发信号"与"接收端锁不上"：
  - TMDS 时钟读数为 0：`TMDS clock 0 for N ms: the source sends no signal (asleep or its output is off)`。信号源有电（有 5V）而没有输出，例如睡着或输出关着；N 是读数连续为 0 的毫秒数，由信号线程在读数由非 0 变 0 时记下起点（`hdmirx/hrx_calc_sig.h` 的 `HrxTmdsZeroSince`），读数不为 0 时清零。
  - TMDS 时钟不为 0：`TMDS clock present: the source sends a signal, the receiver has not locked to it`。
  - 判据脚本按 TMDS 时钟分类：为 0 判 `INVALID`（前提不满足），不为 0 而锁不上判 `FAIL`（[testing.md](testing.md) 的"末行与错误行"）。
- 就绪时的 path 一段在 TMDS 时钟、三个锁定条件与锁定耗时之后另写两项，都只在有内容时写：HDCP 在认证中、已认证或 HDCP 2 已解密时写 `HDCP <状态>: the picture is encrypted`；交叉核对有不一致时写 `cross-check N mismatch(es), first <obj>.<field> want N got N`（"信号源属性与交叉核对"）。
- 就绪时的画面一项：有应用在采集且最近一秒有完成帧时写引脚最近一秒的交帧率、输入画面数、转换最长用时、丢帧与 FIFO 上溢；帧 DMA 开着而最近一秒没有完成帧写 `STALLED`；没有应用在采集时写帧 DMA 自检的结果。
- 帧 DMA 自检（`hdmirx/hrx_diag.c` 的 `HrxDmaProbeRun`）：每次发布锁定之后、放开单飞闸之后，信号线程按 `FRAME` 导出同一套次序领 DMA 占用凭据、开帧 DMA、等第一个完成帧、在 16 × 9 的网格上取亮度（`HrxFrameLumaProbe`；BGR24 按 (77 R + 150 G + 29 B) >> 8，YUV 只读 Y）、停 DMA、放凭据，写一行 `dma: probe: status …, first frame N ms after the start (limit N ms), …, luma max N mean N …`。亮度最大值不超过 40 判为一片黑（有限范围的黑是 16，留出噪声余量 [推断]），写 `picture BLACK`：信号源送的就是黑画面，或帧写入有问题，结论只报读数不下断语。凭据被占（应用已在采集）时不开 DMA，写 `self-check skipped`。自检期间应用来开流时，引脚 `ACQUIRE` 先等自检让出，最多 800 ms（`HRX_DMA_PROBE_YIELD_MS`），应用不因凭据被占而失败。
- 就绪时的音频一项：接收控制器在输出音频时写采样率、ACR 的 N 与 CTS、`AUDIO_PROC_STATUS1` 的有样本与平样本位，以及输入音频驱动的电平报告与判读（[输入音频](../audio/design.md)的"输入电平"）；DVI 模式写 `none (DVI mode …)`；HDMI 模式而 ACR 求不出标准采样率写 `NONE … the source sends no audio`；接收控制器在输出音频而 Audio 信息帧的编码类型既不是 PCM 也不是"看码流"时写 `NOT PCM, the audio info frame gives coding type N (N Hz from the ACR packets, N …, CTS …): compressed audio is not captured`。音频的数值（`HRX_READY_AUDIO_*`）依次是 0 有音频、1 DVI、2 没有音频、3 未锁定不判、4 不是 PCM。
- 上层可见的标准做法：`KSPROPERTY_VIDEODECODER_STATUS` 的 `SignalLocked`（[Windows 采集接口](../avstream/design.md)的"标准属性"）随锁定与受支持变化，应用与 Frame Server 据它知道有没有信号；设备状态不因没接信号源而报错（设备本身正常，只是没有输入）。

### 计数、事件环与调试开关

定位锁不上、反复失锁一类问题要的读数由驱动自己记下，诊断属性随时拷出，不必上板复现。

- 驱动计数（`hdmirx/hrx_calc_sigfsm.h` 的 `HRX_SIG_COUNTERS`）：去抖后 5V 的上升与下降、HPD 的置位与撤销、发布锁定（进入 `LOCKED`）、由 `LOCKED` 转出（失锁，另按原因码分 16 格，越界的原因码归入最后一格）、一次锁定尝试失败（连续失败次数加 1）与其中子模块初始化与 PHY 配置失败的次数。5V 与 HPD 只计电平变化：与最近一次计入的电平比，重复置位、重复撤销不计。
- 计数自添加设备起单调递增（设备上下文在添加设备时清零；停用再启用、重启设备会移除并重新添加设备，从 0 重新计），信号线程重新启动（回到 D0）不清零；读数按两次之间的增量判，不按绝对值判。
- 写者：5V 计数在信号线程去抖之后、写 5V 采样的同一次持 `SigLock` 里计入；锁定、失锁、锁定失败与 PHY 失败在每轮提交的同一次持 `SigLock` 里计入（`HrxSignalCountRound`），读到的计数、事件环与状态是同一轮的结果。HPD 计数在 `hdmirx/hrx_hw.c` 的 `HrxHwHpdSet` 释放 `CtlLock` 之后另取 `SigLock` 计入，两把锁不嵌套；诊断路径的 `hpd on`、`hpd off` 也走这里，同样计入。
- 状态转换环（`HRX_SIG_EVENT_RING`，32 项）：一轮提交时状态改变或连续失败次数增加就写一项（`HrxSignalEventDue`；失败后转 `IDLE` 的那一轮旧新状态都可能是 `IDLE`，靠失败次数认出）。每项 64 字节：提交时的中断时刻（100 ns，与发布锁定的时刻是同一次 `KeQueryInterruptTimePrecise`，与日志行首同一时基）、序号、旧新状态、原因码、该次读数的三个锁定条件、时序摘要（有效宽高、隔行、DVI、帧率 × 100、TMDS 时钟 kHz）、提交后的信号代号、去抖后的 5V 与连续失败次数。时序摘要在发布锁定的那一轮取发布的信号描述，其余取该次读数的解码。满 32 项后覆盖最旧的一项；序号是 32 位的写入总数，2^32 是 32 的整数倍，回绕之后写入位置 `Total % 32` 仍与写入次序一致。
- 诊断属性（只读，不要求管理员，不访问硬件；计数与环在同一次持 `SigLock` 里拷出）：
  - `READY` 版本 2（808 字节）在版本 1 的 688 字节之后追加信号代号、音频代号、状态转换总数、调试开关的剩余毫秒与驱动计数；`hrxdiag ready` 第四行 `counters gen=<n> audio_gen=<n> events=<n> debug_ms=<n> fivev_rise=<n> fivev_fall=<n> hpd_assert=<n> hpd_revoke=<n> lock=<n> lock_lost=<n> lock_fail=<n> phy_fail=<n> lost_by=<原因:次数,…|->`。旧驱动的版本 1 照旧解出前三行。
  - `EVENTS`（2192 字节）：计数、`now`（拷出时的中断时刻）与环里的各项（从旧到新）。`hrxdiag events` 打印计数一行、`events count=<n> total=<n> now=<秒.微秒>` 一行与每项一行 `event seq= time= age_ms= from= to= reason= code= lock=<三位> fivev= fail= gen= mode=<宽x高p|i帧率|-> tmds_khz= link=hdmi|dvi`。
- 运行时调试开关（诊断属性 `DEBUG`，`hrxdiag debug on [秒数]`、`hrxdiag debug off`、不带参数只查询）：打开 N 秒（1～600，缺省 10），到期自动关；不写注册表，不重启设备。打开与关闭要管理员。
  - 驱动按中断时间记到期时刻（`Interlocked*64` 读写，0 表示关）。打开时写 `debug: on for N s (…)` 并唤醒信号线程；信号线程每轮与查询时先看到到期的一方清零并写一行 `debug: off (expired after N s)`（比较交换只成功一次）；`hrxdiag debug off` 写 `debug: off (requested, N ms were left)`。
  - 开着期间，信号线程在读到原始读数的那一轮（`hdmirx/hrx_signal.c` 的 `HrxDebugRound`）写三类 D 级日志行，每行 `hdmirx: <模块>.dump <段>: …`：
    - `signal.dump raw: <14 个寄存器字> (state N, changes N since the last dump)`、`signal.dump avi: <10 个字节>` 与 `signal.dump source: <16 个寄存器字>`：打开后的首轮必写，此后原始读数变化才写，两次至少相隔 100 ms（每秒最多 10 份），间隔内的变化次数写进下一份。AVI 信息帧的版本、长度与 PB0～PB7 取自同一份读数；`source` 一行是信号源属性的 16 个寄存器（"信号源属性与交叉核对"的表，次序同 `HRX_SIGNAL_RAW` 第 15 个字段起）。调试开关不增加寄存器访问。
    - `pin.dump stages: …`：有应用在采集时，引脚每结算一秒写一行最近一秒的读数与转换、缓存维护、等待、调度四段耗时的汇总。
    - `audio.dump level: …`：每秒一行接收控制器一侧的音频读数（有效、采样率、FIFO 水位、上溢、下溢、复位次数、微调 ppm）与输入音频驱动的电平报告。
  - 没有读到原始读数的轮次（线程不在、还在上电、单飞闸被占、读数守卫拒绝）不写转储。秒数上限 600：开着忘了关时，转储不会在无人看管时一直写日志。
- `hrxdiag dump` 一次取齐只读的诊断读数：`state`、`signal`、`ready`、`5v`、`ddc`、`frame stats`、`audio`、`events` 各段与采集驱动日志环的末 200 行，每段 `dump: <段> begin` … `dump: <段> end exit=<该段的退出码>`；单段失败不中止其余各段，日志环读不出时以 1 退出。判据脚本在结论不是 `PASS` 时调用它（[testing.md](testing.md) 的"末行与错误行"）。

## 并发与加锁

- 快照、上电、下电、EDID、HPD、PHY 与状态机都在 `PASSIVE_LEVEL` 执行。诊断操作（上电、下电、探测、EDID 的写入与回读、HPD 的置位与撤销）与信号线程经同一个单飞闸互斥——诊断请求与信号线程对闸是 try-lock，不等待：诊断请求遇闸被占时拒绝并写一次原因，信号线程遇闸被占时跳过每轮的动作，状态与两个计数不变，下一个周期重新判定。共享字段（快照、控制器状态、HPD 电平与置位、撤销时刻）的写入与拷出持 `CtlLock`——锁是自旋锁，会把 IRQL 抬到 `DISPATCH_LEVEL`，持闸的操作只在字段赋值时短暂持锁，硬件访问、读快照与落盘在锁外进行。上电成功时，快照与状态 `IDLE` 在同一个临界区内写入，诊断属性 `STATE` 不会读到新状态配旧快照的组合。
- 信号线程只在持闸时访问寄存器：每轮开始时取闸，动作里的等待期间放闸，等完重新取闸，取不到就不再执行余下的动作；一轮中途结束时只放自己手上的闸，不替别人放。收尾时线程没有在时限内退出，收尾方取闸后一直持有，以此挡住线程此后的寄存器访问，见"调用者"的"线程不退出时的收尾"。
- 信号描述与信号状态机的状态、两个计数、去抖后的 5V 与两个时刻，以及驱动计数与状态转换环由 `SigLock` 保护：信号线程持锁更新，读者复制一份后释放。HPD 计数由 `HrxHwHpdSet` 在释放 `CtlLock` 之后另取 `SigLock` 计入，不在持 `CtlLock` 时取。调试开关的到期时刻不用锁，只经 `Interlocked*64` 读写。更新前先经 `HrxDmaAbort` 通知帧写入与缓冲停止 DMA（信号线程持单飞闸调用它），见 [采集驱动](../README.md#锁)。
- 加锁顺序：`CtlLock` → `SigLock`（持 `CtlLock` 时可以再取 `SigLock`，反过来不行）。
- 5V 的 GPIO 中断 ISR 不访问接收控制器，不取锁；DPC 只计数、置 5V 变化事件与写一行日志。断开中断之后等已排队的 DPC 执行完（`KeFlushQueuedDpcs`），再往下走：DPC 用设备上下文，移除随后释放它。
- 设备上下文在移除时交给仍在运行的信号线程的，归属由上下文里的 `SigOwner` 决定：移除一侧与线程各做一次比较交换，线程先做完则由移除一侧释放，否则由线程在结束时释放。交出之后移除一侧不再访问上下文。日志的落盘工作项由移除一侧释放；线程此后写的行只进内存环（排队前先占排队标志、再看是否已停，不会对已释放的工作项排队）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 接收控制器是独立的 ACPI 设备与独立的驱动，不并入 GPU 节点 | 当采集设备挂在 GPU 节点时，它要经 AVStream（`ks.sys`）建立设备栈，而 GPU 节点的设备栈属于 dxgkrnl，两者不能共存。因此另设 `HRX0` 与 `rk3588hdmirx.sys`，两个驱动的故障互不影响 | 像视频单元那样并入 GPU 节点 | [AVStream 小端口驱动](../../../external/windows-capture/README.md#AVStream%20小端口驱动) |
| 不用 `hdmi` 中断，以轮询代替 | 当固件是瑞芯微的闭源 BL31 时，`hdmi` 中断被 BL31 改道，打开它要经 SMC 调用未公开的接口。因此 PHY 读写、定时器基准、AVI 信息帧与信号变化都用轮询。代价：锁定后每 20 ms 读约 10 个寄存器 | 经 SMC 调用 BL31 的 `sip_fiq_control`；换用开源 TF-A（要烧写固件） | [hdmi 中断与 BL31](../../../external/rk3588-hdmirx/README.md#hdmi%20中断与%20BL31) |
| 驱动自己设置引脚复用、时钟与复位 | 当固件不设置这四个脚、Windows 的 ACPI 又不支持时钟资源时，没有别的组件能完成这些设置。因此驱动自映射 CRU、IOC、GRF，用写使能位只写自己的位，并逐步回读核对；与 GPU 内核驱动处理显示与视频的做法相同 | 在 ACPI 方法 `_PS0` 中写寄存器（无日志，无法单测）；改固件（要烧写） | [GRF 与引脚](../../../external/rk3588-hdmirx/README.md#GRF%20与引脚) |
| `PD_VO1` 与共用父时钟只检查、不写 | 当这些时钟与电源域被显示输出使用时，本模块开关它们会影响桌面。因此它们不满足时不上电，写出原因 | 不满足时由本模块打开 | [电源域](../../../external/rk3588-hdmirx/README.md#电源域) |
| 开关 `HdmiRxEnable` 缺省为 1，只用来关掉；上电与写 EDID 在信号线程上做，启动设备的派遣只建线程 | 当上电、写 EDID、PHY 与锁定在开发板上已多轮稳定通过时，HDMI 输入应像其它硬件一样装上驱动即用，不写注册表、不重启整板；两段寄存器序列每步之前同步落盘，放在 PnP 的派遣里会拖住启动设备。改值之后重启设备即生效 | 缺省 0、写 1 后整板重启（上电序列验证期的做法）；在启动设备的派遣里上电 | 维护者的要求；[参考: ext-src/ms-wdd-dch/develop_driver-isolation.md:95-125] |
| 驱动自己给出一行就绪结论，锁定后做帧 DMA 自检 | 当判断"接上之后对不对"要拼多条命令、或跑应用几十秒才能推断时，插线 3 秒内就该知道对不对的要求做不到。结论与最近一秒的交帧读数由驱动持续维护，判据与测试者一读即得 | 只在日志里分散写各步；判据自己跑采集统计 | 维护者的要求 |
| 5V 用 GPIO 中断通知、直接读输入寄存器取电平 | 当 GPIO 类扩展模拟双沿中断时，连接时刻的初始电平如何报告未确认。因此电平一律直接读 `EXT_PORT`（只读），中断只用于唤醒；中断不可用时改为轮询 | 同一脚再声明 `GpioIo` 读电平；仅用轮询 | [GRF 与引脚](../../../external/rk3588-hdmirx/README.md#GRF%20与引脚) |
| EDID 由本项目生成，缺省为 1080p 首选、TMDS 300 MHz | 当 EDID 声明 600 MHz 时，信号源可能选 4K 60 Hz，需要扰码与 1/40 时钟比，采集与转换的带宽也是 1080p 的 4 倍。因此缺省档上限 300 MHz（4K 30 Hz），600 MHz 放在第 1 档。两份 Linux EDID 为 GPL，不复制 | 复制主线或厂商的缺省 EDID；缺省 600 MHz | [EDID、热插拔与 SCDC](../../../external/rk3588-hdmirx/README.md#EDID、热插拔与%20SCDC) |
| DDC 从机一侧的六项（`HDCP2_CONFIG`、SDA 保持值、SCDC 接收端版本、定时器基准与它的锁定）在写 EDID 的序列里写，不进上电步骤表 | 当置 HPD 以 EDID 已写入并校验一致为前提时，序列里的这几项保证每次置 HPD 之前它们都已写好，与厂商驱动"先做这几项、后置 HPD"的次序相同；它们是接收控制器自身的寄存器，下电的复位把它们恢复为复位后的值，不需要进快照与恢复表 | 作为上电步骤写入（要为它们加恢复步与快照项）；等状态机的子模块初始化再写（诊断路径的 `hpd on` 不经状态机） | [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3422-3438] |
| DDC 两脚的施密特输入作为上电第 21 步写，排在表尾 | 当它与引脚复用、上下拉同属 IOC 的引脚配置时，应随上电写入、随下电恢复；排在表尾是为了不改动已有的步号（日志、单测与文档都按步号引用） | 插在第 15 步之后、后面的步号顺延；像 5V 检测脚那样在启动设备时写一次（下电不恢复） | [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s-pinctrl.dtsi:626-637] |
| `POWERPROVIDED` 在置 HPD 时按一次 5V 去抖写 | 当诊断路径的 `hpd on` 不经状态机时，只有在这一步写，才能保证信号源读 EDID 时它已按 5V 置好，与厂商驱动"先置 `POWERPROVIDED`、后置 HPD"相同；没有 5V 时清 0，不留上一次信号源的状态 | 在写 EDID 的序列里写（写 EDID 与 5V 无关）；只在状态机里写 | [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3433-3438] |
| 存储核对只写日志，不改变是否置 HPD | 当 HPD 置位之后寄存器一侧读存储是否有效还没有依据时，核对的结果只能作为诊断；置位的前提仍是写入时的校验一致。核对不一致就不置 HPD，上板就看不到信号源在这种状态下的读取 | 核对不一致时不置 HPD；只在写入时校验 | 开发板实测：置 HPD、信号源读过之后读回 256 × `0x71` |
| DDC 线电平从 GPIO3 的 `EXT_PORT` 采样，GPIO3 只在采样时临时映射一页 | 当线电平只用于诊断、GPIO3 又不属于接收控制器时，临时映射不改自映射块表与 STATE 出参的布局；读之前查 `PCLK_GPIO3` | 把 GPIO3 加进自映射块表（STATE 出参的块数与布局要改） | [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1105-1106] |
| EDID 声明 YCbCr 4:4:4 与 4:2:2，不声明深色与 HDR | 当信号源发送 4:2:2 时，转换为 NV12 与 YUY2 只需重排；当信号源发送 10 位时，RGB 与 4:4:4 无法按 10 位存储。因此声明 YCbCr，不声明深色 | 只声明 RGB；声明深色 | [能力上限](../../../external/rk3588-hdmirx/README.md#能力上限) |
| 收尾等信号线程有时限；线程不退出时持单飞闸撤销 HPD 与下电、闸一直不放，移除时把设备上下文交给线程 | 当线程不退出、收尾无限等待时，即插即用锁一直被移除线程持有，禁用不返回，重启时系统等锁 300 秒后蓝屏 0x9F。线程只在持闸时访问寄存器，因此持闸即可安全下电；上下文与驱动映像由线程在结束时释放、由 `IoCreateSystemThread` 保住 | 无限等线程；超时后仍然释放上下文与解除映射（线程会访问已释放的内存）；超时后不下电 | 开发板实测：禁用一直不返回时的 live 转储与重启时 0x9F 的完整转储 |
| 子模块初始化与 PHY 配置失败立即按一次失败处理，不等锁定上限 | 当本模块的 PHY 步骤表在某一步失败时停在失败步，其后的步骤（清 `PHY_PDDQ`、清 `HDMI_DISABLE` 等）没有执行，接收器不会锁定，转 `WAIT` 只能等满 4620 ms 才判失败。因此失败时按拔出处理、撤销 HPD，200 ms 后重试（第 5 次起每 1 秒），与厂商驱动等锁定失败时调 `hdmirx_plugout` 相同 | 照两份 Linux 驱动的做法在等待失败后继续执行后面的步骤（本模块的执行器在失败步即停，没有"继续"的分支）；不撤销 HPD，直接重试 PHY 配置 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:928-985][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3441-3448] |
| 信号描述的"不支持"与帧布局共用一套原因码，HDR 的 EOTF 与 YCbCr 的 BT.2020 判为不支持 | 当两处各自编号时，同一个码在日志与判据里指不同的字段，读者要先查是哪个函数给的。本模块的转换只有 BT.601、BT.709 两套系数，也不做色调映射，HDR 或 BT.2020 的输入照常采集会得到颜色不对的画面，判据也会误判为通过。因此合成一套，次序是采集能力、帧布局、不做的转换，写出字段名与取值 | 两套原因码各自编号；HDR 与 BT.2020 照常采集、按 BT.709 转换 | 拒绝路径统一写出对象、字段与取值 |
| YCbCr 的色度按 AVI 的 C 与 EC 取；C 为 0 时与 AVI 缺失同样按高取缺省值 | 当信号源在 AVI 里写明色度时，按高判定会把 720p 以上的 BT.601 信号转错系数。C 为 0 表示"没有写明"，与没有 AVI 是同一种情形，按同一条规则处理，读者不必区分两种缺省 | 只按高判定；照厂商驱动在 C 为 0 时取 BT.709 | [参考: ext-src/linux-drm-modes/hdmi.h:116-155][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:843-878] |
| 交叉核对的不一致写 W 行，每次锁定每项只写第一次；VIC 核对的总长取 1% 容差 | 当信号源的信息帧写错时，那是信号源的问题，不是驱动出错；写 E 行会让与信号源无关的判据失败。"同一原因只写第一次"的去重表整个开机只写一次，换一台信号源之后的不一致就看不到了，因此按信号代号去重。总长的容差与锁定后比较信号变化的容差相同，按相等比较会把读数的抖动判成不一致 | 写 E 行；经去重表只写一次；总长按相等比较 | 开发板实测：1280x720p60 信号源（VIC 4）的行总长在 1648 与 1652 之间交替 |
| 定位用的读数由驱动自己记：计数、最近 32 次状态转换与限时的运行时调试开关，都经诊断属性取 | 当锁不上、反复失锁一类问题只在开发板上出现、日志里又只有每类原因的第一行时，要靠再上板复现才看得到经过。计数与事件环随时可取；调试开关做成诊断属性，打开 N 秒后驱动自己关，不写注册表、不重启设备，转储只取信号线程本来就读的寄存器，不改变线程的寄存器访问 | 注册表里的调试开关（要重启设备才生效，重启又改变了要看的现象）；不限时的开关；调试时另读一套寄存器 | 失败时从错误行直接定位原因，打开调试开关时一并转储所需状态 |
