# HDMI 控制器：工作原理

本文件写 HDMI 控制器的引脚通路、一次性准备核对、控制器配置与 AVI 信息帧。两个微模块共用端口参数表 `RkgDispHdmiQpPort[]` 与执行上下文 `RKG_DISP_HDMIQP_CTX`。

## 概述

- 顺序照 EDK2 的 `DwHdmiQpSetup`：PHY 锁相环之后、PHY lane 之前配置控制器。
- 本模块的执行入口各自独立，互不调用，顺序由点亮序列编排：`RkgDispHdmiQpGrfIomux`、`RkgDispHdmiQpTxOnSet`、`RkgDispHdmiQpCtrlConfig`、`RkgDispHdmiQpAvmuteClear`、`RkgDispHdmiQpTxOnRestore`；另有只重写 AVI 的 `RkgDispHdmiQpAviRewrite`、只改内容类型的 `RkgDispHdmiQpAviContentSet` 与写 DRM 静态元数据信息帧的 `RkgDispHdmiQpDrmFrameSet`。
- 端口参数放在本模块的头文件，端口基址放在端口描述表。执行上下文在一次调用里用完即解，不存设备扩展。

## DSP-HDMI-CTRL-IFACE 引脚通路与 TX_ON

### 触发条件

当点亮序列要打开第二个口时，先调 `RkgDispHdmiQpGrfIomux` 写引脚通路，再调 `RkgDispHdmiQpTxOnSet` 拉高 TX_ON；停止设备时调 `RkgDispHdmiQpTxOnRestore` 写回。第一个口在换模式拿锁后、PHY0 锁相环之前调一次 `RkgDispHdmiQpGrfIomux` 做只读核对，`RkgDispHdmiQpCtrlConfig` 的开头再核一次。

### 流程

| 顺序 | 入口 | 做什么 |
|---|---|---|
| 1 | `RkgDispHdmiQpGrfIomux` | VO GRF 的复用位、`SYS_GRF` 的 HPD 通路位、VO GRF 的 `GRANT_SEL` |
| 2 | `RkgDispHdmiQpTxOnSet` | TX_ON 脚置输出高 |
| 3 | `dispout_hdptx.c` 的 CMN 相 | PHY 锁相环，等 `PHY_CLK_RDY` |
| 4 | `RkgDispHdmiQpCtrlConfig` | 控制器配置（六步，见下） |
| 5 | `dispout_hdptx.c` 的 lane 相 | PHY 的 4 条 lane，等 `PHY_RDY | PLL_LOCK_DONE` |
| 6 | `RkgDispHdmiQpAvmuteClear` | 等 50 µs，写 `PKTSCHED_PKT_CONTROL0` = 2，置 `GCP_TX_EN` |

