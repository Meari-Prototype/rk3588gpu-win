# 温控降频的平台规则

本文件写 GPU 温度的来源、开发板上 Windows 的温度传感器驱动与温控区、Windows 温控框架的规则、厂商与主线的温控参数，以及风扇的控制。方案见 [README.md](README.md)。

依据中以 `../` 开头的路径相对于本仓库的根目录，指向工作区中与本仓库并列的目录：`../ext-src/` 是取回的第三方源码与网页，`../edk2-rk3588-pr/` 是 edk2 固件源码树，`../rwd-pr/` 是 Rockchip Windows 驱动集。

术语：

- TSADC：RK3588 的片上温度传感器控制器，基址 `0xFEC00000`，共 7 个通道。
- 温控区：ACPI 的 `ThermalZone` 对象。Windows 按它的温度与触发点执行风扇控制、降频或关机。
- 被动散热：温度超过 `_PSV` 后，Windows 要求温控区内的设备降低性能。
- 主动散热：温度超过 `_ACx` 后，Windows 打开对应的风扇档。

## 温度来源

### TSADC 的寄存器与通道

| 项 | 内容 | 依据 |
|---|---|---|
| `AUTO_CON`（`0x04`） | bit0 为 1 表示自动采样已开启；写入时 bit16 是 bit0 的写使能 | `[参考: ../ext-src/linux-7.4-rc1-files/drivers/thermal/rockchip_thermal.c:190、:928-938]` |
| `AUTO_SRC_CON`（`0x0C`） | bit n 为 1 表示通道 n 参与自动采样 | `[参考: ../ext-src/linux-7.4-rc1-files/drivers/thermal/rockchip_thermal.c:193]` |
| `DATA(n)`（`0x2C + 4n`） | 通道 n 的码值，低 9 位有效。GPU 通道的地址是 `0xFEC00040` | `[参考: ../ext-src/linux-7.4-rc1-files/drivers/thermal/rockchip_thermal.c:202、:950-958]` |
| 码值与温度 | 215 = −40 °C，285 = 25 °C，350 = 85 °C，395 = 125 °C，其间线性插值 | `[参考: ../ext-src/linux-7.4-rc1-files/drivers/thermal/rockchip_thermal.c:568-575]` |

| 通道 | 位置 | 依据 |
|---|---|---|
| 0 | 封装中心（Linux 名 `package-thermal`） | `[参考: linux/soc/rk3588-base.dtsi:3065-3068]` |
| 1、2 | 两组大核 | `[参考: linux/soc/rk3588-base.dtsi:3080-3113]` |
| 3 | 小核 | `[参考: linux/soc/rk3588-base.dtsi:3140-3143]` |
| 4 | 中心区域 | `[参考: linux/soc/rk3588-base.dtsi:3172-3175]` |
| 5 | GPU | `[参考: linux/soc/rk3588-base.dtsi:3186-3189]` |
| 6 | NPU | `[参考: linux/soc/rk3588-base.dtsi:3214-3217]` |

### 固件对 TSADC 的设置

开发板固件在开机时启动 TSADC `[参考: ../edk2-rk3588-pr/edk2-rk3588 的分支 rk3588-acpi-thermal：edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/RK3588Dxe/RK3588Dxe.c:315-341]`：

- 时钟取 24 MHz 晶振 ÷12 = 2 MHz（`CLKSEL_CON41` bit8 为 1）。bit8 为 0 时时钟取 GPLL，空闲时读数为 85～115 °C，不可信。
- 7 个通道都开启自动采样，采样周期寄存器为 5000。
- 任一通道达到 120 °C（码值 389）时，CRU 复位整个芯片。主线 Linux 的设置相同 `[参考: linux/soc/rk3588-base.dtsi:3239-3240]`。
- 之后 Windows 下没有组件写 TSADC 的寄存器：温度传感器驱动与温控区的 `_TMP` 只读，见下文。

## 开发板上的温控区与温度传感器驱动

### 温控区 TZ00

开发板固件的 DSDT 含一个温控区 `TZ00` 与一个温度传感器设备 `\_SB.TADC`（`_HID` 为 `RKCP3004`，`_CRS` 为 `0xFEC00000` 起 `0x400` 字节）`[参考: ../edk2-rk3588-pr/edk2-rk3588 的分支 rk3588-acpi-thermal：edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Thermal.asl:128-168]`。

