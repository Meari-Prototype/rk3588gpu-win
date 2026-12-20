# 视频单元的硬件事实

本文件列出 RK3588 各视频单元与图像处理单元的寄存器窗口、中断、IOMMU、电源域、时钟与复位，以及访问这些单元时必须遵守的硬件规则。电源域与时钟的寄存器位、上下电的步骤见[电源域与时钟的硬件事实](power-clock/platform.md)；IOMMU 的寄存器见[瑞芯微 IOMMU 第 2 版的硬件事实](../iommu/rk-iommu/platform.md)。

## 依据的来源

下表的参考源码位于仓库旁的外置参考目录（`ext-src/`，只读，不随本仓库分发）。本目录各文件的 `[参考: …]` 按下表的相对路径书写。

| 简称 | 内容 | 本地路径 | 版本 | 许可证 |
|---|---|---|---|---|
| 主线源码 | Linux 主线的 RK3588 设备树、`rkvdec` 与 `hantro` 驱动、`rockchip-iommu.c`、`vsi-iommu.c`、电源域与时钟驱动 | `ext-src/linux-mainline-video/` | Linux 7.4-rc1 | GPL-2.0，仅阅读 |
| 厂商内核 | 瑞芯微内核的 MPP 服务驱动 `drivers/video/rockchip/mpp/`、RGA3、IEP、IOMMU、设备树 `rk3588s.dtsi` | `ext-src/rockchip-kernel-6.1-mpp/` | `develop-6.1` 分支，内核 6.1.172 | MPP 驱动为 `GPL-2.0+ OR MIT` |
| MPP 用户态 | 瑞芯微 MPP 的解析器与寄存器生成 | `ext-src/rockchip-mpp/` | `develop` 分支 | 逐文件不同，见[硬件视频解码与编码](../../external/rk3588-video/README.md) |

- 主线源码与厂商内核是稀疏克隆，只含上表列出的目录与文件。
- 两份设备树不一致时，以开发板上运行的厂商内核读数为准；读数也没有时写"未确认"。

## 地址与中断的写法

- 寄存器窗口写物理基址与长度。长度取设备树 `reg` 的第二项。
- 中断写 GIC SPI 号，括号里写 ACPI 用的 GSIV 号：GSIV = SPI + 32。GPU 节点的四路中断按同一规则写进测试 ACPI 表，例如 GPU 的 job 中断是 SPI 92、GSIV 124 `[参考: linux/dts/rk3588-base.dtsi:459-461][参考: acpi/gpu0-ssdt.asl:56-59]`。
- 设备树中的中断全部是电平触发、高有效（`IRQ_TYPE_LEVEL_HIGH`）。

## 寄存器窗口、中断与 IOMMU