- 第一个口没有第 1、2 步的写入：固件已做好，两个入口对它只读核对。
- 停止设备的顺序是：关链路 → 关图层 → 撤回 VP → PHY 复位（`RkgDispHdptxStopCleanup`）→ `RkgDispHdmiQpTxOnRestore` 把 TX_ON 写回。
- 引脚归属 ACPI 设备 `GPI0`，由 `rk3xgpio` 持有。只写 `SWPORT_DR_L`（`+0x00`）与 `SWPORT_DDR_L`（`+0x08`）的第 15 位，hiword 单位写，不读改写。
- 置位顺序先数据后方向；恢复顺序同向。反过来做会在切换方向的一瞬间把引脚驱动低。
- `SWPORT_EXT_PORT`（`+0x70`）只读，给回读判"方向输出且电平为 1"用。
- 第一个口的 TX_ON 是 `GPIO4_PB1`（位号 9），本模块只读核对：CRU `GATE_CON17` bit4 = 0 且 `EXT_PORT` bit9 = 1 判为通过，GPIO4 一笔都不写。引脚、门位与开发板读数见[显示控制器 VOP2 与 HDMI › 端口 0 的 TX_ON 引脚](../../../external/vop2-hdmi/README.md#端口%200%20的%20TX_ON%20引脚)。

第一个口的一次性准备只读核对，一笔不写：

1. 读 VO1_GRF 的 `CON3`、`CON9` 与 `SYS_GRF` 的 `SOC_CON7`，本口的复用位、`GRANT_SEL`、HPD 通路位都在才通过。
2. 读 CRU `GATE_CON17`。bit4（`PCLK_GPIO4`）为 1 时不读 GPIO4，判失败。
3. 读 GPIO4 的 `SWPORT_DR_L`、`SWPORT_DDR_L`、`EXT_PORT`。`EXT_PORT` bit9 = 1 才通过，方向位不看。

- 四个页都只读映射。判据是头文件里的纯函数 `RkgDispHdmiQpPrepGrfCheck`、`RkgDispHdmiQpPrepGateOpen`、`RkgDispHdmiQpPrepTxOnCheck`。
- 任一项对不上、门关着或映射失败：写一行 `E`（块、物理地址、偏移、读到的值、期望），返回失败。调用方（换模式）在第 1 步之前就停下，一笔不写、不写回。
- 端口 0 的控制器访问每笔过 hdmi0 白名单（`RkgDispCalcHdmi0Access`）。被拒的那一笔不访问，按偏移写一行 `E`，整次配置或清 avmute 返回失败。端口 1 不过这道检查。
- 停止设备时端口 0 没有要恢复的 TX_ON，`RkgDispHdmiQpTxOnRestore` 对它直接返回。
- 第一个口另有一道开关：换模式的开关为 0 时在入口拒绝，一个偏移都不访问（连 `CMU_STATUS` 也不读）。

### 数据结构与归属

| 数据 | 归属 | 说明 |
|---|---|---|
| 本口的 GRF 位、TX_ON 引脚 | `RKG_DISP_HDMIQP_PORT`（`RkgDispHdmiQpPort[]`，`dispout_hdmiqp.h`） | 每口一项，两个口都齐。端口 0 另有 `PrepReadOnly` = 1 与 GPIO4 的时钟门位；端口 1 的这三项为 0 |
| 本口的 HDMI 基址、VO GRF 页基址 | `RKG_DISP_PORT_HW`（`RkgDispPortHw[]`，`dispout_regs.h`） | 由端口描述表统一管，本模块只读 |
| 一次执行的映射窗、端口参数、被白名单拒掉的笔数 | 函数内的 `RKG_DISP_HDMIQP_CTX` | 用完即解，不存设备扩展 |
| TX_ON 进入前的数据与方向位 | 模块静态量，按端口分开 | 单适配器实例 |
| 一次性准备核对的拒绝计数、已写过日志的原因 | 模块静态量，按端口分开 | 同一原因只写第一次，之后只计数 |

- 本模块在 `RKG_DISP` 里只加 DRM 信息帧的状态 `InfoFrame.Drm[Port]`：它要跨调用保留"在发与否、当前帧与序号"，不像 TX_ON 的进入前状态那样一次启动内用完就清。其余状态仍放模块静态量。
- 端口 0 的表项照 EDK2 `DwHdmiQpSetIomux` 的端口 0 分支与第一个口的 TX_ON 引脚填，每项的取值见 [platform.md › VO GRF 与 SYS_GRF 的位](platform.md#VO%20GRF%20与%20SYS_GRF%20的位)。

### 并发与加锁

- IRQL：PASSIVE。
- 锁：本模块不拿锁。调用方（点亮序列、换模式、停止路径）在 PASSIVE 持 `Disp->Lock`；模块静态量靠这把锁串行。
- 分配：不分配内存。映射窗用完立即解映射。
- 日志：每笔写之前 `GpuLog` + `GpuLogPersist`；`Disp` 为空时一条日志都不写。

## DSP-HDMI-CTRL-CFG 控制器配置与 AVI

### 触发条件

当点亮序列在第 4 步配置控制器、第一个口换模式、读到 EDID 之后重写 AVI，或要点亮完成时清 avmute，调本微模块。配置之前先过时钟守卫（时钟没全开时等它开，等不到判失败）。

### 流程

控制器配置按厂商驱动 `dw_hdmi_qp_setup` 分 HDMI 与 DVI 两支 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2853-2903]。显示器是不是 HDMI 按目标 EDID 有没有 HDMI VSDB 判，没有解析出的 EDID 时按 HDMI（厂商驱动的缺省）；判据是纯函数 `RkgDispHdmiQpSinkKindOf`。第 2～5 步的读改写由纯函数 `RkgDispHdmiQpCtrlPlan` 给出：

| 步骤 | HDMI 显示器 | DVI 显示器 | 落在哪一块 |
|---|---|---|---|
| 1 | 颜色格式与位深：VO GRF 的颜色字段 `[3:0]` 格式、`[7:4]` 位深 | 同左 | VO GRF（hiword 写） |
| 2 | `LINK_CONFIG0` 清 `OPMODE_DVI`；`HDCP2LOGIC_CONFIG0` 置 `HDCP2_BYPASS` | `HDCP2LOGIC_CONFIG0` 置 `HDCP2_BYPASS`；`LINK_CONFIG0` 置 `OPMODE_DVI` | 控制器 |
| 3 | `FRAME_COMPOSER_CONFIG9` 的 `KEEPOUT_REKEY` = always | 清 `AVI_TX_EN` 与 `VSI_TX_EN` | 控制器 |
| 4 | AVI 信息帧：五个字写 `PKT_AVI_CONTENTS0..4`，清 `AVI_FIELDRATE`，置 `AVI_TX_EN` | 不写 | 控制器 |
| 5 | 清 `VSI_TX_EN`（不发 VSI）；TMDS 工作模式：`GLOBAL_SWDISABLE` 清 `AVP_DATAPATH_VIDEO_SWDISABLE`，`LINK_CONFIG0` 清 `OPMODE_FRL` 与 `OPMODE_FRL_4LANES` | 不写 | 控制器 |
| 6 | 读一次 `CMU_STATUS` 输出日志 | 同左 | 控制器（只读） |

- TMDS 工作模式照厂商驱动 `hdmi_set_op_mode` 的 TMDS 一支 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2515-2519]：上一会话或固件留下视频通路禁用位或 FRL 位时，时序到不了线上。端口 0 的 `0x044` 与 `0x968` 都在 hdmi0 的访问白名单里。
- DVI 一支：厂商驱动随后写 `PKTSCHED_PKT_CONTROL0` = 2 并置 `GCP_TX_EN`，这两笔由点亮序列随后的清 avmute 一步写。清两个信息帧使能是本驱动加的 [推断]：DVI 模式不发数据岛，清掉只为寄存器状态与"不发信息帧"一致。
- 厂商驱动对 DVI 显示器拒绝高于 340 MHz 的模式 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:4058-4059]。没有 HDMI VSDB 与论坛块的 EDID，链路上限按 340 000 kHz 算（EDID 解析的 `LinkMaxKhz`），模式枚举因此不报高于这一档的模式。

