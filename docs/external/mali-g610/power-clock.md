# RK3588 的 PMU、CRU 与电压

本文件记 RK3588 上 GPU 的电源域、时钟和复位线，以及开机时这些寄存器的状态。寄存器语义以 Linux `ref/linux/soc/` 与 TF-A `ref/tfa/rk3588/` 为准，板上值来自开发板日志。

- 文档号：`EXT-MALI-PWR`。

## PMU

基址 `0xFD8D8000`，常开域，任何时候都能读写。GPU 的电源域定义在 `rk3588_pm_domains`，寄存器偏移在 `rk3588_pmu` `[参考: linux/soc/pm-domains.c:1325、:1541-1550]`。

| 偏移 | Linux 名 | 位 | 含义 |
|---|---|---|---|
| `0x10C` | `req_offset` | bit0 | 1 = 请求 GPU 总线空闲 `[参考: linux/soc/pm-domains.c:1544]` |
| `0x118` | `ack_offset` | bit0 | 总线空闲应答 `[参考: linux/soc/pm-domains.c:1546]` |
| `0x120` | `idle_offset` | bit0 | 1 = 总线已空闲 `[参考: linux/soc/pm-domains.c:1545]` |
| `0x14C` | `pwr_offset` | bit0 | 1 = 断电，0 = 上电 `[参考: linux/soc/pm-domains.c:1542]` |
| `0x180` | `status_offset` | bit0 | 1 = 断电。Linux 不用它判上电 `[参考: linux/soc/pm-domains.c:1543]` |
| `0x290` | `repair_status_offset` | bit1 | 1 = 已上电且修复完成 `[参考: linux/soc/pm-domains.c:1325、:1550]` |

- 写协议：高 16 位是低 16 位的逐位写使能，只有写 1 的位会变 `[参考: linux/soc/pm-domains.c:131]`。
- GPU 没有内存复位：域定义里的 `mem_status_mask` 为 0 `[参考: linux/soc/pm-domains.c:1325]`。
- 等待电源域状态变化的超时上限为 10 ms `[参考: linux/soc/pm-domains.c:434-445]`。

## CRU

基址 `0xFD7C0000`，常开域。寄存器地址公式：`CLKSEL_CON(x) = x*4 + 0x300`、`CLKGATE_CON(x) = x*4 + 0x800`、`SOFTRST_CON(x) = x*4 + 0xa00` `[参考: linux/soc/clk.h:492-494]`。

| 偏移 | 名称 | 位 | 内容 |
|---|---|---|---|
| `0x578` | `CLKSEL_CON158` | `[7:5]` | `clk_gpu_src` 的源：0 GPLL、1 CPLL、2 AUPLL、3 NPLL、4 SPLL `[参考: linux/soc/clk-rk3588.c:446、1362]` |
| | | `[4:0]` | `clk_gpu_src` 的分频，÷(n+1) `[参考: linux/soc/clk-rk3588.c:1362-1364]` |
| | | bit14 | 1 = 使用 GPU GRF 的 PVTPLL，0 = 使用普通 PLL `[参考: tfa/rk3588/rk3588_clk.c:150-151]` |
| `0x57C` | `CLKSEL_CON159` | `[4:0]` | `clk_gpu_stacks` 的分频 `[参考: linux/soc/clk-rk3588.c:1369-1371]` |
| `0x908` | `GATE_CON66` | bit1 | `clk_gpu_src` `[参考: linux/soc/clk-rk3588.c:1364]` |
| | | bit3 | PVTPLL 选择器之后的 `CLK_GPU_SRC`，Linux 不建模 |
| | | bit4 | `clk_gpu`，即 PD_GPU 的 core 时钟 `[参考: linux/soc/clk-rk3588.c:1365-1366]` |
| | | bit6 | `clk_gpu_coregroup` `[参考: linux/soc/clk-rk3588.c:1367-1368]` |
| | | bit7 | `clk_gpu_stacks` `[参考: linux/soc/clk-rk3588.c:1369-1371]` |
| `0x90C` | `GATE_CON67` | bit2 / bit3 | `PCLK_GPU_GRF` / `CLK_GPU_PVTPLL` |
| `0xB08` | `SOFTRST_CON66` | bit4 | `SRST_GPU`，1 = 复位 |
| `0xB0C` | `SOFTRST_CON67` | — | 同一组复位线 |

