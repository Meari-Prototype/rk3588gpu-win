# 编码单元的硬件事实

本文件写 VEPU580 两核（rkvenc0、rkvenc1）的寄存器窗口、IOMMU、电源域、上电与下电用到的写值、访问规则，以及开发板上读到的编码核读数。CRU 的时钟与复位位、PMU 的寄存器与视频域的位见[电源域与时钟的硬件事实](../../platform/power-clock/platform.md)；四块窗口在测试 ACPI 表里的位置与六路中断的登记见[视频资源并入 GPU 节点](../../../install/acpi/merge-video/README.md)。

## 窗口与 IOMMU

| 项 | 编码核 0 | 编码核 1 |
|---|---|---|
| 寄存器窗口 | `0xFDBD0000`，长 `0x6000` | `0xFDBE0000`，长 `0x6000` |
| 中断 | SPI 101（GSIV 133） | SPI 104（GSIV 136） |
| IOMMU 组 0、组 1 | `0xFDBDF000`、`0xFDBDF040`，各 `0x40` | `0xFDBEF000`、`0xFDBEF040`，各 `0x40` |
| IOMMU 中断 | SPI 99、100（GSIV 131、132） | SPI 102、103（GSIV 134、135） |
| 电源域 | `PD_VENC0` | `PD_VENC1` |

下表每一行的依据都是 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4990]`。

- 窗口长 `0x6000`，可写寄存器的偏移从 `0x030` 到 `0x347C`，状态段从 `0x4000` 起。可写区段与地址表见[编码寄存器库的设计](../h264-regs/design.md)。
- 两核的 IOMMU 节点兼容串为 `rockchip,iommu-v2`，各带两组寄存器与两路中断，属性 `rockchip,disable-mmu-reset`、`rockchip,enable-cmd-retry` 与 `rockchip,shootdown-entire`；vdec0 的组另有 `rockchip,master-handle-irq` `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4939-4953、:4978-4992]`。两组寄存器、命令与页表格式见[瑞芯微 IOMMU 第 2 版的硬件事实](../../iommu/rk-iommu/platform.md)；本文件只写编码核两组的位置与中断号。
- 设备树的 `rockchip,ccu` 指向双核协调单元（`rkvenc-ccu`），它的寄存器窗口与调度作用未查到 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:2754-2757]`。本模块不用它：两核各自独立上电与复位。

## 电源域与外部电源

- `PD_VENC0` 的父域是 `PD_VCODEC`，`PD_VENC1` 的父域是 `PD_VENC0` `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:929-951]`。
- `PD_VCODEC` 需要外部电源 `vdd_vdenc_s0`。Windows 下没有 RK806 的驱动，GPU 内核驱动不能开关这一路电源，固件已让 `PD_VCODEC` 保持上电 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1341]`。PMU 与外部电源的读数见[电源域与时钟的硬件事实](../../platform/power-clock/platform.md)的"Windows 冷启动时"与"外部电源"两节。
- 两核都没有 `status` 位，用 `repair` 位判断是否上电：`PD_VENC0` 是 `0x290` bit5、`PD_VENC1` 是 bit6；`pwr` 位是 `0x14C` 的 bit6、bit7（写 1 断电）；总线空闲握手是 `0x10C`、`0x118`、`0x120` 的 bit4、bit5；内存电源与状态是 `0x1F0`、`0x1F8` 的 bit14、bit15，内存复位的写值是 `0x1A0` 的同两位 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1341-1355]`。

## 时钟

