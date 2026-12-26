# DP 控制器与链路训练的设计

本文件写 GPU 内核驱动里 DP0 控制器的上电与资源、AUX 通道、EDID、链路训练与降速、单流视频输出、IRQ_HPD 与链路守护、关输出，以及设计选择。寄存器与序列的取值见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md)。

## 概述

DP 控制器的代码在 GPU 内核驱动里（`driver/dispout_dp.c`），由[显示目标接入](../target/README.md)（`DPA-OUT-TGT`）调用。目前 `RkgDpInit` 与 `RkgDpAttach` 的调用方是 `driver/dispout_core.c` 的 `RkgDispCreate`，它在映射 DP0 窗口时调这两个入口。组合 PHY 的 DP 侧操作经[连接器驱动](../../typec/connector/README.md)的接口调用（`DpPhyPowerOn`、`DpPhySetRate`、`DpPhySetVoltages`、`DpPhyPowerOff`）；接口没有绑定时这些调用返回 `STATUS_DEVICE_NOT_READY`。

入口与调用次序：

| 入口 | 何时调 |
|---|---|
| `RkgDpInit`、`RkgDpAttach` | 启动设备时：初始化状态，交入三个已映射的窗口 |
| `RkgDpSetConnector` | 连接器接口绑定或解绑时，与 PHY 接口表 `RKG_DP_PHY_OPS` 成对登记（由 `driver/dispout_dpconn.c` 调） |
| `RkgDpPowerOn` | DP 目标第一次需要控制器时 |
| `RkgDpDetect`、`RkgDpReadEdid` | 接上且 DP 已配置、HPD 为高时：组合 PHY 的 DP 侧上电、读能力、读 EDID |
| `RkgDpLinkTrain`、`RkgDpVideoEnable` | 换模式时：视频端口已按目标时序与线路格式输出之后。两者都收本次的编码与每分量位数（`RKG_DP_TIMING` 的 `Encoding`、`Bpc`） |
| `RkgDpAudioEnable` | 每次打开视频流之后（换模式的第 6 步、子设备 D0 的恢复）配置音频；关闭不走单独入口，关输出与下电的控制器软复位清掉音频配置并把 `AudioOn` 清 0；见 [DP 音频](../audio/README.md)（`DPA-OUT-AUD`） |
| `RkgDpSdpWrite`、`RkgDpSdpDisable` | 写一组 SDP 或关掉一组 SDP：音频信息帧（组 0）在这里，VSC（组 1）在打开视频流时由 `RkgDpVideoEnable` 写，HDR 静态元数据（组 2）留给[线路格式与 HDR 信令](../wire-hdr/README.md) |
| `RkgDpWatch` | 收到 IRQ_HPD 时，以及训练通过后每秒一次 |
| `RkgDpAuxRead`、`RkgDpI2cTransfer` | 系统经 [AUX 系统接口](../aux-interface/README.md)读 DPCD 或读写 AUX 上的 I2C 时：两者整段持 `AuxLock`，与上面的 AUX 请求按到达次序串行 |
| `RkgDpOutputOff`、`RkgDpPowerOff` | 拔出、退出 DP 模式或停止设备时，先停视频端口再调 |

状态（`RKG_DP`，挂在显示上下文上，持 `Dp->Lock` 访问）：

