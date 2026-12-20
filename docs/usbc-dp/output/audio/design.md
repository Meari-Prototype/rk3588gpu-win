# DP 音频的设计

本文件写 DP0 的声音怎样从系统音频引擎经 `SPDIF_TX2` 进 DP 控制器，以及测试 ACPI 表里这个节点的放置与设计选择。硬件取值见 [platform.md](platform.md)；DP 控制器的音频寄存器与音频 SDP 见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md)，社区的 `csaudiork3x` 与 `rk3xi2sbus` 见 [Rockchip Windows 社区驱动与固件 ACPI](../../../external/rockchip-windows-drivers/README.md)。

## 通路

```
系统音频引擎 ─> 补丁版 csaudiork3x（48 kHz、16 位、2 声道）─SPDIF_TX2 (DMA1 req 6)─> DP0 的音频输入
            ─DP 主链路：音频流 SDP、时间戳 SDP、音频信息帧─> 显示器扬声器
```

- 分工：音频流、SPDIF/I2S 控制器配置、DMA 传输与播放端点归社区的补丁版 `csaudiork3x`、`rk3xi2sbus` 与 `pl330dma`；`SPDIF_TX2` 的 ACPI 节点、DP0 的音频配置（含切换时钟门控与采样器复位）与 SDP 归本项目。
- 输入选 SPDIF 而不是 I2S：实机排查与 TRM（第 9.3.6.1 节）证实，DPTX0 的 I2S 采样器要求 512×fs 与 IEC 60958 控制位，直接走 `I2S4` 裸 16 位 PCM 会导致显示器完全无声；改走 `SPDIF_TX2`（与 ROCK 5T 官方 Linux BSP 一致）由硬件把 16 位立体声 PCM 编码为带 IEC 60958 声道状态的 BMC 流（内部分频 MCD=3 到 128×fs，DPTX0 4 倍过采样），补丁版 `csaudiork3x` 复用既有 `RKCP3003` 绑定并按寄存器特征自动识别 `SPDIF_TX2`。
- 格式固定为 2 声道、16 位、48 kHz：`csaudiork3x` 只支持这一种格式；DP0 的控制器软复位会清掉音频配置。

## DP 控制器一侧

`AUD_CONFIG1` 的四个字段与三个音频 SDP 由 GPU 内核驱动写。寄存器与 SDP 的字节定义见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#音频与%20SDP)，控制器一侧的做法见 [DP 控制器与链路训练 › DPA-OUT-CTRL-AUDIO](../controller/design.md#DPA-OUT-CTRL-AUDIO%20音频输入与音频%20SDP)。

| 时机 | 动作 |
|---|---|
| 每次打开视频流之后（换模式的第 6 步、子设备 UID 2 的 D0 恢复） | 写前同时打开 CRU `GATE_CON57`（`spdif_clk`）与 `GATE_CON56`（`i2s_clk`），按固定格式写 `AUD_CONFIG1`（`Spdif=1`、`0x12001203`），延时后关 `i2s_clk` 保留 `spdif_clk`，脉冲 `SOFT_RESET_CTRL` bit3 清音频采样器 FIFO；打开时间戳与音频流 SDP、把音频信息帧写进组 0、只在竖消隐发；记"音频已打开" |
| 关输出、子设备 D3、停止设备、断开 | 控制器软复位已清掉这些寄存器，`Tgt[2].AudioOn` 清 0；下一次开流之后重写 |
| 守护里的重训（`RkgDpWatch`） | 不复位控制器，不重写 |

