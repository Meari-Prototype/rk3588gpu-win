# 电源域与时钟的硬件事实

本文件写视频电源域在 PMU 中的寄存器位、Linux 打开与关闭电源域的步骤、vdec0 与 VDPU 根时钟在 CRU 中的寄存器，以及开机时与 Linux 空闲时这些寄存器的读数。各视频单元属于哪个电源域、使用哪些时钟与复位线，见[视频单元的硬件事实](../README.md)。本文件的源码路径与版本见该文件的"依据的来源"一节。

## PMU

- 基址 `0xFD8D8000`，在常开域，任何时候都可以读写。GPU 内核驱动已映射 `0x1000` 字节，见[上电与时钟](../../../kmd/hw-access/power-clock/README.md)（`KMD-HW-PWR`）。
- 写协议：高 16 位是低 16 位的逐位写使能，仅写使能为 1 的位会改变。整字直写不影响其他电源域 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:169-186]`。

偏移取自 `rk3588_pmu` `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1555-1568]`，位的含义取自同一文件的判定函数 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:505-548]`。

| 寄存器 | 偏移 | 位的含义 |
|---|---|---|
| `pwr` | `0x14C`（第二组 `0x150`） | 写 1 断电，写 0 上电 |
| `status` | `0x180` | 1 = 已断电。仅没有 `repair` 位的域用它判断 |
| `req` | `0x10C` | 1 = 请求总线空闲 |
| `ack` | `0x118` | 1 = 空闲请求已应答 |
| `idle` | `0x120` | 1 = 总线已空闲 |
| `mem_pwr` | `0x1A0` | 内存电源，位号与 `pwr` 相同；写 1 断电 |
| `chain` | `0x1F0` | 1 = 内存电源链已上电 |
| `mem_status` | `0x1F8` | 0 = 内存已上电，1 = 已断电 |
| `repair` | `0x290` | 1 = 已上电且修复完成。有此位的域用它判断是否上电 |

### 视频电源域的位

| 域 | `pwr` 位 | `status` 位 | `repair` 位 | `req`、`ack`、`idle` 位 | `chain`、`mem_status` 位 | 需要外部电源 |
|---|---|---|---|---|---|---|
| `PD_VCODEC` | bit2 | bit2 | — | — | — | 是：`vdd_vdenc_s0` |
| `PD_VENC0` | bit6 | — | bit5 | bit4 | bit14 | 否 |
| `PD_VENC1` | bit7 | — | bit6 | bit5 | bit15 | 否 |
| `PD_RKVDEC0` | bit8 | — | bit7 | bit6 | bit16 | 否 |
| `PD_RKVDEC1` | bit9 | — | bit8 | bit7 | bit17 | 否 |
| `PD_VDPU` | bit10 | — | bit9 | bit8 | bit18 | 否 |
| `PD_RGA30` | bit11 | — | bit10 | — | bit19 | 否 |
| `PD_AV1` | bit12 | — | bit11 | bit9 | bit20 | 否 |
| `PD_RGA31` | `0x150` 的 bit0 | — | bit15 | bit12 | bit24 | 否 |

依据：`[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1341-1355]`。厂商内核的表与主线相同 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/soc/rockchip/pm_domains.c:2321-2352]`。

- `PD_RGA31` 的 `pwr` 与 `mem_pwr` 在 PMU 的第二组：`0x150` 的 bit0 与 `0x1A4` 的 bit0（位号按 `rk3588_pmu` 的 `pwr_offset` 平移，`0x14C + 4`、`0x1A0 + 4`）。它的 `repair` 位是 `0x290` bit15，`req`、`ack`、`idle` 与 `mem_status` 的位号是 bit12 与 bit24。`PD_RGA30` 没有 `req`/`idle`。`[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1350-1354、:1555-1568]`
- 写值举例：`PD_RKVDEC0` 上电写 `0x14C ← 0x01000000`，断电写 `0x01000100`；请求总线空闲写 `0x10C ← 0x00400040`，撤销写 `0x00400000`。`PD_RGA30` 上电写 `0x14C ← 0x08000000`，断电写 `0x08000800`；`PD_RGA31` 上电写 `0x150 ← 0x00010000`，断电写 `0x00010001`，请求空闲写 `0x10C ← 0x10001000`，撤销写 `0x10000000`。`PD_VCODEC` 没有总线空闲握手，也没有内存电源位。

### Linux 切换一个电源域的步骤

`rockchip_pd_power` 按以下顺序切换一个域 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:647-695]`：

1. 域已处于目标状态时直接返回。
2. 打开该域在设备树中列出的全部时钟（下一节的表）。
3. 断电时：保存 QoS；写 `req` 请求总线空闲，等 `ack` 位为 1，再等 `idle` 位为 1，各最多 10 ms `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:408-454]`。
4. 写 `pwr`。上电前若 `mem_status` 位为 0（域断电期间内存仍上电），写 `pwr` 之后先做内存复位 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:597-628]`。
5. 等电源状态：有 `repair` 位的域等该位等于目标值（上电 1，断电 0）；`PD_VCODEC` 等 `status` 位等于目标值（上电 0）。最多 10 ms `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:505-524、:630-635]`。
6. 上电时：写 `req` 撤销空闲请求，等 `ack` 位为 0，再等 `idle` 位为 0，各最多 10 ms；然后恢复 QoS。
7. 关闭第 2 步打开的时钟。

内存复位 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:550-595]`：

1. 等 `chain` 位为 1，最多 10 ms。
2. 延时 20 µs。
3. 写 `mem_pwr`：位号同 `pwr`，值与写使能都置 1（`PD_RKVDEC0` 写 `0x1A0 ← 0x01000100`）。
4. 等 `mem_status` 位为 1，最多 10 ms。
5. 写 `mem_pwr`：仅置写使能（`0x1A0 ← 0x01000000`）。
6. 等 `mem_status` 位为 0，最多 10 ms。

- Linux 每次切换后经 SMC（`ROCKCHIP_SIP_SUSPEND_MODE`）通知 BL31 记住该域的状态，供系统挂起使用 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:637-640]`。
- `PD_RKVDEC0` 有两个父域，Linux 在两个父域都上电之后才为它上电 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:819-821]`。父域先于子域上电、后于子域断电，这是 genpd 的通用规则 `[推断]`。

### 切换期间要打开的时钟

Linux 打开一个时钟时同时打开它的全部父时钟，因此下表的门控位包含父时钟。

| 域 | 设备树列出的时钟 | 要打开的 CRU 门控位 | 依据 |
|---|---|---|---|
| `PD_VDPU` | `HCLK_VDPU_ROOT`、`ACLK_VDPU_LOW_ROOT`、`ACLK_VDPU_ROOT`、`ACLK_JPEG_DECODER_ROOT`、`ACLK_IEP2P0`、`HCLK_IEP2P0`、`ACLK_JPEG_ENCODER0`～`3`、`HCLK_JPEG_ENCODER0`～`3`、`ACLK_JPEG_DECODER`、`HCLK_JPEG_DECODER`、`ACLK_RGA2`、`HCLK_RGA2` | `GATE_CON(44)`：bit0、1、2、3、5、7、10～15（掩码 `0xFCAF`）；`GATE_CON(45)`：bit0～5、7、8（掩码 `0x01BF`） | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:954-985]` |
| `PD_RKVDEC0` | `HCLK_RKVDEC0`、`HCLK_VDPU_ROOT`、`ACLK_VDPU_ROOT`、`ACLK_RKVDEC0`、`ACLK_RKVDEC_CCU` | `GATE_CON(40)`：bit0～6（掩码 `0x007F`）；`GATE_CON(44)`：bit0、2（掩码 `0x0005`） | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:910-918]` |
| `PD_AV1` | `PCLK_AV1`、`ACLK_AV1`、`HCLK_VDPU_ROOT` | `GATE_CON(68)`：bit0～5（掩码 `0x003F`）；`GATE_CON(44)`：bit0、2（掩码 `0x0005`） | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:987-994]` |
| `PD_RKVDEC1` | `HCLK_RKVDEC1`、`ACLK_RKVDEC1`、`HCLK_VDPU_ROOT`、`ACLK_VDPU_ROOT` | `GATE_CON(41)`：bit0～5（掩码 `0x003F`）；`GATE_CON(44)`：bit0、2（掩码 `0x0005`） | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:920-928]` |
| vdec0 设备 | `ACLK_RKVDEC0`、`HCLK_RKVDEC0`、`CLK_RKVDEC0_CA`、`CLK_RKVDEC0_CORE`、`CLK_RKVDEC0_HEVC_CA` | `GATE_CON(40)`：bit0、1、3～9 | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1406-1409]` |

- `PD_AV1` 的两个设备时钟挂在 `GATE_CON(68)` 的两个链接门控上：`aclk_av1_pre` 链接 `aclk_vdpu_root`、`pclk_av1_pre` 链接 `hclk_vdpu_root`。父时钟一并打开就是 `GATE_CON(44)` 的 bit0 与 bit2；这两个根时钟由 vdec0 的上电链打开并保持，`PD_AV1` 切换期间不需要另写 `GATE_CON(44)`。

- 主线设备树在 `PD_VDPU` 下另写了一份 `PD_RKVDEC0`，它的时钟表不含 `ACLK_RKVDEC_CCU`。Linux 采用先遇到的一份，即 `PD_VCODEC` 下的这一份 `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:819-821]`。

## CRU

- 基址 `0xFD7C0000`，在常开域。GPU 内核驱动已映射 `0x1000` 字节。
- 地址公式：`CLKSEL_CON(n)` = `0x300 + 4n`，`CLKGATE_CON(n)` = `0x800 + 4n`，`SOFTRST_CON(n)` = `0xA00 + 4n`，`PLL_CON(n)` = `4n`，`MODE_CON0` = `0x280` `[参考: linux/soc/clk.h:487-494]`。本文件把 `CLKGATE_CON` 简写为 `GATE_CON`。
- 选源、分频与门控都用高 16 位写使能。门控位为 1 表示时钟停止；复位位为 1 表示复位 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:522-524]`。

