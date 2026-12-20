# 接收控制器的寄存器与序列

本文件列出 RK3588 HDMI 接收控制器的寄存器偏移与位，以及 Linux 驱动在上电、PHY 配置、EDID、热插拔、锁定、时序识别、帧 DMA 与音频各阶段的寄存器序列。地址、时钟、复位、引脚与能力上限见 [README.md](README.md)。

- 文档号：`EXT-HRX-REG`。
- 本文件的 `[参考: …]` 中，`snps_hdmirx.c` 与 `snps_hdmirx.h` 指 `ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/` 下的文件（Linux 7.4-rc1）；`rk_hdmirx.c` 指 `ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c`（瑞芯微 `develop-6.1`）。路径以工作区上级目录为根。

## 访问规则

- 偏移相对寄存器窗口基址 `0xFDEE0000`，每个寄存器 32 位。
- 接收控制器的寄存器没有写使能位，驱动按"读、改、写"修改部分位 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:187-218]。
- 中断寄存器四个一组：状态、屏蔽（`MASK_N`，1 = 打开）、清除、强制，偏移依次为 `+0x0`、`+0x4`、`+0x8`、`+0xC`。写清除寄存器之前先读一次状态寄存器 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:612-621]。DVI 模式下清除要写两次才生效 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:630-634]。
- 中断处理函数读出状态后再与屏蔽寄存器相与 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1933-1950]。因此状态寄存器记录事件，不受屏蔽位影响 [推断]。未验证。
- 访问 EDID 存储之后，必须把 `DMA_CONFIG11` 的读使能与写使能都清 0，否则会影响其他寄存器的读写 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:590-597]。

> 警告：读写接收控制器的寄存器之前，先确认 `PD_VO1` 已上电、`PCLK_HDMIRX` 与 `PCLK_S_HDMIRX` 的门控已打开、`SRST_P_HDMIRX` 已撤销。否则总线不应答，整机停止响应；开发板没有看门狗，只能断电重启恢复。开发板实测：HDMI 输出控制器的时钟与电源域都打开时，读它的部分偏移仍会使整机停止响应，见[视频单元的硬件事实](../../video/platform/platform.md)。因此第一次访问接收控制器时，仅读两份 Linux 驱动在同一阶段读过的偏移。

## 控制与状态寄存器