| 单元 | 硬件 | 寄存器窗口 | 中断 SPI（GSIV） | IOMMU | IOMMU 中断 SPI（GSIV） | 依据 |
|---|---|---|---|---|---|---|
| vdec0 | VDPU381 解码核 0 | `0xFDC38000` 长 `0x800`：link 段 `+0x000`（`0x100`）、function 段 `+0x100`、cache 段 `+0x600`（`0x100`）、IOMMU `+0x700` | 95（127） | 瑞芯微 IOMMU 第 2 版，两组：`0xFDC38700`、`0xFDC38740`，各 `0x40` | 96（128） | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1400-1430][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5043-5095]` |
| vdec1 | VDPU381 解码核 1 | `0xFDC48000` 长 `0x800`：link 段 `+0x000`（`0x100`）、function 段 `+0x100`、IOMMU `+0x700`（各段与 vdec0 同布局；厂商设备树的 function 段长 `0x400`，没有单独的 cache 段） | 97（129） | 两组：`0xFDC48700`、`0xFDC48740`，各 `0x40` | 98（130） | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5097-5149]` |
| CCU | 两个 VDPU381 核的协调单元 | `0xFDC30000` 长 `0x100` | 无 | 无 | — | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5026-5041]` |
| av1d | VDPU981，AV1 解码 | `0xFDC70000` 长 `0x800`；厂商设备树另有 cache `0xFDC80000`、afbc `0xFDC90000`，各 `0x400` | 108（140）；厂商设备树另有 107（139）、106（138） | Verisilicon IOMMU 1.2，`0xFDCA0000` 长 `0x600` | 109（141） | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1464-1486][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5151-5183]` |
| vpu121 | VDPU121 解码（MPEG-1/2、MPEG-4 Part 2、VP8）与 VEPU2 编码共用一块 | 主线：`0xFDB50000` 长 `0x800`；厂商：编码 `0xFDB50000`、解码 `0xFDB50400`，各 `0x400` | 解码 119（151）；厂商设备树的编码 120（152） | 瑞芯微 IOMMU 第 2 版，`0xFDB50800` 长 `0x40` | 118（150） | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1244-1263][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4578-4632]` |
| avsd | AVS+ 解码 | `0xFDB51000` 长 `0x200` | 119（151），与 VDPU121 共用 | 与 VDPU121 共用 `0xFDB50800` | — | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4634-4655]` |
| jpegd | 瑞芯微 JPEG 解码 | `0xFDB90000` 长 `0x400` | 129（161） | 瑞芯微 IOMMU 第 2 版，`0xFDB90480` 长 `0x40` | 130（162） | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4715-4745]` |
| rkvenc0、rkvenc1 | VEPU580 编码核，H.264 与 HEVC | `0xFDBD0000`、`0xFDBE0000`，各 `0x6000` | 101（133）、104（136） | 瑞芯微 IOMMU 第 2 版，各两组：`0xFDBDF000`、`0xFDBDF040`；`0xFDBEF000`、`0xFDBEF040` | 99 与 100（131 与 132）；102 与 103（134 与 135） | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4990]` |
| jpege0～jpege3 | VEPU121，四个 JPEG 编码核 | `0xFDBA0000` 起，每个间隔 `0x4000`；主线长 `0x800`，厂商长 `0x400`；清缓存寄存器在窗口 `+0xC10`（两份参考的 `reg` 之外） | 122、124、126、128（154、156、158、160） | 瑞芯微 IOMMU 第 2 版，各在窗口 `+0x800`，长 `0x40` | 121、123、125、127（153、155、157、159） | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1320-1398][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4747-4881][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:79]` |
| rga2 | RGA2 二维加速 | `0xFDB80000`；主线长 `0x180`，厂商长 `0x1000` | 116（148） | 设备树没有 IOMMU 节点 | — | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1309-1318][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4704-4714]` |
| rga3_core0、rga3_core1 | RGA3 二维加速 | `0xFDB60000`、`0xFDB70000`；主线长 `0x200`，厂商长 `0x1000` | 114（146）、115（147） | 瑞芯微 IOMMU 第 2 版，`0xFDB60F00`、`0xFDB70F00`，长 `0x100` | 与所属单元共用 | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1265-1307][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4656-4703]` |
| iep | IEP2，去隔行与图像增强 | `0xFDBB0000` 长 `0x500`；测试 ACPI 表给一块 `0x1000`（盖住单元、性能计数与 IOMMU） | 117（149）；同时是单元与它的 IOMMU 的中断，测试 ACPI 表只登记一路 | 瑞芯微 IOMMU 第 2 版，`0xFDBB0800` 长 `0x100` | 与 iep 共用 | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4914]` |

