# 调频与调压的平台规则

本文件写调频与调压用到的硬件与系统事实：时钟源、运行中切换频率的规则、三条电压路径各自涉及的部件、Windows 的 P 状态规则与负载统计的参照。方案的比较与选择见 [design.md](design.md)。PLL 寄存器、开机状态与频率电压表见[外部文档的电压一节](../../../external/mali-g610/power-clock.md#电压)。

依据中以 `../` 开头的路径相对于本仓库的根目录，指向工作区中与本仓库并列的目录：`../ext-src/` 是取回的第三方源码与网页，`../fw-poweroff/` 是开发板当前固件的 RK806 源码与 Rockchip 内核的 RK806 头文件，`../edk2-rk3588-pr/` 是 edk2 固件源码树，`../rwd-pr/` 是 Rockchip Windows 驱动集。

术语：

- CRU：RK3588 的时钟与复位单元。GPU 的源与分频在 `CLKSEL_CON158`。
- PVTPLL：GPU GRF 中的环形振荡器。输出频率由环长与供电电压决定，不是 PLL 的整数分频。
- BUCK1：电源管理芯片 RK806 的第一路降压输出，即 GPU 的供电 `vdd_gpu_s0`。
- 档：本驱动频率表中的一项。

## 本模块的结论

| 结论 | 依据 |
|---|---|
| 不调压时，750 mV 允许的最高频率是 800 MHz。普通 PLL 的整数分频在 800 MHz 以下可用的档是 198、297、396、594、750 MHz | `[参考: linux/soc/rk3588-opp.dtsi:141-144]`；见下文"时钟源" |
| 普通 PLL 的整数分频在 750 MHz 与 1000 MHz 之间没有可用的档。把电压提高后，仍要换用 PVTPLL 或空闲的 NPLL，才能得到更高的频率 | 见下文"时钟源" |
| 运行中切换频率不需要停 MCU，也不需要关时钟门控。Linux 主线与 TF-A 都在时钟运行时直接改源与分频 | 见下文"运行中切换频率" |
| 本驱动上电时的写频步骤先关四个门控，只能用于 GPU 断电时；运行中切换要用另一套不关门控的步骤 | [上电与时钟的设计](../../hw-access/power-clock/design.md#KMD-HW-PWR-CLK%20频率选择与写入) |
| P 状态 DDI 由系统选档，微软文档注明它供系统使用；按负载选档要由驱动自己统计并切换 | 见下文"Windows 的 P 状态规则" |
| Windows 下没有任何组件在运行期间访问 RK806 所在的 SPI2；驱动直接写 SPI2 在技术上可行，但同一器件还供 CPU 小核、逻辑、DDR 等电源轨 | 见下文"电压的三条路径" |

## 时钟源

`clk_gpu_src` 的源有五个，分频为 ÷1～÷32 `[参考: linux/soc/clk-rk3588.c:1362-1364]`。PLL 频率取自 TF-A 的定义 `[参考: tfa/rk3588/rk3588_clk.c:57-61]`。

| 源 | 频率 | 能否作 GPU 的源 |
|---|---|---|
| GPLL | 1188 MHz | 可以。÷2～÷6 得 594、396、297、198 MHz；÷1 为 1188 MHz，超过 GPU 的最高频率 1000 MHz |
| CPLL | 1500 MHz | 可以。÷2 得 750 MHz，÷3 得 500 MHz，÷5 得 300 MHz。CPLL 还供显示、总线等外设，每次使用前要核对它仍是 1500 MHz |
| AUPLL | 786.43 MHz | 不用。它是 I2S 与 SPDIF 的父时钟 `[参考: linux/soc/rk3588-base.dtsi:2464-2465]`，音频驱动可能按采样率修改它 [推断] |
| NPLL | Linux 与 TF-A 都按 850 MHz 处理 `[参考: linux/soc/rk3588-base.dtsi:745-757][参考: tfa/rk3588/rk3588_clk.c:61]` | 暂不用。Windows 下 `CON0`～`CON2`（`0xFD7C01E0`～`0x01E8`）为 `0x000001A9`、`0x00000083`、`0`，按公式为 850 MHz；但 `MODE_CON0`（`0xFD7C0280`）为 `0x00000544`，NPLL 的模式位 bit1～0 为 0，不在正常模式（开发板实测）。其它使用者未确认 |
| SPLL | 702 MHz | 不用。SPLL 在安全总线的 CRU 中，由 BL31 以 SCMI 时钟管理 `[参考: tfa/rk3588/rk3588_clk.c:1722-1739]`。开机时 GPU 的源是 SPLL ÷1（开发板实测） |

PVTPLL 是第六条路径，由 `CLKSEL_CON158` bit14 选中 `[参考: tfa/rk3588/rk3588_clk.c:150-151]`：

- 配置寄存器在 GPU GRF（基址 `0xFD5A0000`），偏移 `0x00`～`0x0C` 为环选择、环长、计数周期与门控间隔，`0x18` 为实测频率（MHz）`[参考: tfa/rk3588/rk3588_def.h:41][参考: tfa/rk3588/rk3588_clk.c:45-49、:923-929]`。
- TF-A 按频率查表配置环长。800、900、1000 MHz 三档的环长都是 12 `[参考: tfa/rk3588/rk3588_clk.c:236-248]`。因此这三档的实际频率由供电电压决定；在 750 mV 下，这三档的输出都接近 800 MHz [推断]。
- PVTPLL 的两个时钟门控（`GATE_CON67` bit2、bit3）由本驱动上电的门控步骤打开，见[上电与时钟的设计](../../hw-access/power-clock/design.md#KMD-HW-PWR-SEQ%20上电与下电序列)。
- 本驱动不使用 PVTPLL，上电时把 bit14 写 0。

## 运行中切换频率

- Linux 主线的 panthor 每 50 ms 按负载选一次档，经 OPP 层调用 `clk_set_rate`，不通知固件，也不停 MCU `[参考: linux/panthor/panthor_devfreq.c:63-77、:125-131]`。
- 主线调频改的是 CRU 的 `clk_gpu`。`clk_gpu` 是门控，频率请求转给 `clk_gpu_src` 的源与分频 `[参考: linux/soc/clk-rk3588.c:1362-1366][参考: linux/soc/clk.c:602-603]`。
- 源与分频同时改变时，Linux 先计算"新源配旧分频"的频率：高于目标时先写分频，否则先写源。这样中间频率不超过新旧两端的较大值 `[参考: ../ext-src/linux-7.4-rc1-files/drivers/clk/clk-composite.c:152-175]`。本驱动的上电写频采用同一判据。
- 主线切换时不关门控。TF-A 经 SCMI 设 GPU 频率时同样直接写 `CLKSEL_CON158`，不关门控 `[参考: tfa/rk3588/rk3588_clk.c:955-1001]`。
- 本驱动运行中切换同样只写 `CLKSEL_CON158` 三笔（先写分频还是先写源由判据决定，最后一笔 `bit14` = 0），`GATE_CON66` 的四个门保持打开；先关门控的写法只在上电时用。见[上电与时钟的设计](../../hw-access/power-clock/design.md#运行中切换不关门控)。
- 调压时，OPP 层在升频之前设置电压，在降频之后设置电压 `[参考: ../ext-src/linux-7.4-rc1-files/drivers/opp/core.c:1323-1368]`。
- CSF 固件的空闲与断电定时器按 24 MHz 系统计数器计时，与 GPU 频率无关；进度定时器按 GPU 周期计时，198 MHz 时约 13.2 s，594 MHz 时约 4.4 s。参数见[着色器核心空闲关电](../core-idle/README.md)。
- 厂商设备树有 `intermediate-threshold-freq` = 400 MHz 一项，用途未查证 `[参考: ../edk2-rk3588-pr/edk2-rk3588/devicetree/vendor/rk3588-rock-5b.dtb，节点 /gpu-opp-table]`。

## 电压的三条路径

### 供电与固件的现状

- GPU 的供电是 RK806 的 BUCK1。固件在开机时写 750 mV，之后没有软件修改，见[外部文档的电压一节](../../../external/mali-g610/power-clock.md#电压)。
- 开发板固件中设置 BUCK1 的只有一处：初始化表的 `RK8XX_VOLTAGE_INIT (MASTER_BUCK1,  750000)`，由 `Rk806Configure` 在开机时写入 `[参考: ../fw-poweroff/src/ROCK5T-RockchipPlatformLib.c:23、:161-170]`。
- 固件别处的调压只修改 BUCK2（CPU 小核）与 RK860x（CPU 大核）`[参考: ../edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/RK3588Dxe/CpuPerformance.c:299-303]`。
- 以上都是开机阶段的驱动。运行期间的复位与关机经 PSCI 交给 BL31，不访问 SPI2 `[参考: ../edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Library/ResetSystemLib/ResetSystemLib.c:57-117]`。
- 主线 TF-A 仅在系统挂起时把 SPI2 的片选脚改为 GPIO，运行期间不发 SPI 传输 `[参考: tfa/rk3588/pmu.c:1035-1037]`。开发板上的 BL31 是闭源版本，是否访问 SPI2 未确认。
- 开发板上 `powercfg /a` 报告 S1～S3 睡眠被图形组件禁用（开发板实测）。因此 BL31 的挂起路径在 Windows 下不运行 [推断]。

### RK806 的寄存器

| 项 | 内容 | 依据 |
|---|---|---|
| 总线 | SPI2（`0xFEB20000`）片选 0，最高 1 MHz | `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:647-658]` |
| 各路降压的电压寄存器 | BUCK1 为 `0x1A`，BUCK2 为 `0x1B`，依次相邻到 BUCK10 的 `0x23` | `[参考: ../fw-poweroff/ref/rk806.h:40-49]` |
| BUCK1 的编码 | 500 mV 起，每级 6.25 mV：675 mV 为 `0x1C`，750 mV 为 `0x28`，850 mV 为 `0x38` | `[参考: ../fw-poweroff/src/RK806.c:15、:177]` |
| 使能寄存器 | `0x00`～`0x05` | `[参考: ../fw-poweroff/ref/rk806.h:14-19]` |
| 整机断电位 | `0x72` bit0（`DEV_OFF`） | `[参考: ../fw-poweroff/ref/rk806-core.c:267]` |
| SPI 帧 | 命令字节（bit7 写、bit6 校验、低 4 位长度），寄存器地址低字节、高字节，数据 | `[参考: ../fw-poweroff/src/RK806.c:54-59、:314-363]` |
| 跳变斜率 | 12.5 mV/µs；BUCK1 的范围 550～950 mV | `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:704-710]` |

同一器件的其余输出 `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:704-830]`：

| 输出 | 电源轨 |
|---|---|
| BUCK2 | CPU 小核 `vdd_cpu_lit_s0` |
| BUCK3 | 逻辑 `vdd_log_s0` |
| BUCK4 | 视频编解码 `vdd_vdenc_s0` |
| BUCK5、BUCK6、BUCK9 | DDR |
| BUCK7、BUCK8、BUCK10 | 2.0 V、3.3 V、1.8 V 常开电源 |

当命令字节的长度字段或寄存器地址写错时，写入会落到相邻的电源轨、使能寄存器或断电位，可能使整机断电或停止响应 [推断]。

### 三条路径涉及的部件

| 路径 | 要改的部件 | 运行期间的冲突 |
|---|---|---|
| 甲：不调压，仅调频 | 仅 GPU 内核驱动 | 无 |
| 乙：固件把开机电压提高到 850 mV | 初始化表的一项；重新编译固件并烧写 SPI 闪存 | 无。固件中没有别的代码会把 BUCK1 改回 |
| 丙：Windows 下经 SPI2 写 RK806 | GPU 内核驱动映射 SPI2 寄存器并移植固件的 SPI 传输；或另写 SPI 控制器驱动并在 ACPI 表中加入 SPI2 与 RK806 节点 | 运行期间未发现别的访问者；闭源 BL31 未确认 |

- 开发板的 DSDT 不含 SPI 控制器：`Spi.asl` 一行被注释 `[参考: ../edk2-rk3588-pr/edk2-rk3588 的分支 rk3588-acpi-thermal：edk2-rockchip/Platform/Radxa/ROCK5T/AcpiTables/Dsdt.asl:43]`。`Spi.asl` 中的 SPI2 节点是 `PRP0001`，只适用于 Linux `[参考: ../edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Spi.asl:56-64]`。
- Rockchip Windows 驱动集有音频、DMA、GPIO、I2C、网络、SD、USB 等驱动，没有 SPI 控制器驱动 `[参考: ../rwd-pr/Rockchip-Windows-Drivers/drivers/]`。
- Windows 下无法读取 RK806，因此三条路径都无法在 Windows 下直接确认实际电压。乙的写入值可以在 Armbian 开机日志的 `vdd_gpu_s0: 550 <--> 950 mV at <电压> mV` 一行确认。该行在电源轨注册时输出，早于 GPU 驱动调压 [推断]。

### 经 SMC 调用 BL31 的 SCMI 时钟

- Windows 内核驱动可以执行 SMC：Rockchip Windows 驱动集的 SD 驱动经 `ArmCallSmc` 执行 SMC `[参考: ../rwd-pr/Rockchip-Windows-Drivers/drivers/sd/rk_sip_sdmmc_lib/rk_sip_sdmmc_lib.c:80]`。
- BL31 的 SCMI 传输：共享内存 `0x0010F000`，门铃为 SMC `0x82000010` `[参考: linux/soc/rk3588-base.dtsi:357-359、:442-446]`。开发板上的 Armbian 经这条通路设 GPU 频率（`scmi_clk_gpu`）。
- ACPI 表中的 `\_SB.SCMI` 设备以 `_CRS` 占用这块共享内存，其方法以 MBOX0 作门铃，没有 SMC `[参考: ../edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Scmi.asl:15、:31-40]`。RK3588 的 ACPI 表中没有调用这些方法的代码。
- BL31 的 GPU 时钟在 300～1000 MHz 使用 PVTPLL，200 MHz 使用 GPLL，表外频率返回参数错误 `[参考: tfa/rk3588/rk3588_clk.c:275-279、:955-1001]`。
- BL31 的 SCMI 只有时钟与复位两个协议，没有电压域 `[参考: tfa/common/plat_rockchip_common_scmi_scmi.c:24-30]`。因此经 SMC 只能得到 PVTPLL 的频率，不能调压；驱动直接写 GPU GRF 可以得到同样的结果。

## Windows 的 P 状态规则

| 项 | 内容 | 依据 |
|---|---|---|
| 前提 | 驱动报告 `SupportRuntimePowerManagement` 为真，报告电源组件与 F 状态表，再报告 P 状态表 | [运行时电源组件](../../../external/dxgkrnl/adapter-startup.md#运行时电源组件) |
| P 状态表 | `DXGK_POWER_P_COMPONENT`：最多 32 档，每档仅一个 `OperatingFrequency` | `[SDK: d3dkmddi.h:3632-3659]` |
| 切换 | 系统调用 `DxgkDdiSetPowerPState`，IRQL 为 PASSIVE；返回 `STATUS_PENDING` 时表示已投票，可能因热限制等原因不完成 | `[SDK: d3dkmddi.h:8477-8487]` `[参考: ../ext-src/ms-learn/dn265416-dxgkddisetpowerpstate-archived.html:779、:822]` |
| 使用范围 | 微软的 DDI 参考写明该 DDI 供系统使用，驱动不应使用 | `[参考: ../ext-src/ms-learn/dxgkddisetpowerpstate.html:787]` |
| 选档规则 | 系统按什么负载选档，未查到文档 | [推断] |
| 稳定功耗状态 | `DxgkDdiSetStablePowerState` 传入 `Enabled`，IRQL 为 PASSIVE。D3D12 的 `SetStablePowerState` 用于性能分析，通常把 GPU 时钟固定在明显低于正常负载的档 | `[SDK: d3dkmddi.h:5756-5771]` `[参考: ../ext-src/ms-learn/d3d12-setstablepowerstate.html:801、:817]` |
| 频率与电压的报告 | `DXGK_NODE_PERFDATA` 的 `Frequency`、`MaxFrequency`、`Voltage`（mV）、`MaxTransitionLatency`（100 ns） | `[SDK: d3dkmdt.h:2038-2049]` |

驱动在内部切换频率时，系统不知道档位的变化，也不会干预；系统仅经节点性能数据读取当前频率 [推断]。

## 负载统计的参照

- panthor 记录忙与闲两种状态的累计时间。调度 tick 发现全部组空闲时记为闲，有组在运行或有新作业提交时记为忙 `[参考: linux/panthor/panthor_sched.c:2551-2563、:3395]`。
- 每次选档时取出忙时间与总时间并清零 `[参考: linux/panthor/panthor_devfreq.c:86-114]`。
- 选档算法是 simple_ondemand `[参考: ../ext-src/linux-7.4-rc1-files/drivers/devfreq/governor_simpleondemand.c:57-82]`：
  - 负载高于上限阈值时选最高档。
  - 负载在"上限阈值减回差"与上限阈值之间时保持当前档。
  - 其余情况下，目标频率为"当前频率 × 负载 ÷（上限阈值 − 回差/2）"。
- 目标频率落在两档之间时，devfreq 选不低于目标的最低档 `[参考: ../ext-src/linux-7.4-rc1-files/drivers/devfreq/devfreq.c:2089-2096]`。
- panthor 的上限阈值为 45%，回差为 5% `[参考: linux/panthor/panthor_devfreq.c:246-247]`。厂商设备树为 30% 与 10%（`upthreshold`、`downdifferential`）`[参考: ../edk2-rk3588-pr/edk2-rk3588/devicetree/vendor/rk3588-rock-5b.dtb，节点 /gpu@fb000000]`。
- 本驱动可用的信号：调度线程写队列门铃寄存器表示有作业开始执行；固件的 `GLB_IDLE` 事件表示全部任务组已空闲 800 µs，见[着色器核心空闲关电](../core-idle/README.md)。驱动没有累计忙时间的计数器。
- 硬件寄存器 `GPU_STATUS` bit0 表示 GPU 正在工作 `[参考: linux/panthor/panthor_gpu_regs.h:51-52]`。按它统计负载要高频采样，本模块不采用。

## 实施前提

- 运行中切换频率要有不关门控的写频步骤，并与上电、下电、复位互斥。
- 负载统计要在作业开始与 `GLB_IDLE` 两处记录时间。
- 调压另需 SPI2 的访问代码，或改固件；见 [design.md](design.md) 的路径比较。
