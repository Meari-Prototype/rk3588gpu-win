# DesignWare DP 发送控制器

本文件记录 RK3588 的 DP 发送控制器（Synopsys DesignWare DP TX，下称 DP 控制器）的地址、时钟与复位、寄存器、AUX 传输、热插拔、链路训练、视频参数、音频与 SDP，以及它与 VOP2 视频端口的连接方式。

- 文档号：`EXT-DWDP`。
- 使用这些事实的模块：[DP 控制器与链路训练](../../usbc-dp/output/controller/README.md)（`DPA-OUT-CTRL`）、[显示目标接入](../../usbc-dp/output/target/README.md)（`DPA-OUT-TGT`）。本项目的做法写在这些模块的文档里，本文件不写。
- 本文件的外部参考源码路径以工作区上级目录为根。"主线驱动"指 `ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c`（Linux 7.4-rc1，GPL-2.0，版权 Rockchip 2025），"瑞芯微驱动"指 `ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c`（开发板 Armbian 的内核 6.1.115），"固件驱动"指 `edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwDpLib.c`。

## 地址、中断、时钟与复位

| 项 | DP0 | 依据 |
|---|---|---|
| 寄存器窗口 | `0xFDE50000`，长 `0x4000` | [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1838-1841] |
| 中断 | GIC SPI 161，电平高有效；GSIV 193 | [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1841]；开发板实测（Armbian 的中断表）：`GICv3 193 Level fde50000.dp` |
| 电源域 | `PD_VO0` | [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1849] |
| APB 时钟 `pclk_dp0` | CRU `GATE_CON56`（`+0x8E0`）bit4 | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:1823-1824] |
| AUX 时钟 `clk_aux16m_0` | GPLL 分频，`CLKSEL_CON117` bit7:0；门 `GATE_CON56` bit2；设备树指定 16 MHz | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:1887-1889][参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1842-1843]；开发板实测（Armbian 的时钟表）：15 840 000 Hz |
| `clk_dp0`（HDCP） | `GATE_CON56` bit8 | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:1831-1832] |
| 复位 `SRST_DP0` | CRU `SOFTRST_CON56`（`+0xAE0`）bit8 | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/rst-rk3588.c:565][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwDpLib.c:1834-1847] |
| PHY | 组合 PHY0 的 DP 侧 | [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1848] |

- `PD_VO0` 的请求位、上电完成位与 VO0 的根时钟见 [RK3588 USB 与 DP 组合 PHY](../rk3588-usbdp-phy/README.md#地址与相关块)。VO0 的根时钟在 `GATE_CON55`：bit0 `aclk_vo0_root`、bit1 `hclk_vo0_root`、bit3 `pclk_vo0_root` [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:1807-1819]。
- DP1 在 `0xFDE60000`，本板不使用 [参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:213]。

## 寄存器

RK3588 的 `DPTX_CONFIG_REG1`（`0x0100`）为只读寄存器，复位值 `0x02212D0D`。bit18:16 `NUM_STREAMS` = 1（SST），bit21:19 `MP_MODE` = 4（四像素模式）；TRM 的功能列表明确写明不支持多流。版本寄存器 `VERSION_NUMBER`（`0x0000`）、`VERSION_TYPE`（`0x0004`）也为只读。这里的值均为 TRM 复位值，不是开发板实测值。[参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:31-58][参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:486-490][参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:669-733]

主线驱动的定义 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:32-185]：

