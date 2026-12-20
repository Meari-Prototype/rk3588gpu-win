---
id: HRX
title: HDMI 输入采集
paths: []
---
# HDMI 输入采集

ROCK 5T 的 HDMI 输入口接 RK3588 的 HDMI 接收控制器。本大模块把收到的画面报告为 Windows 的视频采集设备，把收到的声音报告为录音设备，相机应用、OBS 与会议软件可以直接使用。

## 职责

- 负责：接收控制器的上电、EDID、热插拔、信号锁定与时序识别；帧写入内存与缓冲轮转；格式转换；AVStream 采集设备；输入音频的录音端点；测试 ACPI 表中接收控制器与 I2S7 的两个节点；诊断请求与 `hrxdiag` 工具。
- 不负责：GPU 与显示输出。本大模块与 GPU 内核驱动是两个设备、两个驱动，不经 GPU 驱动收发任何数据。
- 不负责：`PD_VO1` 电源域的开关、显示输出共用的父时钟。这些由显示输出使用并保持打开，本大模块仅检查，见"与其他大模块的接口"一节。
- 不负责：HDCP 解密与 CEC 控制，见"已知限制"一节。

## 在系统里的位置

| 组件 | 是什么 | 由谁提供 |
|---|---|---|
| `\_SB.HRX0`（`ACPI\RKCP3008`） | 接收控制器的 ACPI 设备：寄存器窗口、`dma` 中断、5V 检测的 GPIO 中断 | 本项目的测试 ACPI 表 |
| `rk3588hdmirx.sys` | 采集驱动：AVStream 小端口驱动，安装类 `Camera`。包含接收控制器、帧写入与缓冲、Windows 采集接口三个小模块，以及输入音频中属于接收控制器的部分 | 本项目 |
| `\_SB.HRXA`（`ACPI\RKCP3009`） | I2S7 的 ACPI 设备：寄存器窗口、中断、DMA 请求号 | 本项目的测试 ACPI 表 |
| `rk3588hdmirxaud.sys` | 输入音频驱动：I2S7 从模式接收与录音端点 | 本项目 |
| `pl330dma` | DMAC2 的驱动，I2S7 的数据经它传输 | 社区驱动，本项目提交补丁 |
| `rk3xgpio` | GPIO2 的驱动，5V 检测的中断经它送达 | 社区驱动 |
| `hrxdiag.ps1` | 诊断工具：状态、日志、按需上电、只读探测、EDID、热插拔、信号与帧导出 | 本项目 |

- 硬件 ID 取社区约定中未用的号，见 [Rockchip Windows 社区驱动与固件 ACPI](../external/rockchip-windows-drivers/README.md#硬件%20ID%20的分配)。
- 两个驱动之间经命名回调对象 `\Callback\RkHdmiRxAudio` 通知采样率与信号状态，不互相持有设备对象，见 [输入音频](capture/audio/design.md)。

## 一帧画面从插头到应用

1. 信号源在插头上提供 5V。`GPIO2_B7` 变低，GPIO 中断送达采集驱动；驱动去抖后判为接上。
2. 驱动写好 EDID 并置 HPD。信号源经 DDC 读 EDID，选定分辨率与色彩格式开始发送。
3. 驱动配置 PHY，轮询三个锁定条件；锁定后读出时序与色彩格式，生成信号描述。
4. 应用打开采集引脚。驱动为当前信号分配 4 GB 以下的连续缓冲，打开帧 DMA。
5. 接收控制器每写完一帧产生 `dma` 中断。驱动在 DPC 中记下完成的帧，并请 AVStream 调用处理函数。
6. 处理函数把完成的帧转换为应用协商的格式（NV12、YUY2 或 RGB32），写进应用的帧缓冲，附上时间戳交出。
7. 声音：接收控制器把音频经 I2S 送到 I2S7，DMAC2 搬进音频驱动的循环缓冲，Windows 音频引擎从录音端点读取。

细节见中模块 [采集驱动](capture/README.md)。

## 与其他大模块的接口

| 大模块 | 接口 | 规则 |
|---|---|---|
| [安装与发布](../install/README.md)（`INS`） | 测试 ACPI 表加 `HRX0` 与 `HRXA` 两个节点；驱动包加 `hdmirx` 目录；安装脚本安装两个 INF | 表与 GPU 节点在同一个文件里，换表的风险与回退按 ACPI 表的规则 |
| [显示输出](../display/README.md)（`DSP`） | 共用 `PD_VO1`、`HCLK_VO1`、`PCLK_VO1_ROOT`、`aclk_hdcp1_root` 等父时钟，共用 CRU、`VO1_GRF` 寄存器 | 本大模块不开关电源域与共用的父时钟，仅检查它们已打开；写 CRU 与 GRF 时仅写自己的位，用写使能位，不读改写 |
| [GPU 内核驱动](../kmd/README.md)（`KMD`） | 无 | 两个驱动互不调用 |

## 已知限制

- HDCP 加密的输入：不解密。需要 HDCP 许可与设备密钥，开源驱动无法提供。信号源对受保护内容输出黑屏或拒绝输出。
- CEC 控制：不实施。Windows 没有 CEC 的系统接口。
- 4K 120 Hz 与 8K 输入：接收控制器支持到 HDMI 2.0（TMDS 字符率 600 MHz），不支持 HDMI 2.1 FRL。

## 下级模块

<!-- docs-tree:begin -->
- [采集驱动](capture/README.md)（`HRX-CAP`）
<!-- docs-tree:end -->

## 外部事实

- 接收控制器、板上连接、寄存器序列：[RK3588 HDMI 接收控制器](../external/rk3588-hdmirx/README.md)（`EXT-HRX`）。
- AVStream、相机与录音端点的系统要求：[Windows 视频采集与录音设备的接口](../external/windows-capture/README.md)（`EXT-WCAP`）。

## 术语

| 术语 | 定义 |
|---|---|
| 接收控制器 | RK3588 的 HDMI 接收控制器及其 PHY |
| 信号源 | 接到 HDMI 输入口、发出 HDMI 信号的设备，例如电脑或开发板自己的 HDMI 输出口 |
| 信号描述 | 锁定后识别出的分辨率、帧率、扫描方式、色彩格式、位深与量化范围 |
| 采集驱动 | `rk3588hdmirx.sys` |
| 输入音频驱动 | `rk3588hdmirxaud.sys` |