| 偏移 | 名称 | 位 | 含义 | 依据 |
|---|---|---|---|---|
| `0x0020` | `GLOBAL_SWRESET_REQUEST` | 12 `DATAPATH_SWRESETREQ` | 锁定后复位数据通路 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:75-76] |
| `0x0024` | `GLOBAL_SWENABLE` | 21 PHY 控制、16 CEC、13 TMDS、12 数据通路、11 包 FIFO、9 音频、8 音视频处理、0 主单元 | 各子模块的使能 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:77-85] |
| `0x0028` | `GLOBAL_TIMER_REF_BASE` | `[31:0]` | 写参考时钟的频率（Hz）。两份驱动都写 428571429，只写不读；写入后 `MAINUNIT_0` 的 bit26 表示已锁定 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:86][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:993-1008] |
| `0x0050` | `CORE_CONFIG` | bit0 | HPD 输出电平。驱动写 0 或 1 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:546-548] |
| `0x0060` | `CMU_CONFIG0` | `[30:16]` TMDS 时钟稳定判定余量，`[11:9]` 音频时钟稳定判定余量 | 主线写 2 与 1 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:88-92] |
| `0x007C` | `CMU_STATUS` | bit4 `TMDSQPCLK_LOCKED_ST` | TMDS 时钟已锁定 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:93-94] |
| `0x0084` | `CMU_TMDSQPCLK_FREQ` | `[31:0]` | TMDS 时钟频率，单位 4 kHz（驱动按 读数 × 4 × 1000 Hz 计算） | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:458-459] |
| `0x00C0` | `PHY_CONFIG` | `[24:23]` `LDO_AFE_PROG`、21 `LDO_PWRDN`、16 `TMDS_CLOCK_RATIO`、15 `RXDATA_WIDTH`、`[11:9]` `REFFREQ_SEL`、8 `HDMI_DISABLE`、1 `PHY_PDDQ`、0 `PHY_RESET` | PHY 的控制 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:96-106] |
| `0x00C8` | `PHY_STATUS` | 1 `HDMI_DISABLE_ACK`、0 `PDDQ_ACK` | PHY 的应答 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:107-109] |
| `0x00E0` | `PHYCREG_CONFIG0` | `[1:0]` | 3 = 经 CR 并行接口访问 PHY 寄存器 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:110-112] |
| `0x00E4`～`0x00F4` | `PHYCREG_CONFIG1`、`CONFIG2`、`CONTROL`、`STATUS` | 地址、写数据；`CONTROL` bit1 写、bit0 读；`STATUS` bit24 读数有效、`[15:0]` 读数 | PHY 寄存器的间接访问 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:113-121] |
| `0x0150` | `MAINUNIT_STATUS` | bit1 `TMDSVALID_STABLE_ST` | TMDS 数据稳定 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:123-124] |
| `0x0164` | `I2C_SLAVE_CONFIG1` | `[15:8]` SDA 输出保持、`[7:0]` SDA 输入保持 | DDC 从设备的时序，两份驱动都写 `0x80` 与 `0x15`，都在置 HPD 之前，对所有信号源用同一组值；开发板实测复位后已是 `0x00008015`。计数用的时钟与起算的 SCL 沿未查到：两份驱动只有字段名与这两个取值，没有注释。按各候选时钟算（值 ÷ 频率）：`clk_hdmirx_ref` 428.571429 MHz 为 299 ns 与 49 ns；`aclk` 500 MHz 为 256 ns 与 42 ns；`pclk` 150 MHz 为 853 ns 与 140 ns；`clk_cr_para` 24 MHz 为 5.33 µs 与 875 ns。前三种都短于标准模式 SCL 低电平的下限 4.7 µs；24 MHz 的 5.33 µs 长于 100 kHz 信号源的 SCL 低电平 5.0 µs。哪一种成立未定 [推断]。厂商驱动在每次接上处理的子模块初始化里重写这两个值，在置 HPD 之前；经 `/dev/mem` 改它时，下一次接上处理就把它写回 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3433][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1867-1871]。开发板实测（Armbian，本板第二个 HDMI 输出口经线接 HDMI 输入口）：把整个寄存器持续保持为 `0x00002015`（输出保持 `0x20`）15 s，其间信号源的三轮读取共 135 次超时，与 `0x00008015` 时相同。这三轮开始之前 SDA 已经被从机拉住；这一实测只证明 SDA 被拉住之后的超时与输出保持值无关，没有检验输出保持值与 SDA 第一次被拉住的关系，也不能用来判定计数时钟；输出保持 `0xFF` 没有在信号源读取期间生效过。见 [controller/design.md](../../hdmi-rx/capture/controller/design.md#DDC%20从机的时序与引脚) | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:803-813][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1462-1472] |
| `0x0210` | `DESCRAND_EN_CONTROL` | `[1:0]` | 解扰的选择，主线写 1 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:125-127] |
| `0x0270` | `DEFRAMER_CONFIG0` | bit8 场同步重映射滤波、`[1:0]` 滤波阶数 | 主线写 1 与 3 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:133-142] |
| `0x027C` | `DEFRAMER_STATUS` | `[6:4]` | 0 = DVI 模式，非 0 = HDMI 模式 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:454-455] |
| `0x02F0` | `HDCP2_CONFIG` | 12 `HDCP2_CONNECTED`、2 开关覆盖值、1 开关覆盖使能、0 `HDCP2_SWITCH_LCK` | HDCP 2.x 开关：主线写覆盖使能 = 1、覆盖值 = 0，注释写明不写会出错；厂商不实施 HDCP 2.x 时在置 HPD 之前置覆盖使能，实施时改写 bit0、bit12。复位值未读过 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1197-1206][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:175-178][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx_hdcp.c:130-185] |
| `0x042C` | `VIDEO_CONFIG2` | 19、18 场同步极性的覆盖值与使能，17、16 行同步极性的覆盖值与使能，`[6:4]` 与 0 格式覆盖 | 极性切换时使用 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:172-179] |
| `0x0580` | `SCDC_CONFIG` | 1 `HPDLOW`、0 `POWERPROVIDED` | HPD 拉低请求；信号源供电 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:211-213] |
| `0x058C` | `SCDC_REGBANK_STATUS1` | bit1 `SCDC_TMDSBITCLKRATIO` | 信号源经 SCDC 设置的 1/40 时钟比 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:214-215] |
| `0x05C0` | `SCDC_REGBANK_CONFIG0` | `[7:0]` | SCDC 的接收端版本，主线写 1 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:217-219] |
| `0x0760` | `CED_CONFIG` | 27、25、24 三项检查使能，`[14:0]` 锁定最大误码 | 主线写 1、1、1 与 `0x10` | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1017-1026] |
| `0x076C` | `CED_DYN_CONTROL` | 0 `ced_dyn_clr_p`（只写） | 开始采集时写 1；TRM 写 bit0 的含义是清除动态误码检查的计数器 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3026 页] | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1651][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:7156-7165] |
| `0x1100`～`0x1108` | `PKTDEC_ACR_*` | 包头与包体 | 音频时钟再生包：CTS 为包体字节 1～3，N 为字节 4～6，各 20 位，按字节倒序存放 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2703-2731] |
| `0x1200`～`0x121C` | `PKTDEC_AVIIF_*` | 包头与包体 | AVI 信息帧，`PB7_4` 的 `[6:0]` 为 VIC | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1066-1083] |
| `0x2000`～`0x2068` | `CEC_*` | — | CEC 控制器 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:263-275] |

## 帧 DMA 与 EDID 寄存器