| 偏移 | 名称 | 本项目用到的位 |
|---|---|---|
| `0x0200` | `CCTL` | bit4 `FORCE_HPD`；bit2 `DEFAULT_FAST_LINK_TRAIN_EN`；bit1 `ENHANCE_FRAMING_EN`；bit0 `SCRAMBLE_DIS` |
| `0x0204` | `SOFT_RESET_CTRL` | bit5 视频；bit4 AUX；bit1 PHY；bit0 整个控制器 |
| `0x0300` | `VSAMPLE_CTRL` | bit22:21 像素模式（0 单像素、1 双像素、2 四像素）；bit20:16 视频格式映射；bit5 视频流使能 |
| `0x030C` | `VINPUT_POLARITY_CTRL` | bit1 行同步极性；bit0 场同步极性 |
| `0x0310`～`0x0320` | `VIDEO_CONFIG1`～`5` | 有效区、消隐、同步宽度、前肩；平均每 TU 字节数与初始阈值 |
| `0x0324`～`0x032C` | `VIDEO_MSA1`～`3` | MSA 的起点与 MISC0、MISC1 |
| `0x0330` | `VIDEO_HBLANK_INTERVAL` | bit16 使能；bit15:0 行消隐的链路符号数 |
| `0x0400` | `AUD_CONFIG1` | bit29:24 `AUDIO_TIMESTAMP_VERSION_NUM`（DP 1.3 起写 `0x12`）；bit23:16 `AUDIO_PACKET_ID`；bit15 `AUDIO_MUTE`；bit14:12 `NUM_CHANNELS`（0 = 1 声道、1 = 2 声道、其余 = 8 声道）；bit10 `HBR_MODE_ENABLE`；bit9:5 `AUDIO_DATA_WIDTH`（16～24 直接写位宽本身）；bit4:1 `AUDIO_DATA_IN_EN`（每位一对声道）；bit0 `AUDIO_INF_SELECT`（0 = I2S、1 = SPDIF）。复位值 `0x12001202` |
| `0x0500` | `SDP_VERTICAL_CTRL` | bit31 固定优先级仲裁；bit30 关外部 SDP；bit24 用组 1～4 拼 128 字节 SDP；bit19:2 第 0～17 组寄存器在竖消隐的使能；bit1 音频流 SDP；bit0 音频时间戳 SDP |
| `0x0504` | `SDP_HORIZONTAL_CTRL` | 同上，管横消隐；bit30:20 保留，没有 128 字节 SDP 那一位 |
| `0x0600` 起 | `SDP_REGISTER_BANK` | 每组 9 个 32 位寄存器：第 1 个是 SDP 头（HB0～HB3），其余 8 个是载荷；组数由 `DPTX_NUM_SDP_REGISTER_BANKS` 给出 |
| `0x0A00` | `PHYIF_CTRL` | bit20:17 PHY 电源状态（0 = P0、3 = P3）；bit11:8 各通道发送使能；bit7:6 通道数（写通道数 ÷ 2）；bit3:0 训练图样 |
| `0x0B00` | `AUX_CMD` | bit31:28 请求类型；bit27:8 地址；bit4 仅地址（零长度 I2C）；bit3:0 长度减 1 |
| `0x0B04` | `AUX_STATUS` | bit23:19 读到的字节数加 1；bit17 超时；bit7:4 应答 |
| `0x0B08`～`0x0B14` | `AUX_DATA0`～`3` | 最多 16 字节，小端 |
| `0x0D00` | `GENERAL_INTERRUPT` | bit6 视频 FIFO 溢出；bit1 `AUX_REPLY_EVENT`；bit0 `HPD_EVENT`。写 1 清除 |
| `0x0D04` | `GENERAL_INTERRUPT_ENABLE` | 同上，1 = 打开 |
| `0x0D08` | `HPD_STATUS` | bit11:9 HPD 状态（7 = 已插入）；bit8 HPD 电平；bit2 拔出事件；bit1 插入事件；bit0 IRQ_HPD 事件。事件位写 1 清除 |
| `0x0D0C` | `HPD_INTERRUPT_ENABLE` | bit2 拔出、bit1 插入、bit0 IRQ_HPD |

- `SDP_REGISTER_BANK` 按只写寄存器处理，不做写后读回核对。主线驱动与瑞芯微驱动的可读寄存器表都在 `SDP_STATUS_EN`（`0x0510`）之后直接接 `PHYIF_CTRL`，不含 `0x0600` 起的这一段，写组寄存器时只写不读 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1931-1946][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5647-5668][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5248-5291]。TRM 的寄存器说明把它标为 RW [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:1958-1980]。开发板日志里的 `register 0x600: wrote 0x481b8400, read back 0x00000000` 与 `register 0x604: wrote 0x00000001, read back 0x00000000` 两行不是有效的写后读回证据：产生这两行的辅助函数只发了读，没有先发写。因而"读回恒为 0"不能用这两行作证；本项目按参考驱动的可读表与写法则处理，组内容是否发出只能从对端核对。
- 控制器寄存器 `0x0600`（`SDP_REGISTER_BANK`）与 DPCD 地址 `0x600`（`SET_POWER`）同号，属于两个地址空间。
- 训练图样编号：0 无、1～4 为 TPS1～TPS4 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:367-378]。
- 寄存器窗口的最后一个寄存器是 HDCP 段的 `0x3630` [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:250-252]。