- 每一笔写之前先 `GpuLog` 再 `GpuLogPersist` 落盘：停止响应时日志末行就是出错前的那一步。
- 第 1 步写的是 GRF，本可以先于时钟检查做。这里放在检查之后，时钟守卫判失败时整个配置一个寄存器都不写，语义完整。
- 时钟守卫的取值是一个独立入口 `RkgDispHdmiQpCmuClocksOn`：读 `CMU_STATUS`，返回三路是否全开与 off 位掩码；判定本体是 `dispout_calc.c` 的纯函数 `RkgDispCalcHdmiQpCmuClocksOn`（主机单测 `D95` 逐值核对）。第一个口的 DDC 读取也用它，两个口共用一份判据。
- 三路时钟随本口 VP 的像素流开与关：VP 撤回（待机）时关，VP 出时序、像素流到达控制器之后 CMU 才重新放开。重新放开有滞后——板上实测，第二个口点亮到 74.25 MHz（1080p30、720p60）之后 13~26 µs 读是 `0x24a`（ipi+vidqp 关），几十 ms 后同一口是 `0x255`，提交确认之后的图层绑定按一帧自清（像素流当时已在运行）。因此 off 位不全 0 时不跳过，按 100 ms 预算、5 ms 步进轮询等它开；等到后多写一行 `clocks came on after N ms`，仍然继续配置。超时仍关着时写一行 `E`（`cmu_status`、off 掩码、等了多少 ms）并回 FALSE——调用方（点亮序列与换模式）按失败撤回，换模式向系统报失败，不再有"跳过之后仍报 `applied`"的结果。
- 清 avmute 用 `RkgDispHdmiQpDelayMs` 等 50 µs，再写 `PKTSCHED_PKT_CONTROL0` = 2 与 `GCP_TX_EN`。这段时间用 `KeStallExecutionProcessor`，不睡眠。
- 置 avmute 分两段：`RkgDispHdmiQpAvmuteSetBegin` 读 `CMU_STATUS` 后写 `PKTSCHED_PKT_CONTROL0` = 1 与 `GCP_TX_EN` 并记下时刻，`RkgDispHdmiQpAvmuteSetSettle` 只等余下的时间，两段合计 50 ms（`RKG_DISP_HDMIQP_AVMUTE_SET_MS`），让显示器先收到静音的 GCP 再失去信号 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:3234-3238、4103-4105]。`Begin` 写之前读 `CMU_STATUS`：三路时钟有关着的位时高于 `0xB0` 的偏移一个都不访问，回 FALSE，原因每口只写第一次。调用方是显示器关停与拔线关输出的步骤表（第一步，端口 0 在核对之后）和两个口的换模式（撤回或进待机之前）；停止路径把写入与等待拆开，第二个口写完先做第一个口的写回，`Settle` 再等余下的时间；置不上不判失败。