### vdec0 与 VDPU 根时钟

本表的依据是 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c]`，"行号"一列写该文件中定义这一时钟的行。

| 时钟 | 寄存器 | 选源位与取值 | 分频位（÷(n+1)） | 门控位 | 行号 |
|---|---|---|---|---|---|
| `hclk_rkvdec0_root` | `CLKSEL_CON(89)` `0x464` | `[1:0]`：0 `clk_200m_src`、1 `clk_100m_src`、2 `clk_50m_src`、3 `xin24m` | — | `GATE_CON(40)` `0x8A0` bit0 | 1616-1618 |
| `aclk_rkvdec0_root` | `CLKSEL_CON(89)` | `[8:7]`：0 GPLL、1 CPLL、2 AUPLL、3 SPLL | `[6:2]` | `GATE_CON(40)` bit1 | 1619-1621 |
| `aclk_rkvdec_ccu` | `CLKSEL_CON(89)` | `[15:14]`：0 GPLL、1 CPLL、2 AUPLL、3 SPLL | `[13:9]` | `GATE_CON(40)` bit2 | 1622-1624 |
| `hclk_rkvdec0` | — | 父时钟 `hclk_rkvdec0_pre` | — | `GATE_CON(40)` bit3 | 2380-2381 |
| `aclk_rkvdec0` | — | 父时钟 `aclk_rkvdec0_pre` | — | `GATE_CON(40)` bit4 | 2382-2383 |
| `hclk_rkvdec0_pre` | — | 链接门控，链接 `hclk_vdpu_root` | — | `GATE_CON(40)` bit5 | 2434 |
| `aclk_rkvdec0_pre` | — | 链接门控，链接 `aclk_vdpu_root` | — | `GATE_CON(40)` bit6 | 2435 |
| `clk_rkvdec0_ca` | `CLKSEL_CON(90)` `0x468` | `[5]`：0 GPLL、1 CPLL | `[4:0]` | `GATE_CON(40)` bit7 | 1625-1627 |
| `clk_rkvdec0_hevc_ca` | `CLKSEL_CON(90)` | `[12:11]`：0 GPLL、1 CPLL、2 NPLL、3 `clk_1000m_src` | `[10:6]` | `GATE_CON(40)` bit8 | 1628-1630 |
| `clk_rkvdec0_core` | `CLKSEL_CON(91)` `0x46C` | `[5]`：0 GPLL、1 CPLL | `[4:0]` | `GATE_CON(40)` bit9 | 1631-1633 |
| `aclk_vdpu_root` | `CLKSEL_CON(98)` `0x488` | `[6:5]`：0 GPLL、1 CPLL、2 AUPLL | `[4:0]` | `GATE_CON(44)` `0x8B0` bit0 | 1677-1679 |
| `aclk_vdpu_low_root` | `CLKSEL_CON(98)` | `[8:7]`：0 `clk_400m_src`、1 `clk_200m_src`、2 `clk_100m_src`、3 `xin24m` | — | `GATE_CON(44)` bit1 | 1680-1682 |
| `hclk_vdpu_root` | `CLKSEL_CON(98)` | `[10:9]`：0 `clk_200m_src`、1 `clk_100m_src`、2 `clk_50m_src`、3 `xin24m` | — | `GATE_CON(44)` bit2 | 1683-1685 |
| `aclk_jpeg_decoder_root` | `CLKSEL_CON(99)` `0x48C` | `[6:5]`：0 GPLL、1 CPLL、2 AUPLL、3 SPLL | `[4:0]` | `GATE_CON(44)` bit3 | 1686-1688 |
| `aclk_vdpu_low_pre` | — | 链接门控，链接 `aclk_vdpu_root` | — | `GATE_CON(44)` bit5 | 2431 |
| `aclk_jpeg_decoder_pre` | — | 链接门控，链接 `aclk_vdpu_root` | — | `GATE_CON(44)` bit7 | 2430 |
| `aclk_vpu` | — | 父时钟 `aclk_vdpu_low_pre` | — | `GATE_CON(44)` bit8 | 2346 |
| `hclk_vpu` | — | 父时钟 `hclk_vdpu_root` | — | `GATE_CON(44)` bit9 | 1718 |
| `aclk_jpeg_decoder` | — | 父时钟 `aclk_jpeg_decoder_pre` | — | `GATE_CON(45)` `0x8B4` bit2 | 2358 |
| `hclk_jpeg_decoder` | — | 父时钟 `hclk_vdpu_root` | — | `GATE_CON(45)` bit3 | 1702 |
| `aclk_jpeg_encoder0` | — | 父时钟 `aclk_vdpu_low_pre` | — | `GATE_CON(44)` bit10 | 2350-2351 |
| `aclk_jpeg_encoder1` | — | 父时钟 `aclk_vdpu_low_pre` | — | `GATE_CON(44)` bit12 | 2352-2353 |
| `aclk_jpeg_encoder2` | — | 父时钟 `aclk_vdpu_low_pre` | — | `GATE_CON(44)` bit14 | 2354-2355 |
| `aclk_jpeg_encoder3` | — | 父时钟 `aclk_vdpu_low_pre` | — | `GATE_CON(45)` bit0 | 2356-2357 |
| `hclk_jpeg_encoder0` | — | 父时钟 `hclk_vdpu_root` | — | `GATE_CON(44)` bit11 | 1694-1695 |
| `hclk_jpeg_encoder1` | — | 父时钟 `hclk_vdpu_root` | — | `GATE_CON(44)` bit13 | 1696-1697 |
| `hclk_jpeg_encoder2` | — | 父时钟 `hclk_vdpu_root` | — | `GATE_CON(44)` bit15 | 1698-1699 |
| `hclk_jpeg_encoder3` | — | 父时钟 `hclk_vdpu_root` | — | `GATE_CON(45)` bit1 | 1700-1701 |

- `aclk_vpu` 的父链是 `aclk_vdpu_low_pre` → `aclk_vdpu_low_root` → `aclk_vdpu_root`。`aclk_vdpu_low_root` 没有分频位，`aclk_vpu` 的频率等于它的选源；`CLKSEL_CON(98)` 的 `[8:7]` 写 0 时选 `clk_400m_src` 396 MHz。`hclk_vpu` 挂在 `hclk_vdpu_root` 下，选源为 `clk_200m_src` 时 198 MHz。设备树为 `aclk_vpu` 写 594 MHz，父链只到 396 MHz，达不到（开发板实测，见"Linux 解码 MPEG-2 与 JPEG 时"一表）。
- `aclk_jpeg_decoder` 的父链是 `aclk_jpeg_decoder` → `aclk_jpeg_decoder_pre`（`GATE_CON(44)` bit7，链接 `aclk_vdpu_root`）→ `aclk_jpeg_decoder_root`（`GATE_CON(44)` bit3，选源与分频在 `CLKSEL_CON(99)`）。公共段写 `CLKSEL_CON(99)` ← `0x007F0001` 之后 `[6:5]` 为 0、`[4:0]` 为 1，即 GPLL 1188 MHz ÷2 = 594 MHz；设备树为它写 600 MHz，达不到。`hclk_jpeg_decoder` 挂在 `hclk_vdpu_root` 下，198 MHz。
- 四个 JPEG 编码核的时钟：`aclk_jpeg_encoder0`～`3` 的父时钟是 `aclk_vdpu_low_pre`（`GATE_CON(44)` bit5），即低速段的第二个门控；它的父链再往上是 `aclk_vdpu_low_root`（bit1）与 `aclk_vdpu_root`（bit0）。因此四核访问之前，低速段与公共段都必须在位。`hclk_jpeg_encoder0`～`3` 的父时钟是 `hclk_vdpu_root`（`GATE_CON(44)` bit2，公共段）。设备树为 `aclk_jpeg_encoder0`～`3` 写 594 MHz，父链只到 `clk_400m_src` 396 MHz，达不到；Armbian 实测 `aclk_jpeg_encoder0`～`3` 396 MHz、`hclk_jpeg_encoder0`～`3` 198 MHz。

- `PD_VDPU` 中其余单元的门控位：`GATE_CON(44)` bit10～15 JPEG 编码核 0～2 的 A、H；`GATE_CON(45)` `0x8B4` bit0、1 JPEG 编码核 3，bit2 `aclk_jpeg_decoder`，bit3 `hclk_jpeg_decoder`，bit4 `hclk_iep2p0`，bit5 `aclk_iep2p0`，bit7 `hclk_rga2`，bit8 `aclk_rga2` `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1689-1719、:2346-2359]`。
- 主线时钟驱动没有定义 `GATE_CON(44)` 的 bit4 与 bit6 `[推断]`。依据：在 `clk-rk3588.c` 中搜索 `RK3588_CLKGATE_CON(44)`，仅见 bit0～3、5、7～15。
- `clk_100m_src`、`clk_200m_src`、`clk_400m_src` 与 `clk_1000m_src` 标为 `CLK_IS_CRITICAL`，始终运行 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:691-731]`。
- 链接门控：打开前，它链接的根时钟必须已打开。主线用 `GATE_LINK` 描述这一关系 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2430-2443]`。
- AUPLL 也是 I2S 等音频时钟的可选源 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:885、:921]`，它的频率可能随音频设置改变 `[推断]`。

