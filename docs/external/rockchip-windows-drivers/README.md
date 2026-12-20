# Rockchip Windows 社区驱动与固件 ACPI

本文件记录社区为 RK3588 编写的 Windows 驱动（`worproject/Rockchip-Windows-Drivers`）与 UEFI 固件（`edk2-porting/edk2-rk3588`）的事实：项目与版本、各驱动的职责、固件 ACPI 的约定、许可证、复用方式与回馈上游的途径。HDMI 音频、Type-C、HDMI 输入等模块查证板上外设时，先查本文件。

- 文档号：`EXT-RWD`。
- 使用这些事实的模块：[HDMI 音频](../../display/audio/README.md)。本项目的做法写在各模块的文档里，本文件不写。
- 本文件的外部参考源码路径以工作区上级目录为根。

## 项目与版本

| 项目 | 上游 | 本地副本 | 版本 | 依据 |
|---|---|---|---|---|
| Rockchip Windows 驱动 | `https://github.com/worproject/Rockchip-Windows-Drivers` | `audio/Rockchip-Windows-Drivers/` | 上游 master 的最新提交 | [网页: https://github.com/worproject/Rockchip-Windows-Drivers/commits/master] |
| 同上，另一份副本 | 同上 | `rwd-pr/Rockchip-Windows-Drivers/` | 上游 master 的最新提交之上加一个提交（RK3588 TSADC 温度传感器驱动），对应上游开放中的 PR #63；音频与 DMA 目录与上游 master 相同 | [网页: https://github.com/worproject/Rockchip-Windows-Drivers/pulls?q=is%3Apr] |
| 维护者的 fork | `https://github.com/Meari-Prototype/Rockchip-Windows-Drivers` | `rwd-pr/Rockchip-Windows-Drivers/` | 分支 `rock5t`：上游 master 加 `csaudiork3x` 的 HDMI 插孔、DP0 音频（SPDIF_TX2）、`pl330dma` 的外设请求号、`rk3xi2c` 的 DPC 修复与 `rk3588tsadc`（PR #63）的合并，本项目用这个分支；各项另以单独的 PR 提交上游，PR 分支是 `csaudiork3x-hdmi-jack`、`csaudiork3x-dp-audio`、`pl330dma-request-numbers`、`rk3xi2c-dpc` | [网页: https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t] |
| 预编译驱动包 | 上游发布 `v0.2` | `edk2-rock5t/win/downloads/RkDrvPkg_v0.2/` | `RkDrvPkg_ARM64_Release_v0.2_testsigned.zip`（2.45 MB），驱动版本 1.0.0.0，以 `WDKTestCert runneradmin` 测试签名 | [网页: https://github.com/worproject/Rockchip-Windows-Drivers/releases/expanded_assets/v0.2] |
| UEFI 固件 | `https://github.com/edk2-porting/edk2-rk3588` | `edk2-rk3588-pr/edk2-rk3588/` | 本地副本所用的上游基线是上游 master 的较旧提交；本地副本含其上的两个本地提交（I2S0 MCLK 输出门控，对应上游开放中的 PR #291）。上游 master 在该基线之后的两个提交改 PCIe 与 SPI，与音频无关 | [网页: https://github.com/edk2-porting/edk2-rk3588/commits/master] |
| UEFI 固件的维护者 fork | `https://github.com/Meari-Prototype/edk2-rk3588` | `edk2-rk3588-pr/edk2-rk3588/` | 分支 `rock5t-gpu-win`：`rock5t`（PR #293）与 #292 内存映射、#291 I2S0 MCLK、#295 温控与 ROCK 5T 温控启用、FUSB302、RK806 关机断电的合并，相关 PR 合并前 ROCK 5T 用它构建。风扇在 4 ms 周期下低档不转，见 issue #294 | [网页: https://github.com/Meari-Prototype/edk2-rk3588/tree/rock5t-gpu-win] |
| ROCK 5T 的 DSDT | 移植在上游 PR 准备中 | `edk2-rock5t/port/ROCK5T/AcpiTables/Dsdt.asl` | 与开发板上的固件一致 | [参考: edk2-rock5t/port/ROCK5T/AcpiTables/Dsdt.asl:16-52] |

- 驱动仓库在本地副本所在的提交之后没有新的合并。审阅与合并由 `mariobalanica`、`coolstar`、`idigdoug` 进行 [网页: https://github.com/worproject/Rockchip-Windows-Drivers/pulls?q=is%3Apr]。
- 固件仓库仍在合并新提交；I2S 节点与 MCLK 的改动由 `mariobalanica` 审阅 [网页: https://github.com/edk2-porting/edk2-rk3588/pull/114]。

## 驱动一览

| 驱动 | 绑定的硬件 ID | 职责 | 许可证 | 依据 |
|---|---|---|---|---|
| `rk3xgpio` | `ACPI\RKCP3002` | GPIO 控制器 | Apache-2.0（CoolStar） | [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/LICENSE.txt:1-3] |
| `rk3xi2c` | `ACPI\RKCP3001` | I2C 控制器 | Apache-2.0（CoolStar） | [参考: audio/Rockchip-Windows-Drivers/drivers/i2c/rk3xi2c/LICENSE.txt:1-3] |
| `pl330dma` | `ACPI\ARMH0330` | PL330 DMA 控制器，向其他驱动提供 DMA 接口 | Apache-2.0（CoolStar） | [参考: audio/Rockchip-Windows-Drivers/drivers/dma/pl330dma/LICENSE.txt:1-3] |
| `rk3xi2sbus` | `ACPI\RKCP3003` | I2S 总线驱动：映射寄存器、连接中断、读取 `_DSD`，为每个 I2S 节点枚举一个子设备 `CSAUDIO\RK&CLTR` | Apache-2.0（CoolStar） | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/rk3xi2sbus/LICENSE.txt:1-3][参考: audio/Rockchip-Windows-Drivers/drivers/audio/rk3xi2sbus/buspdo.cpp:195] |
| `csaudiork3x` | `CSAUDIO\RK&CLTR` | PortCls WaveRT 音频驱动：I2S 控制器的格式与时钟分频、DMA 传输、音频端点 | 未声明，见下文 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/README.md:1-15] |
| `es8323` | `ACPI\ESSX8323`、`ACPI\ESSX8388` | ES8323/ES8388 模拟音频编解码器 | Apache-2.0（CoolStar） | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/codecs/es8323/LICENSE.txt:1-3] |
| `dwc_eqos` | GMAC | 千兆以太网 | MIT（Doug Cook） | [参考: audio/Rockchip-Windows-Drivers/drivers/net/dwc_eqos/LICENSE:1-3] |

- `csaudiork3x` 的目录与仓库根目录都没有许可证文件。它的源文件头均为 `Copyright (c) Microsoft Corporation All Rights Reserved`，由微软 SYSVAD 示例派生 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:1-14]。SYSVAD 所在的 `Windows-driver-samples` 采用 MS-PL [参考: rk3588gpu-win/ref/Windows-driver-samples/LICENSE:1-2]。CoolStar 所作修改的许可条件未声明 [网页: https://github.com/worproject/Rockchip-Windows-Drivers]。
- 开发板实测：上游 `v0.2` 预编译包的 `rk3xgpio`、`rk3xi2c`、`pl330dma`、`rk3xi2sbus`、`csaudiork3x` 已装在开发板上。`csaudiork3x` 经 I2S0 与 ES8316 编解码器驱动使 3.5 mm 耳机出声。

## GPIO 控制器的寄存器写法

- `rk3xgpio` 写 `SWPORT_DR` 与 `SWPORT_DDR` 时先读整个寄存器，改位后以全掩码 `0xFFFF` 写回 [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:195-198]。RK3588 的这两个寄存器带写掩码（高 16 位选中要改的低 16 位），本可以只写一位；全掩码写回会把读写之间别处写入的位改回原值。
- 因此，`rk3xgpio` 之外直接写同一 GPIO 控制器的代码（例如测试 ACPI 表里拉高 M.2 B 键槽控制线的 `_INI`）只在不与它的读改写重叠时可靠。`rk3xgpio` 启动控制器时不写这两个寄存器 [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:1066-1072]，读改写只在使用者连接或写脚时发生。分析见 [M.2 B 键槽的控制线 › 设计](../../install/acpi/wwan-slot/design.md)。

## I2C 控制器的补丁

原驱动在设备中断级映射传输缓冲区的 MDL。开发板的驱动验证程序报告了该处 IRQL 违规。内核模式调用 `MmMapLockedPagesSpecifyCache` 时，IRQL 不得高于 `DISPATCH_LEVEL`。[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-mmmaplockedpagesspecifycache.md:99]

补丁将缓冲区访问和传输的推进移到 DPC。中断服务例程保存中断状态，屏蔽设备中断，再排入 DPC。DPC 执行 FIFO 收发与传输完成处理，并恢复当前传输所需的中断。DPC 运行在 `DISPATCH_LEVEL`。

进入 D0 时，驱动在 KMDF 启用中断前清零 `REG_IEN` 并清除 `REG_IPD` 的待处理中断。传输超时时，请求线程先等待正在访问缓冲区的 DPC 结束，再将请求交还给 SpbCx。

补丁在维护者 fork 的 `rk3xi2c-dpc` 分支，单独向上游提 PR，也合进 fork 的 `rock5t` 分支（见[项目与版本](#项目与版本)）。从 `rock5t` 分支构建后，用 `tools\build.ps1 -RkI2cDir <输出目录>`（`build\ARM64\Release\Output\rk3xi2c`）将补丁版随包分发。包内保留 Apache-2.0 许可证，INF 按本包版本盖章，驱动与目录文件使用本项目的测试证书签名。安装与回退见[常驻安装](../../install/setup/resident/README.md#退回社区-i2c-驱动)。

## 音频链路

### I2S 节点的 ACPI 写法

固件的 I2S 节点按下表书写，`rk3xi2sbus` 读取这些项 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/I2s.asl:19-91][参考: audio/Rockchip-Windows-Drivers/drivers/audio/rk3xi2sbus/rk-tplg.cpp:142-161]。

| 项 | 写法 | 含义 |
|---|---|---|
| `_HID` | `"RKCP3003"` | 由 `rk3xi2sbus` 绑定 |
| `_UID` | I2S 控制器的编号 | 区分同类节点 |
| `_CRS` | `Memory32Fixed` 一页（`0x1000`），一路电平中断 | 中断写 GSIV（GIC SPI 加 32） |
| `_DSD` 的 `rockchip,dma` | DMA 节点 `_DSD` 里的 `ctlrName`，例如 `"DMA0"` | `csaudiork3x` 打开 `\DosDevices\<名称>` 取得 DMA 接口 |
| `_DSD` 的 `rockchip,tx`、`rockchip,rx` | DMA 请求号 | 见下文 `pl330dma` 一节 |
| `_DSD` 的 `rockchip,tplg` | `"i2s-jack"`、`"hdmi"` 或 `"dp"` | 决定 `csaudiork3x` 报告哪些端点 |
| `_DSD` 的 `rockchip,i2s-tx-route`、`rockchip,i2s-rx-route` | 每 4 位一条数据线的映射 | 可省略 |
| `_DEP` | DMA 节点 | DMA 驱动先启动 |
| `_INI`、`_DSM` | `_INI` 调 `_DSM` 功能 1，把 TX 的 MCLK 设为 256 × 48000 Hz | 见下一节 |

- `rk3xi2sbus` 忽略 `_DSD` 中无法识别的键，因此新增键不影响已发布的驱动 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/rk3xi2sbus/rk-tplg.cpp:142-161]。
- `rk3xi2sbus` 不访问时钟与复位。I2S 的时钟由固件与 ACPI 方法设置。