AVI 信息帧的字节布局、打包、校验和、VIC 与量化范围的取值规则、开发板读到的原帧见 [platform.md › AVI 信息帧](platform.md#AVI%20信息帧)。本模块决定的是：

- AVI 写参数里的 `AviVic`：第二个口由调用方（模式设置）按 CTA-861 与 HDMI 1.4b/2.0 的规则从模式的 VIC 计算（判据在本模块头文件的纯函数 `RkgDispHdmiQpAviVic`，判序表见 [模式设置 › AVI 的 VIC 规则](../../topology/mode-set/design.md#AVI%20的%20VIC%20规则)），第一个口等于模式的 VIC。模式的 VIC 为 0（详细时序、CVT）时 AVI 的 VIC 写 0（CEA-861 允许）；本模块不查模式表。
- 量化范围 Q 按 EDID 的 QS 与开关 `RgbRange` 取，按模式的 VIC（不是 AVI 写的 `AviVic`）判 CE 格式；写 Q = 1 且 VIC ≥ 2 时，查找表同时压到 10 位的 64～940。
- AVI 的字段按 Linux 的 `drm_hdmi_avi_infoframe_from_display_mode` 与厂商驱动的 `hdmi_config_AVI` 填，打包按 `hdmi_avi_infoframe_pack_only`（纯函数 `RkgDispHdmiQpAviFieldsOf`、`RkgDispHdmiQpAviPack`、`RkgDispHdmiQpAviWords`，控制器配置与只重写 AVI 两个入口共用）[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:110-175][参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:7447-7536][参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1553-1672]：
  - 有效格式 R = 8（与图像相同），数据字节 1 的 A0 置 1；图像宽高比 M 按模式的 CTA VIC 查（4:3、16:9，大于 16:9 的写"无"，由 VIC 带宽高比）。
  - 色度 C：BT.2020 时 C = 扩展、EC = BT.2020；YCbCr 线路按 VIC 写 ITU-601（VIC 2、3、6、7、17、18、21、22）或 ITU-709；RGB 写"无"。
  - YQ：RGB 线路、显示器是 HDMI 2.0（论坛块声明 SCDC 或声明 4:2:0）且 Q = 全范围时写全范围，其余写有限。
  - 扫描信息 S 写 underscan（2），RGB 线路的色度 C 写"无"（0）。这两项取 Linux 主线与 EDK2 的值，与厂商驱动不同：
    - Linux 主线 `drm_hdmi_avi_infoframe_from_display_mode` 写 `HDMI_SCAN_MODE_UNDERSCAN`，不设色度，RGB 时 C 保持 `hdmi_avi_infoframe_init` 清出的 0 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:7417-7427、7476-7480]；EDK2 的固件帧同样写 S = underscan、C = 0 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:800-811]。
    - 厂商驱动 `hdmi_config_AVI` 写 `HDMI_SCAN_MODE_NONE`（0），RGB 走 `default` 一支写 C = ITU-601 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1607-1611、1624]。
    - 取主线的理由：C 的 0 是"无数据"、S 的 2 是"Underscan"、S 的 0 是"无数据" [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1046-1073]。ITU-601 与 ITU-709 是 YCbCr 的色度，RGB 线路写 ITU-601 不对应任何事实，写"无数据"由显示器按 RGB 的缺省解释 [推断]。S = underscan 声明画面边缘就是有效像素，显示器不必过扫描裁边；它与 EDK2 的固件帧相同，第一个口接管前后 AVI 的这两项不变。这组取值已在开发板上随点亮与换模式发出，没有观察到显示问题。
  - DVI 显示器不写 AVI：只重写 AVI 的入口返回成功并记"跳过"。