## AUX 传输

主线驱动的 `dw_dp_aux_transfer` [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1457-1517]：

1. 一次最多 16 字节。写请求先把数据按小端写进 `AUX_DATA0`～`3`。
2. 写 `AUX_CMD`：长度大于 0 时写"长度减 1"，长度为 0 时置"仅地址"；请求类型与地址同时写入。写入即发起传输。
3. 等 `GENERAL_INTERRUPT.AUX_REPLY_EVENT`，主线驱动等 10 ms，超时返回 `-ETIMEDOUT`。
4. 读 `AUX_STATUS`：bit17 为 1 时返回 `-ETIMEDOUT`，不看应答位；否则 bit7:4 是应答（ACK、NACK、DEFER）。
5. 读请求且应答为 ACK 时，`AUX_STATUS.bit23:19` 减 1 应等于请求长度，再从 `AUX_DATA` 读出数据。I2C 读的字节数不符时返回 `-EBUSY`。

- 传输函数本身不重发，重发在 DRM 的 AUX 辅助层：
  - 原生请求（读写 DPCD）：任何失败都重发，连同第一次共 32 次。上一次是超时时立即重发，其余失败（NACK、DEFER、ACK 但字节数不符）等 500～600 µs 再发；全部失败时返回第一次的错误。源码注释写明 DP 规范没有给出原生请求的重试建议，原先的 7 次对实际的显示器不够 [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:590-650][参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:562]。
  - I2C-over-AUX：原生 DEFER 与 I2C DEFER 等 500～600 µs 重发，至少 7 次（源码注释引 DP 1.2 第 2.7.7.1.5.6.1、2.7.7.1.6.6.1 节）；`-EBUSY` 直接重发；超时与 NACK 立即失败 [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:1991-2091]。
- 开发板实测的一次应答超时：`AUX_STATUS` = `0x78060000`（bit17 为 1，读到的字节数与应答都是 0），出现在设链路速率之后的第二笔 DPCD 写（`0x107` 两字节）。
- 固件驱动用轮询代替中断等待应答 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwDpLib.c:377-443]。
- 固件驱动经 I2C-over-AUX 读 EDID：段地址 `0x30`、偏移地址 `0x50`，每次 16 字节，收到 DEFER 时重试 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwDpLib.c:1460-1549]。
- PHY 上电后要等 10 ms 再发 AUX，见 [RK3588 USB 与 DP 组合 PHY](../rk3588-usbdp-phy/README.md#上电与下电)。

## 热插拔

- 有物理 HPD 输入时，控制器自己判断插入、拔出与 IRQ_HPD，结果在 `HPD_STATUS`，经 `GENERAL_INTERRUPT.HPD_EVENT` 报中断 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1394-1406][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1882-1932]。
- `CCTL.FORCE_HPD` 置 1 时控制器视为 HPD 一直为高，AUX 与链路可以工作。瑞芯微驱动在 Type-C 交替模式下置这一位，HPD 状态改由软件按 PD 消息给出 [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2888-2900][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5940-5952]。
- 另一条路是 VO0 GRF 的 HPD 模拟位，见 [RK3588 USB 与 DP 组合 PHY](../rk3588-usbdp-phy/README.md#GRF%20字段)。
- 收到 IRQ_HPD 时，瑞芯微驱动读 DPCD 的服务中断向量与链路状态：链路状态不对时重新训练；否则按测试请求处理 [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:4992-5009][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5060-5090]。主线驱动判断是否重训的条件是"上一次训练成功且读到的链路状态不满足通道均衡" [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1599-1612]。两份驱动都只在 IRQ_HPD（短脉冲）时检查链路，不定时读。
- 重训调与点亮相同的 `dw_dp_link_train`：对端支持快速训练且上一次训练有效时先快速训练，否则（或快速训练失败时）从配置链路开始做完整训练。速率与通道数取当前值，降过速的保持降后的值；视频流不关 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1015-1037][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1830-1857]。
- 重训失败时两份驱动都只写一行警告（`Retrain link failed`），不降参数再试、不关链路、不报告断开。完整训练开头清掉上一次的训练记录，之后"上一次训练成功"不再成立，再来的 IRQ_HPD 也不重训；链路停在失败的状态，直到下一次长 HPD 由上层重新设模式 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1859-1880][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:898-954][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:4426-4439][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5091-5096]。`dw_dp-rockchip.c` 只有平台数据与时钟、复位，没有链路维护 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/dw_dp-rockchip.c:1-170]。
- 链路状态六字节（DPCD `0x202`～`0x207`）的读法：`0x202`、`0x203` 每通道四位（bit0 时钟恢复、bit1 通道均衡、bit2 符号锁定）；`0x204` bit0 通道间对齐、bit7 `LINK_STATUS_UPDATED`；`0x206`、`0x207` 每通道四位是对端请求的调整值（低两位摆幅、高两位预加重）[参考: ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h:812-846]。开发板实测的 `77 77 80`：四条通道的时钟恢复、通道均衡与符号锁定都在，只缺通道间对齐，按通道均衡不满足判为要重训。