设备树为编码核列出三个时钟，下表每一行的上限取自节点 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4976]`：

| 时钟 | 设备树名 | 上限 |
|---|---|---|
| `aclk_rkvenc0`、`aclk_rkvenc1` | `ACLK_RKVENC0`、`ACLK_RKVENC1` | 500 MHz |
| `hclk_rkvenc0`、`hclk_rkvenc1` | `HCLK_RKVENC0`、`HCLK_RKVENC1` | 不写频率 |
| `clk_rkvenc0_core`、`clk_rkvenc1_core` | `CLK_RKVENC0_CORE`、`CLK_RKVENC1_CORE` | 800 MHz |

- 三个可配的时钟挂在 `CLKSEL_CON(102)`（核 0）与 `(104)`（核 1）上：`hclk_rkvencN_root`、`aclk_rkvencN_root` 与 `clk_rkvencN_core`。选源位、分频位与门控位见[电源域与时钟的硬件事实](../../platform/power-clock/platform.md)的"编码核的时钟"一节。
- 本模块的目标分频：`hclk_rkvencN_root` 取 `clk_200m_src`（198 MHz），`aclk_rkvencN_root` 取 GPLL ÷3（396 MHz），`clk_rkvencN_core` 取 GPLL ÷2（594 MHz）。三个频率都不高于上表的上限。
- 核 1 的两个链接门控（`GATE_CON(48)` bit2、bit3）挂在核 0 的 `hclk_rkvenc0`、`aclk_rkvenc0` 下，核 0 的时钟打开之后才能切换核 1。
- `GATE_CON(47)` 的 bit2、bit3 两份时钟驱动都没有定义，本模块不写这两位。

## 复位

- 复位线在 `SOFTRST_CON(47)`（核 0）与 `(48)`（核 1）的 bit2～6，位为 1 表示复位保持。设备树为两核只列 `video_a`、`video_h`、`video_core` 三根（bit4～6），BIU 的两根没有列。位表见[电源域与时钟的硬件事实](../../platform/power-clock/platform.md)的"编码核的复位位"一节。
- 编码核另有寄存器里的软复位：`0x014` 写 1 启动安全清零、写 2 再写 0 完成，等待 `0x02C` 的完成位；`0x024`、`0x028` 是中断屏蔽与清除 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2427-2450]`。这些偏移属于内核自管的寄存器，不写进可写区段，见[编码寄存器库的设计](../h264-regs/design.md)。
- 两核的节点带 `rockchip,skip-pmu-idle-request`，厂商驱动在这种情况下不发 PMU 的总线空闲请求 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.h:823-829]`。

## 上电与下电的写值

PMU 与 CRU 的写协议相同：高 16 位是低 16 位的逐位写使能，整字直写 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:169-186]`。下表是两核的表用到的全部写值，每一笔只覆盖本核的位。

| 写值 | 用在 | 依据 |
|---|---|---|
| `GATE_CON(47)` ← `0x00730073` | 核 0 上电第 1 步、下电第 3 步：关闭五个门控 | 门控位 bit0、1、4、5、6 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1728-1740]` |
| `GATE_CON(47)` ← `0x00330000` | 核 0 上电第 3 步：打开切换期间的四个门控 | `PD_VENC0` 的时钟表是 `HCLK_RKVENC0`、`ACLK_RKVENC0`，Linux 连同父时钟一并打开 `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:929-938][参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:647-695]` |
| `GATE_CON(47)` ← `0x00400000` | 核 0 上电第 9 步：打开核心时钟 | bit6 `clk_rkvenc0_core` `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1738-1740]` |
| `GATE_CON(48)` ← `0x007F007F` | 核 1 上电第 1 步、下电第 3 步：关闭七个门控 | 门控位 bit0～6 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1722-1743、:2342-2345]` |
| `GATE_CON(48)` ← `0x003F0000` | 核 1 上电第 3 步：打开切换期间的六个门控 | `PD_VENC1` 的时钟表是 `HCLK_RKVENC1`、`HCLK_RKVENC0`、`ACLK_RKVENC0`、`ACLK_RKVENC1`，连父时钟与两个链接门控共六位 `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:940-951]` |
| `GATE_CON(48)` ← `0x00400000` | 核 1 上电第 9 步：打开核心时钟 | bit6 `clk_rkvenc1_core` `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1741-1743]` |
| `0x14C` ← `0x00400000`、`0x00400040` | 核 0 上电第 5 步、下电第 2 步 | `PD_VENC0` 的 `pwr` 位是 bit6，写 1 断电 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1341-1355]` |
| `0x14C` ← `0x00800000`、`0x00800080` | 核 1 上电第 5 步、下电第 2 步 | `PD_VENC1` 的 `pwr` 位是 bit7 |
| `0x1A0` ← `0x00400040` 再 `0x00400000` | 核 0 上电第 6 步：内存复位 | 位号同 `pwr`；先断内存电再上电 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:550-595]` |
| `0x1A0` ← `0x00800080` 再 `0x00800000` | 核 1 上电第 6 步：内存复位 | 位号同 `pwr`，位换 bit7；先断内存电再上电 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:550-595]` |
| `0x10C` ← `0x00100010`、`0x00100000` | 核 0 下电第 1 步请求、上电第 8 步撤销 | 握手位 bit4 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:408-454]` |
| `0x10C` ← `0x00200020`、`0x00200000` | 核 1 下电第 1 步请求、上电第 8 步撤销 | 握手位 bit5 |
| `CLKSEL_CON(102)` ← `0xFFFF0208` | 核 0 上电第 2 步：选源与分频 | 字段见[电源域与时钟的硬件事实](../../platform/power-clock/platform.md)的"编码核的时钟"一节；取值按字段位置推出 `[推断]` |
| `CLKSEL_CON(104)` ← `0xFFFF0208` | 核 1 上电第 2 步 | 与核 0 同一字段布局，寄存器换 `(104)`；取值按字段位置推出 `[推断]` |
| `SOFTRST_CON(47)` ← `0x00700070`、`0x00700000` | 核 0 的 CRU 复位：拉住与撤销 | 三根复位线 bit4～6 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:486-497]` |
| `SOFTRST_CON(48)` ← `0x00700070`、`0x00700000` | 核 1 的 CRU 复位 | 三根复位线 bit4～6 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:495-497]` |