- 打开的条件与两个 HDMI 口相同：EDID 有 CTA 扩展块且声明基本音频（`RkgDispEldCtaAudio`）。不满足时一个音频寄存器都不写，写一行 `disp.dp: audio not enabled: <原因>`（取缓存里没有 EDID、没有 CTA 扩展块、CTA 头没有基本音频位、控制器没接受写入四种），同一原因只写第一次。
- 成功时写一行 `disp.dp: audio on: spdif 2ch 16bit, aud_config1 <读回值>`（正常为 `0x12001203`）。
- 条件在持 `Disp->Lock` 时判、控制器在放锁之后写：持 `Disp->Lock` 时不调 DP 控制器的入口，见 [并发与加锁](../controller/design.md#并发与加锁)。锁内只把 `Tgt[2]` 的 EDID 缓存拷一份。
- `AUD_CONFIG1` 的时间戳版本号保持复位值 `0x12`；`AUDIO_PACKET_ID`、`AUDIO_MUTE` 与 `HBR_MODE_ENABLE` 不动（TRM 的取值：DP 1.3 起时间戳版本号应为 `0x12`）。
- 结果记在 `Tgt[2].AudioOn`，音频状态消息的 `Flags` bit2 取它；`0xE03` 的布局不变。

## 音频状态消息的接入点

目标 2 是音频回调对象 `\Callback\RkHdmiAudio` 的第三个口（`Port` = 2），消息布局与版本不变；ELD 的连接类型写 DP，`Flags` 的 bit2 取 `Tgt[2].AudioOn`。状态快照与通知在 `driver/dispout_audio.c` 的 `RkgDispAudioStatusSync` / `RkgDispAudioStatusCapture` 里造好，通知由系统工作项发出、发出时不持 `Disp->Lock`，与两个 HDMI 口同一套。含 `Port` 2 的消息由旧版 `csaudiork3x` 按"不是自己的口"忽略。

| 时机 | 调用点 | 动作 |
|---|---|---|
| 目标 2 接上、读完 EDID 并报告连接之后 | `driver/dispout_dptgt.c` 的 `RkgDispDpConnect` | 发一次口 2 的状态：`Flags` 0x3（连接、声明音频），ELD 带显示器名与 SAD |
| 目标 2 断开之后 | `RkgDispDpDisconnect` | 发一次口 2 的状态：`Flags` 0、`EldLength` 0，音频端点显示未连接 |
| 每次打开视频流之后（换模式第 6 步） | `RkgDispDpSetMode`，在 `RkgDispDpAudioOpen` 之后 | 发一次口 2 的状态：`Flags` bit2 取本次打开的结果 |
| 每次打开视频流之后（子设备 UID 2 的 D0 恢复） | `RkgDispDpPowerRequest` 的 D0 分支，在 `RkgDispDpAudioOpen` 之后 | 同上；打开失败时 `Flags` bit2 为 0 |
| 子设备 UID 2 的 D3 关停 | `RkgDispDpPowerRequest` 的 D3 分支 | 发一次口 2 的状态：`Tgt[2].AudioOn` 已清 0，连接位不变 |
| 停止设备、适配器离开 D0 | `RkgDispDpOutputStop` | 同上；停止设备时状态通知已在前面的 `RkgDispAudioShutdown` 里停掉，这里只更新快照 |
| 设备启动与停止 | `RkgDispAudioStart`、`RkgDispAudioShutdown` | 按三个口轮流发：启动时按当前状态各发一次，停止时三个口都发 `Flags` 0 |
| 容器 ID 记下时 | `driver/dispout_child.c` 的 `RkgDispGetChildContainerId` | 系统查询 UID 2 的容器 ID 时按子设备号记下，随查询应答与状态消息转发 |

- 关闭音视频流之后口 2 的状态只改 `Flags` 的 bit2：显示器仍接着（bit0）与"声明音频"（bit1）都不变。
- 状态消息与查询应答的取值、`Size` 与 `Version` 的检查、拒因见 [ELD 与插拔通知 › 消息、状态与通知](../../../display/audio/eld/README.md#消息状态与通知)。

## ACPI 节点

节点 `\_SB.I2D0` 放在 `#ifdef RKG_SSDT_AUDIO` 段内、`\_SB.I2H1` 之后，硬件 ID 仍保持 `RKCP3003`、`_UID` 4（让社区 `rk3xi2sbus` 直接枚举子设备，再由补丁版 `csaudiork3x` 探测 `SPDIF_TX2`），资源指向 `SPDIF_TX2`（`0xFDDB0000`、GSIV 227），`_DSD` 指 `DMA1` 外设请求号 6，`_DEP` 依赖 `\_SB.DMA1`。逐项取值表、五笔 `_INI` 的掩码与两条 `_STA` 判据见 [ACPI 表 › DP 音频的 SPDIF 节点](../../../install/acpi/README.md#DP%20音频的%20SPDIF%20节点)。

- 节点名不用 `SPD2`：固件以后定义同名节点时重名会让整张表加载失败，GPU 设备随之消失。`_STA` 用 `CondRefOf (\_SB.SPD2)` 探测固件节点，存在时本节点返回 0 隐藏，以后不必改表。
- `"rockchip,tplg"` 写 `"hdmi"` 而不是 `"dp"`：`csaudiork3x` 按拓扑名选播放端点，只有 `"hdmi"` 得到 HDMI 类端点；`hw.h` 的 `"dp"` 常量没有使用者，写 `"dp"` 得到扬声器端点。`"rockchip,hdmi-port"` = 2 让补丁后的驱动按第三个口报插孔状态与显示器信息。
- `_INI` 写五笔：把 `MCLK_SPDIF2_DP0` 设成 24.576 MHz（512 × 48 kHz），打开 `SPDIF_TX2` 的四个时钟门（`GATE_CON57` bit2～5），放开它的两个复位（`SOFTRST_CON57` bit2、6）。理由：社区驱动访问寄存器之前不自己开时钟与复位，HDMI 音频的两个节点用同一做法。
- `_STA` 的第二条判据读 PMU1（`0xFD8D8000`）`+0x290`（BISR_STATUS4）的 bit17：`SPDIF_TX2` 在 `PD_VO0` 里，电源域关着时访问它的寄存器会使总线停止响应。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| DP0 的音频经 `SPDIF_TX2` 输入，测试 ACPI 表将 `\_SB.I2D0` 资源指向 `SPDIF_TX2`（`0xFDDB0000`、DMA1 req 6），并由补丁版 `csaudiork3x` 自动识别 | DPTX0 的 I2S 入口要求 512×fs 与 IEC 60958 控制位，走 `I2S4` 裸 PCM 实测完全静音；`SPDIF_TX2` 硬件直接收 16 位立体声 PCM 并封装 IEC 60958（与 ROCK 5T Linux BSP 一致），同时改走 DMAC1 消除与 HDMI IN（DMAC2）的通道 0 争用 | 走 `I2S4`（裸 PCM 实测无声）；或另写一套独立 SPDIF 驱动 | 实机验证（[testing.md](testing.md)）；`SPDIF_TX2` 时钟与 DMA 事实见 [platform.md](platform.md) |
| `_UID` 4、节点名 `\_SB.I2D0`、硬件 ID 沿用 `RKCP3003` | 沿用 `RKCP3003` 让现有 `rk3xi2sbus` 无需修改即可枚举 `csaudiork3x`；`_UID` 4 与两个 HDMI 口的 5、6 区分；节点名避开固件可能用的 `SPD2` | `\_SB.SPD2`（与固件节点重名时整张表加载失败） | [ACPI 表 › DP 音频的 SPDIF 节点](../../../install/acpi/README.md#DP%20音频的%20SPDIF%20节点) |
| `"rockchip,tplg"` 写 `"hdmi"`、`"rockchip,hdmi-port"` = 2 | `csaudiork3x` 只按 `"hdmi"` 建 HDMI 类播放端点；补丁后的驱动接受第三个口，并按 ELD 的连接类型报 DisplayPort，没有 ELD 时按 ACPI 的 `rockchip,hdmi-port` = 2 报 DisplayPort | 写 `"dp"`（`hw.h` 的常量没有使用者，得到扬声器端点） | 社区驱动 `csaudiork3x` 的拓扑名与端点处理（[Rockchip Windows 社区驱动与固件 ACPI](../../../external/rockchip-windows-drivers/README.md)） |
| 时钟、门控与复位写在 ACPI 表的 `_INI` 里 | 社区驱动访问 `SPDIF_TX2` 寄存器之前不自己开 CRU 时钟与复位；HDMI 音频的两个节点用同一做法，表加载即生效 | 由音频驱动在启动时直接映射 CRU | 与两个 HDMI 音频节点同一口径（[platform.md](platform.md)） |
| 每次打开视频流之后按固定格式写音频寄存器，写前双开 `spdif_clk`/`i2s_clk` 门控并脉冲采样器复位 | 控制器软复位（`RkgDpOutputOff`）会清掉音频配置与 SDP 寄存器组；上游 `dw-dp.c` 切换音频接口要求两路时钟门控同开后关未选一路并清采样器 FIFO；`csaudiork3x` 只支持 2 声道、16 位、48 kHz | 照瑞芯微驱动在音频流开始时配置（Windows 上没有音频驱动到显示驱动的格式通知） | `RkgDpAudioEnable`（`driver/dispout_dp.c`）与 `RkgDispDpAudioOpen`（`driver/dispout_dptgt.c`） |
| SDP 寄存器组固定分配：组 0 音频信息帧，组 1、2 留给 VSC 与 HDR 静态元数据 | 参考实现把组 0 留给音频；本芯片只支持单流，固定分配去掉占用位图与它的回收 | 照参考按"第一个空组"取并维护占用位图 | [DesignWare DP 发送控制器 › 音频与 SDP](../../../external/dw-dp/README.md#音频与%20SDP) 的组分配 |
| 打开音频的条件与两个 HDMI 口相同：EDID 有 CTA 扩展块且声明基本音频 | 两种口用同一判据，状态消息的 `Flags` bit1、bit2 含义不变；瑞芯微驱动在音频设备被打开时才配置，Windows 上 GPU 内核驱动只能按显示器的声明判 | 不看 EDID 一律打开 | `RkgDispEldCtaAudio`（`driver/dispout_audio.c`）；与两个 HDMI 口同一判据 |
| 走 DMAC1 请求号 6，与 HDMI 输入音频（DMAC2 请求号 21）物理隔离 | `SPDIF_TX2` 在硬件上接 `DMAC1` 外设请求号 6，与 `HRXA` / `I2H0` / `I2H1` 所在的 `DMAC2` 分属不同 DMA 控制器，无需修改 `pl330dma` 即彻底消除通道 0 争用 | 留在 DMAC2 请求号 0（与 HDMI 输入录音并发冲突） | 开发板并发验证通过（[platform.md › DMA 通道](platform.md#DMA%20通道)） |

- DMA 通道分配与并发验证见 [platform.md › DMA 通道](platform.md#DMA%20通道)。