### vdec1 的时钟

本表的依据是 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c]`，"行号"一列写该文件中定义这一时钟的行。`CLKSEL_CON(93)` 的偏移是 `0x474`，`(94)` 是 `0x478`，`GATE_CON(41)` 是 `0x8A4`。布局与 vdec0 的 `CLKSEL_CON(89)`～`(91)` 不同：两个根时钟与 `clk_rkvdec1_ca` 合在 `CLKSEL_CON(93)` 里，`clk_rkvdec1_hevc_ca` 与 `clk_rkvdec1_core` 合在 `(94)` 里。

| 时钟 | 寄存器 | 选源位与取值 | 分频位（÷(n+1)） | 门控位 | 行号 |
|---|---|---|---|---|---|
| `hclk_rkvdec1_root` | `CLKSEL_CON(93)` `0x474` | `[1:0]`：0 `clk_200m_src`、1 `clk_100m_src`、2 `clk_50m_src`、3 `xin24m` | — | `GATE_CON(41)` `0x8A4` bit0 | 1634-1636 |
| `aclk_rkvdec1_root` | `CLKSEL_CON(93)` | `[8:7]`：0 GPLL、1 CPLL、2 AUPLL、3 NPLL | `[6:2]` | `GATE_CON(41)` bit1 | 1637-1639 |
| `clk_rkvdec1_ca` | `CLKSEL_CON(93)` | `[14]`：0 GPLL、1 CPLL | `[13:9]` | `GATE_CON(41)` bit6 | 1640-1642 |
| `clk_rkvdec1_hevc_ca` | `CLKSEL_CON(94)` `0x478` | `[6:5]`：0 GPLL、1 CPLL、2 NPLL、3 `clk_1000m_src` | `[4:0]` | `GATE_CON(41)` bit7 | 1643-1645 |
| `clk_rkvdec1_core` | `CLKSEL_CON(94)` | `[12]`：0 GPLL、1 CPLL | `[11:7]` | `GATE_CON(41)` bit8 | 1646-1648 |
| `hclk_rkvdec1` | — | 父时钟 `hclk_rkvdec1_pre` | — | `GATE_CON(41)` bit2 | 2376-2377 |
| `aclk_rkvdec1` | — | 父时钟 `aclk_rkvdec1_pre` | — | `GATE_CON(41)` bit3 | 2378-2379 |
| `hclk_rkvdec1_pre` | — | 链接门控，链接 `hclk_vdpu_root` | — | `GATE_CON(41)` bit4 | 2436 |
| `aclk_rkvdec1_pre` | — | 链接门控，链接 `aclk_vdpu_root` | — | `GATE_CON(41)` bit5 | 2437 |

- `GATE_CON(41)` 只有九个门控位（bit0～8），没有 vdec0 `GATE_CON(40)` bit2 的 CCU 位；bit2、3 与 bit6～8 比 vdec0 的对应位前移一位。
- `aclk_rkvdec1_root` 的选源表（`gpll_cpll_aupll_npll_p`）有四个父时钟，没有无定义的编码。
- 设备树为 `PD_RKVDEC1` 列出 `HCLK_RKVDEC1`、`ACLK_RKVDEC1` 加两个 VDPU 根时钟，切换期间要打开的门控见上面"切换期间要打开的时钟"表的 `PD_RKVDEC1` 一行；两个链接门控挂在两个 VDPU 根时钟下，父时钟一并打开就是 `GATE_CON(44)` 的 bit0 与 bit2。
- 设备树为 `aclk_rkvdec1` 写 800 MHz 上限，`clk_rkvdec1_core` 与 `clk_rkvdec1_ca` 写 600 MHz，`clk_rkvdec1_hevc_ca` 写 1000 MHz `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1430-1451]`。

### AV1 的时钟

本表的依据是 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c]`，"行号"一列写该文件中定义这一时钟的行。`GATE_CON(68)` 的偏移是 `0x910`，`CLKSEL_CON(163)` 的偏移是 `0x58C`。

| 时钟 | 寄存器 | 选源位与取值 | 分频位（÷(n+1)） | 门控位 | 行号 |
|---|---|---|---|---|---|
| `aclk_av1_root` | `CLKSEL_CON(163)` `0x58C` | `[6:5]`：0 GPLL、1 CPLL、2 AUPLL | `[4:0]` | `GATE_CON(68)` bit0 | 979-981 |
| `pclk_av1_root` | `CLKSEL_CON(163)` | `[8:7]`：0 `clk_200m_src`、1 `clk_100m_src`、2 `clk_50m_src`、3 `xin24m` | — | `GATE_CON(68)` bit3 | 982-984 |
| `aclk_av1_pre` | — | 链接门控，链接 `aclk_vdpu_root` | — | `GATE_CON(68)` bit1 | 2442 |
| `pclk_av1_pre` | — | 链接门控，链接 `hclk_vdpu_root` | — | `GATE_CON(68)` bit4 | 2443 |
| `aclk_av1` | — | 父时钟 `aclk_av1_pre` | — | `GATE_CON(68)` bit2 | 2420-2421 |
| `pclk_av1` | — | 父时钟 `pclk_av1_pre` | — | `GATE_CON(68)` bit5 | 2418-2419 |

- `aclk_av1_root` 的选源表（`gpll_cpll_aupll_p`）只有三个父时钟，第 4 种编码没有定义。
- 设备树为 `aclk_av1` 与 `pclk_av1` 各写 400 MHz 上限；`pclk_av1_root` 的四个源最高 198 MHz（`clk_200m_src`），400 MHz 达不到 `[推断]`。`aclk_av1_root` 取 GPLL ÷3 = 396 MHz，不高于上限。

### 编码核的时钟