- 门控极性：1 表示关闭门控（时钟停）。标志位是 `HIWORD_MASK | SET_TO_DISABLE` `[参考: linux/soc/clk-rk3588.c:524]`。
- 分频与选源也用高 16 位写使能，标志是 `MFLAGS`/`DFLAGS` `[参考: linux/soc/clk-rk3588.c:522-523]`。
- 复位写法：高 16 位写使能加 bit4 置位 `0x00100010`，10 µs 后写 `0x00100000` 清位。
- RK3588 没有 GPU 专用 PLL。普通路径的源是系统 PLL。
- 板上 PLL 频率：GPLL 1188 MHz、CPLL 1500 MHz、SPLL 702 MHz、AUPLL 786.43 MHz `[参考: tfa/rk3588/rk3588_clk.c:57-60]`。
- CPLL 是共享的系统 PLL：Linux 下它还供 VOP、总线根时钟、HDMI、VI 等（开发板实测）。
- PLL 输出 = 24 MHz × m / p >> s，字段是 `CON0[9:0]` = m、`CON1[5:0]` = p、`CON1[8:6]` = s。
- CPLL 的模式字段是 `MODE_CON0[9:8]`，编码 0 = 24 MHz 晶振、1 = PLL、2 = 32 kHz；TF-A 对 SPLL 的同一字段按这一编码解读 `[参考: linux/soc/clk-rk3588.c:666-668][参考: tfa/rk3588/rk3588_clk.c:1726-1736]`。
- CPLL 掉电位是 `CPLL_CON1` bit13。
- CPLL 输出 1500 MHz 的参数是 p = 2、m = 250、s = 1、k = 0，此时 `CPLL_CON2[15:0]` 为 0（整数模式）`[参考: linux/soc/clk-rk3588.c:69]`。
- 用 CPLL ÷2 得 750 MHz 的前提有四条：处于 PLL 模式、未掉电、整数模式、输出恰为 1500 MHz。
- BL31 的 SCMI 时钟 5 对 GPU 的门控是空操作，调频改 CRU 或 PVTPLL `[参考: tfa/rk3588/rk3588_clk.c:1017-1020]`。
- CRU 与 PMU 都在常开域，GPU 电源域关着也能读写。

## 开机时的状态

- 开机过程中没有代码打开 GPU 电源域：BL31 每次启动输出的 `pd_st` bit0 = 1，`repair_st` bit1 = 0。
- 板上一份 Windows 冷启动快照（开发板实测）：

| 项 | 读到的值 | 结论 |
|---|---|---|
| PMU `0x10C` / `0x118` / `0x120` | `00000000` / `00000fff` / `00000fff` | 总线已空闲，没有在途请求 |
| PMU `0x14C` / `0x180` / `0x290` | `0000fff9` / `0000fff9` / `ffff8001` | 域断电，`0x290` bit1 = 0 |
| CRU `CLKSEL_CON158` | `00001f80` | SPLL ÷1 = 702 MHz |
| CRU `CLKSEL_CON159` | `00000000` | stacks ÷1 |
| CRU `GATE_CON66` / `GATE_CON67` | `00000004` / `00000000` | 四个 GPU 门是开的，只留 bit2 |
| CRU `SOFTRST_CON66` / `SOFTRST_CON67` | `00000000` / `00000000` | 没有复位线拉着 |

- 与 Linux 板的差别：Linux 下 `CLKSEL_CON158` = `0x00001F05`（GPLL ÷6 = 198 MHz），门控随省电状态是 `0x04` 或 `0xD6`（开发板实测）。
- GPU 域断电时读 `0xFB000000` 段会使总线报告错误，表现为异步 SError 或停止响应 `[推断]`。
- PMU 与 CRU 整页在断电时也能读；板上读过 PMU 4 KiB、CRU 3 KiB 无异常（开发板实测）。

## 电压

板上只有一颗 PMIC（RK806），GPU 的供电是它的 BUCK1。原理图 `radxa_rock5t_schematic_v1.2_20250109.pdf` 的 PMIC 页列出 U2200A BUCK1 为 6.5 A，输出供 `VDD_GPU_S0`。

