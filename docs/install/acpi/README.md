---
id: INS-ACPI
title: ACPI 表
paths: []
---
# ACPI 表

本项目 ACPI 表在 `\_SB` 下声明四个设备：GPU 设备 `\_SB.GPU0`、HDMI 接收控制器设备 `\_SB.HRX0`、USB-C 端口控制器 `\_SB.USBC`（子设备 `CON0` 是连接器）与 M.2 B 键槽控制线节点 `\_SB.WWS0`，另在 `\_TZ` 下声明 GPU 温控区 `\_TZ.TZG0`，由 Windows 开机加载。本目录说明表的加载、节点与驱动的对应关系、寄存器窗口与中断资源，以及 M.2 B 键槽的控制线和 GPU 温控区。

## 开机时表从哪里加载

1. 电脑上把 `acpi/gpu0-ssdt.asl` 编成 `ACPITABL.DAT`（`tools/build-ssdt.ps1`）。
2. 生成驱动包时把它拷到包根（`tools/build.ps1`）。
3. 板上由安装脚本拷到 `System32\`（`tools/install-gpu.ps1`）。
4. Windows 下一次开机加载表，四个设备与 GPU 温控区随之出现；带音频节点的表另含四个音频设备。

- 表不替换固件的 DSDT，仅在 `\_SB` 下新增 `GPU0`、`HRX0`、`USBC` 与 `WWS0` 四个设备（`USBC` 下另有子设备 `CON0`），并在 ACPI 预定义作用域 `\_TZ` 下新增温控区 `TZG0`。固件的温控区 `TZ00` 在 `\_SB` 下，两区共用温度传感器 `\_SB.TADC`。
- 换表与已有另一张表时的停止行为见 [GPU 设备节点](gpu-node/README.md) 与 [首次安装](../setup/first-install/README.md)。
- 放表与装驱动可以在同一次运行里做完。设备要重启后才出现，那次只把包装进驱动库。

## 节点对应到驱动

表里有四个设备：`\_SB.GPU0`、`\_SB.HRX0`、`\_SB.USBC` 与 `\_SB.WWS0`。`GPU0` 的硬件 ID 是 `ACPI\RKCP3005`，实例 ID 是 `ACPI\RKCP3005\0`，由 GPU 内核驱动绑定（`driver/rk3588gpu.inf`，ID 见 `Gpu_Device` 节）。

- 节点交给驱动的资源是二十三块寄存器窗口与三十一路中断：GPU 寄存器、六块显示窗口、vdec0 窗口、AV1 的两块窗口、编码核 0/1 的四块窗口、vdec1、VDPU121、rkjpegd 与 VEPU121 的窗口、DP0（USB-C 口的 DisplayPort 输出控制器）的窗口、VOP2 的 IOMMU（设备树 `vop_mmu`）的寄存器窗口、RGA3 两个核的窗口，以及 IEP2 的窗口。逐项值与驱动怎么用见 [GPU 设备节点](gpu-node/README.md)；视频窗口的识别见 [视频资源并入 GPU 节点](merge-video/README.md)。
- 显示控制器节点 `\_SB.DSP0`（`ACPI\RKCP3006\1`）已删除，它的四个寄存器窗口并进 `GPU0`。并入显示资源那一步的表：`GPU0` 的寄存器窗口里有六块是显示窗口（共八块寄存器窗口与六路中断）；现行表二十三块与三十一路，见 [GPU 设备节点](gpu-node/reference.md#资源)。经过见 [显示资源并入 GPU 节点](merge-display/README.md)。
- 第 4 路中断 GSIV 188 归显示侧使用（`driver/device.c` 的 `GpuParseResources`，显示侧在 `driver/dispout_core.c`）。
- `HRX0` 是 HDMI 接收控制器设备，硬件 ID `ACPI\RKCP3008`，实例 ID `ACPI\RKCP3008\0`，由 HDMI 输入采集驱动绑定（`hdmirx/rk3588hdmirx.inf`，安装类 Camera）。它的 `_CRS` 给一块接收控制器寄存器窗口（`0xFDEE0000`，长 `0x6000`）、一路 `dma` 中断（GSIV 211）与一路 5V 检测的 GPIO 中断（`\_SB.GPI2` 第 15 脚）。节点内容逐项见 [采集控制器设计](../../hdmi-rx/capture/controller/design.md) 的"HRX-CAP-CTRL-ACPI ACPI 节点"一节。
- `\_SB.USBC` 的硬件 ID 是 `ACPI\RKCP3007`，由连接器驱动 `rk3588usbc.sys` 绑定；它下面的 `CON0` 没有硬件 ID，由系统的 UcmTcpciCx 建连接器。资源与能力表见 [连接器驱动的设计 › ACPI 节点](../../usbc-dp/typec/connector/design.md#ACPI%20节点)。
- `\_SB.WWS0` 的硬件 ID 是 `PNP0C02`（`_UID` 9），由系统自带的空驱动接管，设备管理器显示为"主板资源"。它没有 `_CRS`，只有一个 `_INI`：开机时按电源、射频、复位的次序把 M.2 B 键槽的三根控制线设为输出高。写法、写掩码与时序见 [M.2 B 键槽的控制线](wwan-slot/README.md)。

## 新旧两份表

- 现行表（新表）：`GPU0` 有二十三块内存窗口。前七块是 GPU 寄存器与显示窗口，驱动用资源映射这些窗口（`driver/device.c` 的 `GpuParseResources`）；第 8～18 块是视频窗口：第 8 块 vdec0、第 9、10 块 AV1 的两块、第 11～14 块编码核 0/1 的四块、第 15 块 vdec1、第 16 块 VDPU121、第 17 块 rkjpegd、第 18 块 VEPU121，驱动按基址识别；第 19 块是 DP0 的窗口 `0xFDE50000`（长 `0x4000`），驱动按基址与长度认它并交给显示目标 2，视频窗口的识别把它视为已知块；第 20 块是 VOP2 的 IOMMU（设备树 `vop_mmu`）的寄存器窗口 `0xFDD97E00`（长 `0x200`，两组在 `+0x000` 与 `+0x100`），驱动按基址与长度认它；映射之后经这一块在接管时打开两组分页、停机交回时按确认结果关闭，接管与交回各读一次两组寄存器写一行 `vopmmu:` 探测日志；缺块或长度不足时按固定地址自映射，视频窗口的识别把它视为已知块；第 21、22 块是 RGA3 两个核的窗口 `0xFDB60000`、`0xFDB70000`（各长 `0x1000`，块内 `+0xF00` 是该核的 IOMMU），驱动按基址识别；第 23 块是最后并入的 IEP2 窗口 `0xFDBB0000`/`0x1000`，盖住单元、性能计数 `0x600`～`0x61C` 与 `+0x800` 的 IOMMU。表只有六块内存时没有 Gamma 窗口，Gamma 按固定地址 `0xFDD95000` 自映射；没有第 8 块时驱动不做视频识别。
- 旧表：只有一个 `GPU0` 与一块 GPU 寄存器窗口，没有显示窗口，也没有 `HRX0` 与 `USBC`。驱动按固定地址自映射，行为与新表之前相同。
- 表改一次，要开机一次才生效。

## HDMI 音频的两个 I2S 节点

`acpi/gpu0-ssdt.asl` 里有一对可选节点，包在 `#ifdef RKG_SSDT_AUDIO` 段内：`\_SB.I2H0`（`ACPI\RKCP3003`、`_UID` 5、I2S5，寄存器窗口 `0xFDDF0000`，GSIV 217）与 `\_SB.I2H1`（`_UID` 6、I2S6，窗口 `0xFDDF4000`，GSIV 218）。它们给社区的 `rk3xi2sbus` 与 `csaudiork3x` 用：`_DSD` 指 `\_SB.DMA2` 的发送通道，`_DEP` 依赖 `\_SB.DMA2`（方法式，固件没有该设备时返回空包），`_INI` 写 `CLKSEL_CON140`～`CON142`（第二个口写 `CON144`～`CON146`）把 MCLK 设成 12.288 MHz。逐项值见 [HDMI 音频的设计 › ACPI 节点的放置](../../display/audio/design.md#ACPI%20节点的放置)。