| 字段 | 含义 |
|---|---|
| `Mapped`、`Powered` | 寄存器窗口已映射；`PD_VO0`、时钟与复位已就绪 |
| `HwVersion`、`HwVersionType`、`HwConfig1` | 每次上电后读取的控制器版本与配置原值 |
| `MstCap`、`MstCtrl`、`MstKind`、`MstCleared` | 对端多流能力、写零前的控制字节、类别与本次写零是否成功；字段与失败语义见 [DP 多流](../mst/README.md) |
| `Dpcd[16]`、`SinkCount`、`IsBranch` | DPCD 能力区、转接头后的显示器数、是否为转接头 |
| `MaxRate`、`MaxLanes` | 本次可用的上限：平台、PHY（引脚分配提供的通道数）与 DPCD 三者取小 |
| `Rate`、`Lanes`、`Trained`、`LastTrainOk100ns` | 当前链路参数、是否训练通过与最近一次训练通过的 100 ns 时刻 |
| `TrainFailStage`、`TrainFailStatus` | 最近一次训练失败的阶段与状态码；成功训练后清 0 |
| `Swing[4]`、`PreEmph[4]` | 当前每通道的摆幅与预加重 |
| `Edid`、`EdidLen`、`EdidValid` | EDID 缓存 |
| `StreamOn`、`Timing` | 视频流是否打开、当前时序与线路格式（编码、每分量位数、是否发 VSC、色度） |
| `AudioOn` | 音频输入、时间戳与音频流 SDP、组 0 的音频信息帧是否已按固定格式打开 |
| `VscOk` | 对端支持 VSC SDP 的色度扩展（DPCD `0x2210` 的 bit3）。`RkgDpDetect` 每次重读，解绑时清 0 |
| `LastIrqHpdSeq` | 已处理到的 IRQ_HPD 序号 |

## DPA-OUT-CTRL-RES 资源与上电

### 资源

- 测试 ACPI 表的 `\_SB.GPU0` 增加一块内存：`0xFDE50000`，长 `0x4000`，是第 19 块内存，排在第 18 块（VEPU121 的窗口）之后、第一个中断之前。基址与长度取主线设备树的 `dp0` 节点 `[参考: linux/dts/rk3588-base.dtsi:1838-1841]`。GPU 内核驱动按基址与长度识别这块窗口，不依赖块序号；视频窗口的识别（`driver/video_calc.h` 的 `RkgVidCalcWinFromRes`）把它视为已知块，不报未知块，也不为它建视频映射。
- 识别与映射：`driver/dispout_regs.h` 的 `RkgDispCalcDpWinFromRes` 在全部内存描述符里按基址找这一块，长度不小于 `0x4000` 才接受；`driver/device.c` 的 `GpuParseResources` 把结果交给 `driver/dispout_core.c` 的 `RkgDispSetDpWindow`，`RkgDispCreate` 映射它、连同 CRU 与 PMU1 交给 `RkgDpInit`、`RkgDpAttach`，`RkgDispDestroy` 解映射。`_CRS` 里没有这一块时启动日志写一行 `disp.dp: dp0 window not in _CRS, target 2 stays disconnected`；有这一块而长度不足时写基址、长度与资源序号。两种情况下驱动都仍然启动成功，目标 2 保持断开。
- 本模块不自己映射：DP0 的窗口与 CRU、PMU1 的映射由调用方（显示目标接入）交入（`RkgDpAttach`）。DP0 的窗口短于本模块访问到的最后一个寄存器（`0x0D10`）时不接受，之后的上电失败并写日志。调用方交入的是 `0x4000` 长的一整块资源，CRU 映射一页（`0x1000`，DP 上电写到 `+0xAE0`），PMU1 用常开域已有的窗口（`0x1000`，DP 用到 `+0x294`）。
- 不增加中断资源。AUX 用轮询，HPD 来自连接器驱动的事件，见"设计选择"。

### 上电与下电

DP 目标第一次需要 DP 控制器时（接上、且引脚分配已配置）：

1. 读 PMU1 `+0x290` bit17；为 0 时 `+0x150` 写 bit2 = 0（高 16 位写使能），轮询 bit17，10 ms 超时。
2. CRU `GATE_CON55` 打开 bit0、bit1、bit3、bit10；`GATE_CON56` 打开 bit2、bit4。
3. `CLKSEL_CON117` bit7:0 不为 74 时写 74（GPLL 1188 MHz ÷ 75 = 15.84 MHz，与开发板实测的 Linux 相同）。
4. `SOFTRST_CON56` bit8 置 1，等 10 µs，清 0。
5. `CCTL`：`FORCE_HPD` 置 1，`DEFAULT_FAST_LINK_TRAIN_EN` 清 0。
6. `GENERAL_INTERRUPT_ENABLE` 与 `HPD_INTERRUPT_ENABLE` 全部清 0（不用中断）；`GENERAL_INTERRUPT` 写 1 清全部位。