| 项 | 内容 | 依据 |
|---|---|---|
| 哪一路 | `VDD_GPU_S0` 与 `VDD_GPU_MEM` 是同一路：RK806 的 BUCK1，设备树里叫 `dcdc-reg1` | `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:704]` |
| 额定电流 | BUCK1 是 6.5 A 的 DCDC | — |
| 电压范围 | 550～950 mV | `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:706-707]` |
| 时序 | 两侧跳变斜率 12500 µV/µs，使能后 400 µs 稳定 | `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:708-710]` |
| 开机状态 | `regulator-boot-on`，不是 always-on；挂起时断电 | `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:705、712-714]` |
| 板上读数（Linux） | 750 mV、已打开、限流 6500 mA | 开发板实测 |
| 同一颗 PMIC 的其它输出 | 还供 CPU 小核（`dcdc-reg2`）、DDR 与逻辑电压 | `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:717-728]` |

开机时 UEFI 把 BUCK1 设为 750 mV 并使能，之后没有其他软件修改：

- 固件源码写 `RK8XX_VOLTAGE_INIT (MASTER_BUCK1, 750000)`，由 `RK3588InitPeripherals` 调 `Rk806Configure` 写入（`RockchipPlatformLib.c`、`RK3588Dxe.c`）。
- BUCK1 低段从 500 mV 起，每级 6.25 mV；750 mV 即 `ON_VSEL1`（`0x1A`）写 `0x28`（`RK806.c`）。
- 调试版固件的串口输出包含 `buck_set_voltage: volt=750000, buck=1, reg=0x1A, mask=0xFF, val=0x28`（开发板实测）。
- 固件里别处的调压只动 BUCK2（CPU 小核）与 RK860x（CPU 大核）（`CpuPerformance.c`）。
- ROCK 5T 的 DSDT 不含 SPI 控制器（`Dsdt.asl`），Windows 枚举不到 RK806 所在的 SPI2。
- 板上 Windows 没有 SPI、PMIC 或调压器设备，也没有这类内核服务（开发板实测）。
- 板上实际电压没有实测：这一路没有接 ADC，Windows 下也读不了 RK806 `[推断]`。

主线的频率电压表 `[参考: linux/soc/rk3588-opp.dtsi:118-153]`：

| 频率 | 下限与推荐值 | 上限 |
|---|---|---|
| 300、400、500、600 MHz | 675 mV | 850 mV |
| 700 MHz | 700 mV | 850 mV |
| 800 MHz | 750 mV | 850 mV |
| 900 MHz | 800 mV | 850 mV |
| 1000 MHz | 850 mV | 850 mV |

- `opp-microvolt` 三个数是下限、推荐值、上限；推荐值与下限相同 `[参考: linux/soc/rk3588-opp.dtsi:121-152]`。
- 750 mV 可以运行到 800 MHz；要到 900 MHz 以上才需要修改电压。
- 表中没有 750 MHz；按 OPP 的规则取更高一档 800 MHz 的电压 `[推断]`。

厂商 mali 驱动用的表（Armbian `rk-6.1-rkr1` 的 ROCK 5B 设备树 `rk3588-rock-5b.dtb`）按芯片体质分 L0～L5，取值见下表（开发板实测）：

| 频率 | L0（缺省） | L1～L5 |
|---|---|---|
| 300～600 MHz | 675 mV | 同 L0 |
| 700 MHz | 700 mV | L2 687.5 mV，L3～L5 675 mV |
| 800 MHz | 750 mV | 737.5、725、712.5、700、700 mV |
| 900 MHz | 800 mV | 787.5～737.5 mV |
| 1000 MHz | 850 mV | 837.5～787.5 mV |