| 对象 | 内容 |
|---|---|
| `_TMP` | 读通道 0（封装中心）的码值并换算 |
| `_DSM` 功能 2 | 指向 `\_SB.TADC`，Windows 经温度传感器驱动取温度 |
| `_DEP` | `\_SB.TADC`：传感器设备没有启动时，温控区也不启动 |
| `_TZP` | 10（1 s） |
| `_CRT` | 115 °C：Windows 执行紧急关机 |
| `_AC0`～`_AC3` | 80、70、60、48 °C（开发板固件经 `MSAcpi_ThermalZoneTemperature.ActiveTripPoint` 读出 3532、3432、3332、3212），回差 2 °C；对应风扇 100%、75%、50%、25% |
| `_PSV`、`_TZD`、`_TC1`、`_TC2`、`_TSP` | 没有。因此 TZ00 不做被动散热 |

GPU 设备由本项目 SSDT 的 `\_TZ.TZG0` 管理被动散热，两个温控区共用 `\_SB.TADC`。

### GPU 温控区 TZG0

`acpi/gpu0-ssdt.asl` 的缺省表与带音频节点的表均含 `\_TZ.TZG0`，其 `_TZD` 仅列 `\_SB.GPU0`。

- 封装中心通道 0 提供 Windows 一侧的温度；GPU 通道 5 的驱动内部温控独立运行。Windows 上限档与内部温度上限档取较低者。
- `_DEP` 在 `\_SB.TADC` 存在时返回该设备的包。`_DSM` 使用 UUID `14d399cd-7a27-4b18-8fb4-7cb7b9f4e500`，功能 0 返回 `0x05`，功能 2 返回传感器路径字符串。接法同固件 TZ00。[参考: ../edk2-rk3588-pr/edk2-rk3588 的分支 rk3588-acpi-thermal：edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Thermal.asl:136-150]
- 固件没有 `\_SB.TADC` 时，`_DEP` 返回空包，功能 0 返回 `0x01`，功能 2 返回 `0x00` 缓冲。表仍能加载，但本区没有越限通知，不要求降频。GPU 通道温控与 120 °C 硬件复位仍然有效。
- `_TMP` 使用本区的 `TSRG` 内存域与 `PTMP` 字段，只读 `0xFEC0002C` 的低 9 位码值。换算表与整数除法同固件 `TCVT`，低于 215 取 −40 °C，高于 395 取 125 °C；返回单位为 0.1 K。[参考: 同上:18-42]
- `OperationRegion` 用于 AML 访问地址，不声明设备资源；本区不在 `_CRS` 重复分配 TSADC。固件同样以传感器 `_CRS` 与内存域访问该地址。[参考: 同上:18-22、124-134]
- 正常 `_PSV` 为 3582（85 °C），`_TC1` 为 2、`_TC2` 为 3、`_TSP` 为 10（1 s）。`_TC1`、`_TC2` 取 Microsoft 设计指南的计算例，实际百分比序列须在开发板核对。[参考: ../ext-src/ms-learn/thermal-design-guide.html:1319-1325]
- 本区不设置 `_CRT`、`_HOT`、主动散热对象或 `_TZP`。115 °C 紧急关机仍由同通道的 TZ00 管理；Windows 不以 `_TZP` 轮询代替越限通知。
- `-ThermalTest` 仅在临时输出目录另编测试表，`_PSV` 锁存第一次求值的 `_TMP () + 30`，即初始温度加 3 °C；测试表不进入驱动包。构建与换表步骤见 [ACPI 表](../../../install/acpi/README.md#GPU%20温控区)。

### 温度传感器驱动

开发板上安装了 `rk3588tsadc` 驱动（KMDF），绑定 `ACPI\RKCP3004`（开发板实测）`[参考: ../rwd-pr/Rockchip-Windows-Drivers/drivers/thermal/rk3588tsadc/rk3588tsadc.c:1-30]`：

- 只读通道 0 的 `DATA`，换算表与 Linux 相同 `[参考: 同上:61-104]`。
- 启动时检查 `AUTO_CON` bit0，为 0 时启动失败 `[参考: 同上:329]`。
- 回答 `IOCTL_THERMAL_READ_TEMPERATURE`，单位 0.1 K。有读请求在等待时每 1 s 读一次温度 `[参考: 同上:30、:162-210]`。
- 不写 TSADC 的任何寄存器。

### Windows 的实际行为

以下均为开发板实测：

- Windows 不按 `_TZP` 轮询 `_TMP`。没有传感器驱动时，温控区的温度停在开机时的读数。
- WMI 的 `MSAcpi_ThermalZoneTemperature` 只返回缓存值。读一次性能计数器 `Thermal Zone Information`，Windows 就重新取一次温度。
- 有传感器驱动时，WMI 报的触发点为 80/70/58/48 °C：已打开的两档按回差显示为 Tn − 2。封装温度 61 °C 时开着 50 °C 与 60 °C 两档，PWM 周期 60 µs，占空比 50%。
- 8 核满载、风扇不转时，封装温度约 80 s 内从 56 °C 升到 73 °C。
- GPU 以 750 MHz 运行压力测试 30 分钟：GPU 通道 49.9～51.8 °C，7 个通道最高 53.6 °C，TZ00 为 50.9～52.7 °C。温度低于 60 °C，风扇一直不转。

### GPU 内核驱动读 TSADC

- 通道 0 以外的通道没有 Windows 组件读取。GPU 内核驱动只读 `DATA(5)` 与两个状态寄存器，不写寄存器，因此与传感器驱动和 `_TMP` 不冲突。
- TSADC 的寄存器范围已在 `RKCP3004` 的 `_CRS` 中。GPU 节点的 `_CRS` 再列同一范围，会与它发生资源冲突 [推断]。因此 GPU 内核驱动按固定地址映射 TSADC，做法与 PMU、CRU 相同。

## Windows 温控框架

| 项 | 规则 | 依据 |
|---|---|---|
| 温控区内的设备 | `_TZD` 列出受温控区控制的设备 | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1159-1160]` |
| 开始降频的温度 | `_PSV` | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1171-1172]` |
| 降频的力度 | `_TC1` 按温度变化、`_TC2` 按与 `_PSV` 的差值调整降频力度；`_TSP` 是采样间隔，单位 0.1 s | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1186-1193]` |
| 降频的计算 | 每个采样间隔计算 ΔP = `_TC1` ×（Tₙ − Tₙ₋₁）+ `_TC2` ×（Tₙ − Tₜ），性能百分比为前值减 ΔP。指南写温度单位 0.1 K，计算例按整 K；开发板实测按整 K 计算：`_TC2` 为 3、温度高出 `_PSV` 1.7 °C 时每次采样约降 5%，低出 3.8 °C 时约升 11%；降到 0% 后停在 0%，温度回落后逐次回升到 100% | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1311-1325]` |
| 越限通知 | 越过 `_PSV` 必须有硬件事件通知；采用传感器驱动时，由带阈值与超时的读请求完成通知。此后按 `_TSP` 取样 | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1005、1307]` |
| 共享传感器 | 一个传感器可供多个温控区；各区以 `_DSM` 功能 2 指定传感器，并以 `_DEP` 依赖它 | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1048-1056]` |
| 本区取样间隔 | `_TSP` 为 10，即 1 s；与 `rk3588tsadc` 有待完成读请求时的轮询周期一致 | `[参考: ../rwd-pr/Rockchip-Windows-Drivers/drivers/thermal/rk3588tsadc/rk3588tsadc.c:30、162-210]` |
| 散热设备的接口 | 驱动实现 `GUID_THERMAL_COOLING_INTERFACE`：`PassiveCooling` 收到百分比，`ActiveCooling` 收到开关 | `[SDK: poclass.h:598-660][SDK: wdmguid.h:155]` |
| 接口的注册 | 设备驱动加载时，ACPI 查询这个接口，回答的设备登记为散热设备 | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1411、:1415]` |
| 多个温控区 | 同一设备在多个温控区中时，取最低的百分比 | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1409]` |
| 显示适配器 | dxgkrnl 实现散热接口，再把降频请求转给显示驱动；由显示驱动换算成自己的动作 | `[参考: ../ext-src/ms-learn/thermal-design-guide.html:1473]` |
| 温度的报告 | `DXGK_ADAPTER_PERFDATA.Temperature`，单位 0.1 °C；`DXGK_ADAPTER_PERFDATACAPS` 的 `TemperatureWarning` 与 `TemperatureMax`，同样是 0.1 °C | `[SDK: d3dkmdt.h:2051-2071]` `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ns-d3dkmdt-_dxgk_adapter_perfdatacaps]` |