- `RkgDpPowerOn` 在控制器基本设置之后、置 `Powered` 之前读 `VERSION_NUMBER`（`0x0000`）、`VERSION_TYPE`（`0x0004`）、`CONFIG_REG1`（`0x0100`）。每次上电记录原值、流数与像素模式；流数不是 1 时写警告，仍只使用流 0。这三个寄存器均只读。[参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:669-733]
- 每一步写之前读回并写日志；第 1 步超时时停止，日志写出 `+0x150`、`+0x290` 的读数，DP 目标报告断开。
- 拔出、退出 DP 模式或停止设备时按相反顺序：关视频流与链路（见"关输出"），`SOFTRST_CON56` bit8 置 1，关 `GATE_CON56` 的两个门。`PD_VO0` 与 VO0 根时钟不关：同一电源域里有 VO0 GRF，组合 PHY 的 HPD 模拟位要写它 [推断]。
- 这一节是第一次写 VO0 电源域与 DP 控制器的寄存器，出错时可能使总线停止响应。

## DPA-OUT-CTRL-AUX AUX 通道

### 一次传输

1. 长度大于 16 时拆分。写请求先写 `AUX_DATA0`～`3`。
2. 清 `GENERAL_INTERRUPT.AUX_REPLY_EVENT`（写 1），写 `AUX_CMD`。
3. 每 50 µs 读一次 `GENERAL_INTERRUPT`，等 `AUX_REPLY_EVENT`，10 ms 超时。
4. 读 `AUX_STATUS`：超时位为 1 时按超时处理；应答为 DEFER 时忙等 500 µs 重发，连同第一次最多 8 次；NACK 时失败。
5. 读请求按 `AUX_STATUS.bit23:19` 核对长度，再读数据。

- 全部在 PASSIVE，持 `Dp->AuxLock`（`FAST_MUTEX`）。蓝屏与中断路径不发 AUX。
- 失败写一行日志：请求类型、地址、长度、`AUX_STATUS` 读数与重试次数；同一地址的同一失败仅写第一次，之后计数。超时与 DEFER 用尽都返回 `STATUS_IO_TIMEOUT`（`0xC00000B5`），NACK 返回 `STATUS_IO_DEVICE_ERROR`。
- 限制：只有 DEFER 重发，超时、NACK 与字节数不符一次即失败。参考实现对原生请求的任何失败都重发，共 32 次，超时后立即重发，见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#AUX%20传输)。开发板实测过一次单笔超时：设链路速率之后写 DPCD `0x107` 收到 `AUX_STATUS` = `0x78060000`，那一次训练因此在配置链路一步失败。

### DPCD 与 EDID

- DPCD 读写用原生 AUX。接上后先读 `0x0000`～`0x000F`；对端是转接头时再读 `SINK_COUNT`（`0x0200`），为 0 时按"转接头已接、没有显示器"报告断开。
- 能力区 `0x007` 的 bit6（`MSA_TIMING_PAR_IGNORED`）记进 `Caps.MsaTimingParIgnored`，表示显示器能忽略主链路属性里的时序参数；它是可变刷新率的四项前提之一 [参考: ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h:144-146]。
- EDID 用 I2C-over-AUX：每块 128 字节，按 16 字节分次读；块号大于 1 时先写段指针 `0x30`，再从 `0x50` 读。按扩展块数读完整个 EDID，缓存上限与 HDMI 口相同 [推断]。
- EDID 的解析与模式表交给现有的 [EDID 读取与解析](../../../display/monitors/edid/README.md)（`DSP-MON-EDID`），本模块仅提供字节。

## DPA-OUT-CTRL-LINK 链路训练

### 选参数

