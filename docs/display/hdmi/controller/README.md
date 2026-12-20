---
id: DSP-HDMI-CTRL
title: HDMI 控制器
paths:
  - driver/dispout_hdmiqp.c
  - driver/dispout_hdmiqp.h
  - driver/dispout_calc.c
  - driver/dispout_regs.h
  - driver/dispout.h
  - driver/rk3588gpu.h
---
# HDMI 控制器

本模块配置两个口的 HDMI 控制器：写 VO GRF 与 `SYS_GRF` 的引脚通路、把 TX_ON 脚拉高、按 EDK2 的顺序配置控制器的帧与信息帧、最后清 avmute。第一个口的引脚通路与 TX_ON 由固件做好，本模块只读核对、不写。按机制分成两个微模块。

## 职责

- 负责：引脚通路，包括本口 VO GRF 的 `SCLIN` / `SDAIN` / `MODE` / `I2S_SEL`、`SYS_GRF` 的 HPD 通路位、VO GRF 的 `GRANT_SEL`。读回已是目标值就不写。见 [design.md › DSP-HDMI-CTRL-IFACE](design.md#DSP-HDMI-CTRL-IFACE%20引脚通路与%20TX_ON)。
- 负责：TX_ON 引脚置输出高，并记住进入前的数据与方向位；停止设备时写回。见 [design.md › DSP-HDMI-CTRL-IFACE](design.md#DSP-HDMI-CTRL-IFACE%20引脚通路与%20TX_ON)。
- 负责：第一个口的一次性准备只读核对（GRF 三项、GPIO4 的时钟门与 TX_ON 电平），对不上就让本次换模式失败。见 [design.md › DSP-HDMI-CTRL-IFACE](design.md#DSP-HDMI-CTRL-IFACE%20引脚通路与%20TX_ON)。
- 负责：控制器配置，包括颜色格式（RGB 8bpc）、`HDCP2LOGIC_CONFIG0` bypass、`LINK_CONFIG0` 的 HDMI 模式、`KEEPOUT_REKEY`、AVI 信息帧（VIC 按模式）与 `VSI`。见 [design.md › DSP-HDMI-CTRL-CFG](design.md#DSP-HDMI-CTRL-CFG%20控制器配置与%20AVI)。
- 负责：DRM 静态元数据信息帧的写入与停发（`RkgDispHdmiQpDrmFrameSet`）：30 字节按 dw-hdmi-qp 打包写八个字，写后读回比对；每口记在发与否、当前帧与序号。见 [design.md › DRM 静态元数据信息帧](design.md#DRM%20静态元数据信息帧)。
- 负责：清 avmute。等 50 µs 后写 `PKTSCHED_PKT_CONTROL0`，再置 `GCP_TX_EN`。
- 负责：访问控制器寄存器之前先读 `CMU_STATUS`。三路时钟任一路关着就等它开（最多 100 ms），等不到时本次配置判失败，一个控制器寄存器都不访问。
- 不负责：PHY 的锁相环与 lane，归 [HDMI PHY 与锁相环](../phy-pll/README.md)（`DSP-HDMI-PHY`）。控制器配置夹在 PHY 两相之间，顺序由点亮序列编排。
- 不负责：VP 时序、图层与扫描地址，归 [视频端口与图层](../vp-layers/README.md)（`DSP-HDMI-VP`）。
- 不负责：SCDC 与源端扰码的算法、顺序与每口状态，归 [HDMI 2.0 高码率](../hdmi20-tmds/README.md)（`DSP-HDMI-H20`）。本模块只提供三个执行入口与写 `SCRAMB_CONFIG0` 的硬件写入口。
- 不负责：HDCP 的握手与密钥，只把 HDCP2 逻辑置 bypass。
- 不负责：第一个口的引脚通路与 TX_ON。固件已做好，GPIO4 整组归 Windows 的 GPIO 驱动。第一个口只在换模式的开关非 0 时进来，控制器配置与清 avmute 的每笔访问都过 hdmi0 白名单（见[第一个口的模式切换 › hdmi0 的访问守卫与 SCDC](../port0-mode-switch/design.md#DSP-HDMI-P0SW-ACC%20hdmi0%20的访问守卫与%20SCDC)）。
- 不负责：模式从哪来。VIC 由调用方按当前模式给，本模块不查模式表。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 引脚通路与 TX_ON | `DSP-HDMI-CTRL-IFACE` | 映射控制器窗、VO GRF、`SYS_GRF` 与 GPIO 页；按端口写引脚复用、HPD 通路与 TX_ON；第一个口的一次性准备只读核对；hdmi0 访问白名单 | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpMapPage`、`RkgDispHdmiQpMapPageRo`、`RkgDispHdmiQpRead`、`RkgDispHdmiQpWrite`、`RkgDispHdmiQpMod`、`RkgDispHdmiQpGrfWrite`、`RkgDispHdmiQpHdmiAllowed`、`RkgDispHdmiQpHdmiRead`、`RkgDispHdmiQpHdmiWrite`、`RkgDispHdmiQpHdmiMod`、`RkgDispHdmiQpMapHdmi`、`RkgDispHdmiQpMapGrf`、`RkgDispHdmiQpMapSysGrf`、`RkgDispHdmiQpMapGpio`、`RkgDispHdmiQpUnmap`、`RkgDispHdmiQpBegin`、`RkgDispHdmiQpPrepRefuse`、`RkgDispHdmiQpPrepVerify`、`RkgDispHdmiQpGrfIomux`、`RkgDispHdmiQpTxOnSet`、`RkgDispHdmiQpTxOnRestore`；`driver/dispout_hdmiqp.h` 的 `RkgDispHdmiQpPortUsable`、`RkgDispHdmiQpPrepGrfCheck`、`RkgDispHdmiQpPrepGateOpen`、`RkgDispHdmiQpPrepTxOnCheck`、`RkgDispHdmiQpPrepName` |
| 控制器配置与 AVI | `DSP-HDMI-CTRL-CFG` | 时钟守卫、控制器配置六步、AVI 帧的构造与重写、DRM 静态元数据信息帧、清 avmute | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpCmuClocksOn`、`RkgDispHdmiQpAviQuantNote`、`RkgDispHdmiQpCtrlConfig`、`RkgDispHdmiQpAviRewrite`、`RkgDispHdmiQpAviContentSet`、`RkgDispHdmiQpDrmFrameSet`、`RkgDispHdmiQpAvmuteClear`、`RkgDispHdmiQpDelayMs`；`driver/dispout_hdmiqp.h` 的 `RkgDispHdmiQpAviFrame`、`RkgDispHdmiQpDepthWrite`、`RkgDispHdmiQpDrmFrame`；`driver/dispout_calc.c` 的 `RkgDispCalcDrmWriteTable`、`RkgDispCalcDrmPktEn` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_hdmiqp.c` | 映射、读写、一次性准备核对、引脚通路与 TX_ON、控制器配置、AVI 重写、DRM 信息帧、清 avmute、hdmi0 访问白名单 |
| `driver/dispout_hdmiqp.h` | 寄存器偏移、每口的 GRF 与 TX_ON 参数、AVI 信息帧与 DRM 信息帧的构造、纯函数段与执行入口原型 |
| `driver/dispout_calc.c` | hdmi0 访问白名单的判据 `RkgDispCalcHdmi0Access` 与原因名；DRM 信息帧的八个字与使能位 |
| `driver/dispout_regs.h` | 本口的 HDMI 基址与 VO GRF 页基址（`RkgDispPortHw`） |
| `driver/dispout.h` | 日志前缀 `disp.hdmi:` |

常量与端口参数表、一次性准备的核对判据、AVI 帧的构造是纯数据与纯算术，不包含 `rk3588gpu.h` 与 `ntddk.h`，能在电脑上编进主机单测；执行入口原型在同一个头的 `_NTDDK_` 段。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 排障

本模块记控制器寄存器上出过的问题：现象、原因、怎么查、怎么处理。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 读控制器寄存器时整机停止响应，要断电 | 有些偏移是只写或写入触发的控制寄存器，读它会挂住总线。已知四个：`0x40` `GLOBAL_SWRESET_REQUEST`、`0x148` `SCDC_CONTROL0`、`0x804` `VIDEO_INTERFACE_CONFIG1`、`0x82C` `AUDIO_INTERFACE_CONTROL0`。读 `0x82C` 不一定当场挂住：读取可能返回，几十毫秒内以总线错误 `0x124` 复位 | 挂住时，日志最后一行是上一个偏移，挂死点就是下一个偏移；总线错误是异步上报，日志最后一行不能判定肇事访问，要按位分开读 | 这四个偏移一个都不读。新加偏移之前先确认 EDK2 或 Linux 的 HDMI 驱动读过它 |
| 蓝屏 `0x124`（参数 1 = `0x12`），日志末行是"读改写 `0x8E0` / `0x968`" | 控制器的三路时钟没有全开时读改写这两批复位寄存器 | 日志里守卫那一行的 `cmu_status` 值：bit1、bit3、bit5 有任一位是 1 就是时钟关着 | 守卫先读 `CMU_STATUS`，三路全开才继续；off 位不全 0 时按 100 ms / 5 ms 轮询等它开，超时判失败并写一行 `E` |
| 第二个口不出图，日志里守卫的 `W` 行之后是 `clocks off … after 100 ms; controller config refused` | 等了 100 ms 三路时钟仍没开：像素流没到控制器（PHY 没锁上、VP1 没出时序，或像素时钟断了） | 看 `E` 行的 `cmu_status` 与之前的 PHY 阶段日志；PHY 锁相行有 `pll locked (grf status 0x0000000c …)` 说明锁相环已锁 | 本次换模式判失败、按撤回回落；再查像素流断在哪一层（PHY、VP 时序还是 CRU 的像素时钟源） |
| TX_ON 回读不是"输出高" | 引脚归属 `rk3xgpio`，别的代码改过方向；或写入被忽略 | 看回读那行的 `dr` / `ddr` / `ext_port` | 记 `W` 后继续：TX_ON 只管 TMDS 端接，不影响 HPD 与 DDC |
| 引脚复用后读 EDID 失败 | 本口 VO GRF 的 `SCLIN` / `SDAIN` / `I2S_SEL` 没配上 | 看 iomux 那三行日志里的读回值 | 按端口参数表补齐复用位；两个口的位分开写 |

### 判读要点

- 本模块每笔写之前都落盘：停止响应时日志文件末行就是出错前的那一步，下一行本该写的日志就是出错点。
- 日志前缀是 `disp.hdmi:`。控制器配置的六步各有 `step n/6:` 一行，`guard` 那一行给出 `CMU_STATUS` 的读数；时钟没全开时先有一行 `W`（等待），等到后另有一行 `clocks came on after N ms`，超时判失败时是 `E`。
- 已退役的 HDMI 显示驱动（`rk3588disp.sys`）的日志前缀是 `hdmi1qp:`。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 两个微模块的触发条件、步骤顺序、数据结构与归属、IRQL 与锁、设计选择 |
| [platform.md](platform.md) | 控制器寄存器、`CMU_STATUS` 与三路时钟、VO GRF 与 `SYS_GRF` 的位、TX_ON 引脚、开发板实测值 |
| [testing.md](testing.md) | 编译与主机单测、开发板判据与验证记录 |

## 术语

| 术语 | 定义 |
|---|---|
| AVI 信息帧 | 随每帧发给显示器的信息帧（InfoFrame），告诉它当前画面的 VIC、量化范围与扫描方式 |
| VIC | CEA-861 的视频标识码（Video Identification Code），一个编号对应一组宽高与刷新率 |
| VSI | 厂商专用信息帧（Vendor Specific InfoFrame）。HDMI 用它携带 4K 的 `HDMI_VIC` |
| CMU | 控制器里的时钟管理单元。`CMU_STATUS` 给出 IPI、视频、链路三路时钟的开关 |
| GRF | 通用寄存器文件（General Register File）。引脚复用、HPD 通路这类 SoC 级配置放在这里，写入带高 16 位掩码 |
| `SYS_GRF` | SoC 级的 GRF 页（`0xFD58C000`）。两个口的 HPD 通路位在同一寄存器里 |
| 信息帧 | 随帧发送的包头（InfoFrame）。AVI 帧描述视频格式，VSI 帧描述厂商扩展 |
| 挂死 | 读某个寄存器后整机失去响应，只能断电恢复。与蓝屏不同，没有转储 |
| 守卫 | 访问一批寄存器之前先做的条件检查。本项目指 `CMU_STATUS` 的三路时钟检查 |
| TX_ON | 每口的 TMDS 输出使能引脚（原理图上的 `HDMI0_TX_ON_H`、`HDMI1_TX_ON_H`），物理高即普通 HDMI（TMDS）模式 |
| avmute | 音视频静音位。清掉之前显示器认为信号无效 |