- vdec0 的 function 段在主线设备树中长 `0x500`，在厂商设备树中长 `0x400`（名为 `regs`）。两者的起点都是 `0xFDC38100`。
- 主线设备树没有 VEPU580、JPEG 解码、IEP2 与 AVS+ 的节点。这几行仅有厂商设备树一个来源。
- 测试 ACPI 表给 VDPU121 与 rkjpegd 各一块窗口：VDPU121 取 `0xFDB50000` 长 `0x1000`，盖住 VEPU2 编码段、解码段 `+0x400`、IOMMU `+0x800` 与清缓存寄存器 `+0xC10`；rkjpegd 取 `0xFDB90000` 长 `0x500`，盖住寄存器 `+0x000`～`+0x0A4` 与 IOMMU `+0x480`～`+0x4BF`（设备树 `jpegd` 的 `reg` 只有 `0x400`，IOMMU 落在它之外）。四路中断按上表：VDPU121 解码 GSIV 151、它的 IOMMU 150，rkjpegd 161、它的 IOMMU 162。驱动只建映射，不访问这两块窗口（[GPU 设备节点的资源与方法](../../install/acpi/gpu-node/reference.md)）。
- 测试 ACPI 表给 VEPU121 一块窗口：`0xFDBA0000` 长 `0x10000`，盖住四个核的寄存器组（核 n 在 `+n×0x4000`，组内 `+0x000`～`+0x2DC`）、IOMMU 组（各在 `+0x800`，长 `0x40`）与清缓存寄存器 `+0xC10`；末端到 IEP 的 `0xFDBB0000` 为止。八路中断按上表：核 0～3 的 GSIV 154、156、158、160，各自 IOMMU 的 153、155、157、159。驱动只建一块映射，不访问窗口（同一份[GPU 设备节点的资源与方法](../../install/acpi/gpu-node/reference.md)）。
- 测试 ACPI 表给 RGA3 核 0 一块窗口：`0xFDB60000` 长 `0x1000`，盖住核 0 的单元与它内部 `+0xF00` 的 IOMMU（长 `0x100`）。核 0 的中断按上表 GSIV 146（SPI 114）；厂商设备树的 `rga3_core0` 与 `rga3_0_mmu` 用同一个中断号，本表只登记一路，这一路同时是单元与它的 IOMMU 的中断（开发板实测 Armbian 的中断表把 GSIV 146 同时列给 `fdb60f00.iommu` 与 `rga3`）。驱动只建一块映射，不访问窗口（同一份[GPU 设备节点的资源与方法](../../install/acpi/gpu-node/reference.md)）。
- 测试 ACPI 表给 RGA3 核 1 一块窗口：`0xFDB70000` 长 `0x1000`，盖住核 1 的单元与它内部 `+0xF00` 的 IOMMU（长 `0x100`）。核 1 的中断按上表 GSIV 147（SPI 115），`rga3_core1` 与 `rga3_1_mmu` 共用这一路（开发板实测 `fdb70f00.iommu, rga3`）。驱动只建一块映射，不访问窗口（同一份[GPU 设备节点的资源与方法](../../install/acpi/gpu-node/reference.md)）。
- 测试 ACPI 表给 IEP2 一块窗口：`0xFDBB0000` 长 `0x1000`，盖住单元（设备树 `reg` 长 `0x500`）、性能计数 `0x600`～`0x61C` 与 `+0x800` 的 IOMMU（长 `0x100`；手册的寄存器到 `0x828`）。一路中断按上表 GSIV 149（SPI 117）：设备树的 `iep` 与 `iep_mmu` 用同一个中断号，本表只登记一路，这一路同时是单元与它的 IOMMU 的中断（开发板实测 Armbian 的中断表把 GSIV 149 同时列给 `fdbb0800.iommu` 与 `fdbb0000.iep`）。驱动只建一块映射，不访问窗口（同一份[GPU 设备节点的资源与方法](../../install/acpi/gpu-node/reference.md)）。
- 厂商设备树的 vdec0、vdec1、CCU、编码核与 IOMMU 节点状态为 `disabled`，由板级设备树打开。开发板上运行的 Armbian 厂商内核打开了它们，见下一节的读数。

## 电源域、时钟与复位