1. 速率上限 = min（HBR3，DPCD `MAX_LINK_RATE`）；通道上限 = min（连接器接口状态里的 `DpLanes`，DPCD `MAX_LANE_COUNT`）。
2. 训练从上限开始：通道数取上限，速率取上限，与主线驱动相同 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:504-546]。上限的带宽装不下目标模式（像素时钟 × 本次的每像素位数 ÷ 8 大于通道数 × 速率）时不训练，直接失败。每像素位数由编码与位深定：RGB 与 4:4:4 是每分量 3 位、4:2:2 是 2 位、4:2:0 是 1.5 位，8 位色下分别是 24、24、16、12 位。
3. 增强帧、TPS3、TPS4、0.5% 扩频按 DPCD 能力。DPCD 版本为 0、速率码不认识或通道数不是 1、2、4 时能力不可用，按读取失败处理。

### 训练

按 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#链路训练)的完整训练：

1. DPCD `SET_POWER` 写 D0。
2. 配置链路：`PHYIF_CTRL` 置 P3；接口调 `DpPhySetRate`；写通道数；置 P0；打开发送；写 DPCD `0x100`、`0x101`、`0x107`、`0x108`。
3. 时钟恢复：TPS1，循环调 `DpPhySetVoltages` 并写 DPCD `TRAINING_LANEx_SET`、等待、读状态；同一请求连续 5 次无变化即失败。
4. 通道均衡：TPS4、TPS3 或 TPS2，最多 4 次。
5. 失败时降速一档后从第 2 步重来；降速后带宽不够或已是 RBR 时，先在同一速率从第 2 步再来，至多两次，每次之间等 20 ms，仍不过才判训练失败。参考实现降不了档就判失败；多给的两次来自开发板实测：换到 3840x2160@60 时 4 x 540000 的通道均衡读满 4 次仍缺通道间对齐（`77 77 80`），1.1 s 后同一速率重新接上训练通过，链路守护在对齐丢失后同一速率重训也通过过。
6. 关训练图样，DPCD `TRAINING_PATTERN_SET` 写 0。