### MCLK 的设置

- 固件的 `RK3588SetupAudio` 把 AUPLL 设为 786.432 MHz，并为 I2S0、I2S1 设置引脚复用与 CRU 选择器；I2S5、I2S6 不设置 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/RK3588Dxe/RK3588Dxe.c:258-296]。
- `_DSM` 的 UUID 是 `7056bfa1-af0b-48e5-b67f-139f2004a26a`。功能 0 返回支持的功能位；功能 1 的参数是目标频率（Hz），方法按"AUPLL ÷（分频值 + 1）"求出源频率，用连分数求出小数分频的分子与分母并写入 CRU，返回实际频率 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/I2s.asl:15、:46-90]。
- 上游维护者对运行时要改的时钟（I2S、GMAC、eMMC）采用 `_DSM`，不采用 ACPI 的 `ClockInput`：Windows 的 ACPI 总线驱动不支持 `ClockInput` [网页: https://github.com/edk2-porting/edk2-rk3588/pull/131]。
- I2S0 的 MCLK 要输出到引脚时，另须设置 `CRU_CLKSEL_CON28[3:2]` 与 `SYS_GRF_SOC_CON6` bit0。这一改动在上游开放中的 PR #291 里 [网页: https://github.com/edk2-porting/edk2-rk3588/pull/291]。

### HDMI 控制器的 `aud` 时钟

- Linux 设备树把 hdmi1 的 `aud` 直接接到 `MCLK_I2S6_8CH_TX`，不是 I2S6 的 HCLK/APB 时钟；控制器还有独立的 `pclk`、`ref` 与 `hclk_vo1` [参考: linux/soc/rk3588-extra.dtsi:243-252]。
- Linux 在访问 HDMI 控制器前用 `devm_clk_bulk_get_all_enabled` 打开包括 `aud` 在内的全部时钟 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/rockchip/dw_hdmi_qp-rockchip.c:634-636]。`MCLK_I2S6_8CH_TX` 的源、小数分频与输出门分别在 `CLKGATE_CON62` bit13、14、15，MCLK 复位在 `SOFTRST_CON62` bit15 [参考: linux/soc/clk-rk3588.c:2033-2042][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:606-614]。
- Linux 对 `AUDIO_INTERFACE_CONTROL0`（`0x82C`）只写 FIFO 清脉冲，没有读取该寄存器的用例 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:346-358]。因此 Windows 社区音频驱动枚举 I2S 设备并不能证明 HDMI 控制器的音频时钟已可供只读访问；GPU 驱动读取前要另核对该链，不能用社区驱动代替这个判断 [推断]。