本表的依据是 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c]`，"行号"一列写该文件中定义这一时钟的行。厂商内核的同一份表在 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/clk/rockchip/clk-rk3588.c:1712-1733]`，字段与门控位相同；两核的链接门控在厂商的 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/clk/rockchip/clk-link.c:99-100]`。`CLKSEL_CON(102)` 的偏移是 `0x498`，`(104)` 是 `0x4A0`，`GATE_CON(47)` 是 `0x8BC`，`(48)` 是 `0x8C0`。

| 时钟 | 寄存器 | 选源位与取值 | 分频位（÷(n+1)） | 门控位 | 行号 |
|---|---|---|---|---|---|
| `hclk_rkvenc0_root` | `CLKSEL_CON(102)` `0x498` | `[1:0]`：0 `clk_200m_src`、1 `clk_100m_src`、2 `clk_50m_src`、3 `xin24m` | — | `GATE_CON(47)` `0x8BC` bit0 | 1728-1730 |
| `aclk_rkvenc0_root` | `CLKSEL_CON(102)` | `[8:7]`：0 GPLL、1 CPLL、2 NPLL | `[6:2]` | `GATE_CON(47)` bit1 | 1731-1733 |
| `hclk_rkvenc0` | — | 父时钟 `hclk_rkvenc0_root` | — | `GATE_CON(47)` bit4 | 1734-1735 |
| `aclk_rkvenc0` | — | 父时钟 `aclk_rkvenc0_root` | — | `GATE_CON(47)` bit5 | 1736-1737 |
| `clk_rkvenc0_core` | `CLKSEL_CON(102)` | `[15:14]`：0 GPLL、1 CPLL、2 AUPLL、3 NPLL | `[13:9]` | `GATE_CON(47)` bit6 | 1738-1740 |
| `hclk_rkvenc1_root` | `CLKSEL_CON(104)` `0x4A0` | 与 `hclk_rkvenc0_root` 相同 | — | `GATE_CON(48)` `0x8C0` bit0 | 1722-1724 |
| `aclk_rkvenc1_root` | `CLKSEL_CON(104)` | 与 `aclk_rkvenc0_root` 相同 | `[6:2]` | `GATE_CON(48)` bit1 | 1725-1727 |
| `hclk_rkvenc1_pre` | — | 链接门控，链接 `hclk_rkvenc0` | — | `GATE_CON(48)` bit2 | 2433 |
| `aclk_rkvenc1_pre` | — | 链接门控，链接 `aclk_rkvenc0` | — | `GATE_CON(48)` bit3 | 2432 |
| `hclk_rkvenc1` | — | 父时钟 `hclk_rkvenc1_pre` | — | `GATE_CON(48)` bit4 | 2342-2343 |
| `aclk_rkvenc1` | — | 父时钟 `aclk_rkvenc1_pre` | — | `GATE_CON(48)` bit5 | 2344-2345 |
| `clk_rkvenc1_core` | `CLKSEL_CON(104)` | 与 `clk_rkvenc0_core` 相同 | `[13:9]` | `GATE_CON(48)` bit6 | 1741-1743 |

- `aclk_rkvencN_root` 的选源表（`gpll_cpll_npll_p`）只有三个父时钟，第 4 种编码没有定义。
- 设备树为编码核列出 `ACLK_RKVENC0` 500 MHz 与 `CLK_RKVENC0_CORE` 800 MHz 的上限，`HCLK_RKVENC0` 不写频率 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4937]`。
- `PD_VENC0` 的设备树时钟表是 `HCLK_RKVENC0`、`ACLK_RKVENC0`；`PD_VENC1` 的是 `HCLK_RKVENC1`、`HCLK_RKVENC0`、`ACLK_RKVENC0`、`ACLK_RKVENC1` `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:929-951]`。Linux 打开一个时钟时同时打开它的父时钟，因此两核切换期间要打开的门控是：核 0 打开 `GATE_CON(47)` 的 bit0、1、4、5；核 1 打开 `GATE_CON(48)` 的 bit0～5（含两个链接门控）。
- 核 1 的四个门控挂在核 0 的 `hclk_rkvenc0`、`aclk_rkvenc0` 下（两个链接门控），核 0 上电之后它们保持打开。核 1 只能在核 0 的时钟打开之后切换。
- `GATE_CON(47)` 的 bit2、bit3 两份时钟驱动都没有定义：两份 `clk-rk3588.c` 中 `RK3588_CLKGATE_CON(47)` 只有 bit0、1、4、5、6 `[推断]`。
- 开发板实测（Windows 运行中）：两核的 `CLKSEL_CON(102)`、`(104)` 都是 `0x00008088`，`hclk` 取 `clk_200m_src`（198 MHz），`aclk` 取 CPLL ÷3（500 MHz），`core` 取 AUPLL ÷1（786 MHz）。

### RGA3 的时钟

本表的依据是 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c]`，"行号"一列写该文件中定义这一时钟的行。`CLKSEL_CON(100)` 的偏移是 `0x490`，`CLKSEL_CON(174)` 是 `0x5B8`，`GATE_CON(76)` 是 `0x930`。

| 时钟 | 寄存器 | 选源位与取值 | 分频位（÷(n+1)） | 门控位 | 行号 |
|---|---|---|---|---|---|
| `clk_rga3_0_core` | `CLKSEL_CON(100)` `0x490` | `[15:13]`：0 GPLL、1 CPLL、2 NPLL、3 AUPLL、4 SPLL | `[12:8]` | `GATE_CON(45)` `0x8B4` bit12 | 1715-1717 |
| `hclk_rga3_0` | — | 父时钟 `hclk_vdpu_root` | — | `GATE_CON(45)` bit10 | 1711-1712 |
| `aclk_rga3_0` | — | 父时钟 `aclk_vdpu_root` | — | `GATE_CON(45)` bit11 | 1713-1714 |
| `clk_rga3_1_core` | `CLKSEL_CON(174)` `0x5B8` | `[15:14]`：0 GPLL、1 CPLL、2 AUPLL、3 SPLL | `[13:9]` | `GATE_CON(76)` `0x930` bit6 | 1601-1603 |
| `aclk_rga3_root` | `CLKSEL_CON(174)` | `[6:5]`：0 GPLL、1 CPLL、2 AUPLL | `[4:0]` | `GATE_CON(76)` bit0 | 1604-1606 |
| `hclk_rga3_root` | `CLKSEL_CON(174)` | `[8:7]`：0 `clk_200m_src`、1 `clk_100m_src`、2 `clk_50m_src`、3 `xin24m` | — | `GATE_CON(76)` bit1 | 1607-1609 |
| `hclk_rga3_1` | — | 父时钟 `hclk_rga3_root` | — | `GATE_CON(76)` bit4 | 1610-1611 |
| `aclk_rga3_1` | — | 父时钟 `aclk_rga3_root` | — | `GATE_CON(76)` bit5 | 1612-1613 |

- 核 1 的五个门控只服务它自己：两个 root、`hclk_rga3_1`、`aclk_rga3_1` 与 `clk_rga3_1_core`。`GATE_CON(76)` 的 bit2、bit3 两份时钟驱动都没有定义：`RK3588_CLKGATE_CON(76)` 只有 bit0、1、4、5、6 `[推断]`。这两个位本驱动不写，只在"能否访问核 1"里核为 0。
- 核 0 的 `hclk_rga3_0`、`aclk_rga3_0` 挂在公共段的两个 VDPU 根时钟下（`GATE_CON(44)` 的 bit2 与 bit0），不另选源；`clk_rga3_0_core` 的 `CLKSEL_CON(100)` `[7:0]` 是 `clk_rga2_core` 的选源与分频，本驱动不读写 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1708-1710]`。
- 两份设备树都没有为 RGA3 写频率。开发板 Armbian 下固件把 `clk_rga3_0_core`、`aclk_rga3_root` 与 `clk_rga3_1_core` 留在 CPLL ÷2 = 750 MHz、两个 `hclk` root 留在 `clk_200m_src` 198 MHz（`clk_summary` 与 `CLKSEL_CON` 的读数，见"RGA3 的读数"）。本模块的目标是 GPLL ÷2 = 594 MHz 与 `clk_200m_src`（[电源域与时钟的设计](design.md)的"选源与分频"）。CPLL 的频率由固件定，本驱动不核它。
- 设备树的 `rga3_core0` 在 `PD_RGA30` 下（父域 `PD_VDPU`），时钟表是 `ACLK_RGA3_0`、`HCLK_RGA3_0`；`rga3_core1` 是顶层域 `PD_RGA31`，时钟表是 `HCLK_RGA3_1`、`ACLK_RGA3_1` `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4005-4011、:4095-4101]`。

### RGA3 的复位位

`SOFTRST_CON(45)` 的偏移是 `0xAB4`，`SOFTRST_CON(76)` 是 `0xB30`。两核各三根复位线的位取自 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:481-483、:732-736]`。主线设备树为两核各列 `SRST_RGA3_n_CORE`、`SRST_A_RGA3_n`、`SRST_H_RGA3_n` 三根；厂商设备树没有 `resets` `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1265-1307]`。

| 寄存器 | 位 | 复位线 |
|---|---|---|
| `SOFTRST_CON(45)` `0xAB4` | bit10、bit11、bit12 | `H_RGA3_0`、`A_RGA3_0`、`RGA3_0_CORE` |
| `SOFTRST_CON(45)` | bit0、bit1 | `A_JPEG_ENCODER3`、`H_JPEG_ENCODER3`（VEPU121 核 3） |
| `SOFTRST_CON(45)` | bit2、bit3 | `A_JPEG_DECODER`、`H_JPEG_DECODER`（rkjpegd） |
| `SOFTRST_CON(76)` `0xB30` | bit2、bit3 | `H_RGA3_BIU`、`A_RGA3_BIU`（本驱动不拉，只核为 0） |
| `SOFTRST_CON(76)` | bit4、bit5、bit6 | `H_RGA3_1`、`A_RGA3_1`、`RGA3_1_CORE` |

- 复位位为 1 表示复位保持。本驱动拉本核的三根，次序是 core、axi、ahb，每根拉住之后延时 1 µs 再撤销，写使能只覆盖本核的一位 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga.c:692-702]`。