| 偏移 | 名称 | 位 | 含义 | 依据 |
|---|---|---|---|---|
| `0x4400` | `DMA_CONFIG1` | `[31:28]` `uv_wid`、`[27:24]` `y_wid`、`[15:12]` `ddr_store_format`、0 `abandon_en` | 主线写 `UV_WID` = 1、`Y_WID` = 2、`ABANDON_EN` = 1；`abandon_en` 置 1 时失锁期间把输入当无效数据丢弃 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3071、3129 页] | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:277-284][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1192-1194][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11486-11570] |
| `0x4404` | `DMA_CONFIG2` | `[31:0]` | Y 平面（或 BGR24 的唯一平面）的物理地址 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1633-1636][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11570-11579] |
| `0x4408` | `DMA_CONFIG3` | `[31:0]` | UV 平面的物理地址；BGR24 时与 Y 相同 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1529-1540][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11579-11588] |
| `0x440C` | `DMA_CONFIG4` | 8 `line_flag_int_en`、7 `hdmirx_dma_idle_int_en`、6 `hdmirx_lock_disable_int_en`、5 `last_frame_axi_unfinish_int_en`、4 `false_frame_end_int_en`、3 `timing_mismatch_int_en`、2 FIFO 上溢、1 FIFO 下溢、0 总线错误 | DMA 中断的打开位；bit3、bit4 两个中断主线不打开 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3072～3073 页] | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:287-295][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11588-11628] |
| `0x4410` | `DMA_CONFIG5` | 位同 `DMA_CONFIG4`（写清除寄存器） | 写 `0xFFFFFFFF` 清 DMA 中断 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2143][参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3073 页] |
| `0x4414` | `DMA_CONFIG6` | 9 `uv_swap_en`（主线叫 `RB_SWAP_EN`）、5 行同步翻转、4 场同步翻转、1 `hdmirx_dma_en` | `uv_swap_en` 的正式含义是"输入数据 UV 交换使能"，操作顺序表写"格式为 YCbCr422 时置 0，其余置 1"（主线注释写明 RB 不能交换，硬件文档有误）；`hdmirx_dma_en` 置 1 时 DMA 开始接收并存 FIFO [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3074、3129 页] | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1183-1187][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11663-11809] |
| `0x4418` | `DMA_CONFIG7` | `[31:16]` `line_flag_num`、`[11:0]` `lock_frame_num` | 主线：行号 = 高 ÷ 2（隔行为高 ÷ 4），锁定帧数 2；`lock_frame_num` 是 `hdmirx_lock` 需连续有效的帧数 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3074 页] | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1189-1191][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1638-1645][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11809-11825] |
| `0x441C` | `DMA_CONFIG8` | 0 `reg_mirror_en` | 置 1 时寄存器配置在下一帧开始时生效；操作顺序表建议置 1，两份 Linux 驱动都不写它 | [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3075、3128～3129 页] |
| `0x4424` | `DMA_CONFIG10` | `[7:0]` | EDID 写数据，每写一次存一个字节 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:572-573] |
| `0x4428` | `DMA_CONFIG11` | 8 `EDID_READ_EN`、7 `EDID_WRITE_EN`、`[6:0]` 从地址 | 写 EDID 时从地址为 `0x50`。开发板实测写 `0x600100D0` 读回 `0x60010050`：bit7 读回为 0，写进 `DMA_CONFIG10` 的字节照样进入存储；`[31:9]` 的 `0x60010000` 含义未查到 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:308-316] |
| `0x4430` | `DMA_STATUS1` | 位同 `DMA_CONFIG4` | DMA 中断的状态 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2110-2135][参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3075～3076 页] |
| `0x4434` | `DMA_STATUS2` | `[31:16]` 有效宽、`[15:0]` 有效高 | 时序 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:280-282] |
| `0x4438` | `DMA_STATUS3` | `[31:16]` 行总长、`[15:0]` 场总长 | 时序 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:284-286] |
| `0x443C` | `DMA_STATUS4` | `[31:16]` 行同步宽、`[15:0]` 场同步宽 | 时序 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:288-290] |
| `0x4440` | `DMA_STATUS5` | `[31:16]` 行后沿、`[15:0]` 场后沿 | 时序 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:292-294] |
| `0x4444` | `DMA_STATUS6` | `[31:0]` `hdmirx_error_axi_cmd1` | 总线错误时最后一笔 AXI 写的地址（`awaddr[31:0]`） | [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3077 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:12012-12024] |
| `0x4448` | `DMA_STATUS7` | `[31:0]` `hdmirx_error_axi_cmd2` | 总线错误时最后一笔 AXI 写的属性：bit1 `Awvalid`、`[13:15]` `Awsize`、`[20:23]` `Awlen` 等 | [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3077 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:12024-12056] |
| `0x4454` | `DMA_STATUS10` | bit3 `hdmirx_lock`、bit4 `hdmirx_dma_idle`、bit5 `interlace_en`、`[15:6]` `axi_unfinish_frame_num`、bit17 `line_flag_raw_int` | bit3 = 1 表示三个通道都已锁定、输入 TMDS 数据有效；bit4 是 DMA 空闲状态；bit17 是行标志的原始中断；`[15:6]` 是总线写未完成的帧数 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3078 页] | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:326-327][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:12102-12126] |
| `0x4458` | `DMA_STATUS11` | `[8:7]` 扫描类型（bit7 = 1 为隔行）、`[6:3]` 位深编码、`[2:0]` 色彩格式 | 位深编码 4、5、6、7 分别为 24、30、36、48 位；色彩格式 0 RGB、1 4:2:2、2 4:4:4、3 4:2:0 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:391-421][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:59-64] |
| `0x4464` | `DMA_STATUS14` | `[7:0]` | EDID 读数据，`EDID_READ_EN` = 1 时每读一次取一个字节；`[31:8]` 的含义未查到。两份驱动只在写完之后（调试级别）读它，置 HPD 之后都不读。开发板实测：写入时两遍读回都与写入一致；置 HPD、信号源读过之后，256 次读全是 `0x71` | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:576-584] |

- 存储格式字段的取值：0 RGB888、1 RGBA 或 ARGB、2 4:2:0 8 位、3 4:2:0 10 位、4 4:2:2 8 位、5 4:2:2 10 位、6 4:4:4 8 位、8 4:2:0 16 位、9 4:2:2 16 位 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:66-76]。

## 中断寄存器组