## 链路训练

### 读能力与选参数

[参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:504-546]

- 读 DPCD 能力区（`0x0000` 起）。对端是转接头（分支设备）时读 `SINK_COUNT`，为 0 表示转接头后面没有显示器。
- 链路速率取三者的最小值：平台上限（RK3588 为 HBR3）、PHY 上限、DPCD `MAX_LINK_RATE`。通道数取 PHY 当前可用的通道数与 DPCD `MAX_LANE_COUNT` 的较小值。
- 同时记下增强帧、TPS3、TPS4、快速训练、8b/10b 编码与 0.5% 扩频的支持情况。
- RK3588 的平台数据：最高 HBR3，四像素模式 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/dw_dp-rockchip.c:141-144]。

### 配置链路

[参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:590-656]

1. `PHYIF_CTRL` 的 PHY 电源写 P3。
2. 调 PHY 设速率与通道数（见组合 PHY 的"设速率"）。
3. `PHYIF_CTRL` 写通道数，PHY 电源写 P0，打开各通道的发送。
4. DPCD `LINK_BW_SET`（`0x100`）写速率码，`LANE_COUNT_SET`（`0x101`）写通道数，支持增强帧时同时置增强帧位并置 `CCTL.ENHANCE_FRAMING_EN`。
5. DPCD `DOWNSPREAD_CTRL`（`0x107`）与 `MAIN_LINK_CHANNEL_CODING_SET`（`0x108`）按能力写。

### 完整训练

[参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:679-720][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:778-954]

1. 时钟恢复：控制器发 TPS1，DPCD `TRAINING_PATTERN_SET` 写 1 并关扰码。循环：按当前摆幅与预加重调 PHY，并写 DPCD `TRAINING_LANEx_SET`；等 DPCD 规定的时间；读链路状态。全部通道 CR 完成即成功；对端请求的调整值与上一次相同时计次，连续 5 次失败。
2. 通道均衡：按对端能力发 TPS4、TPS3 或 TPS2（TPS4 时不关扰码）。最多 4 次：调 PHY、等待、读状态；时钟恢复丢失即失败；全部通道均衡完成即成功。
3. 任一步失败时降速：HBR3 → HBR2 → HBR → RBR。降速后的带宽装不下当前模式、或已是 RBR 时，训练失败。降速后从配置链路重来。
4. 结束时关训练图样。

- 摆幅与预加重的调整值取对端在链路状态里请求的值：预加重取请求值，到 3 档置"预加重已到上限"；摆幅取请求值与"3 减预加重"的较小值，到 3 档置"摆幅已到上限"；两者之和因此不超过 3 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:722-776]。组合 PHY 驱动对两者之和大于 3 的取值返回 `-EINVAL` [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1132-1150]。开发板实测的请求 `55 55`（四条通道都是摆幅 1、预加重 1）按原值采用；`bb 99`（通道 0、1 摆幅 3、预加重 2）按上式取摆幅 1、预加重 2。
- 读状态之前的等待：时钟恢复在 DPCD 1.4 起或 `TRAINING_AUX_RD_INTERVAL` 为 0 时等 100 µs，否则等字段值 × 4 ms；通道均衡在字段为 0 时等 400 µs，否则等字段值 × 4 ms [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:238-260][参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:385-415]。
- 快速训练：对端支持且上一次完整训练成功时，依次发 TPS1、TPS2/3/4 各约 0.5～1 ms，读一次状态；不通过时改做完整训练 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:956-1037]。
- 训练前 DPCD `SET_POWER`（`0x600`）写 D0；关链路时写 D3 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1614-1644]。