### IEP2 的时钟

本表的依据是 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c]`，行号写该文件中定义这一时钟的行。`CLKSEL_CON(99)` 的偏移是 `0x48C`，`GATE_CON(45)` 是 `0x8B4`。

| 时钟 | 寄存器 | 选源位与取值 | 分频位（÷(n+1)） | 门控位 | 行号 |
|---|---|---|---|---|---|
| `clk_iep2p0_core` | `CLKSEL_CON(99)` `0x48C` | `[12]`：0 GPLL、1 CPLL | `[11:7]` | `GATE_CON(45)` `0x8B4` bit6 | 1691-1693 |
| `hclk_iep2p0` | — | 父时钟 `hclk_vdpu_root` | — | `GATE_CON(45)` bit4 | 1689-1690 |
| `aclk_iep2p0` | — | 父时钟 `aclk_vdpu_low_pre` | — | `GATE_CON(45)` bit5 | 2348-2349 |

- `CLKSEL_CON(99)` 的 `[6:0]` 是 `aclk_jpeg_decoder_root` 的选源与分频（`[6:5]` 选源、`[4:0]` 分频），属公共段；本模块只写 `[12:7]`（写使能 `0x1F80`）`[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1686-1688]`。
- 开发板读数（探测模式 0，视频单元都不上电时）：第一次上电之前 `GATE_CON(45)` 为 `0x01BF`（固件留下的状态：核心时钟的 bit6 为 0，其余两个关着；本模块下电一次之后为 `0x01FF`）、`CLKSEL_CON(99)` 为 `0x0101`、`SOFTRST_CON(45)` 为 0；上电表之后 `GATE_CON(45)` 为 `0x018F`（bit4～6 为 0，三个时钟打开），`CLKSEL_CON(99)` 的 `[12:7]` 为 `0x02`；下电表之后 `GATE_CON(45)` 回到 `0x01FF`，随后公共段放掉，`PD_VDPU` 断电。
- 核心时钟取 GPLL ÷3 = 396 MHz：`[12]` 写 0、`[11:7]` 写 2。手册的复位值就是分频 `0x02`，Armbian 下实测 396 MHz；设备树没有给核心时钟定上限，本模块不取"可分频时钟取 GPLL ÷2"的规则（594 MHz 没有在板上运行过）`[参考: ext-src/rk3588-trm/text/part1-ch02-cru.txt:5651-5675]`。
- `aclk_iep2p0` 的父时钟 `aclk_vdpu_low_pre` 是低速段的门控（`GATE_CON(44)` bit5），`hclk_iep2p0` 的父时钟 `hclk_vdpu_root` 是公共段的门控（`GATE_CON(44)` bit2）；`aclk` 的父时钟最高只有 `clk_400m_src` 396 MHz，与低速段同频，因此本模块不写这两个时钟的频率。
- 设备树的 `iep` 节点在 `PD_VDPU` 下，时钟表是 `ACLK_IEP2P0`、`HCLK_IEP2P0`、`CLK_IEP2P0_CORE`，带 `rockchip,skip-pmu-idle-request`，本模块不写 PMU、不发空闲请求 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4901]`。
- 公共段在 `GATE_CON(45)` 上的掩码是 `0x01BF`，含 bit0～5、7、8（`PD_VDPU` 下各单元的门控在切换期间一并关闭），不含 bit6；本模块的上电表与下电表只写 bit4～6（掩码 `0x0070`），其中 bit4、5 与公共段的掩码相交。公共段只在引用计数由 0 变非 0、由非 0 变 0 时执行它的表（`RkgVidVdpuGet`/`RkgVidVdpuPut` 里的 `RkgVidVdpuGetPlan`/`RkgVidVdpuPutPlan`，`driver/video_hw.c` 的 450～463 行）；IEP2 的上电表在公共段之后执行、下电表在公共段之前执行，运行期间公共段不运行，因此这两位不与 IEP2 的稳定态重叠。

### IEP2 的复位位

`SOFTRST_CON(45)` 的偏移是 `0xAB4`，位取自 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:475-477]`；设备树为 `iep` 节点列出三根（`rst_a`、`rst_h`、`rst_s`）`[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4893-4894]`。

| 寄存器 | 位 | 复位线 |
|---|---|---|
| `SOFTRST_CON(45)` `0xAB4` | bit4 | `H_IEP2P0`（设备树 `rst_h`） |
| `SOFTRST_CON(45)` | bit5 | `A_IEP2P0`（设备树 `rst_a`） |
| `SOFTRST_CON(45)` | bit6 | `IEP2P0_CORE`（设备树 `rst_s`） |

- 复位位为 1 表示复位保持。复位先试软复位：`IEP_CONFIG0` 的 bit21（厂商 `ACLK_SRESET_P`）写 1，等 `STATUS` 的 bit0（`arst_finish_done`）置起；超时才按 A、H、CORE 的次序拉住三根、延时 5 µs、再依次撤销。厂商的注释写明这个延时不能省，否则复位之后 IOMMU 不工作 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:1017-1043]`。

### vdec0 与 VDPU 的复位位

`SOFTRST_CON(40)` 的位取自 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:420-428]`，`SOFTRST_CON(44)` 的位取自 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:456-462]`，`SOFTRST_CON(44)` 的 bit10～15 与 `SOFTRST_CON(45)` 的 bit0、1 取自同文件 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:463-472]`。

| 寄存器 | 位 | 复位线 |
|---|---|---|
| `SOFTRST_CON(40)` `0xAA0` | bit2 | `A_RKVDEC_CCU` |
| `SOFTRST_CON(40)` | bit3、bit4 | `H_RKVDEC0`、`A_RKVDEC0` |
| `SOFTRST_CON(40)` | bit5、bit6 | `H_RKVDEC0_BIU`、`A_RKVDEC0_BIU` |
| `SOFTRST_CON(40)` | bit7、bit8、bit9 | `RKVDEC0_CA`、`RKVDEC0_HEVC_CA`、`RKVDEC0_CORE` |
| `SOFTRST_CON(44)` `0xAB0` | bit4、bit5、bit6 | `A_VDPU_BIU`、`A_VDPU_LOW_BIU`、`H_VDPU_BIU` |
| `SOFTRST_CON(44)` | bit7 | `A_JPEG_DECODER_BIU`（设备树没有用这一根，驱动只核它为 0、不拉） |
| `SOFTRST_CON(44)` | bit8、bit9 | `A_VPU`、`H_VPU`（VDPU121 与 AVS+ 共用；VEPU2 编码段也在同一窗口） |
| `SOFTRST_CON(44)` | bit10～bit15 | `A_JPEG_ENCODER0`、`H_JPEG_ENCODER0`、`A_JPEG_ENCODER1`、`H_JPEG_ENCODER1`、`A_JPEG_ENCODER2`、`H_JPEG_ENCODER2`（JPEG 编码核 0～2 的 A、H） |
| `SOFTRST_CON(45)` `0xAB4` | bit0、bit1 | `A_JPEG_ENCODER3`、`H_JPEG_ENCODER3`（JPEG 编码核 3 的 A、H） |
| `SOFTRST_CON(45)` `0xAB4` | bit2、bit3 | `A_JPEG_DECODER`、`H_JPEG_DECODER`（JPEG 解码单元的两根；设备树 `video_a`、`video_h`） |

### vdec1 的复位位

`SOFTRST_CON(41)` 的偏移是 `0xAA4`，位取自 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:430-437]`。设备树为 vdec1 列出五根（`video_a`、`video_h`、`video_cabac`、`video_core`、`video_hevc_cabac`），与 vdec0 的五根同名同位序前移一位 `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1447-1450]`。

| 寄存器 | 位 | 复位线 |
|---|---|---|
| `SOFTRST_CON(41)` `0xAA4` | bit2、bit3 | `H_RKVDEC1`、`A_RKVDEC1`（设备树 `video_h`、`video_a`） |
| `SOFTRST_CON(41)` | bit4、bit5 | `H_RKVDEC1_BIU`、`A_RKVDEC1_BIU` |
| `SOFTRST_CON(41)` | bit6 | `RKVDEC1_CA`（设备树 `video_cabac`） |
| `SOFTRST_CON(41)` | bit7、bit8 | `RKVDEC1_HEVC_CA`、`RKVDEC1_CORE`（设备树 `video_hevc_cabac`、`video_core`） |

### AV1 的复位位

`SOFTRST_CON(68)` 的偏移是 `0xB10`，位取自 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:660-663]`。设备树为 av1d 列出四根（`video_a`、`video_h`、两根 BIU），厂商设备树只用前两根 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5151-5171]`。