- 不使用快速训练。
- `0x107` 的 bit7（`MSA_TIMING_PAR_IGNORE_EN`）只在本目标的链路能力成立时置 1：开关 `Parameters\Vrr` 为 1、DPCD `0x007` 的 bit6 为 1、EDID 的范围成立 [参考: ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h:652-655]。控制器这一层按自己的 DPCD 与 EDID 缓存用显示模块的同一组纯函数重算，结论与 `UpdateMonitorLinkInfo` 报的 `VariableRefresh` 同源；EDID 在训练之后才变化时，下一次训练生效。
- 每次训练写一行日志：起始与最终的速率和通道数、两阶段各用的次数、最后一次读到的六字节链路状态。失败的行另写失败的阶段（`bandwidth`、`set-power`、`link-configure`、`clock-recovery`、`channel-equalization`）与状态码；阶段与状态码一并交给调用方，供失败收尾写清原因。
- 训练入口先清"训练通过"，失败时不恢复；成功时记下 100 ns 时刻，链路守护用它写"距最近一次训练通过的毫秒数"。
- 摆幅与预加重按对端请求取值，规则与参考实现相同：预加重取请求值，摆幅不超过"3 减预加重"，到 3 档置上限标志。读状态之前的等待与参考实现相同。见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#完整训练)。
- 换模式时训练失败：DP 目标报告断开，日志写出失败的阶段。子设备回到 D0 时训练失败也走同一份失败收尾：连接态不保留，先报告断开；显示目标的热插拔拍随后按有预算的退避重走完整接上（见[显示目标接入](../target/design.md#DPA-OUT-TGT-HPD%20热插拔)）。

## DPA-OUT-CTRL-VIDEO 单流视频输出

按 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#视频参数)写 MSA、`VIDEO_CONFIG1`～`5`、`VIDEO_HBLANK_INTERVAL` 与极性，像素模式取四像素，线路格式按编码与位深；最后打开视频流。

- 线路格式取时序里的 `Encoding` 与 `Bpc`：RGB、YCbCr 4:4:4、4:2:2、4:2:0 各 8 位与 10 位。`RkgDpCalcVideoFormat` 换成 `VSAMPLE_CTRL` 的映射号与每像素位数，表里没有的组合（6 位、12 位、16 位与不认识的编码）返回不合法，开视频流时拒绝并写出取值。系统选中哪一种编码与位深由[目标 2 的线路格式位](../target/design.md)决定，VP0 按同一组取值输出。
- MSA 的 MISC0、MISC1 按编码取颜色格式、按位深取每分量位数；4:4:4 与 4:2:2 写 BT.709 那一组，4:2:0 的颜色格式是 0（色度由 VSC SDP 带过去）。要发 VSC SDP 时置 MISC1 的 bit6。
- 平均每 TU 字节数、初始阈值与行消隐的链路符号数按每像素位数算：`t1` 按位深与编码取（8 位时 4:2:2 用 `1000 ÷ 2`、其余用 `3000 ÷ 16`；10 位时 4:2:2 用 `2000 ÷ 5`、其余用 `4000 ÷ 15`），4:2:0 的 `t2` 除以像素时钟的一半 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1299-1381]。主机单测按 1920×1080@60（RGB 8 位与 10 位、4:4:4 10 位、4:2:2 8 位与 10 位）、3840×2160@60 的 CEA 时序（4:2:0 8 位与 10 位）与 CVT 缩减消隐时序（RGB 10 位）逐项核对。
- 链路带宽按"像素时钟 × 每像素位数 ÷ 8"判（见"链路训练"第 2 条），4:2:2 与 4:2:0 的同一模式能装在更窄的链路上。RGB 8 位时与改前的 24 位口径相同。
- VSC SDP 写组 1、只在竖消隐发：SDP 头 `00 07 05 13`（修订号 5、长度 `0x13`），DB16 是像素编码（高 4 位）与色度（低 4 位），DB17 是每分量位数（bit3:0）与动态范围（bit7）。色度与动态范围按编码取：RGB 用 `DP_COLORIMETRY_DEFAULT`（sRGB）与 VESA，YCbCr 用 BT.709 与 CTA；HDR 的 BT.2020 色度由时序的 `Colorimetry` 传入，动态范围仍按编码取 [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:3609-3670][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2302-2385]。
- 发 VSC SDP 的条件（4:2:0 或 HDR，且对端支持色度扩展）由目标 2 的模式表定，结果放进时序的 `Vsc`。对端不支持时 `RkgDpVideoEnable` 按不发处理：MSA 的 VSC 位与组 1 的使能一起不置，并写一行日志。`Vsc` 为 0 时清组 1 在两个控制寄存器里的使能位，上一次模式留下的 VSC 不再发。
- 对端是否支持色度扩展由 `RkgDpDetect` 读 DPCD `0x2210`（`DPRX_FEATURE_ENUMERATION_LIST`）的 bit3 定；DPCD 版本低于 1.3 时不读、按不支持处理，读失败按 0 并写一行 [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:3585-3599]。
- 时序不满足"行前肩为偶数、行同步不小于 9、行后肩不小于 16"时，该模式在模式表阶段被过滤，本模块不改时序（见[显示目标接入的设计](../target/design.md)）。
- 控制器只支持单流（见 [DP 多流](../mst/README.md)）；对端是多流转接头时读 `DP_MSTM_CAP`，留有多流使能位时写 `DP_MSTM_CTRL` = 0，仍按单流训练与输出。能力读取位于 DPCD 能力解析之后、`SINK_COUNT` 读取之前；DPCD 版本低于 1.2 时不访问这两个字节。

## DPA-OUT-CTRL-AUDIO 音频输入与音频 SDP

音频输入的格式固定为 I2S、2 声道、16 位，每次打开视频流之后写一次，不随音频流的开关改寄存器。为什么固定、为什么在开流之后写，见 [DP 音频的设计](../audio/design.md)；寄存器与 SDP 的外部事实见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#音频与%20SDP)。

1. `AUD_CONFIG1` 掩码写四个字段：`NUM_CHANNELS` 写 2 声道、`AUDIO_DATA_WIDTH` 写 16、`AUDIO_DATA_IN_EN` 只有 bit0、`AUDIO_INF_SELECT` = 0（I2S）。时间戳版本号保持复位值 `0x12`，`AUDIO_PACKET_ID`、`AUDIO_MUTE` 与 `HBR_MODE_ENABLE` 不动。
2. `SDP_VERTICAL_CTRL` 置 bit0（时间戳 SDP）与 bit1（音频流 SDP）；`SDP_HORIZONTAL_CTRL` 置 bit1。
3. 组 0 写音频信息帧：9 个字里字 0 是 SDP 头 `0x481B8400`，字 1～3 是信息帧头之后 10 字节载荷（2 声道时字 1 是 `0x00000001`），字 4～8 为 0；只在竖消隐发。
4. 记 `AudioOn` = 1。