## 视频参数

主线驱动的 `dw_dp_video_enable` [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1157-1392]：

| 寄存器 | 写什么 |
|---|---|
| `VSAMPLE_CTRL` | 像素模式（RK3588 为四像素）与视频格式映射 |
| `VIDEO_MSA1` | `VSTART` = 总行数 − 场同步起点；`HSTART` = 总列数 − 行同步起点 |
| `VIDEO_MSA2`、`3` | MISC0、MISC1：颜色格式与每分量位数 |
| `VINPUT_POLARITY_CTRL` | 行、场同步为正极性时置位 |
| `VIDEO_CONFIG1` | 有效列数、行消隐；隔行；部分 CEA 模式置 `R_V_BLANK_IN_OSC` |
| `VIDEO_CONFIG2` | 场消隐、有效行数 |
| `VIDEO_CONFIG3` | 行同步宽度、行前肩 |
| `VIDEO_CONFIG4` | 场同步宽度、场前肩 |
| `VIDEO_CONFIG5` | 平均每 TU 字节数（整数与一位小数）与初始阈值，按像素时钟、每像素位数、速率与通道数计算 |
| `VIDEO_HBLANK_INTERVAL` | 使能位；行消隐 × 速率 ÷ 4 ÷ 像素时钟 |
| `VSAMPLE_CTRL` bit5 | 最后置 1，开始输出视频流 |

- 时序限制：行前肩必须是偶数，行同步宽度不小于 9 像素，行后肩不小于 16 像素。主线驱动对不满足的模式修正时序 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1519-1568]。
- 带宽判定：像素时钟（kHz）× 每像素位数 ÷ 8 不超过通道数 × 速率（RBR 162 000、HBR 270 000、HBR2 540 000、HBR3 810 000）[参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:460-472][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1570-1597]。
- 关输出：清视频流使能；对端在时 DPCD `SET_POWER` 写 D3；关发送；PHY 下电；控制器软复位后重新初始化 HPD 与 AUX 中断 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1210-1214][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1614-1627][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1681-1708]。

### 线路格式

- 视频格式映射号（`VSAMPLE_CTRL` 的 bit20:16）取主线输出格式表里枚举的序号：RGB 8 位是 1、10 位是 2；YCbCr 4:4:4 从 5 起（8 位 5、10 位 6），4:2:2 从 9 起（9、10），4:2:0 从 13 起（13、14）；6 位色占 0 与 4 两组 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:340-353]。
- 每像素位数：RGB 与 4:4:4 每分量 n 位是 3n 位，4:2:2 是 2n 位，4:2:0 是 1.5n 位；8 位与 10 位分别是 24、30（RGB 与 4:4:4）、16、20（4:2:2）、12、15（4:2:0）[参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:390-399]。
- 初始阈值的 `t1` 按位深与编码取：四像素模式下 8 位时 4:2:2 用 `1000 ÷ 2`、其余用 `3000 ÷ 16`，10 位时 4:2:2 用 `2000 ÷ 5`、其余用 `4000 ÷ 15`，都再乘通道数；`t2` =（速率 ÷ 4）× 1000 ÷ 像素时钟，4:2:0 除以像素时钟的一半 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1299-1381]。
- MSA 的 MISC0、MISC1 按 `MISC1 << 8 | MISC0` 编号：bit2:1 与 bit4:3 是颜色格式（RGB 取 0；YCbCr 4:2:2 的 BT.709 取 1 与两位 1、4:4:4 的 BT.709 取 2 与两位 1；4:2:0 取 0），bit7:5 是每分量位数（8 位 1、10 位 2、12 位 3、16 位 4），bit14 表示色度在 VSC SDP 里、落在 MISC1 的 bit6 [参考: ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h:44-83][参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1157-1205]。

### VSC SDP