| 寄存器 | 位 | 复位线 |
|---|---|---|
| `SOFTRST_CON(68)` `0xB10` | bit1 | `A_AV1_BIU` |
| `SOFTRST_CON(68)` | bit2 | `A_AV1`（设备树 `video_a`） |
| `SOFTRST_CON(68)` | bit4 | `P_AV1_BIU` |
| `SOFTRST_CON(68)` | bit5 | `P_AV1`（设备树 `video_h`） |

### 编码核的复位位

`SOFTRST_CON(47)` 的偏移是 `0xABC`，`SOFTRST_CON(48)` 是 `0xAC0`，下表每一行的位取自 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:486-497]`。设备树为 rkvenc0 与 rkvenc1 只列 A、H、CORE 三根复位线（`video_a`、`video_h`、`video_core`），BIU 的两根没有列 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4937、:4955-4976]`。

| 寄存器 | 位 | 复位线 |
|---|---|---|
| `SOFTRST_CON(47)` `0xABC` | bit2、bit3 | `H_RKVENC0_BIU`、`A_RKVENC0_BIU` |
| `SOFTRST_CON(47)` | bit4、bit5、bit6 | `H_RKVENC0`、`A_RKVENC0`、`RKVENC0_CORE` |
| `SOFTRST_CON(48)` `0xAC0` | bit2、bit3 | `H_RKVENC1_BIU`、`A_RKVENC1_BIU` |
| `SOFTRST_CON(48)` | bit4、bit5、bit6 | `H_RKVENC1`、`A_RKVENC1`、`RKVENC1_CORE` |

- 复位位为 1 表示复位保持。厂商驱动复位编码核时依次拉住 `video_a`、`video_h`、`video_core` 三根、延时 5 µs、再依次撤销 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2474-2480]`。
- 设备树的 rkvenc0、rkvenc1 带 `rockchip,skip-pmu-idle-request`，厂商驱动在这种情况下不写 PMU 的总线空闲请求 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.h:823-829]`。

### GPLL

| 寄存器 | 偏移 | 内容 |
|---|---|---|
| `GPLL_CON0` | `0x1C0` | `[9:0]` = m |
| `GPLL_CON1` | `0x1C4` | `[5:0]` = p，`[8:6]` = s |
| `GPLL_CON2` | `0x1C8` | `[15:0]` = k（小数部分） |
| `MODE_CON0` | `0x280` | `[3:2]` = GPLL 模式：0 晶振、1 PLL |