### DMA 节点

| 节点 | 基址 | 中断（GSIV） | `ctlrName` |
|---|---|---|---|
| `DMA0` | `0xFEA10000` | 118、119 | `DMA0` |
| `DMA1` | `0xFEA30000` | 120、121 | `DMA1` |
| `DMA2` | `0xFED10000` | 122、123 | `DMA2` |

- 三个节点无条件写在 `Dma.asl` 里，ROCK 5T 的 DSDT 包含该文件 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Dma.asl:13-103][参考: edk2-rock5t/port/ROCK5T/AcpiTables/Dsdt.asl:36]。
- `pl330dma` 以 `ctlrName` 建立符号链接 `\DosDevices\<ctlrName>` [参考: audio/Rockchip-Windows-Drivers/drivers/dma/pl330dma/pl330.c:434-477]。
- 上游 `pl330dma` 用同一个编号作为通道号与外设请求号：`GetChannel(Idx)` 取第 `Idx` 号通道，传输程序的 `WFP`、`FLUSHP` 使用该通道号作为外设请求号 [参考: audio/Rockchip-Windows-Drivers/drivers/dma/pl330dma/threads.c:94-107][参考: audio/Rockchip-Windows-Drivers/drivers/dma/pl330dma/insn.c:287]。因此 `rockchip,tx` 与 `rockchip,rx` 必须写外设的 DMA 请求号，且同一个 DMA 控制器上不能重复。
- 本项目的补丁（上游 `worproject/Rockchip-Windows-Drivers` 的 fork 分支 `pl330dma-request-numbers`，基点上游 `origin/master`，单独向上游提 PR，也合进 fork 的 `rock5t` 分支；补丁合入前随本项目驱动包分发修改后的 `pl330dma`）解除了"请求号小于通道数"的限制：`GetHandle` 在 `0 ≤ Idx <` 通道数时行为不变（取第 `Idx` 号通道，请求号 = `Idx`），`Idx == -1` 保持现有行为（任一空闲通道，请求号 = 通道号），通道数 `≤ Idx < 32` 时取第一个空闲通道并把请求号记到通道上（`PL330_MAX_PERI` = 32 [参考: rwd-hrx/drivers/dma/pl330dma/pl330.h:5]），其他值返回 NULL [参考: rwd-hrx/drivers/dma/pl330dma/threads.c:97-128]；传输程序里用到外设号的指令（`WFP`、`FLUSHP` 等）改用通道携带的请求号 `PeriphReq`，通道号仍用于通道自身的寄存器与中断 [参考: rwd-hrx/drivers/dma/pl330dma/driver.h:84][参考: rwd-hrx/drivers/dma/pl330dma/insn.c:289]。修改的文件（`driver.h`、`threads.c`、`insn.c`）头部注明本项目修改说明并保留原许可证文本。用途：HDMI 输入音频的 I2S7 在 DMAC2 的外设请求号 21（见[输入音频的通路](../../hdmi-rx/capture/audio/design.md#通路)），大于通道数 8，上游分配不到；HDMI 输出音频的请求号 2、4 与耳机 I2S0 的请求号 0、1 不受影响。分发：`tools\build.ps1 -Pl330Dir` 打包（INF 按本项目版本盖章、用本项目证书签名），见[驱动包的构建](../../install/package/build/README.md)。

### csaudiork3x 的行为

| 项 | 行为 | 依据 |
|---|---|---|
| I2S 格式 | 主模式（SoC 输出 BCLK 与 LRCK），标准 I2S，有效位 16 位，每帧 64 个 BCLK，BCLK = MCLK ÷ 4 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:146-191] |
| MCLK 的要求 | 由上一行，LRCK = MCLK ÷ 256。MCLK 必须是 12.288 MHz，采样率才是 48 kHz | [推断] |
| 流格式 | 仅 48 kHz、16 位、2 声道 PCM | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Filters/speakerwavtable.h:19-25] |
| `rockchip,tplg` = `"hdmi"` | 仅报告一个播放端点（`TopologyHdmi` 与 `WaveHdmi`），不报告录音端点 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/adapter.cpp:460-463][参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/adapter.cpp:606-614][参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Filters/minipairs.h:127-145] |
| HDMI 端点的插孔 | 支持 `KSPROPERTY_JACK_DESCRIPTION` 与 `KSPROPERTY_JACK_DESCRIPTION2`；`KSJACK_DESCRIPTION` 写死为立体声、`eConnTypeOtherDigital`、`eGeoLocHDMI`、`IsConnected` = TRUE | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Filters/hdmitopo.cpp:60-75][参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Filters/hdmitoptable.h:86-95] |
| ELD 与显示器信息 | 不支持 `KSPROPERTY_JACK_SINK_INFO`，不产生插孔变化事件，不读取 ELD | 全文搜索 `SINK_INFO`、`JACKINFOCHANGE` 无命中 |
| HDMI 控制器 | 不访问 HDMI 控制器 | 同上，源码中没有 HDMI 控制器的地址 |
| `"i2s-jack"` 拓扑 | 报告耳机与麦克风两个端点，流开始与停止时经 `\CallBack\CsAudioCallbackAPI` 通知编解码器驱动 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:88-93][参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/csaudioapi.cpp:28] |
| 两个 I2S 节点 | `rk3xi2sbus` 为每个节点枚举一个子设备，每个子设备由一个 `csaudiork3x` 实例驱动，各自注册自己的端点 | [推断]，未在开发板上验证 |