时钟名与复位名是设备树的写法。复位线在 CRU 的 `SOFTRST_CON(n)` 中，写 1 表示复位，地址公式见[电源域与时钟的硬件事实](power-clock/platform.md#CRU)。

| 单元 | 电源域 | 时钟与设备树频率 | 复位线（`SOFTRST_CON` 的寄存器号与位） | 依据 |
|---|---|---|---|---|
| vdec0 | `PD_RKVDEC0`。它有两个父域：`PD_VCODEC` 与 `PD_VDPU` | `ACLK_RKVDEC0` 800 MHz、`HCLK_RKVDEC0`、`CLK_RKVDEC0_CA` 600 MHz、`CLK_RKVDEC0_CORE` 600 MHz、`CLK_RKVDEC0_HEVC_CA` 1000 MHz | 40：bit3 `H_RKVDEC0`、bit4 `A_RKVDEC0`、bit5 `H_RKVDEC0_BIU`、bit6 `A_RKVDEC0_BIU`、bit7 `RKVDEC0_CA`、bit8 `RKVDEC0_HEVC_CA`、bit9 `RKVDEC0_CORE` | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1406-1418][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:420-428]` |
| vdec1 | `PD_RKVDEC1`，父域与 vdec0 相同 | 与 vdec0 相同，编号为 1 | 41：bit2～bit8，顺序与 vdec0 的 bit3～bit9 相同 | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:430-437]` |
| CCU | `PD_RKVDEC0` | `ACLK_RKVDEC_CCU` 600 MHz | 40：bit2 `A_RKVDEC_CCU` | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5026-5041][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:421]` |
| av1d | `PD_AV1`，父域 `PD_VDPU` | `ACLK_AV1` 400 MHz、`PCLK_AV1` 400 MHz | 68：bit1 `A_AV1_BIU`、bit2 `A_AV1`、bit4 `P_AV1_BIU`、bit5 `P_AV1` | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1464-1476][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:660-663]` |
| vpu121、avsd | `PD_VDPU` | `ACLK_VPU`（设备树写 594 MHz；父链 `aclk_vdpu_low_root` 无分频，只到 `clk_400m_src` 396 MHz，开发板实测）、`HCLK_VPU`（198 MHz） | 44：bit8 `A_VPU`、bit9 `H_VPU` | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4600-4621][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:461-462][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1680-1682、:2346]` |
| jpegd | `PD_VDPU` | `ACLK_JPEG_DECODER`（设备树写 600 MHz；父链 `aclk_jpeg_decoder_pre` ← `aclk_jpeg_decoder_root`，选源 `CLKSEL_CON(99)` 的 `[6:5]` 写 0、分频 `[4:0]` 写 1，即 GPLL ÷2 = 594 MHz，开发板 Armbian 实测同值）、`HCLK_JPEG_DECODER`（198 MHz） | 45：bit2 `A_JPEG_DECODER`、bit3 `H_JPEG_DECODER` | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4715-4734][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:473-474][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1686-1688、:2358]` |
| jpege0～jpege3 | `PD_VDPU` | `ACLK_JPEG_ENCODER0`～`3`（设备树写 594 MHz；父时钟 `aclk_vdpu_low_pre` → `aclk_vdpu_low_root` 由公共段选 `clk_400m_src`，Armbian 实测 396 MHz）、`HCLK_JPEG_ENCODER0`～`3`（198 MHz） | 44：bit10～bit15（编码核 0～2 的 A、H）；45：bit0、bit1（编码核 3 的 A、H） | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1694-1701、:2350-2357][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:463-472]` |
| rkvenc0 | `PD_VENC0`，父域 `PD_VCODEC` | `ACLK_RKVENC0` 500 MHz、`HCLK_RKVENC0`、`CLK_RKVENC0_CORE` 800 MHz | 47：bit4 `H_RKVENC0`、bit5 `A_RKVENC0`、bit6 `RKVENC0_CORE` | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4931][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:488-490]` |
| rkvenc1 | `PD_VENC1`，父域 `PD_VENC0` | 与 rkvenc0 相同，编号为 1 | 48：bit4～bit6 | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:495-497]` |
| rga2 | `PD_VDPU` | `ACLK_RGA2`、`HCLK_RGA2`、`CLK_RGA2_CORE` | 45：bit7 `H_RGA2`、bit8 `A_RGA2`、bit9 `RGA2_CORE` | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:478-480]` |
| rga3_core0 | `PD_RGA30`，父域 `PD_VDPU` | `ACLK_RGA3_0`、`HCLK_RGA3_0`、`CLK_RGA3_0_CORE`（设备树不写频率；固件留 CPLL ÷2 = 750 MHz，本驱动取 GPLL ÷2 = 594 MHz，两个 `hclk`/`aclk` 挂公共段的 VDPU 根时钟） | 45：bit10～bit12 | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:481-483]` |
| rga3_core1 | `PD_RGA31`，没有父域 | `ACLK_RGA3_1`、`HCLK_RGA3_1`、`CLK_RGA3_1_CORE`（设备树不写频率；固件留 `aclk` 与 `core` CPLL ÷2 = 750 MHz、`hclk` 198 MHz，本驱动取 GPLL ÷2 = 594 MHz 与 `clk_200m_src` 198 MHz） | 76：bit4～bit6 | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:734-736]` |
| iep | `PD_VDPU` | `ACLK_IEP2P0` 594 MHz、`HCLK_IEP2P0`、`CLK_IEP2P0_CORE` | 45：bit4 `H_IEP2P0`、bit5 `A_IEP2P0`、bit6 `IEP2P0_CORE` | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4903][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:475-477]` |

- 电源域的层级：`PD_VCODEC` 下有 `PD_RKVDEC0`、`PD_RKVDEC1`、`PD_VENC0`，`PD_VENC0` 下有 `PD_VENC1`；`PD_VDPU` 下有 `PD_AV1`、`PD_RKVDEC0`、`PD_RKVDEC1`、`PD_RGA30` `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:904-1019]`。
- `PD_RKVDEC0` 与 `PD_RKVDEC1` 在设备树中出现两次，分别挂在 `PD_VCODEC` 与 `PD_VDPU` 下。Linux 驱动把它们登记为有两个父域的域，两个父域都打开之后才能打开它们 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:819-821]`。厂商设备树的写法相同 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:3884-4004]`。
- 设备树的频率是上限。开发板上 Armbian 厂商内核的实际频率：`aclk_rkvdec0` 786 MHz（AUPLL），`clk_rkvdec0_core` 与 `clk_rkvdec0_ca` 594 MHz，`clk_rkvdec0_hevc_ca` 1000 MHz，`hclk_rkvdec0` 198 MHz，`aclk_vdpu_root` 750 MHz（开发板实测，`/sys/kernel/debug/clk/clk_summary`）。
- 主线 `rkvdec` 驱动不使用复位线，仅打开时钟与电源域 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1791-1810]`。厂商 MPP 驱动在任务出错时经复位线复位解码核。