- 第一个口在 `FirstPortModeset` = 0 时驱动不写 AVI；启动时只从第一个口的快照里解出固件的 Q 与 VIC，记一行日志。

VSI 与 HDMI VIC：

- 对 HDMI VIC 厂商信息帧，本驱动一律清 `VSI_TX_EN`，不发 VSI；也不解析 HDMI VSDB 里的 HDMI VIC 列表。立体 3D 只在进出帧封装 3D 时经同一通道发 3D/2D 尾随厂商信息帧（见[立体 3D](../../topology/stereo/design.md)），不改变 HDMI VIC 厂商帧不发的规则。HDMI 1.4b 的四档 4K（CTA VIC 95、94、93、98 = HDMI VIC 1～4，297 MHz）按 HDMI 1.4b 该由厂商信息帧带 HDMI VIC，本驱动没有这个渠道：这四档且 VIC 来自显示器 EDID 时，AVI 按 `HDMI_NO_VSI` 一支写 CTA VIC（显示器自己列了它）；VIC 不来自 EDID 时写 0（`HDMI_ONLY`）。立体 3D VSI 已实现并复用同一 VSI 通道：进入帧封装 3D 时发 3D VSI，离开时发 2D 尾随 VSI；HDMI VIC 1～4 所需厂商帧与 HDMI VIC 列表解析仍未实现。
- 对 VIC 大于 64 且显示器不是 HDMI 2.0（无 SCDC 声明也无 4:2:0）的，AVI 写 0（`HDMI14`）；EDK2 对没有 HDMI 论坛能力块的显示器同样写 0，Linux 还看 EDID 的视频数据块。

颜色位深：