同一 `#ifdef` 段内还有 HDMI 接收一侧的音频输入设备 `\_SB.HRXA`（`ACPI\RKCP3009`、`_UID` 0、I2S7，寄存器窗口 `0xFDDF8000`，GSIV 219），给本项目的输入音频驱动 `rk3588hdmirxaud.sys` 用：`_DSD` 的 `"rockchip,dma"` 指 `\_SB.DMA2`、`"rockchip,rx"` 是 DMAC2 的外设请求号 21，`_DEP` 依赖 `\_SB.DMA2`（方法式，同两个 `I2H` 节点）——驱动的启动路径要打开 `\DosDevices\DMA2`，需要 `pl330dma` 先启动。它没有 `_INI`：I2S7 是从设备，位时钟与帧时钟由接收控制器给出，时钟门控与复位由驱动在确认 `PD_VO1` 已上电、`HCLK_VO1` 已开之后自己写。逐项值见 [输入音频的设计 › HRXA 节点](../../hdmi-rx/capture/audio/design.md#HRXA%20节点)。

- 构建产物：`tools/build-ssdt.ps1` 每次编两张正常表。缺省的 `ACPITABL.DAT` 为 2208 字节，不含音频节点；带 `RKG_SSDT_AUDIO` 的 `ACPITABL-audio.DAT` 为 3530 字节，包含四个音频设备（两个 HDMI I2S 节点、一个 DP `SPDIF_TX2` 节点与 `HRXA`）。脚本核对两表共有的四个设备块和 GPU 温控区逐字相同；音频表有七份 `_CRS`、五份 `_STA`、四份 `_INI`（`WWS0` 与三个输出音频节点）、五份 `_DEP`（四个音频设备与 `TZG0`，都是方法）及十二个 `OperationRegion`。
- `_DEP` 的写法：四个音频节点与温控区 `TZG0` 都用方法式 `_DEP`——`CondRefOf` 成立时返回只含该设备的包，否则返回空包；空包的长度用变量给出，避开 iasl 对空包长度写法的备注。微软温控设计指南的示例就是 `_DEP` 方法返回 `Package () { \_SB.TSEN }` [参考: ext-src/ms-learn/thermal-design-guide.html:1078]，本表的 `TZG0` 已按这一写法随驱动包上板。写成 `Name (_DEP, Package () { \_SB.DMA2 })` 时这个名字在表载入时就要解析，固件没有 `DMA2` 时整表能否载入没有参考；方法式只在条件成立的分支里解析它，固件没有该设备时表照常载入。
- 包内名称：`tools/build.ps1` 把带音频节点的表放成包根 `ACPITABL.DAT`，把不带音频节点的表放成 `ACPITABL-no-audio.DAT`。两张表都写入包的 `SHA256SUMS`，`build-info.txt` 分别记录两张表的 SHA-256。
- 缺省安装：`tools/install-gpu.ps1` 与 `tools/install-resident.ps1` 都安装包根 `ACPITABL.DAT`，即带音频节点的 3530 字节表。目标文件名始终是 `System32\ACPITABL.DAT`。
- 回退开关：两个安装脚本都接受 `-NoAudioNodes`，给出时改选包根 `ACPITABL-no-audio.DAT`。已装的表与选中的表相同时不动；不同时仍按现有规则备份后停止，或在 `-SsdtReplace` 下备份后替换并要求重启。常驻安装会把该开关传给执行换表的 `install-gpu.ps1`。
- 缺省选择音频表的依据：整机复位由 GPU 内核驱动读取只写寄存器 `AUDIO_INTERFACE_CONTROL0`（`0x82C`）引起。现行驱动仅读取其余 12 项音频寄存器，不读 `0x82C`，也不读禁止访问的 `0x040`。原因定位与读取清单见 [HDMI 音频 › 新表下启用 GPU 设备时的总线错误](../../display/audio/platform.md#新表下启用%20GPU%20设备时的总线错误)。
- 开发板实测：带两个音频节点的表在"GPU 设备停用时开机再启用""带这张表重启""重启 GPU 设备"三种情形下都不复位，三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK，两个 HDMI 口各有一个播放端点。默认安装的冷开机判据见 [HDMI 音频驱动 › 测试](../../display/audio/audio-driver/testing.md#缺省%20ACPI%20表的开发板判据)。
- 固件隐藏：固件 DSDT 已有 `SPD2`、`I2S5`、`I2S6` 名字时，对应节点的 `_STA` 返回 0，自动隐藏测试表中的节点。
- 无法进入 Windows 时的恢复：在 Armbian 运行 `tools/recover.sh remove-ssdt` 把表移走，回到 Windows 后用 `-NoAudioNodes` 安装回退表并重启（见[恢复脚本](../setup/recovery/README.md)）。

## DP 音频的 SPDIF 节点

同一 `#ifdef RKG_SSDT_AUDIO` 段内还有第三个输出音频节点 `\_SB.I2D0`（`ACPI\RKCP3003`、`_UID` 4、`SPDIF_TX2`，寄存器窗口 `0xFDDB0000`，GSIV 227）。它把 USB-C 口 DP0 的声音接到 `SPDIF_TX2`：DP0 的音频输入选 SPDIF（`AUD_CONFIG1` 的 `AUDIO_INF_SELECT` = 1），硬件 ID 沿用 `RKCP3003` 让 `rk3xi2sbus` 枚举子设备，由补丁版 `csaudiork3x` 自动识别 `SPDIF_TX2` 并枚举第三个 HDMI 类播放端点。

| 项 | 取值 | 依据 |
|---|---|---|
| 硬件 ID、`_UID` | `ACPI\RKCP3003`，4 | 沿用 `RKCP3003` 复用 `rk3xi2sbus` 绑定；`_UID` 4 与 `I2H0` 的 5、`I2H1` 的 6 区分 |
| 寄存器窗口 | `0xFDDB0000`，长 `0x1000` | RK3588 `SPDIF_TX2` 寄存器窗口 |
| 中断 | GSIV 227（SPI 195），电平高有效 | `SPDIF_TX2` 中断 |
| `"rockchip,dma"` | `"DMA1"` | `SPDIF_TX2` 接在 DMAC1（`dmas = <&dmac1 6>`） |
| `"rockchip,tx"` | 6（DMAC1 的外设请求号） | 同上节点的 `dmas` |
| `"rockchip,tplg"` | `"hdmi"` | `csaudiork3x` 按拓扑名选播放端点：只有 `"hdmi"` 得到 HDMI 类端点 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/adapter.cpp:460-463]；`hw.h` 的 `"dp"` 常量没有使用者 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.h:81]，写 `"dp"` 得到扬声器端点 |
| `"rockchip,hdmi-port"` | 2 | 第三个口是 DP0 |
| `_DEP` | 有 `\_SB.DMA1` 时为该设备的包，否则为空包 | 驱动的启动路径要打开 `\DosDevices\DMA1`，需要 `pl330dma` 先启动；方法式写法使固件没有该设备时表仍能载入 |

`_INI` 写五笔：前三笔把 `MCLK_SPDIF2_DP0` 设成 24.576 MHz（512 × 48 kHz），后两笔打开 `SPDIF_TX2` 的时钟门、放开它的复位。掩码规则同两个 `I2H` 节点——高 16 位是低 16 位的逐位写使能，掩码以外的位保持原值：

| 寄存器 | 偏移 | 写入值 | 掩码覆盖的位 | 同一寄存器里不在掩码里的位 |
|---|---|---|---|---|
| `CLKSEL_CON122` | `0x4E8` | `0x01F80100` | bit8 源选择（1 = AUPLL）、bit7:3 源分频值 0 | `[1:0]` 属 `mclk_i2s8_8ch_tx_sel` |
| `CLKSEL_CON123` | `0x4EC` | `0x00020040` | 整字：分子 2、分母 64 | 无：这个寄存器是整字的小数分频，没有写使能 |
| `CLKSEL_CON124` | `0x4F0` | `0x00030001` | `[1:0]` MCLK 选择（1 = 小数分频） | bit8 与 `[7:3]` 属 `spdif5_dp1` |
| `GATE_CON57` | `0x8E4` | `0x003C0000` | bit2～5 四个门，写 0 = 开：`hclk_spdif2_dp0`、源、小数分频、MCLK | bit0..1 属 I2S8，bit6..10 属 `SPDIF5_DP1` |
| `SOFTRST_CON57` | `0xAE4` | `0x00440000` | bit2、bit6 两个复位，写 0 = 放开：`SRST_H_SPDIF2_DP0`、`SRST_M_SPDIF2_DP0` | bit1 属 I2S8，bit7/11 属 `SPDIF5_DP1` |

- 时钟换算：786.432 MHz × 2 ÷ 64 = 24.576 MHz（512 × 48 kHz）；`SPDIF_TX2` 内部设分频 `MCD = 3`（÷4）到 128 × fs，供 DPTX0 4 倍过采样。
- `_STA` 有两条判据：`CondRefOf (\_SB.SPD2)` 为真时返回 0，固件以后提供该节点时自动隐藏；读 PMU1（`0xFD8D8000`）`+0x290`（BISR_STATUS4）bit17，为 0（`PD_VO0` 未上电）时返回 0，不让社区驱动启动。`SPDIF_TX2` 在 `PD_VO0` 里，电源域关着时访问它的寄存器会使总线停止响应。两条都不成立时返回 `0x0F`。
- DMA 通道：`"rockchip,dma" = "DMA1"`、`"rockchip,tx" = 6`，与两个 HDMI 输出口及 HDMI 输入音频（均在 DMAC2 上）完全独立，无通道争用，见 [DP 音频的平台事实](../../usbc-dp/output/audio/platform.md#DMA%20通道)。

## GPU 温控区

`\_TZ.TZG0` 把 GPU 列入被动散热设备，与固件 `\_SB.TZ00` 共用封装中心传感器 `\_SB.TADC`。一个传感器可供多个温控区，Windows 经传感器驱动接收越限通知。[参考: ext-src/ms-learn/thermal-design-guide.html:1005、1048-1056]

| 对象 | 值 | 作用 |
|---|---|---|
| `_TZD` | 包内仅 `\_SB.GPU0` | 系统经 `DxgkDdiQueryInterface` 查询 GPU 的散热接口 |
| `_DEP` | 有 `\_SB.TADC` 时为该设备的包，否则为空包 | 等待传感器设备启动；缺少设备时仍允许表加载 |
| `_DSM` | UUID `14d399cd-7a27-4b18-8fb4-7cb7b9f4e500`，功能 0、2 | 存在传感器时，功能 0 返回 `0x05`、功能 2 返回 `"\\_SB.TADC"`；缺少时分别返回 `0x01` 与 `0x00` 缓冲 |
| `_TMP` | 只读 `0xFEC0002C` 的通道 0 码值并换算 | 单位 0.1 K；换算表与整数除法同固件 `TCVT` |
| `_PSV` | `3582`（`0x0DFE`） | 正常表的被动散热触发点 85 °C：85 × 10 + 2732 |
| `_TC1`、`_TC2` | `2`、`3` | 按温度变化和相对触发点的温差调整性能百分比 |
| `_TSP` | `10` | 被动散热期间每 1 s 取样 |

- `TZG0` 在 `#ifdef RKG_SSDT_AUDIO` 之外，缺省表与音频表均含同一温控区。GPU 通道 5 的驱动内部温控与本区独立，选档线程取两者较低的上限。
- 两张表均声明 `External (\_SB.TADC, DeviceObj)`。固件没有该设备时，`_DEP` 为空包，`_DSM` 不报告功能 2；本区没有越限通知，不要求降频。开发板实测 `ACPI\RKCP3004\0` 的传感器驱动为 `rk3588tsadc.inf`，设备已启动。
- 本区内的 `TSRG`、`PTMP` 仅用于只读 TSADC，不在 `_CRS` 重复声明资源，不写寄存器。换算与传感器接法取自固件 `Thermal.asl`。[参考: edk2-rk3588-pr/edk2-rk3588 的分支 rk3588-acpi-thermal：edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Thermal.asl:18-42、136-150]
- 本区不设 `_CRT`、`_HOT`、主动散热对象或 `_TZP`。同一通道的 115 °C 紧急关机由 TZ00 管理；无传感器驱动时，读取 `_TMP` 不能代替越限通知。
- `_TC1`、`_TC2` 取 Microsoft 设计指南的计算例。指南的温度单位说明与计算例不一致；开发板实测按整 K 计算，温度每高出 `_PSV` 1 °C，每秒约降 3%。[参考: ext-src/ms-learn/thermal-design-guide.html:1311-1325]

测试变体仅用于验证降频与恢复。它带音频节点，`_PSV` 改为方法，锁存首次 `_TMP () + 30`，即初始温度加 3 °C：

```powershell
pwsh -NoProfile -File tools\build-ssdt.ps1 -ThermalTest -OutDir tmp\thermal-test
```

结果：另有 `ACPITABL-tztest.DAT` 与 `gpu0-ssdt-tztest.dsl`。脚本在写入前拒绝将测试变体输出到缺省 `acpi\out`；测试表不进入仓库或驱动包。

### 换表

- 板上还没有表（首次安装）：由 `tools/install-gpu.ps1` 放入包里的缺省表，重启后生效，`TZG0` 随之出现。
- 板上已有一张与本包不同的表：`tools/install-gpu.ps1` 只备份旧表并停下，不覆盖。换表由 `tools/install-resident.ps1` 做：驱动在本包上核对通过后，它调 `install-gpu.ps1 -SsdtOnly -SsdtReplace`，先备份旧表再换，以 3010 结束，重启后生效。已有的表是本项目的表时，按 `install-gpu.ps1` 的提示先运行 `uninstall-gpu.ps1 -SsdtOnly`，再运行一次首次安装。
- 正常驱动包使用带音频节点的表，目标名为 `System32\ACPITABL.DAT`。板上同一时间仅有一张表。
- 换表只在重启后生效。放好文件但未重启时，系统仍按旧表枚举设备。
- 验证测试变体时，将临时目录的 `ACPITABL-tztest.DAT` 放成 `System32\ACPITABL.DAT` 并重启。测试结束后换回正常表，删除测试用 `GpuDvfs` 并再次重启。降频与恢复的完整判据见[温控测试](../../kmd/power/thermal/testing.md#Windows%20温控区)。

### 要看的日志行与判读

换表并重启后，在 `rk3588gpu-kernel.log` 里查本驱动写的这一行：

```
I ddi: QueryInterface {ecbe47a8-c498-4bb9-bd70-e867e0940d22} (thermal cooling) version 1 size 56 uid 0xffffffff -> 0x00000000
```

- 成功行表示系统取得本驱动提供的被动散热接口；不应紧接 `W ddi: QueryInterface`，也不应有散热接口的 `W` 行。
- 返回失败时，首次详细 `W` 会写出上下文、版本、大小、支持值与返回状态；同一原因后续仅计数。
- 没有查询行时，记录 `ACPI\RKCP3004\0` 与 `TZG0` 状态，查明系统要求后再决定处理，不重复换包测试。
- 对照：同一份日志里还有本驱动为其它接口写的 `ddi: QueryInterface {…}` 行。没有这些行时，先确认日志是否取全，不把"没有这一行"当作结论。

Windows 上限变化的日志示例：

```text
I thermal: Windows passive cooling 67%: cap 594 -> 396 MHz (upper 594 MHz)
```

同一时段的 `clock switch` 目标不得高于新上限；温度回落后百分比和固定档应恢复到 100%、594 MHz。正常 85 °C 表在空闲桌面不应出现此类 `I` 行。重启 GPU 设备后应再次出现成功接口查询。

### 退回

- 换表后开不了机，或 GPU 设备消失：在 Armbian 里运行 `tools/recover.sh remove-ssdt`。它把 `System32\ACPITABL.DAT` 挪到备份目录，不删除文件。回到 Windows 后放回上一版驱动包里的 `ACPITABL.DAT` 再重启，步骤见[恢复脚本](../setup/recovery/README.md)。
- 表加载失败时整张表都不生效，表里的四个设备与温控区一起消失，`GPU0` 也不再出现。这是换表的已知风险。
- 测试变体结束时换回正常 85 °C 表。若使用不含 `TZG0` 的旧表回退，旧表还可能缺少较新的设备节点与资源，须按对应驱动包恢复。

## 与安装流程的接口

- 放表归首次安装，移表归恢复脚本：[首次安装](../setup/first-install/README.md)、[恢复脚本](../setup/recovery/README.md)。
- 常驻安装比对包里的表与系统里的表：相同不动；不同时，GPU 内核驱动核对通过后先备份旧表再换表，以 3010 结束；驱动核对未通过时本次不换表（`tools/install-resident.ps1`）。
- 表怎样进包、怎样签名见 [驱动包](../package/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [GPU 设备节点](gpu-node/README.md)（`INS-ACPI-GPU`）：声明 GPU 设备的寄存器窗口与中断，以及 GPU 所在的温控区。
- [显示控制器节点](display-node/README.md)（`INS-ACPI-DISP`）：声明 HDMI 显示驱动使用的显示控制器设备。
- [显示资源并入 GPU 节点](merge-display/README.md)（`INS-ACPI-MDISP`）：分两步：先把显示控制器中断加进 GPU 设备节点；HDMI 显示驱动退役后，删除显示控制器节点，再把显示寄存器窗口并进 GPU 设备节点。
- [视频资源并入 GPU 节点](merge-video/README.md)（`INS-ACPI-MVID`）：GPU 节点的资源表加视频单元的寄存器窗口与中断；驱动按基址认窗口。
- [M.2 B 键槽控制线](wwan-slot/README.md)（`INS-ACPI-WWAN`）：开机时拉高 M.2 B 键槽 LTE 模块的电源、复位与射频三根控制线，模块不再反复复位。
<!-- docs-tree:end -->