## 片上 SRAM

| 用途 | 地址与长度 | 依据 |
|---|---|---|
| vdec0 的行缓冲 | `0xFF001000` 起 `0x78000` | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:8021-8034][参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:3547-3562]` |
| vdec1 的行缓冲 | `0xFF079000` 起 `0x77000` | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:8021-8034][参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:3547-3562]` |

- 厂商驱动把 SRAM 经 IOMMU 映射到固定地址：vdec0 在 `0xFFF00000`、vdec1 在 `0xFFE00000`，各 1 MiB；并在 `rockchip,rcb-info` 中列出用 SRAM 的 10 个寄存器号与大小 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5070-5077]`。
- 开发板实测（Armbian 厂商内核）：两个核的 `sram_start`、`sram_size` 与 `rcb_iova` 与上表相同——vdec0 `0xff001000` / `491520` / `0xfff00000`，vdec1 `0xff079000` / `487424` / `0xffe00000`；另报 `rcb_size 1048576`、`min_width 512` 与十项的寄存器号、大小。
- 开发板运行时设备树的 `sram@ff001000` 与两个子节点与厂商设备树同值。
- SPI 固件的 BL31 是 Rockchip v1.56（`--open-tfa false`），据 EDK II 启动。这一段 SRAM 在 `0xF0000000` 以上的设备区里，固件不使用它。

## 两份设备树的差异与结论

| 项 | 主线 | 厂商 | 结论 |
|---|---|---|---|
| vdec1 基址 | `0xFDC40000` `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1432-1462]` | `0xFDC48000` | 采用 `0xFDC48000`。开发板实测：Armbian 厂商内核的 `/proc/iomem` 有 `fdc48700-fdc4873f` 与 `fdc48740-fdc4877f` 两段 IOMMU |
| av1d 的窗口与中断 | 一块窗口、一路中断 | 三块窗口、三路中断 | 解码只用第一块与第一路；另两块未确认用途 |
| vpu121 | 一块 `0x800` 窗口，仅解码 | 编码与解码各 `0x400`，另有 AVS+ | 寄存器地址相同；VEPU2 编码与 AVS+ 在 Windows 下没有标准接口 |
| CCU | 没有节点 | `0xFDC30000` | 单核解码不需要 CCU：主线驱动不使用它 |

## 访问规则

> 警告：读写视频单元的寄存器之前，先确认它的电源域已上电、总线已撤出空闲、它的时钟门控已打开、复位线已撤销。否则总线不应答，整机停止响应。开发板没有看门狗，只能手动断电恢复。

- 开发板实测：显示侧遇到过同类情况。HDMI 控制器的电源域与时钟都已打开，读视频段配置寄存器 `0x804` 时整机停止响应。因此，满足上一条仍不足以保证安全。
- 仅读 Linux 驱动在同一状态下读过的寄存器。本项目对每个视频单元列出允许读的寄存器与依据，列表写在该单元的模块文档中。
- AV1 解码器与它的 VSI IOMMU 在 `PD_AV1` 断电时不可访问。访问前的判定与 vdec0 相同，判定项见[电源域与时钟的设计](power-clock/design.md)的 AV1 一节；`PD_AV1` 的切换依赖两个 VDPU 根时钟（`aclk_vdpu_root`、`hclk_vdpu_root`）：AV1 的两根链接门控挂在它们下面，AV1 因此只能在 vdec0 的上电链完成之后访问。
- PMU 与 CRU 在常开域，任何时候都可以读写，GPU 内核驱动已映射这两块，见[上电与时钟](../../kmd/hw-access/power-clock/README.md)（`KMD-HW-PWR`）。
- QoS 寄存器（vdec0 在 `0xFDF62000`）属于各自的电源域，电源域关着时不能读 `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:2063-2066]`。

## 术语

| 术语 | 定义 |
|---|---|
| GSIV | ACPI 的全局系统中断号。RK3588 上等于 GIC SPI 号加 32 |
| 电源域 | PMU 可单独上电、断电的一组电路；断电时其中单元的寄存器不能访问 |
| 总线空闲握手 | 断电前请求电源域的总线接口停止接收访问，上电后撤销请求；PMU 用应答位与空闲位报告进度 |
| 链接门控 | CRU 中的一种门控。打开它之前，它所链接的根时钟必须已打开 |

其余术语见[视频编解码](../README.md#术语)。