- 何时发：主线只在 4:2:0 时发 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1139-1155]；瑞芯微驱动在 4:2:0 或 HDR 输出、且对端报告支持色度扩展时发 [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2461-2484]。
- 对端能力：DPCD 版本不低于 1.3 且 `DPRX_FEATURE_ENUMERATION_LIST`（`0x2210`）的 bit3 为 1 [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:3585-3599]。
- 头 `00 07 05 13`：HB1 `0x07` 是 VSC SDP，HB2 是修订号 5，HB3 是有效载荷长 `0x13`。载荷只用三个字节：DB16 的高 4 位是像素编码（RGB 0、4:4:4 1、4:2:2 2、4:2:0 3）、低 4 位是色度（缺省 sRGB 0、BT.709 1、BT.2020 R'G'B' 6、BT.2020 Y'C'bC'r 7）；DB17 的 bit3:0 是每分量位数（8 位 1、10 位 2、12 位 3、16 位 4）、bit7 是动态范围（1 = CTA、0 = VESA）；DB18 是内容类型 [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:3609-3670][参考: ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h:1805-1860]。
- 色度与动态范围按编码取：RGB 用缺省色度与 VESA，YCbCr 用 BT.709 与 CTA；HDR 时 RGB 改 BT.2020 R'G'B'、YCbCr 改 BT.2020 Y'C'bC'r，动态范围不变 [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2302-2385]。
- 只经竖消隐发：瑞芯微驱动打包时置竖消隐标志，写组寄存器之后只置 `SDP_VERTICAL_CTRL` 的组使能位 [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2336][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2289-2292]。主线驱动对 VSC 同样只置竖消隐 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1091]。

## 音频与 SDP

### 音频输入

- 两路输入：I2S 与 SPDIF，由 `AUD_CONFIG1.AUDIO_INF_SELECT` 选。I2S 的每个 `i2sdata` 信号带两个声道，四路信号支持到 8 声道，采样频率最高 192 kHz（非 HBR）；每个采样的数据位宽 16～24 位，由 `AUDIO_DATA_WIDTH` 指明，取值就是位宽本身（`5'b10000` 是 16 位、`5'b11000` 是 24 位）[参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:227-293][参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:1648-1745]。
- 2 声道时 `NUM_CHANNELS` 字段写 1、`AUDIO_DATA_IN_EN` 只有最低一位有效；8 声道时 `NUM_CHANNELS` 字段写 7，`AUDIO_DATA_IN_EN` 按哪些声道有采样置位 [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:392-407]。
- 寄存器复位值 `0x12001202`：时间戳版本号 `0x12`、`NUM_CHANNELS` 字段 1（2 声道）、`AUDIO_DATA_WIDTH` = 16、`AUDIO_DATA_IN_EN` 的 bit0 有效 [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:1648-1657][参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:539-540]。

### SDP

- 控制器把 SDP 固定按 32 字节发送，载荷不足时补零；软件把 SDP 头与载荷写进寄存器组，再用 `SDP_VERTICAL_CTRL`、`SDP_HORIZONTAL_CTRL` 决定在哪种消隐区发送 [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:354-365]。
- 不用手动模式时，改写某一组之前要先关掉它的使能位，写完再置位 [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:382-383]。
- 时间戳 SDP 的载荷（`Maud` 与 `Naud`）由控制器生成，软件只需在控制寄存器里置对应的使能位；没有主视频流时每 512 个 BS 符号发一次 [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:384-391]。
- 音频信息帧 SDP：SDP 头为 `00 84 1B 48`（HB1 `0x84` 是音频信息帧，HB2 `0x1B`），载荷从 HDMI 音频信息帧的第 4 字节起（头的 4 字节与校验和不进寄存器）[参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5248-5291]；信息帧本身的字节排法（编码类型、声道数、采样频率、采样位数、声道分配）[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:392-456]。
- 打开音频流的次序：竖消隐的音频流与时间戳位、横消隐的音频流位，然后写组 0 的音频信息帧并置这一组在竖消隐的使能 [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5293-5312]。
- 没有主视频流时，已使能的音频信息帧同样每 512 个 BS 符号发一次 [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:407-409]。

## 与 VOP2 视频端口的连接