- 依据：GPLL 用 `PLL_CON(112)` 起的三个寄存器，模式位在 `MODE_CON0` 的 bit2 起两位 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:669-671]`。
- 输出 = 24 MHz × m / p >> s。开发板的 GPLL 为 1188 MHz `[参考: tfa/rk3588/rk3588_clk.c:57-60]`。字段与计算方法与 GPU 内核驱动核对 CPLL 时相同，见[RK3588 的 PMU、CRU 与电压](../../../external/mali-g610/power-clock.md#CRU)。

## 外部电源

- `PD_VCODEC` 需要外部电源 `vdd_vdenc_s0` `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1341]`。它是 RK806 的 `dcdc-reg4`，设备树标 `regulator-always-on` 与 `regulator-boot-on`，范围 550～950 mV `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-rock-5b-5bp-5t.dtsi:743-754]`。
- UEFI 开机时把 RK806 的 BUCK4 设为 750 mV。
- Windows 下没有 RK806 的驱动，GPU 内核驱动不能开关这一路电源，见[RK3588 的 PMU、CRU 与电压 › 电压](../../../external/mali-g610/power-clock.md#电压)。

## 读数

### Windows 冷启动时

开发板实测，取自 GPU 内核驱动启动时的只读快照：

| 寄存器 | 读数 | 视频域的状态 |
|---|---|---|
| PMU `0x10C` | `0x00000000` | 没有空闲请求 |
| PMU `0x118`、`0x120` | `0x00000FFF`、`0x00000FFF` | bit0～11 为 1：对应的域都处于空闲 |
| PMU `0x14C` | `0x0000FFF9` | bit2 为 0：`PD_VCODEC` 已上电；bit6～12 为 1：`PD_VENC0`、`PD_VENC1`、`PD_RKVDEC0`、`PD_RKVDEC1`、`PD_VDPU`、`PD_RGA30`、`PD_AV1` 已断电 |
| PMU `0x180` | `0x0000FFF9` | bit2 为 0：`PD_VCODEC` 已上电 |
| PMU `0x290` | `0xFFFF8001` | bit5～11 为 0：上一行的七个域已断电 |

### Windows 运行中

开发板实测，Windows 桌面运行中、GPU 内核驱动已启动、视频单元都未使用，经 `gpudiag.ps1 rphys` 读取：

| 寄存器 | 读数 | 解读 |
|---|---|---|
| PMU `0x10C`～`0x114` | `0x00000000`、`0x00000000`、`0x00000000` | 没有空闲请求 |
| PMU `0x118`～`0x120` | `0x00000FFE`、`0x00000000`、`0x00000FFE` | bit0 为 0：GPU 域在工作；bit1～11 与冷启动时相同 |
| PMU `0x14C` | `0x0000FFF8` | bit2 为 0：`PD_VCODEC` 已上电；bit6～12 为 1：七个视频域已断电 |
| PMU `0x180` | `0x0000FFF8` | 同上 |
| PMU `0x1A0` | `0x00000000` | — |
| PMU `0x1F0`～`0x1F8` | `0xFF0007FF`、`0x000003FF`、`0x00FFF800` | — |
| PMU `0x290` | `0xFFFF8003` | — |
| CRU `CLKSEL_CON(89)`～`(91)` | `0x00008100`、`0x00001801`、`0x00000001` | — |
| CRU `CLKSEL_CON(93)`、`(94)` | `0x00000300`、`0x000000E0` | 第二个解码核的时钟选择 |
| CRU `CLKSEL_CON(98)`、`(99)` | `0x00000021`、`0x00000160` | — |
| CRU `GATE_CON(40)`～`(45)` | 都是 `0x00000000` | 门控位都为 0：时钟都未关闭，与 Linux 空闲时不同 |
| CRU `SOFTRST_CON(40)`～`(45)` | 都是 `0x00000000` | 复位都未保持 |
| CRU `CLKSEL_CON(102)`、`(104)` | `0x00008088`、`0x00008088` | 编码核两核的时钟选择，两核相同 |
| CRU `GATE_CON(47)`、`(48)` | 都是 `0x00000000` | 编码核的门控位都为 0：时钟都未关闭，与 `GATE_CON(40)`～`(45)` 相同 |
| CRU `SOFTRST_CON(47)`、`(48)` | 都是 `0x00000000` | 编码核的复位都未保持 |
| CRU `GPLL_CON0`～`2` | `0x000000C6`、`0x00000042`、`0xFFFF0000` | — |
| CRU `MODE_CON0` | `0x00000544` | — |

### Linux 空闲时

开发板实测，Armbian 厂商内核空闲时（视频单元都未使用）。这组读数可作为单元测试的真实输入。

| 寄存器 | 读数 | 解读 |
|---|---|---|
| PMU `0x10C` | `0x000013FF` | Linux 对已断电的域保持空闲请求 |
| PMU `0x118`、`0x120` | `0x00081FFF`、`0x00081FFF` | — |
| PMU `0x14C` | `0x0000FFFF` | `PD_VCODEC` 也已断电 |
| PMU `0x180` | `0x0441FFFF` | — |
| PMU `0x1A0` | `0x00000000` | — |
| PMU `0x1F0` | `0xBE0000F1` | bit16、bit18 为 0 |
| PMU `0x1F8` | `0x41FFFF0E` | bit16、bit18 为 1：`PD_RKVDEC0`、`PD_VDPU` 的内存已断电 |
| PMU `0x290` | `0xFEDF0001` | — |
| CRU `CLKSEL_CON(89)` | `0x00000300` | `aclk_rkvdec0_root` = AUPLL ÷1；`aclk_rkvdec_ccu` = GPLL ÷2；`hclk_rkvdec0_root` = `clk_200m_src` |
| CRU `CLKSEL_CON(90)` | `0x00001801` | `clk_rkvdec0_ca` = GPLL ÷2；`clk_rkvdec0_hevc_ca` = `clk_1000m_src` ÷1 |
| CRU `CLKSEL_CON(91)` | `0x00000001` | `clk_rkvdec0_core` = GPLL ÷2 |
| CRU `CLKSEL_CON(98)` | `0x00000021` | `aclk_vdpu_root` = CPLL ÷2；`aclk_vdpu_low_root` = `clk_400m_src`；`hclk_vdpu_root` = `clk_200m_src` |
| CRU `CLKSEL_CON(99)` | `0x00000101` | `aclk_jpeg_decoder_root` = GPLL ÷2 |
| CRU `GATE_CON(40)` | `0x000003FF` | vdec0 的十个门控都关闭 |
| CRU `GATE_CON(41)` | `0x000001FF` | — |
| CRU `GATE_CON(44)` | `0x0000FFAA` | bit0、2、4、6 打开 |
| CRU `GATE_CON(45)` | `0x00001FFF` | — |
| CRU `SOFTRST_CON(40)`、`(44)`、`(45)` | `0x00000000` | 没有复位线拉着 |
| CRU `GPLL_CON0`、`1`、`2` | `0x000000C6`、`0x00000042`、`0xFFFF0000` | m = 198、p = 2、s = 1、k = 0：1188 MHz |
| CRU `MODE_CON0` | `0x00000544` | GPLL 模式 = 1（PLL） |

- Linux 下 `PD_VCODEC` 空闲时断电，Windows 冷启动时它保持上电。差别来自两边的启动软件：Linux 的电源域驱动关闭没有使用者的域，UEFI 不关闭 `[推断]`。
- Linux 空闲时 `GATE_CON(44)` 的 `0x0000FFAA` 里 bit3 `aclk_jpeg_decoder_root` 与 bit7 `aclk_jpeg_decoder_pre` 为 1、`GATE_CON(45)` 的 `0x00001FFF` 里 bit2 `aclk_jpeg_decoder` 与 bit3 `hclk_jpeg_decoder` 为 1：JPEG 解码单元空闲时四个门控位都关着。`CLKSEL_CON(99)` 为 `0x00000101`（GPLL ÷2 = 594 MHz），选源符合本驱动为它上电的前提。

### 编码核的读数

开发板实测，Windows 桌面运行中、视频单元都未使用。PMU 的读数与上面"Windows 运行中"一表相同（同一组寄存器）：`0x14C` 为 `0x0000FFF8`（`PD_VCODEC` 上电，`PD_VENC0`、`PD_VENC1` 断电）、`0x290` 为 `0xFFFF8003`（两核的 repair 位为 0）、`0x1F8` 为 `0x00FFF800`（两核的内存断电）、`0x118` 与 `0x120` 为 `0x00000FFE`（两核的总线处于空闲）。

| 寄存器 | 读数 | 解读 |
|---|---|---|
| CRU `CLKSEL_CON(102)`、`(104)` | 都是 `0x00008088` | `hclk_rkvencN_root` = `clk_200m_src`（198 MHz）；`aclk_rkvencN_root` = CPLL ÷3（500 MHz）；`clk_rkvencN_core` = AUPLL ÷1（786 MHz） |
| CRU `GATE_CON(47)`、`(48)` | 都是 `0x00000000` | 两核的门控位都为 0：时钟都未关闭 |
| CRU `SOFTRST_CON(47)`、`(48)` | 都是 `0x00000000` | 两核的复位都未保持 |

- 固件把编码核的选源留在 CPLL 与 AUPLL 上。本模块上电时改写成 GPLL 整数分频（`aclk` 396 MHz、`core` 594 MHz），见[电源域与时钟的设计](design.md)的"编码核（PD_VENC0、PD_VENC1）"一节。
- 编码核以下读数尚未取得：`0x000` 的产品号、`0x02C` 的状态与两组 IOMMU 的 `STATUS`；编码核的上下电与链的读数见[测试](testing.md)的验证记录，本节只列平台寄存器。
- Armbian 厂商内核是否在这块板上打开了编码核、实际频率与中断号：未取回 `clk_summary`、`pm_genpd_summary` 与 `/proc/interrupts` 的输出。

### vdec1 的读数

第二个解码核的四个专用 CRU 寄存器（`CLKSEL_CON(93)`、`(94)`、`GATE_CON(41)`、`SOFTRST_CON(41)`）在 Windows 下的读数已由 `Windows 运行中` 一表的对应行给出（同一组 rphys 读数，视频单元未使用）；PMU 的位在"Windows 冷启动时"与"Linux 空闲时"两表（`0x14C` bit9 为 1：`PD_RKVDEC1` 断电；`0x118`、`0x120` bit7 为 1：总线空闲；`0x290` bit8 为 0、`0x1F8` bit17 为 1）。上电后与下电后的读数还没有：开发板没有为 vdec1 上过电，随第一次上板的验证记录补进本节。

| 寄存器 | 读数 | 解读 |
|---|---|---|
| CRU `CLKSEL_CON(93)` | `0x00000300` | `hclk_rkvdec1_root` = `clk_200m_src`；`aclk_rkvdec1_root` = GPLL ÷1；`clk_rkvdec1_ca` = GPLL ÷1 |
| CRU `CLKSEL_CON(94)` | `0x000000E0` | `clk_rkvdec1_hevc_ca` = GPLL ÷1；`clk_rkvdec1_core` = GPLL ÷2 |
| CRU `GATE_CON(41)` | `0x00000000`（Windows 运行中）、`0x000001FF`（Linux 空闲时） | Windows 下九个门控都未关闭；Linux 空闲时九个全关 |
| CRU `SOFTRST_CON(41)` | `0x00000000` | 七根复位线都没有拉着 |

- 厂商内核 Armbian 空闲时（开发板实测，`clk_summary`）：`clk_rkvdec1_core` 与 `clk_rkvdec1_ca` 为 594 MHz（GPLL ÷2），`hclk_rkvdec1` 为 198 MHz（`clk_200m_src`），与本模块"所有可分频的时钟取 GPLL ÷2、总线时钟取常开固定源"的目标一致（[电源域与时钟的设计](design.md)的 vdec1 一节）。固件把选源留在 GPLL ÷1 与 GPLL ÷2，时钟都未使用。
- vdec1 的窗口寄存器（ID 等）与两组 IOMMU 的读数也没有：随第一次上板的探测记录补进本节。

### Linux 解码 MPEG-2 与 JPEG 时（VDPU121 与 rkjpegd）

开发板实测，Armbian 厂商内核用厂商 MPP 解码 MPEG-2（由 VDPU121 解）与 JPEG（由 rkjpegd 解）。来源为 `clk_summary`、`pm_genpd_summary` 与解码进行中对单个时钟的连续采样。

| 项 | 读数 | 解读 |
|---|---|---|
| `aclk_vpu` | 396 MHz | 父链为 GPLL 1188 MHz → `clk_400m_src` 396 MHz → `aclk_vdpu_low_root` → `aclk_vdpu_low_pre` → `aclk_vpu`。设备树的 `assigned-clock-rates` 为 594 MHz，父链只能给出 396 MHz |
| `hclk_vpu`、`hclk_jpeg_decoder` | 198 MHz | — |
| `aclk_jpeg_decoder` | 第一次解码之前 594 MHz（GPLL ÷2）；解码过一次之后空闲时为 50 MHz | 设备树写 600 MHz。厂商驱动在空闲时降频（`jpegd` 节点没有 `disable-auto-freq`）；作业运行时为 594 MHz 是推断：解码期间的采样中 594 MHz 与 50 MHz 各约一半 `[推断]` |
| `PD_VDPU`（genpd 名 `vdpu`，域号 21） | 空闲 `off-0`；解码 MPEG-2 或 JPEG 期间 `on` | 两个单元与各自的 IOMMU 都在这个域下；genpd 中 `vdpu` 是 `av1`、`rkvdec0`、`rkvdec1`、`rga30` 的父域 |
| 运行时电源 | 正在用的单元为 `active`，`autosuspend_delay_ms` 为 2000 | 最后一个作业结束 2 秒后才放运行时电源 |
| 时钟门控 | MPEG-2 连续解码期间，`aclk_vpu` 只在 1500 次采样中的 111 次为使能，`hclk_vpu` 只在 1000 次中的 11 次为使能 | 厂商驱动按作业开关时钟：作业开始前打开，结束后关闭 |

- 由最后一行得出：电源域为 `on`、单元为 `active` 时，单元的时钟仍可能是关的。从外部（例如 `/dev/mem`）读这两个单元的寄存器，不能以"解码进行中"作为安全条件；只有在本驱动自己打开时钟并核对门控之后才读。
- rkjpegd 的产品号（`0xFDB90000`）为 `0xdb1f0005`。来源是厂商驱动在 probe 时读取并缓存的值，经 `/proc/mpp_service/supports-device` 与 `/dev/mpp_service` 的产品号查询两处得到，没有直接读寄存器。厂商驱动对产品号小于 `0xdb1f0006` 的单元，在中断状态里软复位完成位为 0（上一帧的软复位没有完成）时再手动软复位一次 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:408-416]`；RK3588 的单元属于这一种。

### AV1 的寄存器

