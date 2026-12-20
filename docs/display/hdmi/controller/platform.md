# HDMI 控制器：寄存器与外部事实

本文件记控制器窗内的寄存器、`CMU_STATUS` 与三路时钟、VO GRF 与 `SYS_GRF` 的位、TX_ON 引脚与开发板实测值。VOP2 的寄存器见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，DDC 与 HPD 状态位见 [EDID 读取的硬件与系统事实](../../monitors/edid/platform.md)。

## 控制器窗

- 端口 1 的 HDMI 控制器基址是 `0xFDEA0000`，端口 0 是 `0xFDE80000`。两个基址放在端口描述表里，映射时代码从表里取。
- 新表的 `GPU0` `_CRS` 带 HDMI 窗口时，驱动在 StartDevice 里用资源地址覆盖表里的基址；旧表没有窗口，保持上面的固定地址。
- 本模块用到的最大偏移是 `0xC7C`（DRM 信息帧的最后一个字），映射一页 `0x1000` 就够。
- 只有 EDK2 或 Linux 的 HDMI 驱动实际读写过的偏移才允许访问。已知读就挂死的三个偏移见 [README.md › 排障](README.md#排障)。
- 端口 0 的这条规矩由代码强制：`RkgDispCalcHdmi0Access` 按偏移与方向核一次，名单外的一律拒。名单与判据见[第一个口的模式切换 › hdmi0 的访问守卫与 SCDC](../port0-mode-switch/design.md#DSP-HDMI-P0SW-ACC%20hdmi0%20的访问守卫与%20SCDC)。端口 1 不过这道检查。
- 名单里另有 `0x0FC`（`I2CM_INTERFACE_WRDATA_0_3`）与 `0x960`（`SCRAMB_CONFIG0`）两项，都只写：EDK2 与 Linux 对这两个偏移都只写不读，第二个口经 DDC 写显示器的 SCDC 要写 `0x0FC`、开或关源端扰码要写 `0x960`，第一个口要采用同一条路就得把它们收进名单，收进来也只收"写"这一向——读它们一律返回"只写寄存器"，任何路径都不读（读了会挂总线）。扰码的当前状态因此记在软件里，不靠读回 `0x960`。
- 本驱动另把 DRM 信息帧的八个字 `0xC60`～`0xC7C` 收进名单，读写都放行：写信息帧之后要读回逐字比对。连同第一个口音频配置用的 11 个偏移（5 个读写、6 个只写），名单从 18 个可读、19 个可写变成 31 个可读、38 个可写。

| 寄存器 | 偏移 | 方向 | 说明 |
|---|---|---|---|
| `CMU_STATUS` | `0x0B0` | 读 | IPI、视频、链路三路时钟的开关（0 = 开）。访问其余控制器寄存器之前先读它 |
| `FRAME_COMPOSER_CONFIG9` | `0x864` | 读改写 | `KEEPOUT_REKEY_CFG` 的 `[9:8]` = 2（always） |
| `HDCP2LOGIC_CONFIG0` | `0x8E0` | 读改写 | `HDCP2_BYPASS` bit0 = 1 |
| `LINK_CONFIG0` | `0x968` | 读改写 | `OPMODE_DVI` bit4 清 0 = HDMI 模式 |
| `PKTSCHED_PKT_CONFIG1` | `0xA9C` | 读改写 | `AVI_FIELDRATE` bit12 清 0；DRM 信息帧另清 `DRMI_FIELDRATE` bit13 |
| `PKTSCHED_PKT_EN` | `0xAA8` | 读改写 | `AVI_TX_EN` bit13、`VSI_TX_EN` bit12、`GCP_TX_EN` bit3；DRM 信息帧 `DRMI_TX_EN` bit17 |
| `PKTSCHED_PKT_CONTROL0` | `0xAAC` | 写 | 写 2 = 清 avmute |
| `PKT_AVI_CONTENTS0`～`4` | `0xBE0`、`0xBE4`、`0xBE8`、`0xBEC`、`0xBF0` | 写 | AVI 信息帧，17 字节按字打包 |
| `PKT_DRMI_CONTENTS0`～`7` | `0xC60`、`0xC64`、`0xC68`、`0xC6C`、`0xC70`、`0xC74`、`0xC78`、`0xC7C` | 读改写 | DRM 静态元数据信息帧，30 字节按字打包；写完读回比对 |
| `SCRAMB_CONFIG0` | `0x960` | 只写 | 写 1 开源端扰码、写 0 关；这一偏移从不读，扰码状态记在软件里（见 [HDMI 2.0 高码率 › platform.md](../hdmi20-tmds/platform.md#源端要写的两个偏移)） |

## CMU_STATUS 与三路时钟

| 位 | 含义 | 0 表示 |
|---|---|---|
| bit1 | IPI 时钟关 | 开 |
| bit3 | 视频（VIDQP）时钟关 | 开 |
| bit5 | 链路（LINKQP）时钟关 | 开 |

- 三路都开，才允许访问 `CMU_STATUS` 以外的控制器寄存器。每个寄存器属于哪一路时钟未查到，因此取三路全开为条件。
- 三路时钟随本口 VP 的像素流开与关：VP 撤回（待机）时关，VP 出时序、像素流到达控制器之后 CMU 才重新放开。重新放开有滞后——开发板实测，第二个口把 VP1 点亮到 74.25 MHz（1920×1080@30、1280×720@60）之后 13~26 µs 读是 `0x24a`（ipi+vidqp 关），几十 ms 后同一口读 `0x255`；同一时刻提交确认之后的图层绑定按一帧（15~31 ms）自清，说明像素流当时已经在运行。控制器配置的守卫因此按 100 ms 预算、5 ms 步进轮询等它开，不按一次读数定成败。
- 开发板实测读到的值每次不同：`0x255`（三路全开，端口在出图）、`0x25a`、`0x26a`、`0x24a`、`0x240`（无 off 位）。bit0、bit2、bit4 是三路时钟"在运行"的指示位（Rockchip BSP 内核把这三位合成 `0x15` 读 `[参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:77]`），bit6 与 bit9 恒为 1，含义未逐位查到；判定只看 bit1、bit3、bit5 这三个 off 位。
- 时钟关着时读改写 `0x8E0` / `0x968` 会蓝屏 `0x124`（参数 1 = `0x12`）。
- `0xB0` 在 PHY 出复位之后读是安全的：它与 `CORE_ID` 同在第 0 页，那一页已经证明可读。

## VO GRF 与 SYS_GRF 的位

两个口的 REUSE 位在同一个 VO GRF 页里，但分成不同的寄存器与不同的位。本项目按端口取。

| 口 | 复用与颜色格式 | HPD 通路 | `GRANT_SEL` |
|---|---|---|---|
| 第一个口 | VO1_GRF `CON3`（`+0x0C`）bit9/10/11/13 = `0x2E00` | `SOC_CON7` bit12 = `0x1000` | VO1_GRF `CON9`（`+0x24`）bit10 = `0x0400` |
| 第二个口 | VO1_GRF `CON6`（`+0x18`）bit9/10/11/13 = `0x2E00` | `SOC_CON7` bit13 = `0x2000` | VO1_GRF `CON9`（`+0x24`）bit12 = `0x1000` |

- 两个口的 HDMI 字段都在 `VO1_GRF` 这一页（`0xFD5A8000`）：hdmi0 在 `CON3`、hdmi1 在 `CON6`（EDK2 的 `DwHdmiQpSetIomux`、Linux 的 `rk3588-base.dtsi`）。
- 两个口的复用位与颜色格式掩码同组：EDK2 的端口 0 分支用与端口 1 相同的宏，只是寄存器换成 `CON3`。
- `GRANT_SEL` 两个口同在 `CON9`：端口 0 是 bit10（`0x0400`），端口 1 是 bit12（`0x1000`）。
- `SOC_CON7` 的 bit12 属 hdmi0、bit13 属 hdmi1（Linux 把 bit13 叫 `HPD_HDMI1_IO_EN`）。
- 第一个口的这三项固件已写好，本模块只读核对、不写。开发板实测读回 `CON3` = `0x00002E00`、`CON9` = `0x00001400`、`SOC_CON7` = `0x00003A00`，本口的位都在。
- 第一个口换模式时，控制器配置的第 1 步按本口这一次的线路编码写 `CON3` 的颜色格式 `[3:0]`（RGB 时仍写 0）；开发板上原值这 8 位已是 0。
- `SYS_GRF` 的基址是 `0xFD58C000`，`SOC_CON7` 的偏移是 `0x31C`，两个口共用一个寄存器，各自占一位。
- GRF 的写入是 hiword 单位：写入值 = `(mask << 16) | (val & mask)`，只改掩码里的位。
- 颜色格式字段在同一个寄存器：`[3:0]` 编码（掩码 `0xF`）、`[7:4]` 位深（掩码 `0xF0`）。RGB 8bpc 是两段都写 0。
- `[3:0]` 的编码：RGB 0、YCbCr 4:2:2 1、YCbCr 4:4:4 2、YCbCr 4:2:0 3（与目标模式集的线路编码同值）。控制器配置的第 1 步按本口这一次的编码写这一笔；线路格式变化按换模式处理，重配控制器时一并写。4:2:0 的 `[3:0]` 是 3，厂商内核的 `rk3588_set_color_format` 对 `UYYVYY8_0_5X24`/`UYYVYY10_0_5X30` 写同一个值 `[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2026-2028、:2050-2053]`。
- 位深字段按 `RkgDispCalcWirePhyBpc` 写（YCbCr 4:2:2 恒按 8，其余编码按线路位深）：8 位写 0，10 位写 `6`（10BPC）。10 位时控制器配置在颜色格式那笔之后补一笔只改 `[7:4]` 的 hiword 写，写入值 = `(0xF0 << 16) | (6 << 4)`；8 位不补。第一个口在 `CON3`、第二个口在 `CON6`，各只改本口寄存器的 `[7:4]`。
- EDK2 一次写 `(3 << 12)`，会连第一个口的 bit12 一起改；本项目只写本口那一位。

## TX_ON 引脚

- 第二个口的 TX_ON 是 `GPIO0_PB7`（位号 15），GPIO0 的基址 `0xFD8A0000`。
- 引脚归属 ACPI 设备 `GPI0`，由 `rk3xgpio` 持有。只写 `SWPORT_DR_L`（`+0x00`）与 `SWPORT_DDR_L`（`+0x08`）的第 15 位，hiword 单位写，不读改写。
- 置位顺序先数据后方向；恢复顺序同向。反过来做会在切换方向的一瞬间把引脚驱动低。
- `SWPORT_EXT_PORT`（`+0x70`）只读，给回读判"方向输出且电平为 1"用。
- 第一个口的 TX_ON 是 `GPIO4_PB1`（位号 9），本模块只读核对：CRU `GATE_CON17` bit4 = 0 且 `EXT_PORT` bit9 = 1 判为通过，GPIO4 一笔都不写。引脚、门位与开发板读数见[显示控制器 VOP2 与 HDMI › 端口 0 的 TX_ON 引脚](../../../external/vop2-hdmi/README.md#端口%200%20的%20TX_ON%20引脚)。

## AVI 信息帧

- 17 字节：类型 `0x82`、版本 2、长度 13、校验和，再 13 个数据字节。
- 打包方式照厂商驱动：版本与长度进 `PKT_AVI_CONTENTS0` 的 `[15:8]` 与 `[23:16]`，校验和与 13 个数据字节按 4 字节一组、低字节在前进 `CONTENTS1`～`4` [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1658-1672]。sink 只取长度声明的前 13 个。
- 字段与 Linux 的 `hdmi_avi_infoframe_pack_only` 相同 [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:110-175]：数据字节 1 是 Y `[6:5]`、A0 `[4]`、S `[1:0]`；数据字节 2 是 C `[7:6]`、M `[5:4]`、R `[3:0]`；数据字节 3 是 ITC `[7]`、EC `[6:4]`、Q `[3:2]`；数据字节 4 是 VIC `[6:0]`；数据字节 5 是 YQ `[7:6]`、CN `[5:4]`、PR `[3:0]`。本驱动写 R = 8、A0 = 1，M 按模式 VIC 的宽高比。
- 校验和 = 256 减全部字节之和（模 256）。
- VIC 写在数据字节第 4 个（缓冲下标 7）。写 `RKG_DISP_HDMIQP_AVI_CFG` 的 `AviVic`：第二个口按 CTA-861 与 HDMI 1.4b/2.0 的规则从模式的 VIC 计算（纯函数 `RkgDispHdmiQpAviVic`，判序表见[模式设置 › AVI 的 VIC 规则](../../topology/mode-set/design.md#AVI%20的%20VIC%20规则)；本驱动不发厂商信息帧，HDMI VIC 的四档 4K 在 VIC 来自显示器 EDID 时写 CTA VIC、否则写 0），第一个口写模式的 VIC。模式的 VIC 为 0 时写 0。
- 线路编码写在数据字节 1 的 `[6:5]`（缓冲下标 4）：00 = RGB、01 = YCbCr 4:2:2、10 = YCbCr 4:4:4、11 = YCbCr 4:2:0。这一字节的 `[1:0]` 是扫描方式（underscan = 2），两个字段一起写。4:2:0 时整字节是 `0x62`，校验和随之下移 0x60（VIC 16、Q 缺省时是 `0xFD`）。厂商内核在 4:2:0 时把 AVI 的 colorspace 写成 `HDMI_COLORSPACE_YUV420` `[参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1572-1577]`。
- 色度写在数据字节 2（缓冲下标 5）的 `[7:6]` C 与数据字节 3（缓冲下标 6）的 `[6:4]` EC：BT.2020 时 C = 3、EC = 6；不是 BT.2020 时，YCbCr 线路写 C = 1（ITU-601，VIC 2、3、6、7、17、18、21、22）或 C = 2（ITU-709），RGB 两个字段都写 0 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2754-2763]。参数结构的 `Colorimetry` 0 = 不是 BT.2020、1 = BT.2020；调用方按目标记录的输出色彩空间给：HDR10（G2084_P2020）时 1，其余 0。见 [HDR10 信令的设计 › AVI 的色度](../../hdr/hdr10-signaling/design.md#avi-的色度)。
- 内容类型分两处写：ITC 在数据字节 3 的 `[7]`（缓冲下标 6），与量化范围 Q 的 `[3:2]` 同一字节，`[6:4]` 与 `[1:0]` 保持 0；CN 是 2 位，在数据字节 5 的 `[5:4]`（缓冲下标 8），四档字节是 `0x00`、`0x10`、`0x20`、`0x30`（00 图形、01 照片、10 影院、11 游戏）。ITC = 1 表示这一帧声明 IT 内容。位布局见 Linux 的 `hdmi_avi_infoframe_pack_only`：ITC 是 `ptr[2]`（数据字节 3）的 bit7、CN 是 `ptr[4]`（数据字节 5）的 `[5:4]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/hdmi.c:156-167]`。系统经 `DxgkDdiSetTargetContentType` 只给图形（1）与视频（2），驱动的映射是图形 → 图形、视频 → 影院，未初始化（0）、未指定（255）与其它值按图形；SDK 的 `D3DKMDT_VIDPN_PRESENT_PATH_CONTENT` 只有 `UNINITIALIZED`、`GRAPHICS`、`VIDEO`、`NOTSPECIFIED` 四个取值，照片与游戏两档在这个接口下收不到 `[SDK: d3dkmdt.h:1082-1095]`。没有收到过请求时 ITC 与 CN 都写 0，与没有内容类型时的帧相同。
- 内容类型的取值只在第二个口与 `FirstPortModeset` = 1 的第一个口写；第一个口缺省由固件写 AVI，驱动不修改。
- 系统切换内容类型时只重写 AVI 的五个字与 `PKT_EN` 的 `AVI_TX_EN`，不重配控制器；控制器时钟没全开或访问被拒时这一笔不算已生效，下一次写 AVI 的路径按记录的请求重试。
- 扫描方式写 Underscan（`0x02`）。EDK2 只在 sink 声明时改它。
- 量化范围在数据字节 3 的 `[3:2]`：0 = 缺省、1 = 有限、2 = 全范围。缓冲下标 6，左移 2 位写入。
- 取值规则由 EDID 视频能力块的 QS 与开关 `RgbRange` 决定：QS = 1 写 2；QS = 0 且 VIC ≥ 2 写 1；其余写 0。开关为 1 强制写 1、为 2 强制写 2。
- 写 Q = 1 且 VIC ≥ 2 时，查找表同时压到 10 位的 64～940。默认斜坡也开表。
- 第一个口在 `FirstPortModeset` = 0 时驱动不写 AVI。启动时只从第一个口的快照里解出固件的 Q 与 VIC，记一行日志。
- 第二个口接上时 EDID 没有读到，第一次 AVI 只能写 Q = 0。EDID 读成功后按新的 Q 只重写 AVI 五个字与 `PKT_EN`，因此系统随后提交同一模式、不重配控制器时 AVI 也是对的。
- 以下是固件（EDK2）与改为 Linux 字段之前本驱动写出的帧（没有 A0、M、R、YQ，YCbCr 不写 601/709），接管时的对照与主机单测按它们核对打包（`RkgDispHdmiQpAviFrame`）。开发板实测第二个口 1080p60 的原帧是 `type 0x82 len 13 vic 16`、Q 缺省、校验和 `0x5d`。同一 VIC 下 Q = 1 时校验和是 `0x59`，Q = 2 时是 `0x55`。4K60 点亮详细时序、AVI 还没有格式号时的原帧是 `vic 0 q 2`、校验和 `0x65`（开发板实测）；点亮 CTA 项后同一档写 VIC 97：Q = 2 时校验和 `0x04`，色度写 BT.2020 时 `0xe4`，整帧字节由主机单测 `D55` 核对。
- 同一帧（VIC 16、Q = 2）加内容类型后，ITC 让数据字节 3 从 `0x08` 变成 `0x88`，CN 字节逐档是 `0x00`、`0x10`、`0x20`、`0x30`，校验和因此逐档减 `0x10`：图形 `0xD5`、照片 `0xC5`、影院 `0xB5`、游戏 `0xA5`。基准是开发板那一帧，四个校验和由主机单测 `D98` 核对。

## DRM 静态元数据信息帧

- 30 字节按 dw-hdmi-qp 的 `dw_hdmi_qp_write_infoframe` 写进 `PKT_DRMI_CONTENTS0`～`7` 八个字。第一个字是头的版本与长度：`版本 << 8 | 长度 << 16`；类型 `0x87` 由硬件固定，不写。之后从校验和（帧下标 3）起每 4 字节一个字，最后一字只放 3 个字节、高字节为 0。
- 写序：清 `PKTSCHED_PKT_EN` 的 `DRMI_TX_EN` → 写八个字 → 清 `PKTSCHED_PKT_CONFIG1` 的 `DRMI_FIELDRATE` → 置 `DRMI_TX_EN`。写完读回八个字与 `PKT_EN`，逐字比对。
- 停发只清 `DRMI_TX_EN`。Pixio 的帧（校验和 `0x6E`）八个字是 `0x001A0100`、`0x6B00026E`、`0xD53D6B83`、`0xCD7D1F34`、`0xA706DE1C`、`0x693C463C`、`0x00051102`、`0x00000000`，由主机单测 `D116` 逐字核对。
- 依据 `[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:896-920、:954-968]`。第一个口的访问白名单与快照项见[第一个口换模式](../port0-mode-switch/design.md)。

## 开发板实测值

| 项目 | 值 |
|---|---|
| VO1_CON6 上电后的原值 | `0x00002E00`（复用位已置） |
| VO1_CON9 上电后的原值 | `0x00001400`（`GRANT_SEL` 已置） |
| SOC_CON7 上电后的原值 | `0x00003A00`（bit13 与 bit12 都是 1） |
| TX_ON 置高后的回读 | `dr 0x00008000`、`ddr 0x00008001`、`ext_port` bit15 = 1 |
| `CMU_STATUS` 在 PHY 锁相后 | `0x24a` / `0x25a` / `0x26a`，三路时钟都关（像素流尚未到达控制器） |
| `CMU_STATUS` 在 74.25 MHz 提交确认后 13~26 µs | `0x24a`（ipi+vidqp 关）；几十 ms 后同一口读 `0x255`（开发板实测） |
| 守卫等待时的 `W` 行 | `clocks off (0x0a); waiting up to 100 ms for ipi/vidqp/linkqp` |
| 守卫等待超时的 `E` 行 | `clocks off (0x…) after 100 ms; controller config refused (…; the mode change fails)` |
| 守卫等到后的 `I` 行 | `clocks came on after N ms (cmu_status 0x…)` |

- 上面的值来自开发板实测。控制器配置已接入点亮与换模式。两个口都在开发板上配置通过：第二个口走完 `port 1 step 1/6`～`6/6`，第一个口换到 720p、1080p 时 `port 0 commit … applied`。
- 复位后 `ddr` 读回 `0x00008001`：bit0 也被置了，不是本模块写的 [推断]。

术语见 [README.md › 术语](README.md#术语)。