| 组 | 状态寄存器 | 使用的位 | 依据 |
|---|---|---|---|
| `MAINUNIT_0` | `0x5010` | 26 `TIMER_BASE_LOCKED`、5 `TMDSQPCLK_OFF_CHG`、4 `TMDSQPCLK_LOCKED_CHG`；`[12:0]` 是 CEC 的事件。开发板实测上电后读 `0xC40000C3`，bit26 已为 1 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:336-354] |
| `MAINUNIT_1` | `0x5020` | 无 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:355-358] |
| `MAINUNIT_2` | `0x5030` | 11 `PHYCREG_CR_READ_DONE`、10 `PHYCREG_CR_WRITE_DONE`、1 `TMDSVALID_STABLE_CHG` | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:359-365] |
| `AVPUNIT_0` | `0x5040` | 22、21、20 三个通道的动态误码计数 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:367-373] |
| `AVPUNIT_1` | `0x5050` | 1 场同步计数达到门限 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:374-380] |
| `PKT_0`、`PKT_1`、`PKT_2` | `0x5080`、`0x5090`、`0x50A0` | `PKT_0` bit3 ACR 变化；`PKT_2` bit11 收到 AVI 信息帧、bit3 收到 ACR | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:381-396] |
| `SCDC` | `0x50C0` | 2 TMDS 配置变化 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:397-400] |
| `HDCP`、`HDCP_1` | 清除寄存器 `0x50D8`、`0x50E8` | 仅在关闭全部中断时清除 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:166-167] |
| `CEC` | `0x5100` | CEC | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:402-404] |

- 以上各组属于 `hdmi` 中断。帧 DMA 的中断属于 `dma` 中断，状态在 `DMA_STATUS1`。

## PHY 寄存器

经 `PHYCREG_*` 间接访问的 PHY 寄存器：

| PHY 地址 | 名称 | 主线写入的值 |
|---|---|---|
| `0x004F` | `SUP_DIG_ANA_CREGS_SUP_ANA_NC` | 依次 2、3、2、2、3、2、0、1、0、0 |
| `0x20E9` | `…_HDMI14_CDR_SETTING_3_REG` | `0x52DA` |
| `0x20EA` | `…_HDMI14_CDR_SETTING_4_REG` | `0x43CD` |
| `0x20EB` | `…_HDMI14_CDR_SETTING_5_REG` | `0x35B3` |
| `0x20FB` | `…_HDMI14_CDR_SETTING_6_REG` | `0x2799` |
| `0x20FC` | `…_HDMI14_CDR_SETTING_7_REG` | `0x1B65` |
| `0x20C4` | `HDMIPCS_DIG_CTRL_PATH_MAIN_FSM_FSM_CONFIG` | 仅读，主线用它检测 `hdmi` 中断 |

- 依据 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:31-72][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:954-979][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2383-2385]。这些值的含义没有公开文档。

## 上电与初始化

主线驱动探测时的顺序 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2490-2513][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2392-2419]：

1. 选引脚复用（`pinctrl` 的缺省状态）。
2. 打开设备树列出的七个时钟。
3. 置位四根复位线，等 150 µs；撤销，再等 150 µs。
4. `PHY_CONFIG` 的 `PHY_RESET` 与 `PHY_PDDQ` 清 0。
5. `VO1_GRF_VO1_CON2` 的 bit1、bit2 置 1。
6. 检测 `hdmi` 中断：`PHYCREG_CONFIG0` = 3，读 PHY 地址 `0x20C4`，20 ms 内等待读完成中断。
7. 关闭全部中断：十组屏蔽寄存器写 0，十二组清除寄存器写 `0xFFFFFFFF` [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2347-2372]。
8. 写缺省 EDID 并置 HPD（下一节）。
9. 打开 `hdmi`、`dma` 与 5V 检测三路中断，110 ms 后检查一次 5V。