- 内存复位只在 `0x1F8` 的对应位为 0（内存仍上电）时执行，与 Linux 的同一判据 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:597-628]`。
- 上电的等待与超时：内存电源链、内存断电、内存上电、上电完成、空闲请求的应答与撤出各 10 ms，内存复位前的延时 20 µs；与 Linux 相同 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:408-454、:550-635]`。

## 访问规则

> 警告：读写编码核的寄存器之前，先确认它的电源域已上电、总线已撤出空闲、门控已打开、复位线已撤销。否则总线不应答，整机停止响应。开发板没有看门狗，只能手动断电恢复。

- 上电表完成之后重读快照，`RkgVidVencCanAccess0`（核 1 为 `RkgVidVencCanAccess1`）逐项判定：`0x290` 的 repair 位为 1、`0x120` 的握手位为 0、门控位为 0、复位位为 0；核 1 另要核 0 的四个门控打开。判定的输入与失败回报见[编码单元（内核）的设计](design.md)。
- 仅读厂商驱动在同一状态下读过的寄存器。编码核与它的两组 IOMMU 只在"能否访问"判定通过之后访问；启动设备只识别并映射四块窗口，不读写其中的寄存器。
- 编码核的两组 IOMMU 与它的电源域相同：`PD_VENC0` 断电时，编码核 0 的两组与编码核 1 的整块都不可访问。

## 开发板读数

### Windows 运行中

开发板实测，Windows 桌面运行中、GPU 内核驱动已启动、编码核未使用，经 `gpudiag.ps1 rphys` 读取：

| 寄存器 | 读数 | 解读 |
|---|---|---|
| CRU `CLKSEL_CON(102)`、`(104)` | 都是 `0x00008088` | `hclk` = `clk_200m_src`（198 MHz）；`aclk` = CPLL ÷3（500 MHz）；`core` = AUPLL ÷1（786 MHz） |
| CRU `GATE_CON(47)`、`(48)` | 都是 `0x00000000` | 门控位都为 0：时钟都未关闭 |
| CRU `SOFTRST_CON(47)`、`(48)` | 都是 `0x00000000` | 复位都未保持 |

- PMU 的读数：`0x14C` 为 `0x0000FFF8`（`PD_VCODEC` 上电，两核断电）、`0x290` 为 `0xFFFF8003`（两核的 repair 位为 0）、`0x1F8` 为 `0x00FFF800`（两核的内存断电）、`0x118` 与 `0x120` 为 `0x00000FFE`（两核的总线处于空闲）。见[电源域与时钟的硬件事实](../../platform/power-clock/platform.md)的"Windows 运行中"一表。
- 固件把编码核的选源留在 CPLL 与 AUPLL 上。本模块上电时改写成 GPLL 整数分频，理由见[电源域与时钟的设计](../../platform/power-clock/design.md)的编码核一节。

- 开发板实测：两个编码核上电后 `0x000` 的产品号都是 `0x50603312`。编码核 0 的两组 IOMMU `STATUS` 为 `0x00000018`，请求安全清除之后 `0x02C` 恒为 `0x00000000`；编码核 1 上电链完成时组 0 的 `STATUS` 为 `0x00000019`。见[复位的设计](../../platform/reset/design.md)与[电源与时钟的测试](../../platform/power-clock/testing.md)。

### 未查到

- Armbian 厂商内核是否在这块板上打开了编码核、实际频率与中断号：未取回 `clk_summary`、`pm_genpd_summary` 与 `/proc/interrupts` 的输出。
- 双核协调单元的寄存器窗口与作用：厂商设备树的 `rkvenc-ccu` 节点没有地址。