- 写一组 SDP 的次序：先清这一组在两个控制寄存器里的使能位，写 9 个字，再按参数置位（非手动模式下改写之前要先关该组）。
- 组号固定分配：组 0 音频信息帧、组 1 VSC、组 2 HDR 静态元数据。音频这一节只写组 0；组 1 在打开视频流时由 `RkgDpVideoEnable` 写，组 2 留给 HDR 一侧。`RkgDpSdpWrite` 与 `RkgDpSdpDisable` 收 0～2 三组。
- 控制寄存器的写之后读回核对，不一致时写一行（偏移、写入值、读回值；掩码写另写掩码）。`SDP_REGISTER_BANK`（`0x0600` 起）按只写寄存器处理，只写不读、不做读回核对：参考驱动的可读寄存器表不含这一段，写组寄存器时也只写不读，见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#寄存器)。因此组 0 的字 0、字 1（控制器偏移 `0x600`、`0x604`）不再写读回不一致的警告；这两个偏移是控制器寄存器，不是同号的 DPCD 地址 `0x600`（`SET_POWER`）。组内容是否发出由对端核对。
- 关音频：清 `AUDIO_DATA_IN_EN`、竖消隐的时间戳与音频流位、横消隐的音频流位、组 0 在两个控制寄存器里的使能位。
- 关输出与下电做的控制器软复位会清掉音频配置与 SDP 寄存器组，`RkgDpOutputOff` 与 `RkgDpPowerOff` 都把 `AudioOn` 清 0；下一次打开视频流之后重写。
- 锁：四个入口自己持 `Dp->Lock`，控制器未上电时一笔不写并回 `STATUS_DEVICE_NOT_READY`。持 `Disp->Lock` 时不能调它们（见"并发与加锁"）。
- 打开的条件（EDID 有 CTA 扩展块且声明基本音频）与调用点（开流之后）归[显示目标接入](../target/README.md)，日志行见 [显示目标接入的日志](../target/reference.md#日志行)。

## DPA-OUT-CTRL-WATCH IRQ_HPD 与链路守护

- 触发：连接器接口状态的 `IrqHpdSeq` 比 `LastIrqHpdSeq` 大；或链路训练通过后每 1 s 一次。
- 读 DPCD `0x0200`～`0x0205`：`SINK_COUNT` 变为 0 时按拔出处理；`DEVICE_SERVICE_IRQ_VECTOR` 非 0 时写回清除并写日志；链路健康用 `0x202`～`0x204` 判：每条通道的时钟恢复、通道均衡与符号锁定都在，且 `0x204` bit0 的通道间对齐为 1。`0x204` bit7 是 `LINK_STATUS_UPDATED`，只表示寄存器组刚更新，不参与健康判断 [参考: ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h:824-831]。因此 `77 77 80` 是丢失（缺通道间对齐），`77 77 81` 与 `77 77 01` 都是健康链路。
- 原因：UcmTcpciCx 的通知里没有 IRQ_HPD（见 [Windows Type-C 连接器框架](../../../external/windows-typec/README.md#硬件请求)），每秒一次的守护保证链路丢失后最迟 1 s 内重训。代价：链路训练通过期间每秒 6 字节的 AUX 读。开发板实测：显示器没有发 IRQ_HPD（`irq-hpd=0`），链路丢失都由每秒一次的读发现。
- 链路丢失的日志写 `0x202`～`0x204` 三个字节与距最近一次训练通过的毫秒数，再写 `retraining`。毫秒数用与日志行首相同的 100 ns 时钟计算。
- 重训从配置链路开始做完整训练；视频流保持打开。守护重训的起始速率取当前训练档（降过速的保持降后的值），第一次点亮与换模式仍从本次可用的上限开始；失败后的降速只降速率、不降通道，与参考实现相同 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:870-954][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1830-1857]。
- 重训成功：训练记录、速率与时刻更新，视频流不中断，守护下一拍继续按健康链路读。
- 重训失败：参考实现只写 `Retrain link failed`，不关链路、不报告断开，也没有后续恢复路径 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1859-1880]。本驱动不采用这个终点：训练入口已经清掉"训练通过"，继续等不会改变状态。控制器把失败阶段与状态码交给显示目标；显示目标按同一份断开收尾先停 VP0、关视频流与发送、组合 PHY 下电、控制器复位并下电，再把目标 2 报告为断开。断开原因写失败阶段与状态码（例如 `link retraining failed at link-configure (ntstatus 0xc00000b5)`），随后连接态在同一行写 `connected 1 -> 0`；热插拔拍按有预算的退避重走完整接上，成功时系统看到清楚的断开之后再一次连接。
- AUX 读链路状态失败不是重训失败：链路保持原样，下一拍再读；AUX 层写地址、状态码与重试次数，守护只在（阶段，读数）变化时补一行说明。