- 厂商驱动在第 5 步另置 `VO1_CON2` bit10 与 `VO1_CON1` bit8，并经 SMC 通知 BL31 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4255-4270]。
- 第 4 步的两位是 `PHY_CONFIG` 的 bit0 `PHY_RESET`（1 = PHY 复位）与 bit1 `PHY_PDDQ`（1 = PHY 掉电）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:96-106]。`0x00000103` 是改动之前用旧驱动时开发板上的读数（上电之后）：这两位都是 1，bit8 `HDMI_DISABLE` 也是 1；清 bit0 与 bit1 之后读 `0x00000100`。本模块第 20 步清后是 `0x00000100`，不要把它当作新序列上电后的读数。
- 这两位是线上应答 EDID 读取的条件之一：DDC 的 SCL 与 SDA 一侧在 PHY 出复位与上电之后才应答信号源（从地址 `0x50`）的读取 [推断]（候选原因，待确认；依据：清位前读 EDID 全部超时、主线在清位之后才写缺省 EDID）。清位与写缺省 EDID 的先后在两份驱动中不同：主线在 `hdmirx_init` 先清位、探测时再写缺省 EDID [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2396][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:3053]；厂商在 `hdmirx_power_on` 里先 `pm_runtime_get_sync`（其中的 `hdmirx_runtime_resume` 写缺省 EDID），返回后才清位 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4254][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4158-4164]。写 EDID 时 `HDMI_DISABLE` 不必清（主线 `hdmirx_init` 之后它仍是 1）；信号源读 EDID 时两份驱动里它已经清 0：接上处理的 PHY 配置清它并等 `HDMI_DISABLE_ACK`，厂商在置 HPD 之后紧接着做，主线在探测置 HPD 之后约 110 ms 的热插拔工作里做 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3438-3439][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1644-1647][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2527-2538][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:985-988]。
- 不在此步的配置：`I2C_SLAVE_CONFIG1` 的两个 SDA 保持值与 `SCDC_REGBANK_CONFIG0` 的版本在"接上之后：子模块与 PHY"一节的子模块初始化里写，`SCDC_CONFIG` 的 `POWERPROVIDED` 也在那里置 1。主线驱动在探测时直接写缺省 EDID 并置 HPD，上述三项在这一路径上都不写 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2944-3055]；第 9 步之后 110 ms 的热插拔工作见到 5V 即进入接上处理，写上述三项 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2527-2538][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2217-2237]。厂商驱动另在探测的上电之后调用一次子模块初始化，置 HPD 只在接上处理里、写完上述三项之后 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:5025][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:5068][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3422-3438]。因此两份驱动在信号源接上后读 EDID 时，两个 SDA 保持值都已写好。子模块初始化里同时写的还有 `HDCP2_CONFIG`（主线）与定时器基准（两份驱动），厂商驱动在 `hdmirx_plugin` 里另在置 HPD 之前置 `HDCP2_CONFIG` 的覆盖使能 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1197-1206][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3433-3438]。
- 信号源读 EDID 逐字节超时不是漏写两个 SDA 保持值造成的：开发板实测复位后 `I2C_SLAVE_CONFIG1` 已是 `0x00008015`，写入前后不变，本板第二个 HDMI 输出口经线读 EDID 都是 0 次 NACK、2 秒内约 97 次字节超时；同一接法在 Armbian 下由厂商驱动写这两个值，同样读不到。这只证明写与不写没有差别。`0x80` 与 `0x15` 这组值同信号源 SCL 时序的配合是否造成 SDA 第一次被拉住，没有证明也没有排除，见上文"控制与状态寄存器"表的 `I2C_SLAVE_CONFIG1` 一行。`SCDC_REGBANK_CONFIG0` 只用于 SCDC（从地址 `0x54`）。两份驱动在信号源读 EDID 之前做、而超时时没有做的设置见 [controller/design.md](../../hdmi-rx/capture/controller/design.md#DDC%20从机的时序与引脚) 的对照表。

## EDID 与热插拔

主线在写 EDID 之前先清 `PHY_CONFIG` 的 `PHY_RESET` 与 `PHY_PDDQ`（见上一节第 4 步）；厂商在 `hdmirx_power_on` 里先经 `pm_runtime_get_sync` 写缺省 EDID，返回后才清这两位。这两位不清时 PHY 处于复位与掉电态，候选原因是 DDC 从机不在线上应答信号源对 `0x50` 的读取 [推断]（待确认；依据：清位前读 EDID 全部超时、主线在清位之后才写缺省 EDID）。线上应答发生在清位之后：主线在清位之后才写缺省 EDID [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2396][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:3053]；厂商先写缺省 EDID，其 `hdmirx_runtime_resume` 里的 `schedule_delayed_work_on` 由 `pm_runtime_get_sync` 调起，早于 `hdmirx_power_on` 的清位，该工作调度时延迟 2000 ms，在清位之后才运行、其中的 `hdmirx_plugin` 才置 HPD [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4254][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4158-4164][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4270-4277][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3422-3438]。

写 EDID [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:555-598]：

1. `DMA_CONFIG11`：`EDID_SLAVE_ADDR` = `0x50`，`EDID_WRITE_EN` = 1，`EDID_READ_EN` = 0。
2. 按顺序把 EDID 的每个字节写进 `DMA_CONFIG10`。
3. 需要核对时：`EDID_READ_EN` = 1、`EDID_WRITE_EN` = 0，从 `DMA_STATUS14` 依次读回同样多的字节。
4. `EDID_READ_EN` 与 `EDID_WRITE_EN` 都清 0。

- 第 4 步只清两个使能位，`EDID_SLAVE_ADDR` 的 `[6:0]` 保持 `0x50`；线上从机地址就是这个字段。
- 第 1 步之后读回的 bit7 为 0（开发板实测写 `0x600100D0` 读回 `0x60010050`），而第 2 步写的字节都进了存储、回读一致：写使能读回恒为 0 [推断]，不能据读回判断它是否置起。两份驱动都不读回这个寄存器。
- 置 HPD 之前，两份驱动都已写好 `I2C_SLAVE_CONFIG1` 的两个 SDA 保持值、`HDCP2_CONFIG` 的开关覆盖与定时器基准，厂商驱动还已置 `POWERPROVIDED`（见上一节"不在此步的配置"）。开发板实测：PHY 两位已清、HPD 已置、SDA 保持值为 `0x8015`，而 `HDCP2_CONFIG`、定时器基准与 `POWERPROVIDED` 都没有写、DDC 两脚的施密特输入关着时，本板第二个 HDMI 输出口经线读 EDID，0 次 NACK，但 2 秒内 97 次字节超时，块 0 第一遍头或校验和不对，第二遍读不完；同一个输出口接显示器时 0 次超时。这四项都按两份驱动的值写好之后（施密特输入打开、`HDCP2_CONFIG` 读 `0x00001002`、定时器基准锁定、`POWERPROVIDED` 为 1），开发板实测结果相同：97 次字节超时、0 次 NACK。因此逐字节超时不是这四项漏写造成的，也不是漏写两个 SDA 保持值造成的；两个 SDA 保持值的取值本身是否合适，这组实测没有检验。同一接法在 Armbian 下（两端都是厂商驱动，上述各项由厂商驱动写好）同样读不到 EDID：10 轮读取共 438 次超时、0 次 NACK。

- 每次进入写或读状态后，存储的读写位置从第 0 字节开始 [推断]：两份驱动都在置使能位后从第 0 字节写起或读起，没有写地址寄存器。
- 开发板实测：写完之后紧接着的那一遍读从第 1 字节起，回读前 8 字节是 `FF FF FF FF FF FF 00 49`，256 字节里有 107 个与写入值相等，第 0 字节写入 `0x00`、读到 `0xFF`。再读一遍时从第 0 字节起，前 8 字节是 `00 FF FF FF FF FF FF 00`，头、两块校验和与名称 `ROCK 5T HDMI` 都正确。第一遍错开一个字节的原因未查明。
- 两份驱动读 EDID 的接口（`VIDIOC_G_EDID`）返回驱动里保存的副本，不读存储 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:741-766][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1394-1421]；第 3 步的回读只在调试级别做，从写状态直接改为读状态，在置 HPD 之前。置 HPD、信号源经 DDC 读过之后寄存器一侧读存储是否有效，两份驱动里没有依据。开发板实测：这时 256 次读 `DMA_STATUS14` 全是 `0x71`（写入时的两遍回读都一致）；同一份 EDID 里 `0x71` 只在第 58、131、171 字节，读出的是同一个字节反复出现，不是读起点错开 [推断]。
- 厂商驱动把 256 个字节写完之后再写一遍（源码注释 `write block3_4`），主线只写一遍 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1325-1331][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:555-576]。主线驱动的 EDID 块数上限是 4（512 字节），厂商是 2（256 字节）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:49-50][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:66]；存储容量是否 512 字节未确认，未确认前不据此改动写入遍数。