- `RkgDispHdmiQpDepthWrite` 给 10 位的补写：8 位写 0，10 位写 `6`（10BPC）。
- 位深字段按 `RkgDispCalcWirePhyBpc` 取（YCbCr 4:2:2 恒为 8，其余编码取线路位深）：为 10 时控制器配置在颜色格式那笔（掩码 `[7:0]`、值 0）之后补一笔只改 `[7:4]` 的 hiword 写，写入值 = `(0xF0 << 16) | (6 << 4)`；为 8 时不补，写入与起点相同。依据：厂商在 8 位或 `YUYV10_1X20` 时写 8BPC [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2045-2048]。
- 第一个口在 `CON3`、第二个口在 `CON6`，各只改本口寄存器的 `[7:4]`。位定义 [网页: 主线 dw_hdmi_qp-rockchip.c（`RK3588_COLOR_DEPTH_MASK` GENMASK(7, 4)、`RK3588_10BPC` 0x6）]。
- 端口 0 的 `CON3` 只在 `FirstPortModeset` 非 0 的换模式路径写；开关为 0 时入口先拒，一个寄存器都不写。
- EDK2 一次写 `(3 << 12)`，会连第一个口的 bit12 一起改；本项目只写本口那一位。

### DRM 静态元数据信息帧

`RkgDispHdmiQpDrmFrameSet` 写或停 HDR 静态元数据信息帧。它不重配控制器，只动信息帧的八个字与 `PKTSCHED_PKT_EN`、`PKTSCHED_PKT_CONFIG1` 的两位。

- 给 30 字节帧（`RkgDispHdmiQpDrmFrame` 的输出）时依次：清 `DRMI_TX_EN` → 写 `PKT_DRMI_CONTENTS0`～`7`（`0xC60`～`0xC7C`）八个字 → 清 `DRMI_FIELDRATE` → 置 `DRMI_TX_EN` → 读回八个字与使能位，逐字比对。给空指针时只清 `DRMI_TX_EN` 并读回确认这一位是 0。
- 打包照 dw-hdmi-qp：第一个字是头的版本与长度（类型 `0x87` 由硬件固定，不写），之后从校验和起每 4 字节一个字，最后一字只放 3 个字节、高字节为 0。纯函数 `RkgDispCalcDrmWriteTable` 在 `dispout_calc.c`。
- 每口记一份状态 `Disp->InfoFrame.Drm[Port]`：在发与否、最后写成的 30 字节帧、调用方给的序号与同一帧重写的次数。换帧写一行日志（端口、EOTF、最大母版亮度、MaxCLL、校验和、读回结果）；同一帧重写只加计数，不再写日志。
- CMU 守卫照 `RkgDispHdmiQpAviRewrite`：三路时钟没全开时不写，`Skipped` 置 `TRUE` 并返回成功。端口 0 先做与控制器配置相同的一次性准备核对，每笔控制器访问过 hdmi0 白名单；白名单为此放行 `0xC60`～`0xC7C` 八个字。
- 调用方是时序提交路径与热插拔线程。第一个口的快照项 `PKTSCHED_PKT_EN` 的掩码含 bit17（连同 AVI、VSI、GCP 与音频包的使能位是 `0x0002B10E`），整组写回时按快照值把信息帧一并停发。

### 并发与加锁

| 项目 | 规则 |
|---|---|
| IRQL | PASSIVE。清 avmute 用 `KeStallExecutionProcessor` 等 50 µs |
| 锁 | 调用方在 PASSIVE 持 `Disp->Lock`。控制器配置从第一笔写到读完 `CMU_STATUS` 持本口的 `Disp->Ddc.DdcLock[Port]`（`RkgDispDdcLinkHold`），与本口的 DDC 事务串行，并把本口 I2CM 记为要重新初始化；锁序先 `Disp->Lock` 后 DDC 锁 |
| 分配 | 不分配内存。映射窗用完立即解映射 |
| 日志 | 每笔写之前 `GpuLog` + `GpuLogPersist` |

## 依赖