- L0 与主线表相同；按 PVTM 选到的 L1～L5 只会更低，因此主线表是每档的最高要求（设备树里的 `rockchip,pvtm-voltage-sel` 与各 `opp-microvolt-L*`）。
- PVTM 在 800 MHz、750 mV 下测（`rockchip,pvtm-freq`、`rockchip,pvtm-volt`）。
- 高于 85 °C 时限制到 800 MHz；低于 10 °C 时电压最低为 750 mV（`rockchip,high-temp`、`rockchip,low-temp-min-volt`）。
- 另有 `opp-j-*`、`opp-m-*` 两组；掩码与型号的对应是推断 `[推断]`：只对 RK3588J、RK3588M 生效，J 的 300～700 MHz 要 750 mV，最高 850 MHz（`opp-supported-hw`）。
- 本板是普通 RK3588：厂商内核开机时各模块都输出 `bin=0`，`SoC : 35881000`（开发板实测）。
- 板上 Armbian（厂商内核 6.1.115）的 GPU 用 panthor，表不分 L 档：700 MHz 700 mV、800 MHz 750 mV、1000 MHz 850 mV；没有 GPU 的漏电与 PVTM 选档行（开发板实测）。
- 它的 GPU 主时钟是 `scmi_clk_gpu`，即经 BL31 设频（开发板实测）。

## TF-A 怎样设 GPU 频率

厂商内核（包括板上的 Armbian）经 SCMI 时钟 `SCMI_CLK_GPU` 让 BL31 设 GPU 频率。主线 TF-A 的做法如下；板上 BL31 是 Rockchip 闭源 v1.56，主线只作参照 `[参考: tfa/rk3588/SOURCE.txt]`。

- 可设的档只有 200～1000 MHz，每 100 MHz 一档 `[参考: tfa/rk3588/rk3588_clk.c:275-279]`。
- 按频率精确匹配，表外的值返回 `SCMI_INVALID_PARAMETERS`；750 MHz 不在表中 `[参考: tfa/rk3588/rk3588_clk.c:294-305、:955-962]`。
- 300～1000 MHz 使用 GPU 的 PVTPLL：按档配环长，`CLKSEL_CON158` bit14 置 1 `[参考: tfa/rk3588/rk3588_clk.c:236-247、:964-987]`。
- PVTPLL 的输出随电压与温度变，芯片慢时频率自动降 `[推断]`。依据为它是环形振荡器、按环长而不是按分频配置。
- 普通 PLL 只用于 200 MHz 一档，只用 GPLL `[参考: tfa/rk3588/rk3588_clk.c:153-155、:990-999]`。
- 主线 Linux 开机经 SCMI 设 200 MHz，之后调频改的是 CRU 的 `CLK_GPU`，即普通 PLL 加分频，不使用 PVTPLL `[参考: linux/soc/rk3588-base.dtsi:453-457][参考: linux/soc/clk-rk3588.c:1362-1366]`。主线在各档选用哪个 PLL 未查证。

经 TF-A 设频时，300 MHz 以上的档都使用 PVTPLL，不用 CPLL `[推断]`。依据是上面各条。本驱动的 750 MHz 是固定的 CPLL ÷2，见 [运行频率](../../kmd/power/clock-rate/platform.md)。

## 电压控制的路径

- 写 PMIC 用 RK806 的 SPI 口，SPI2 在 `0xFEB20000` `[参考: linux/soc/rk3588-base.dtsi:2764-2766]`。
- UEFI 自己调压也经 RK806 的 SPI，不经 SCMI（`CpuPerformance.c`）。
- BL31 的 SCMI 只注册时钟（协议 `0x14`）与复位（`0x16`）两个协议，没有电压域 `[参考: tfa/common/plat_rockchip_common_scmi_scmi.c:24-30]`。
- ACPI 里的 SCMI 方法用 MBOX0 `0xFEC60030` 做门铃，UEFI 与 Linux 都使用 SMC `0x82000010`（`Scmi.asl`、`RkMtlLib.c`）。
- 板上 BL31（Rockchip 闭源 v1.56）中静态扫描 MBOX0 的门铃地址 `0xFEC60030`，命中 0 处；这条通路是否可用未确认。
- ASL 的传输超时是 20000 次 1 ms 睡眠，最少 20 s（`Scmi.asl` 的 `SMT` 方法）。
- 门铃不应答时通道停在 BUSY，后续每次调用都要等同样的超时时间。
- 改 UEFI 的初始电压需要重编 edk2 固件并刷写；这一做法未验证 `[推断]`。

## 术语

| 术语 | 定义 |
|---|---|
| PMU | RK3588 的电源管理单元，管各电源域的上下电 |
| CRU | RK3588 的时钟与复位单元 |
| PVTPLL | GPU GRF 里的电压与温度补偿 PLL |