| 项 | 内容 | 依据 |
|---|---|---|
| 可接的视频端口 | VOP2 的 `SYS_DSP_INFACE_EN`（`0x028`）bit13:12 `dp0_port_sel` 选 VP0、VP1、VP2：`00`、`01`、`1x` | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5018-5028] |
| 设备树的端点 | dp0 的输入端口有 VP0、VP1、VP2 三个端点 | 开发板实测（Armbian 的运行设备树）：三个端点里启用的是 VP2 |
| 接口使能 | `DSP_IF_EN` bit0 | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h:697] |
| 同步极性 | `DSP_IF_POL`（`0x030`）bit10:8 | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h:712] |
| 写法 | 读改写 `DSP_IF_EN` 与 `DSP_IF_POL`，与 HDMI 的接口位同在这两个寄存器 | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1770-1795] |
| 像素时钟 | DP 不用 HDMI PHY 的像素时钟。视频端口的 `dclk_out` = 像素时钟 ÷ 4（YUV420 时 ÷ 8），`dclk` 取能整除且不超过 600 MHz 的值，`VP_CLK_CTRL` 的 bit3:2 写输出分频 | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1563-1625] |
| 视频端口的最大尺寸 | VP0、VP1、VP2 为 4096×2304，VP3 为 2048×1536 | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1056-1090] |

- 各视频端口的 `dclk` 来源：`dclk_vop0`、`dclk_vop1`、`dclk_vop2` 可选本口的 `dclk_vopN_src`（GPLL、CPLL、V0PLL、AUPLL 之一再分频）或两路 HDMI PHY 的像素时钟；`dclk_vop3` 仅可选 GPLL、CPLL、V0PLL、AUPLL [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:505-507][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2099-2122]。
- V0PLL 的配置寄存器在 CRU `PLL_CON(88)` 起（`+0x160`），模式选择在 `MODE_CON0` bit5:4；锁相环参数表与算式在 `clk-rk3588.c` 的 `rk3588_pll_rates` 与 `clk-pll.c` [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:24-30][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:660-662]。
- 开发板实测（Armbian，DP 未接）：V0PLL 停在 24 MHz（旁路），`dclk_vop2_src` 由它分出 12 MHz。

## UEFI 固件的 DP 输出

- ROCK 5T 的固件把 DP0 列在显示接口里，与 HDMI0、HDMI1 一起 [参考: edk2-rock5t/port/ROCK5T/ROCK5T.dsc:113-117]。
- 固件把所有显示接口都接在 VP2 上 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/LcdGraphicsOutputDxe.c:379-384]。DP0 的接口位按同一个视频端口号写 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:1527-1552]。
- 固件判断 DP 有没有接显示器的依据是 `HPD_STATUS` 的状态为"已插入"；不是时视为没接 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwDpLib.c:1691-1719]。本板的 DP0 没有物理 HPD 线：可作 `DP0_HPDIN` 的引脚之一 `GPIO0_C4` 在本板接 SBU 直流偏置（原理图第 6 页）。因此固件在开机时不点亮 DP0 [推断]。
- 固件不执行 PD 协商，转接头或显示器不会进入 DP 交替模式 [推断]。

## 现有驱动

| 驱动 | 版本 | 说明 | 许可证 |
|---|---|---|---|
| 主线 `dw-dp.c` 与 `dw_dp-rockchip.c` | Linux 7.4-rc1 | 单流；HPD 来自控制器自己的 HPD 输入；没有 Type-C 交替模式的 HPD 路径 | GPL-2.0 |
| 瑞芯微 `dw-dp.c` | 6.1.115 | 多流、HDCP、音频；Type-C 交替模式下置 `FORCE_HPD`，HPD 由 Type-C 框架给出 | GPL-2.0 |
| 固件 `DwDpLib.c` | 本地 `edk2-rk3588` | 由 U-Boot 移植；HPD、EDID、链路训练 | GPL-2.0-or-later（文件头声明可经作者同意改为 BSD-2-Clause-Patent）[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwDpLib.c:1-20] |

本项目仅阅读上述代码以核对事实，不复制代码。

## 术语

| 术语 | 定义 |
|---|---|
| AUX | DP 的辅助通道，用于读写显示器的 DPCD 与经 I2C-over-AUX 读 EDID |
| DPCD | 显示器侧的 DP 配置数据寄存器区 |
| TPS1～TPS4 | 链路训练图样 |
| CR、EQ | 链路训练的时钟恢复与通道均衡两个阶段 |
| MSA | 主流属性：随视频流发给显示器的时序与格式描述 |
| TU | 传输单元：链路上承载视频数据的固定长度分组 |
| SST、MST | 单流与多流传输 |