AV1 专用的三块 CRU 寄存器（`GATE_CON(68)`、`CLKSEL_CON(163)`、`SOFTRST_CON(68)`）没有开发板读数：开发板没有为 AV1 单元上过电，固件把 `PD_AV1` 留在断电状态，这三块的读数随 AV1 第一次上板的验证记录补进本节。PMU 与 GPLL 的读数与 vdec0 共用上面三节的取值（同一组寄存器）。

### JPEG 编码四核的读数

开发板实测，Windows 运行中、探测模式 1 逐核上电与下电：

| 寄存器 | 读数 | 解读 |
|---|---|---|
| CRU `GATE_CON(44)` | 四核依次上电后逐次读到 `0xf088`、`0xc088`、`0x0088`、`0x0088`；全部下电后回到 `0xfc88` | 每核上电清它自己的 A、H 两位门控（bit10～15 中核 0～2 的六位）；`0x88` 的 bit3、bit7 是 JPEG 解码单元空闲时关着的两位 |
| CRU `GATE_CON(45)` | 核 3 上电后读到 `0x1bc`；全部下电后回到 `0x1bf` | bit0、1 是核 3 的 A、H，上电后清 0；其余位是 JPEG 解码、IEP2 与 RGA2 的门控，这些单元未使用时为 1 |
| CRU `CLKSEL_CON(98)` | `0x00000001` | 三个 VDPU 根时钟取 GPLL ÷2（594 MHz）、`clk_400m_src`（396 MHz）与 `clk_200m_src`（198 MHz）；单元未使用时的固件读数 `0x21` 见"Windows 运行中" |
| CRU `SOFTRST_CON(44)`、`(45)` | 都是 `0x00000000` | 复位都未保持 |

- 门控读数与主机单测的期望表逐位相同：核 0 上电后 bit10、11 清 0（`0xf088`），核 1 上电后 bit12、13 清 0（`0xc088`），核 2 上电后 bit14、15 清 0（`0x0088`），核 3 的两位在 `GATE_CON(45)`、上电后清 0（`0x1bc`）。

### RGA3 的读数

开发板实测两组。Linux 空闲时（Armbian 厂商内核，视频单元都未使用；`/dev/mem` 读 PMU 与 CRU）；Windows 运行中（GPU 内核驱动已启动、视频单元都未使用，`gpudiag rphys` 读 PMU 与 CRU）。`0x150` 只在 Windows 一组里取到：为 `0`，即固件把 `PD_RGA31` 留在上电状态。

| 寄存器 | Linux 空闲时 | Windows 运行中 | 解读 |
|---|---|---|---|
| PMU `0x14C` | `0x0000FFFF` | `0x0000FFF8` | bit11 为 1：`PD_RGA30` 断电 |
| PMU `0x150` | `0x00000441` | `0x00000000` | bit0 为 1 时是断电请求。Linux 下 `PD_RGA31` 断电；Windows 下为 0 且 `0x290` bit15 为 1，固件留着它上电 |
| PMU `0x10C` | `0x000013FF` | `0x00000000` | Linux 对已断电的 `PD_RGA31` 保持空闲请求（bit12 为 1） |
| PMU `0x118` | `0x00081FFF` | `0x00000EBE` | bit12 是 `PD_RGA31` 的空闲应答 |
| PMU `0x120` | `0x00081FFF` | `0x00000EBE` | 两组 bit12 分别为 1 与 0：Linux 空闲时总线已空闲，Windows 下没有 |
| PMU `0x1F0` | `0xBE0000F1` | `0xFF0007FF` | bit24 是 `PD_RGA31` 的内存电源链 |
| PMU `0x1F8` | `0x41FFFF0E` | `0x00FAF800` | 两组 bit24 分别为 1 与 0：Linux 下 `PD_RGA31` 的内存已断电，Windows 下仍上电 |
| PMU `0x290` | `0xFEDF0001` | `0xFFFF8283` | bit15 为 0 与 1：`PD_RGA31` 的 repair 位；bit10 为 1 与 0：`PD_RGA30` 的 repair 位；Windows 一组的 bit9 为 1（`PD_VDPU` 上着电），与"Windows 运行中"一表的 `0xFFFF8003` 不同（多出 bit7 与 bit9），原因没有查到 |
| CRU `CLKSEL_CON(100)` | `0x00002121` | `0x00002121` | `clk_rga3_0_core` 取 CPLL ÷2 = 750 MHz（`[15:13]` = 1、`[12:8]` = 1） |
| CRU `CLKSEL_CON(174)` | `0x00004221` | `0x00004221` | `aclk_rga3_root` 与 `clk_rga3_1_core` 取 CPLL ÷2 = 750 MHz，`hclk_rga3_root` 取 `clk_200m_src` 198 MHz |
| CRU `GATE_CON(45)` | `0x00001FFF` | `0x000001BF` | 两组 bit10～12 为 1：核 0 的三个时钟都关着 |
| CRU `GATE_CON(76)` | `0x00000073` | `0x00000000` | Linux 下核 1 的五个门控都关闭；Windows 下都未关闭 |
| CRU `SOFTRST_CON(45)`、`(76)` | `0x00000000` | `0x00000000` | 两核的三根复位线都没有拉着 |

- Linux 空闲时 `CLKSEL_CON(100)` 与 `CLKSEL_CON(174)` 的读数与 `clk_summary` 的三个时钟一致：`clk_rga3_0_core`、`aclk_rga3_root` 与 `clk_rga3_1_core` 都是 750 MHz。它们由固件留在 CPLL ÷2；本模块上电时改写成 GPLL ÷2 = 594 MHz，见"RGA3 的时钟"。
- Windows 一组的 `0x1F8` bit24 为 0（内存仍上电）、`0x120` bit12 为 0（总线不在空闲）、`0x150` bit0 为 0：`PD_RGA31` 首次上电走"固件已上电"的路径，不做内存复位（[电源域与时钟的设计](design.md)的 RGA3 一节）。此后下电把它与 Linux 空闲时一样留在断电状态。

### IEP2 的读数

开发板实测两组。Linux 空闲时（Armbian 厂商内核，视频单元都未使用；`/dev/mem` 读 PMU 与 CRU，`clk_summary` 读频率）；Windows 运行中（GPU 内核驱动已启动、视频单元都未使用，`gpudiag rphys` 读 PMU 与 CRU）。

| 寄存器 | Linux 空闲时 | Windows 运行中 | 解读 |
|---|---|---|---|
| PMU `0x290` | `0xFEDF0001` | `0xFFFF8283` | bit9 为 0 与 1：`PD_VDPU` 的 repair 位（Linux 下断电） |
| PMU `0x120` | `0x00081FFF` | `0x00000EBE` | bit8 为 1 与 0：Linux 下总线已空闲，Windows 下没有 |
| CRU `CLKSEL_CON(98)` | `0x00000021` | `0x00000001` | 两个 VDPU 根的选源；`[8:7]` = `clk_400m_src` 396 MHz、`[10:9]` = `clk_200m_src` 198 MHz |
| CRU `CLKSEL_CON(99)` | `0x00000101` | `0x00000101` | `[12]` = 0、`[11:7]` = 2：`clk_iep2p0_core` 取 GPLL ÷3 = 396 MHz；`[6:0]` = 1：`aclk_jpeg_decoder_root` 取 GPLL ÷2 |
| CRU `GATE_CON(44)` | `0x0000FFAA` | `0x0000FCAA` | bit1、5 为 1 与 0：Linux 下低速段的两根门控关着，Windows 下没关 |
| CRU `GATE_CON(45)` | `0x00001FFF` | `0x000001BF` | bit4、5 为 1：IEP2 的 `hclk` 与 `aclk` 门控关着；bit6 为 0：核心时钟的门控开着 |
| CRU `SOFTRST_CON(44)`、`(45)` | 都是 `0x00000000` | 都是 `0x00000000` | 复位都未保持 |
| `clk_summary` | `clk_iep2p0_core` 与 `aclk_iep2p0` 396 MHz、`hclk_iep2p0` 198 MHz | — | 与上一行的选源和分频一致 |

- Windows 一组是"RGA3 的读数"里同一段时间取到的一组：其中的 `GATE_CON(45)` 为 `0x01BF`、`CLKSEL_CON(99)` 为 `0x0101`，与上面"Windows 运行中"一表的 `0x00000000` 与 `0x00000160` 不同（那一组 `0x290` 是 `0xFFFF8003`，这一组是 `0xFFFF8283`），原因没有查到；两组对 IEP2 的判定结果相同（这一组的 `0x290` bit9 为 1，`0x120` bit8 为 0）。
- 上电表执行之后 `GATE_CON(45)` 的 bit4～6 为 0、`CLKSEL_CON(99)` 的 `[12:7]` 不变；下电表执行之后 bit4～6 回到 1（从 Windows 一组起算分别是 `0x018F` 与 `0x01FF`）。