## DPA-OUT-CTRL-OFF 关输出

1. `VSAMPLE_CTRL` 清视频流使能。
2. HPD 为高时 DPCD `SET_POWER` 写 D3。
3. `PHYIF_CTRL` 关发送；接口调 `DpPhyPowerOff`。
4. `SOFT_RESET_CTRL` 置控制器复位、等 10 µs、清零；按"上电与下电"第 5、6 步重写 `CCTL` 与中断屏蔽。

- 关输出不访问 VOP2；视频端口的待机与接口位由显示目标接入负责，顺序为先停视频端口再关 DP 输出 [推断]。
- 第 3 步之后 `PhyOn` 为 0。控制器未上电时不写控制器寄存器，但记录仍是 `PhyOn` = 1 时仍调 `DpPhyPowerOff` 并清记录：组合 PHY 的生命周期不随控制器复位自动消失。
- `RkgDpPowerOff` 只让控制器进复位、关两个时钟门，不关组合 PHY、不清 `PhyOn`：调用方要先关输出再下电。接上失败、换模式失败、断开与停止设备都按这个次序；否则 `PhyOn` 为 1 时 `RkgDpDetect` 不再调 `DpPhyPowerOn`，连接器在两次接上之间重新初始化组合 PHY（换方向或引脚分配）会把 DP 侧下电，这时留下的 `PhyOn` = 1 使下一次训练的设速率被连接器拒绝（`dp side not powered`）。

## 并发与加锁