热插拔 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:539-553]：

| 动作 | `SCDC_CONFIG` 的 `HPDLOW` | `CORE_CONFIG` | 之后 |
|---|---|---|---|
| 置 HPD | 0 | HPD 高有效时写 1 | — |
| 撤销 HPD | 1 | HPD 高有效时写 0 | 至少等 143 ms 再置 HPD |

- 更换 EDID 的顺序：撤销 HPD、写 EDID、置 HPD [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:692-739]。
- 主线驱动以设备树属性 `hpd-is-active-low` 判断极性，没有该属性时为高有效 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2337-2338]。

## 接上之后：子模块与 PHY

信号源接上（5V 有效）后的初始化 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2203-2215]：

1. 子模块初始化 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1197-1206][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:993-1030]：
   1. `HDCP2_CONFIG`：覆盖使能 = 1，覆盖值 = 0。
   2. SCDC：`I2C_SLAVE_CONFIG1` 的两个保持值，`SCDC_REGBANK_CONFIG0` 的版本 = 1。
   3. 清 `MAINUNIT_0` 中断，打开 `TIMER_BASE_LOCKED`；`GLOBAL_TIMER_REF_BASE` 写参考时钟频率 428571429；20 ms 内等待 `TIMER_BASE_LOCKED`。
   4. `CMU_CONFIG0`、`DESCRAND_EN_CONTROL`、`CED_CONFIG`、`DEFRAMER_CONFIG0` 按上文"控制与状态寄存器"表的值写入。
2. `SCDC_CONFIG` 的 `POWERPROVIDED` 置 1。
3. PHY 配置 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:928-991]：
   1. 清 `SCDC` 中断，打开 TMDS 配置变化。
   2. `PHY_CONFIG`：`REFFREQ_SEL` = 0（参考时钟 24 MHz），`RXDATA_WIDTH` = 1。
   3. `PHY_RESET` 置 1，等 100 µs，清 0，再等 100 µs。
   4. `PHYCREG_CONFIG0` = 3。
   5. 10 ms 内等待 `SYS_GRF_SOC_STATUS1` bit10（SRAM 初始化完成）；超时只写错误日志，继续执行。
   6. `SYS_GRF_SOC_CON1` bit1 置 1。
   7. 按"PHY 寄存器"表依次写 PHY。
   8. `PHY_PDDQ` 清 0，10 ms 内等待 `PDDQ_ACK` 为 0。
   9. `HDMI_DISABLE` 清 0，50 ms 内等待 `HDMI_DISABLE_ACK` 为 0。
   10. 读 `SCDC_REGBANK_STATUS1` bit1，相应置或清 `PHY_CONFIG` 的 `TMDS_CLOCK_RATIO`。
4. 打开信号变化中断：`MAINUNIT_0` 的 bit4、bit5，`MAINUNIT_2` 的 bit1，`AVPUNIT_0` 的 bit20～22 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:623-657]。

PHY 寄存器的间接读写 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:842-906]：

1. 清 `MAINUNIT_2` 中断，打开 bit11（读）或 bit10（写）。
2. `PHYCREG_CONFIG1` 写 PHY 地址；写时 `PHYCREG_CONFIG2` 写数据。
3. `PHYCREG_CONTROL` 写 bit0（读）或 bit1（写）。
4. 20 ms 内等待完成。主线经 `hdmi` 中断等待完成。
5. 读时检查 `PHYCREG_STATUS` bit24，读数在 `[15:0]`。

## 等待锁定与时序识别

等待锁定 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2148-2201]：

1. 最多循环 300 次，每次判定三个条件同时满足：`MAINUNIT_STATUS` bit1、`DMA_STATUS10` bit3、`CMU_STATUS` bit4。每次循环先采样 5V（约 10 ms），5V 消失即放弃；再按 SCDC 重设 TMDS 时钟比。
2. 锁定后写 `GLOBAL_SWRESET_REQUEST` 的 `DATAPATH_SWRESETREQ`。
3. 清 `PKT_2` 中断，打开 bit11，300 ms 内等待 AVI 信息帧；超时只写日志。
4. 等 50 ms，读色彩格式（`DMA_STATUS11[2:0]`）与 AVI 信息帧中的量化范围与内容类型。