- 依赖端口描述表的端口表项、`GpuLog` 与 `GpuLogPersist`、`MmMapIoSpaceEx`。
- 被第二个口的点亮与撤回序列调用：引脚通路 → TX_ON → PHY 锁相环 → 控制器配置 → PHY lane → 清 avmute；停止时 TX_ON 写回。被第一个口的换模式调用控制器配置与清 avmute（[第一个口的模式切换](../port0-mode-switch/README.md)）。
- 被显示器电源关停、拔线关输出与两个口的换模式调用置 avmute（[显示器电源](../../monitors/monitor-power/design.md)）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 端口参数表放本模块的头文件 | 端口描述表的表项是"这一口在哪"，GRF 位与 TX_ON 引脚是"这一口怎么配" | 扩 `RKG_DISP_PORT_HW`，把 GRF 位放进端口描述表 | `driver/dispout_hdmiqp.h` 的 `RKG_DISP_HDMIQP_PORT` |
| 端口 0 的一次性准备只读核对、不写 | 固件已做好；GPIO4 整组归 Windows 的 GPIO 驱动，TX_ON 读回已是高；读回已是目标值就不写 | 照第二个口自己写 GRF 与 TX_ON | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpPrepVerify` |
| 换模式在 PHY0 锁相环之前核对，控制器配置开头再核一次 | PHY0 锁相环那一步开头就置 lane 复位，这一位不在快照里；核对放在后面再失败，写回放不开它。控制器配置开头那道留着，对不上时控制器一个偏移都不访问 | 只在控制器配置的开头核对 | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpGrfIomux` 与 `RkgDispHdmiQpCtrlConfig` |
| TX_ON 只看电平、不看方向 | 固件不访问这根脚，开发板上方向是输入、电平是高 | 要求输出高 | 开发板实测（`EXT_PORT` bit9 = 1、方向位为输入） |
| 端口 0 的控制器访问每笔过白名单，被拒判失败 | 读错偏移会挂死整机；被拒是代码写错，不能跳过接着做 | 只在入口核一张偏移表 | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpHdmiAllowed` |
| 端口 0 先判开关、再判端口参数 | 开关为 0 是最常见的拒绝原因，日志要写得出是哪一项、取值多少 | 只留端口参数一条判据 | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpBegin` |
| 每笔写之前落盘 | 控制器寄存器读错会挂死整机；日志末行就是出错点 | 只在入口与出口写日志 | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpCtrlConfig` |
| 时钟检查取三路全开，off 位不全 0 时按预算等它开（100 ms、5 ms 一步） | 每个寄存器属哪一路时钟未查到，仍取三路全开为条件；三路时钟随本口 VP 的像素流开与关，重新放开有滞后（板上实测 74.25 MHz 的换模式在提交确认后 13~26 µs 读 `0x24a`，几十 ms 后 `0x255`），只读一次就判失败会把正在放开的时钟误判成像素流缺失 | 只读一次，关着就跳过或判失败；只看 `LINKQPCLK_OFF`；或干脆不检查（读改写会蓝屏） | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpCtrlConfig`；开发板实测 |
| 等待超时仍关着时判失败（回 FALSE），不再跳过 | 跳过留下的输出没配控制器：板上第二个口 74.25 MHz 的四次换模式出的是错位、横纹与停格的旧画面，日志却报 `applied`；判失败走撤回，第二个口回落 1080p60 并向系统报失败 | 保留旧行为：读到 off 位就跳过（返回 TRUE、置 `Skipped`），调用方继续 lane 与 avmute 之外的步骤 | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpCtrlConfig`；开发板实测 |
| AVI 的 VIC 由模式的 VIC 按规则算（纯函数在本模块头文件），不按宽高查表 | 模式与显示器口径（EDID、HDMI 2.0）在模式设置一处，本模块只做算术，不查模式表 | 模块内按宽高查表推 VIC | `driver/dispout_hdmiqp.h` 的 `RkgDispHdmiQpAviVic` |
| SCDC 与扰码不在控制器配置的六步里 | 扰码要按这条模式的字符率决定，还要经 DDC 读显示器的 SCDC；六步只配控制器自己 | 照 EDK2 把 SCDC 夹在第 3 步与第 4 步之间 | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpLinkSet` |
| 对照诊断不迁移 | 只读对照要读第一个口的控制器；本驱动路径没有这个开关，也没有必要在运行时读 | 把 `Hdmi1Diag` 一起迁移 | `driver/dispout_hdmiqp.c` 的开头说明 |