- IRQL：全部 PASSIVE。AUX 每 50 µs 忙等读一次应答位，DEFER 之后忙等 500 µs；训练中的等待不足 1 ms 时忙等，1 ms 起用 `KeDelayExecutionThread`。
- `Dp->OpLock`（`RKG_LOCK`/KMUTEX，只在 PASSIVE 使用）串行目标 2 的慢操作：热插拔拍的接上/断开/守护、换模式、子设备电源、停止输出、拓扑摘除与 AUX 系统接口的真实传输。锁序固定`DpOpLock → Disp->Lock → Dp->Lock → Dp->AuxLock`；`Conn->Lock`与连接器内部锁只作下游叶子锁，不反向嵌套。
- `Dp->Lock`：保护状态字段。`Dp->AuxLock`：串行化单笔 AUX。顺序：先 `Dp->Lock` 后 `Dp->AuxLock`；持 `Disp->Lock` 时不调本模块的任何会发 AUX 的函数。
- 连接器接口的调用不在任何自旋锁内进行。调组合 PHY 的三处（`RkgDpPhyPower`、`RkgDpApplyVoltages`、`RkgDpLinkConfigure`）不再直接读接口表，也不直接调绑定模块的函数：经 `Dp->PhyOps` 调绑定模块登记的包装，`Conn` 与 `PhyOps` 成对登记，任一为 NULL 按未绑定；`Dp->Conn`只指向`RKG_DPCONN`包装对象，包装里先取`EX_RUNDOWN_REF`，再在`Conn->Lock`内复制本代`Bound`与接口表，锁外调用并释放 rundown。解绑先在`Conn->Lock`内清`Bound/File/Device`，放锁后取得一次`Dp->OpLock`，在锁内清控制器指针并让链路/缓存状态整组失效；之后放开`OpLock`，不持锁等待 rundown 归零，才注销事件、释放接口与文件对象。因此 rundown 继续保护接口表内存，`OpLock`另把训练、接上/断开、系统 AUX 与状态失效串行成整次操作。
- 本模块的调用方（显示目标接入的接上、断开、链路守护、换模式、子设备电源、离开 D0 的关输出、HDR 元数据的定时写入，以及 AUX 系统接口）进入时都不持 `Disp->Lock`。
- AUX 系统接口的`Powered/PhyOn`快照与真实传输在同一次`OpLock`持有期内完成，断开或停止不能在判定之后、第一笔 AUX 之前断电；E-DDC 整串计划也在同一把锁里，驱动自己的 EDID 重读不能在两步之间改写段指针。代价是系统 DDI 可能等一次训练或 EDID 读（数百毫秒量级），但所有入口都是 PASSIVE，且没有反向锁序。
- `Dpcd/CapsValid/Edid/EdidLen`的写侧按整代发布：读能力先把整组能力在`Dp->Lock`内置无效，AUX 只写本地副本，成功后 16 字节能力区、解析结果、速率/通道数、MST 字节与`VscOk`在同一把锁内复制，`CapsValid`最后置位；EDID 同样先清`EdidLen`、读满本地缓冲，传完并放开`AuxLock`后在`Dp->Lock`内一次复制并写长度。DXGK 的缓存命中判定与复制也持`Dp->Lock`，ARM64 的弱序不会把半代缓存拼给系统。真实 AUX 传输仍由`OpLock`串行，不因为缓存发布而缩短。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| DP 控制器的代码放在 GPU 内核驱动里 | DP 是 VOP2 的一个输出接口，模式设置、扫描地址、蓝屏画面与停机交回都在 GPU 内核驱动的显示代码里；设计将 DP 定为第三个显示目标 | 单独的显示驱动或间接显示驱动 | [USB-C DisplayPort 输出](../../README.md) |
| AUX 用轮询，不加 DP 中断资源 | 当 AUX 在 DDI 的 PASSIVE 路径里调用时，轮询 10 ms 以内即可返回，不需要 DPC 与事件。HDMI 口的 DDC 也是轮询。HPD 不经 DP 控制器的中断 | 加 GSIV 193 并在 ISR 里完成 AUX | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwDpLib.c:377-443] |
| `FORCE_HPD` 置 1，HPD 以连接器驱动的事件为准 | 当 DP 经 Type-C 交替模式输出时，没有物理 HPD；HPD 电平与 IRQ_HPD 在 PD 消息里 | 读控制器的 `HPD_STATUS`（依赖 GRF 模拟位与模拟脉冲） | [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2888-2900] |
| 每秒读一次链路状态作为 IRQ_HPD 的补充 | 当 UcmTcpciCx 不转交 IRQ_HPD 时，显示器请求重训的信号会丢失 | 仅依赖 IRQ_HPD | [SDK: km/UcmTcpci/1.0/UcmTcpciPortControllerRequests.h:171-174] |
| 仅做完整训练 | 快速训练依赖上一次训练有效，失败时仍要完整训练；省下的时间在接上时可以忽略 | 支持快速训练 | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1015-1037] |
| 训练从最高速率开始，失败时降速 | 从够用的最低速率开始时，降一档带宽必然不够，降速重试形同虚设；从最高速率开始才有可降的余地，也与参考实现的次序相同 | 从够用的最低速率开始 | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:870-954] |
| 停用 DP 时不关 `PD_VO0` | 当 `PD_VO0` 断电时组合 PHY 无法写 VO0 GRF 的 HPD 模拟位与通道选择 | 拔出时关 `PD_VO0` | [推断] |