- `csaudiork3x` 的 DMA 缓冲区分配在 4 GB 以下 [参考: audio/README-zh.md:59]。

### 补丁的内容与状态

HDMI 音频的补丁加在上游 master 的最新提交之上，用来与 GPU 内核驱动交换状态；第三个口（DP0）的补丁在其上，DP 音频与两个 HDMI 口共用同一套接口与消息格式。公开的分支在维护者的 fork：`csaudiork3x-hdmi-jack`（HDMI 插孔与显示器信息，含 DP0 的端口号）与 `csaudiork3x-dp-audio`（在前者之上加 DP0 用的 SPDIF_TX2 控制器），各以单独的 PR 提交上游，两者都合进 fork 的 `rock5t` 分支。本地开发时的分支是 `hdmi-audio` 与从它开出的 `dp-audio`。接口的约定见 [HDMI 音频的设计 › 驱动间接口](../../display/audio/design.md#驱动间接口)。

| 部分 | 改动 | 状态 |
|---|---|---|
| `rk3xi2sbus` | 读 `_DSD` 的 `rockchip,hdmi-port`（0～2），存进 `RK_TPLG` 末尾新增的 `hdmi_port` 字段 | 已实现，在 `csaudiork3x-hdmi-jack` 分支 |
| `csaudiork3x` | 按总线驱动报告的 `RK_TPLG` 长度判断该字段是否存在；只在 `rockchip,tplg` = `"hdmi"` 且字段存在时登记 `\Callback\RkHdmiAudio` 的回调，启动时发一条查询消息 | 已实现，在 `csaudiork3x-hdmi-jack` 分支 |
| `csaudiork3x` | 按状态消息报告插孔状态与显示器信息，状态变化时发插孔变化事件 | 已实现，在 `csaudiork3x-hdmi-jack` 分支；开发板实测通过的是整理前的同一改动，见 [HDMI 音频驱动 › 测试](../../display/audio/audio-driver/testing.md#开发板验证) |
| `rk3xi2sbus`、`csaudiork3x` | 接受 `rockchip,hdmi-port` = 2（DP0）：该键取 0、1、2，`_DSD` 的读法不变；`KSJACK_SINK_INFO.ConnType` 按 ELD 字节 5 的 bit3:2 报告 HDMI 或 DisplayPort，没有 ELD 时按 ACPI 的 `rockchip,hdmi-port` 取，2 报 DisplayPort、0 与 1 报 HDMI，与显示驱动是否应答无关；`KSJACK_DESCRIPTION` 的位置字段仍为 `eGeoLocHDMI`（SDK 的 `EPcxGeoLocation` 没有 DisplayPort 一项 [SDK: shared/ksmedia.h:8208-8225]） | 已实现，在 `csaudiork3x-hdmi-jack` 分支 |
| `csaudiork3x` | 支持 RK3588 的 SPDIF_TX2 控制器，供 DP0 音频使用 | 已实现，在 `csaudiork3x-dp-audio` 分支（依赖 `csaudiork3x-hdmi-jack`）；开发板实测通过的是整理前的同一改动（2026-12-19），见 [USB-C DP 音频 › 测试](../../usbc-dp/output/audio/testing.md) |

- `rockchip,hdmi-port` 的取值与端口的对应：0 = hdmi0（丝印 HDMI 1），1 = hdmi1（丝印 HDMI 2），2 = DP0（USB-C 的 DisplayPort）。ACPI 节点里的写法见 [HDMI 音频的设计 › ACPI 节点的放置](../../display/audio/design.md#ACPI%20节点的放置)。
- 字段缺失时，`csaudiork3x` 不登记回调、不发查询，按原行为工作：HDMI 端点的插孔一直报告已连接。旧版 `rk3xi2sbus` 报告的长度是旧结构的 88 字节；补丁版 `rk3xi2sbus` 读到的节点没有这个键时同样报告 88 字节。耳机口（`rockchip,tplg` = `"i2s-jack"`）走原来的 `\CallBack\CsAudioCallbackAPI`，不受影响。
- 查询消息的 `Type` 为 2。GPU 内核驱动在同一个缓冲区内填入状态并把 `Type` 改为 1 后返回；`Type` 仍为 2 表示 GPU 内核驱动不在，`csaudiork3x` 按原行为工作。两个驱动任意先后加载都能工作。
- 状态消息的字段按设计文档的约定：`Size`、`Version`、`Type`、`Port`、`Flags`、`EldLength`、`Eld`、`ContainerId`。`csaudiork3x` 先比 `Size` 与 `Version`，只处理 `Port` 与自己相同的状态消息，无法识别的 `Type` 忽略。
- 两个结构定义 `rk-tplg.h` 与 `adsp.h` 的字段顺序相同，新增字段都在末尾。消息的 `Eld` 最多 128 字节。
- 状态：两个驱动在 ARM64 Release 下编译通过，0 警告。`dp-audio` 的产物已用 `CN=ROCK5T local driver test` 签 `.sys`，构建时生成 `.cat` 并签名，打包在 `out\<时间>\` 的 `csaudiork3x\` 与 `rk3xi2sbus\`（每份含 `.sys`、`.inf`、`.cat`、测试证书与 `SHA256SUMS`）。开发板验证见上表。`csaudiork3x` 的许可证 issue 由维护者决定。

### I2S 初始化的寄存器访问与前提

`rk3xi2sbus` 的 `PrepareHardware` 只把 `_CRS` 的第一块内存用 `MmMapIoSpace` 映射并保存物理地址与长度，`D0Entry` 不读写 I2S 寄存器；`SetDSPPowerState` 也只调用 `WdfDeviceStopIdle` 或 `WdfDeviceResumeIdle`，不操作 CRU、软复位或电源域 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/rk3xi2sbus/fdo.cpp:202-268、:295-318][参考: audio/Rockchip-Windows-Drivers/drivers/audio/rk3xi2sbus/adsp.cpp:28-44]。

实际初始化由子设备的 `csaudiork3x` 完成。`CAdapterCommon::Init` 调用 `CCsAudioRk3xHW::rk3x_init`，后者先依次写 `TXCR(0x00)`、`RXCR(0x04)`、`CKR(0x08)`、`DMACR(0x10)`、`INTCR(0x14)`、`TDM_TXCR(0x30)`、`TDM_RXCR(0x34)`、`CLKDIV(0x38)`，再通过 `i2s_update32(DMACR, ...)` 做第一次读改写；随后继续读改写 `DMACR`、`CKR`、`TXCR`、`RXCR` 与 `CLKDIV` [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/common.cpp:569-600][参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:121-191]。对 I2S5、I2S6 而言，第一次写的物理地址分别是 `0xFDDF0000`、`0xFDDF4000`，第一次读分别是 `0xFDDF0010`、`0xFDDF4010`。前八笔写也可能产生迟到的异步总线错误，不能只检查第一次读 [推断]。

Linux 的 `rockchip_i2s_tdm` 在任何这种寄存器读改写之前先启用 `hclk`，再启用 `mclk_tx`、`mclk_rx`；运行时恢复也先开时钟再同步寄存器 [参考: ext-src/linux-hdmi-audio/sound/soc/rockchip/rockchip_i2s_tdm.c:1229-1359、:138-165]。I2S5、I2S6 还需要脱离各自的 HCLK/MCLK 软复位并处于 `PD_VO1` 上电状态；具体门控与复位位见 [HDMI 音频 › 时钟与复位](../../display/audio/platform.md#时钟与复位)。设备树把两个控制器的 TX/RX MCLK 都接到各自的 TX MCLK，DMA 都是 DMA2，请求号分别为 2、4 [参考: linux/soc/rk3588-base.dtsi:1748-1762][参考: linux/soc/rk3588-extra.dtsi:162-176]。

社区 Windows 驱动没有上述时钟、复位与电源检查。新表、停用 GPU 驱动时，I2S0、I2S5、I2S6 对应的三个 `RKCP3003` 与三个 `CSAUDIO` 设备均为 OK（开发板实测），说明社区初始化单独存在不足以复现总线错误；但这不排除它与 GPU 点亮、共享时钟状态或启动时序共同作用 [推断]。
新表、停用 GPU 驱动时的读数把这些前提逐项落实：`CLKGATE_CON59`～`CON63` 全为 0（门全开）、`SOFTRST_CON60`～`CON63` 全为 0（复位全解）、`PD_VO1` 与 `PD_AUDIO` 的上电完成位为 1、`MCLK` 为 12.288 MHz（见 [HDMI 音频 › platform.md › 时钟与复位](../../display/audio/platform.md#时钟与复位) 的读数表）。这些都不是社区驱动打开的：它既没有 CRU 与 PMU 的代码，也不写软复位。

### HDMI 音频的上游现状

- 上游 README 把 HDMI 音频标为"WIP"，说明为"I2S audio driver enumerates, but requires VOP driver" [网页: https://github.com/worproject/Rockchip-Windows-Drivers]。
- 加入 `csaudiork3x` 的 PR #15 写明 HDMI 音频"Supported, but untested"，测试平台仅有 Orange Pi 5 的耳机插孔 [网页: https://github.com/worproject/Rockchip-Windows-Drivers/pull/15]。
- 固件的 `I2s.asl` 仅有 I2S0、I2S1 两个节点，固件中没有 `rockchip,tplg` = `"hdmi"` 的节点 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/I2s.asl:19-172]。
- 固件的 HDMI 库在头文件里定义了音频寄存器 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/DwHdmiQpLib.h:119]，但 `DwHdmiQpLib.c` 不写任何音频寄存器：全文搜索 `audio` 与 `AUD` 均无命中。
- 因此，在已知的平台上，`csaudiork3x` 的 HDMI 端点没有使用过，HDMI 控制器的音频寄存器无人配置。驱动仓库与固件仓库都没有 HDMI 音频的 issue 或 PR [网页: https://github.com/edk2-porting/edk2-rk3588/issues?q=audio][网页: https://github.com/worproject/Rockchip-Windows-Drivers/issues?q=is%3Aissue+audio]。

## 硬件 ID 的分配

| 硬件 ID | 设备 | 来源 |
|---|---|---|
| `RKCP3001` | I2C 控制器 | 固件 `I2c.asl` |
| `RKCP3002` | GPIO 控制器 | 固件 `Gpio.asl` |
| `RKCP3003` | I2S 控制器 | 固件 `I2s.asl` |
| `RKCP3004` | TSADC 温度传感器 | 驱动仓库开放中的 PR #63 |
| `RKCP3005` | 本项目的 GPU 设备 `\_SB.GPU0` | 本项目的测试 ACPI 表 |
| `RKCP3006` | 本项目旧的 HDMI 显示设备，只在回退包中使用 | 回退包的测试 ACPI 表 |
| `RKCP3007` | 本项目的 USB-C 连接器设备 `\_SB.USBC`（Type-C 连接器驱动） | 本项目的测试 ACPI 表（设计中） |
| `RKCP3008` | 本项目的 HDMI 接收控制器 `\_SB.HRX0`（HDMI 输入采集驱动） | 本项目的测试 ACPI 表（设计中） |
| `RKCP3009` | 本项目的 HDMI 输入音频 `\_SB.HRXA`（I2S7 接收） | 本项目的测试 ACPI 表（设计中） |

新的设备类型取未用的号。新的 I2S 节点沿用 `RKCP3003`，以 `_UID` 区分。

## 复用与许可证

本项目按 MIT 许可证开源。

| 来源 | 许可证 | 可以怎样用 |
|---|---|---|
| `rk3xi2sbus`、`pl330dma`、`rk3xgpio`、`rk3xi2c`、`es8323` | Apache-2.0 | 预编译包与源码都可以随本项目分发，须保留许可证文本；修改的文件须写明已修改 |
| `csaudiork3x` | 未声明；源文件头为微软版权，来自 MS-PL 的 SYSVAD | 原样使用上游发布的预编译包；本项目不重新分发它的二进制，也不把它的代码复制进本项目的 MIT 文件。分发修改后的版本之前，须由上游补充许可证声明 |
| 固件（`edk2-rk3588`） | BSD-2-Clause-Patent | ACPI 与固件改动以上游 PR 的形式提交 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/I2s.asl:1-7] |
| Linux 主线 `dw-hdmi-qp.c`、`rockchip_i2s_tdm.c`、`hdmi-codec.c` | GPL-2.0 | 仅阅读，取寄存器与时序事实，代码按事实另写 |
| Linux 主线 `drm_edid.c`（ELD 的构造）、`drm_eld.h`、`drivers/video/hdmi.c`（信息帧打包） | MIT | 可以移植，保留原版权声明 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:1-25][参考: ext-src/linux-hdmi-audio/include/drm/drm_eld.h:1][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1-6] |

## 回馈上游的途径

| 改动 | 途径 |
|---|---|
| `csaudiork3x`、`rk3xi2sbus` 的补丁 | 向 `worproject/Rockchip-Windows-Drivers` 提交 PR：HDMI 插孔与显示器信息一个（fork 分支 `csaudiork3x-hdmi-jack`），DP0 的 SPDIF_TX2 一个（`csaudiork3x-dp-audio`，在前者之后）。新的驱动间接口的头文件可以按 `drivers/include/pl330dma.h` 的做法放进 `drivers/include/` |
| `pl330dma` 的外设请求号 | 向 `worproject/Rockchip-Windows-Drivers` 提交 PR，fork 分支 `pl330dma-request-numbers` |
| `rk3xi2c` 的 DPC 修复 | 向 `worproject/Rockchip-Windows-Drivers` 提交 PR，fork 分支 `rk3xi2c-dpc` |
| `rk3588tsadc` 温度传感器驱动 | `worproject/Rockchip-Windows-Drivers` 的 PR #63 |
| 本项目用的合集 | fork 的 `rock5t` 分支：上游 master 加以上各分支的合并，不开 PR |
| I2S 节点、MCLK 的设置 | 向 `edk2-porting/edk2-rk3588` 提交 PR：节点写进 `I2s.asl` 并以 PCD 控制，CRU 选择器写进 `RK3588SetupAudio`，用 CRU 库的接口，不直接写寄存器（PR #291 的审阅意见） |
| 补充 `csaudiork3x` 的许可证声明 | 在驱动仓库提出 issue |

上述 GitHub 操作由维护者执行。

## 本目录文件

仅有本文件。

## 术语

| 术语 | 定义 |
|---|---|
| MCLK | I2S 的主时钟。`csaudiork3x` 由它分频出 BCLK |
| BCLK、LRCK | I2S 的位时钟与帧时钟。LRCK 的频率等于采样率 |
| GSIV | ACPI 表里写的中断号，等于 GIC SPI 号加 32 |
| PortCls、WaveRT | Windows 音频端口类驱动及其循环缓冲区流模型 |
| `_DSD`、`_DSM` | ACPI 的设备属性对象与设备专用方法 |
| SYSVAD | 微软的虚拟音频驱动示例，许多 PortCls 驱动由它派生 |