时序识别 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:429-498][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:272-332]：

- TMDS 时钟 = `CMU_TMDSQPCLK_FREQ` × 4000 Hz；像素时钟 = TMDS 时钟 × 24 ÷ 位深；4:2:0 时像素时钟再乘 2。
- 有效宽高、总长、同步宽与后沿取自 `DMA_STATUS2`～`DMA_STATUS5`；4:2:0 时行总长、行同步与行后沿乘 2。前沿 = 总长 − 有效 − 同步 − 后沿。
- 帧率 = 像素时钟 ÷（行总长 × 场总长），四舍五入。
- 隔行时高度乘 2。
- 合理性检查：宽与高在 100～5000，同步宽不为 0 且行同步不超过 200、场同步不超过 100，前沿与后沿不为 0 且不超过 3000 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:334-361]。不通过时每 10 ms 重读，最多 20 次；第 10 次时翻转同步极性的覆盖 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:363-389]。

## 信号源属性

信号源在信息帧里写的属性与 HDCP、链路的状态。以下寄存器都只读；读信息帧时先读 `PH2_1` 再读包体，包体的内容才更新 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:848-854]。

| 偏移 | 名称 | 位 | 含义 | 依据 |
|---|---|---|---|---|
| `0x1200` | `PKTDEC_AVIIF_PH2_1` | `[15:8]` 长度、`[7:0]` 版本 | AVI 信息帧的包头（类型码 0x82 不在寄存器里） | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1066-1083] |
| `0x1204`～`0x121C` | `PKTDEC_AVIIF_PB3_0`～`PB27_24` | 每个字 4 个字节，低字节在前 | `PB3_0` 依次是 PB0（校验和）～PB3，`PB7_4` 是 PB4～PB7，以此类推。PB1 的 `[6:5]` 是 Y（色彩格式）；PB2 的 `[7:6]` 是 C（色度）；PB3 的 `[6:4]` 是 EC（扩展色度）、`[3:2]` 是 Q（RGB 量化范围）；PB4 的 `[6:0]` 是 VIC；PB5 的 `[7:6]` 是 YQ、`[5:4]` 是 CN（内容类型）、`[3:0]` 是 PR（像素重复） | [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1582-1608] |
| `0x1240`～`0x125C` | `PKTDEC_AUDIF_PH2_1`～`PB27_24` | 排布同 AVI | Audio 信息帧（版本 1、长度 10）。PB1 的 `[7:4]` 是编码类型、`[2:0]` 是声道数减 1；PB2 的 `[4:2]` 是采样率、`[1:0]` 是样本位数；PB4 是声道分配。驱动只读到 `PB7_4` | [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:274-281][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1692-1699] |
| `0x12A0`～`0x12BC` | `PKTDEC_DRMIF_PH2_1`～`PB27_24` | 排布同 AVI | DRM 信息帧（版本 1、长度 26）。PB1 的 `[2:0]` 是 EOTF（0 SDR、1 HDR 伽马、2 PQ、3 HLG），PB2 的 `[2:0]` 是静态元数据类型。驱动只读到 `PB3_0` | [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:282-289][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1816-1817] |
| `0x0218` | `DESCRAND_STATUS` | bit4 检测到加扰、bit0 解扰器已同步 | 加扰的状态 | [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:3472-3500] |
| `0x02B8` | `HDCP14_STATUS` | `[1:0]` 认证状态机（0 B0 未认证、1 B1 计算中、2 B2 已认证、3 B3 更新 Ri）、bit8 解密开着 | 厂商驱动按它分四种状态：`[1:0]` 为 0 关闭、1 认证中，2 或 3 时 bit8 为 1 已认证、否则认证失败 | [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:3956-3990][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx_hdcp.c:280-290] |
| `0x02F4` | `HDCP2_STATUS` | bit4 选的是 HDCP 2（0 为 HDCP 1.4）、bit0 已解密 | HDCP 2 的状态 | [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:4292-4330] |
| `0x0770`、`0x0774` | `CED_DYN_STATUS1`、`CED_DYN_STATUS2` | `STATUS1` 的 `[14:0]` 通道 0、`[30:16]` 通道 1，`STATUS2` 的 `[14:0]` 通道 2 | 三个通道的动态字符误码计数；写 `CED_DYN_CONTROL` bit0 清零 | [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:7156-7192] |
| `0x50D0` | `HDCP_INT_STATUS` | — | HDCP 一组中断的状态。驱动不打开、不清除这组中断，只记录读数、不解码；屏蔽时状态位是否仍记录事件未验证（"访问规则"），各位的含义未逐位核对 | [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:466-471][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:14412] |

未查到：

- AVI 信息帧版本 3、4 的字节布局：本机的 Linux `hdmi_avi_infoframe_unpack` 只接受版本 2、长度 13 [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1570-1573]。要补 CTA-861-G 或 CTA-861-H 第 6.4 节原文。
- 信号源被读 EDID 的次数：TRM 第 25 章的寄存器表没有 DDC 读次数的计数寄存器（搜索过 `DDC`、`I2C_SLAVE`、`EDID`、`counter`、`cnt`）。要补 Synopsys DesignWare HDMI RX 控制器的数据手册。
- 信号源停发信息帧之后，包寄存器是保留上一次的内容还是清零：TRM 与两份驱动都没有写。
- 隔行时 `DMA_STATUS3` 的场总长是一场还是一帧；像素重复时 `DMA_STATUS2` 的有效宽含不含重复。

## 信号变化与拔出