- 显示驱动经 `DxgkDdiQueryInterface` 提供接口；返回 `STATUS_NOT_SUPPORTED` 时，系统把查询交给下一个驱动 `[参考: ../ext-src/ms-learn/dxgkddi_query_interface.html:807、:823]`。开发板实测：`_TZD` 列出 GPU 后，系统以版本 1、大小 56 查询散热接口，查询在 AddDevice 后、StartDevice 前到达。
- 本驱动提供该接口，由 `PassiveCooling` 记录 Windows 的性能百分比，选档线程换算为频率上限。真实温控区下的百分比变化与恢复须按 [testing.md](testing.md#Windows%20温控区) 在开发板验证。
- 本驱动在 `RkgLogQueryInterface`（`driver/ddi.c`）中为每次查询写一行 `ddi: QueryInterface {<GUID>} … -> <返回值>`。散热接口的 GUID 是 `ecbe47a8-c498-4bb9-bd70-e867e0940d22`。

## 厂商与主线的温控参数

| 项 | Linux 主线 | 厂商内核 | 开发板固件的温控区 |
|---|---|---|---|
| GPU 降频依据的通道 | GPU（通道 5） | 封装中心（通道 0） | 无 |
| 降频温度 | 85 °C | 85 °C；GPU 最高频率另限为 800 MHz | 无 |
| 恢复温度 | 83 °C（回差 2 °C） | 83 °C；800 MHz 限制的回差 5 °C | 无 |
| 被动轮询间隔 | 100 ms | 20 ms | 无 |
| 关机 | 各通道 115 °C；120 °C 时 CRU 复位 | 各通道 115 °C | `_CRT` 115 °C；120 °C 时 CRU 复位 |
| 风扇 | 55、65 °C 两档 | 60 °C 开始转动 | 50、60、70、80 °C 四档 |

- 主线的依据：GPU 温控区 `[参考: linux/soc/rk3588-base.dtsi:3186-3212]`；ROCK 5T 的风扇档 `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:445-473]`。
- 主线超过降频温度后，step_wise 调节器在温度上升时每次把降频状态提高一级，温度下降时降低一级 `[参考: ../ext-src/linux-7.4-rc1-files/drivers/thermal/gov_step_wise.c:19-66]`。
- 厂商内核的温控区取自开发板上 Armbian 运行时的设备树（开发板实测）：封装中心 60 °C 一档只控制风扇，85 °C 一档同时限制 CPU、GPU 与风扇，按 5000 mW 的持续功率分配。
- 厂商的 800 MHz 限制与 5 °C 回差取自 GPU 频率表的 `rockchip,high-temp`、`rockchip,high-temp-max-freq`、`rockchip,temp-hysteresis` `[参考: ../edk2-rk3588-pr/edk2-rk3588/devicetree/vendor/rk3588-rock-5b.dtb，节点 /gpu-opp-table]`。本驱动的档位不超过 750 MHz，这一限制对本驱动不起作用。

## 风扇

- 风扇由 PWM0 通道 1 控制，引脚为 `GPIO0_C0`（`PWM1_M0`），寄存器基址 `0xFD8B0010` `[参考: edk2-rk3588 仓库的分支 rk3588-acpi-thermal：edk2-rockchip/Platform/Radxa/ROCK5T/AcpiTables/Dsdt.asl:24]`。占空比寄存器为 `0xFD8B0018`。
- UEFI 阶段由固件按设置页的"On-board Fan"开关与 0～100% 转速设定，缺省 50% `[参考: edk2-rk3588 仓库的分支 rk3588-acpi-thermal：edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/RK3588Dxe/FanControl.c:17-30、FanControl.h:12-15]`。
- 开关为"关闭"时，固件不配置 PWM 引脚，ACPI 也不修改占空比。此时风扇的状态未确认。开发板断电后风扇全速转动（开发板实测）。
- Windows 下由 TZ00 的主动散热控制：四个风扇设备（`PNP0C0B`）的电源资源打开或关闭时，按最高的已打开档写占空比 `[参考: edk2-rk3588 仓库的分支 rk3588-acpi-thermal：edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Thermal.asl:45-122]`。
- TZ00 不启动时，没有组件修改占空比，风扇保持最后一次写入的状态 [推断]。
- PWM 周期为 4 ms 时，这台风扇在 50% 不转动，仅在 100% 时转动；周期为 60 µs 时，25% 即可从静止开始转动（开发板实测）。周期寄存器 `0xFD8B0014` 以 24 MHz 计数：1440 表示 60 µs，96000 表示 4 ms。
- 开发板固件由平台库把周期设为 60 µs（`RockchipPlatformLib.c` 的 `PeriodNs = 60000`）。Windows 下读到周期寄存器为 1440，两档打开时占空比寄存器为 722（50%）（开发板实测）。
- 四个触发温度、四档占空比与 PWM 周期都在开发板固件里。改法与写入步骤见固件项目 edk2-rk3588 的 `tools/fw/README-zh.md`。

关闭风扇做温控测试的方法：

| 方法 | 做法 | 代价 |
|---|---|---|
| 停止温控区 | 封装温度低于 58 °C、风扇已停时，禁用 `ACPI\RKCP3004\0`；TZ00 因 `_DEP` 停止，占空比保持 0 [推断] | 测试期间 Windows 没有 115 °C 的紧急关机；120 °C 的硬件复位仍然有效 |
| 改 UEFI 设置 | "On-board Fan"保持开启，转速设为 0%，再配合上一种方法 | 要进入 UEFI 设置页 |
| 拔下风扇插头 | 测试者拔下风扇插头，测试后插回 | 需要两次插拔 |