- 信号变化的事件：`TMDSQPCLK_OFF_CHG`、`TMDSQPCLK_LOCKED_CHG`、`TMDSVALID_STABLE_CHG`、三个通道的动态误码计数 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1803-1892]。
- 处理：`HDMIRX_DMA_EN` 清 0，关 DMA 中断，复位 `axi`，50 ms 后重新做"子模块与 PHY"与"等待锁定"；失败则按拔出处理，200 ms 后再检查 5V [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1786-1801][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2239-2269]。
- 拔出：`POWERPROVIDED` 清 0，关信号变化中断，`HDMIRX_DMA_EN` 清 0，关 DMA 中断，复位 `axi`；`PHY_CONFIG` 置 `HDMI_DISABLE`、清 `PHY_RESET` 与 `PHY_PDDQ`；`PHYCREG_CONFIG0` = 0 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:659-690]。

## 帧 DMA

配置（锁定之后）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1148-1195]：

1. `DMA_CONFIG1` 的存储格式按色彩格式：RGB → 0，4:4:4 → 6，4:2:2 → 4，4:2:0 → 2。
2. `DMA_CONFIG6` 的 `RB_SWAP_EN`（TRM 名 `uv_swap_en`）：NV16 时清 0，其余置 1。主线注释写明文档中 UV 交换的说明有误；TRM 操作顺序表写"格式为 YCbCr422 时置 0，其余置 1" [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3129 页]。
3. `DMA_CONFIG7` 的锁定帧数 = 2。
4. `DMA_CONFIG1`：`UV_WID` = 1，`Y_WID` = 2，`ABANDON_EN` = 1。

开始 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1592-1672]：

1. 取第一块缓冲，地址写 `DMA_CONFIG2` 与 `DMA_CONFIG3`。
2. `DMA_CONFIG7` 的行标志行号：主线为高 ÷ 2（隔行为高 ÷ 4）。厂商为高的 2/3（隔行按场高计）；帧率不低于 59 且打开低延迟时为第 10 行 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:2479-2490]。
3. `DMA_CONFIG5` 写 `0xFFFFFFFF`，`CED_DYN_CONTROL` 写 1。
4. `DMA_CONFIG4` 打开 bit0、1、2、5、6、7、8。
5. `HDMIRX_DMA_EN` 置 1。

TRM 第 25.6.1.8 节的操作顺序表（表 25-17）写同一序列：清中断、`DMA_CONFIG4` 写 `0x1FF` 开全部中断、读时序与色彩信息、`reg_mirror_en`、`DMA_CONFIG1` 的存储格式、两个地址寄存器、`uv_swap_en`、两个同步翻转（可选）、`DMA_CONFIG9` 的 VIC 与时序检测、`lock_frame_num` = 2、`abandon_en`、等 `hdmirx_lock`（`DMA_STATUS10` bit3）、`hdmirx_dma_en` 置 1、行标志行号、等行标志中断 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3128～3129 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:16673-16832]。与上表的不同之处：表 25-17 建议开全部九个中断（`0x1FF`）并写 `DMA_CONFIG9` 的 VIC，两份 Linux 驱动都只开七个中断、不写 VIC。

中断处理 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1993-2146]：

- 读 `DMA_STATUS1`，依次处理 DMA 空闲（bit7）与行标志（bit8），最后 `DMA_CONFIG5` 写 `0xFFFFFFFF`。
- 行标志：计数加 1。前 6 次不处理。之后若没有"下一块"，从空闲队列取一块，把地址写进 `DMA_CONFIG2`、`DMA_CONFIG3`。隔行时仅在偶数次处理。
- DMA 空闲：前 6 次不处理。之后若已有"下一块"，把"当前块"作为完成的一帧交出，"下一块"成为"当前块"；没有"下一块"时不交出，硬件继续写当前块。隔行时仅在偶数次处理。
- 停止：置"停止中"，等待下一次 DMA 中断（最多 500 ms）；中断里清并关 DMA 中断后唤醒；然后 `HDMIRX_DMA_EN` 清 0 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1568-1590]。

## 音频

接收控制器一侧的音频设置 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2684-2909]：

1. 由 ACR 与 TMDS 时钟求采样率：fs = TMDS 时钟 × N ÷ CTS ÷ 128，取与之相差不超过 2000 Hz 的标准值；求不出时用 48 kHz。
2. `CLK_HDMIRX_AUD` 设为 fs × 128。
3. `AUDIO_FIFO_CONTROL` 写 1，等 200 µs，写 0。
4. `AUDIO_FIFO_THR_PASS` = 128；`AUDIO_FIFO_THR` 低门限 `0x20`、高门限 `0x160`；`AUDIO_FIFO_MUTE_THR` 低 `0x8`、高 `0x178`。
5. `AUDIO_PROC_CONFIG0` 的 `I2S_EN` 置 1；`GLOBAL_SWENABLE` 的 `AUDIO_ENABLE` 置 1。
6. 每 200～500 ms：读 `AUDIO_FIFO_STATUS2`。bit24 或 bit25（上溢、下溢）为 1 时按新采样率重设时钟并重新初始化 FIFO；`[15:0]` 为水位，与目标 512 比较，按偏差把 `CLK_HDMIRX_AUD` 调 10～450 ppm；采样率变化超过 1000 Hz 时重设。
7. 停止：`AUDIO_ENABLE` 清 0。

- `AUDIO_FIFO_*` 与 `AUDIO_PROC_CONFIG0` 的偏移：`0x0460`～`0x0478`、`0x0480` [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:181-210]。
