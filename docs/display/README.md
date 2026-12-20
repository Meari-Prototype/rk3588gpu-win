---
id: DSP
title: 显示输出
paths: []
---
# 显示输出

上级：[文档总入口](../README.md)。

本大模块是 GPU 内核驱动 `rk3588gpu` 中的显示部分：驱动在同一个 WDDM 适配器上既做 GPU 渲染，也驱动 VOP2 显示控制器与两个 HDMI 口，dwm 在 Mali 上合成的桌面直接由本驱动送上屏幕。代码在 `driver/dispout_*.c` 与 `driver/dispout_*.h`；其中 `dispout_dp.c`、`dispout_dp.h`、`dispout_dpconn.c`、`dispout_dptgt.c` 是第三个显示目标（USB-C DP 输出，视频端口 VP0），归 [DP 输出](../usbc-dp/output/README.md)（`DPA-OUT`），不在本大模块。本文件只写下级模块各自没有写的部分：大模块包含哪些组件、一帧画面依次经过哪些中模块，以及与另外两个大模块的接口。

## 组件

| 中模块 | 在显示链路中的位置 |
|---|---|
| [显示骨架与拓扑](topology/README.md)（`DSP-TOP`） | 挂接显示 DDI，报告显示源与子设备；校验系统提交的拓扑、枚举模式，按选中的模式设置硬件；屏幕旋转。 |
| [显示器管理](monitors/README.md)（`DSP-MON`） | 经 DDC 读取并解析 EDID，检测插拔，显示器电源，容器 ID，DDC/CI。 |
| [内核侧呈现](present/README.md)（`DSP-PRES`） | `DxgkDdiPresent` 的分路：flip 帧只接受，blit 与颜色填充帧由 CPU 或 GPU 完成；识别主表面分配；直接翻转。 |
| [扫描与翻页](scanout/README.md)（`DSP-SCAN`） | 接管第一个口，写扫描地址，垂直同步中断与上报，扫描行查询，硬件光标。 |
| [多平面叠加](mpo/README.md)（`DSP-MPO`） | 每口的窗口池、平面能力核对、多平面翻页与按平面上报完成。 |
| [HDMI 输出通路](hdmi/README.md)（`DSP-HDMI`） | 视频端口的时序与图层、HDMI 控制器、PHY 与锁相环、HDMI 2.0 高码率、复制模式、第一个口的模式切换。 |
| [颜色与 Gamma](color/README.md)（`DSP-CLR`） | 每个视频端口的 Gamma 查找表、斜坡接口、量化范围与输出位深。 |
| [线路格式与 HDR](hdr/README.md)（`DSP-HDR`） | 10 位主表面扫描、色彩变换矩阵、YCbCr 线路格式与 HDR10 信令。 |
| [开机与蓝屏画面](boot-bugcheck/README.md)（`DSP-BOOT`） | 接管开机画面、停机交回固件帧缓冲、蓝屏画面、休眠恢复后的重新接管。 |
| [HDMI 音频](audio/README.md)（`DSP-AUD`） | HDMI 控制器的音频包与时钟再生、ELD 与插拔通知、社区 HDMI 音频驱动的接入。 |
| [受保护内容](protected/README.md)（`DSP-PROT`） | 对 OPM、受保护会话与硬件保护如实回答"不支持"，诊断时只读显示器的 HDCP 能力。 |
| [Miracast 无线投屏](miracast/README.md)（`DSP-MIRA`） | 系统自带 Miracast 栈的接入与对 Wi-Fi 驱动的要求，本大模块没有为它写的代码。 |

两个口的分工：第一个口（丝印 HDMI 1，视频端口 VP2）由固件点亮，驱动接管后可以换模式；第二个口（视频端口 VP1）由驱动点亮。各口的窗口、控制器与 PHY 的对应关系见 [HDMI 输出通路](hdmi/README.md)。

## 一帧画面的路径

dwm 合成的一帧依次经过下列中模块。逐步的寄存器与数据交接见[扫描与翻页](scanout/README.md#一帧的路径)。

1. 系统按[显示骨架与拓扑](topology/README.md)报告的源、子设备与模式提交拓扑，[显示器管理](monitors/README.md)提供 EDID 与连接态。拓扑与模式确定之后，后面的步骤才有可翻的页面。
2. dwm 在 GPU 上把桌面画进主表面。主表面分配由[内核侧呈现](present/README.md)识别，放在可扫描内存段。
3. dwm 发 flip 类 Present，[内核侧呈现](present/README.md)接受这一帧，不生成 GPU 命令。
4. dxgkrnl 调 `DxgkDdiSetVidPnSourceAddress`，[扫描与翻页](scanout/README.md)把段地址换算成物理地址、核对整面，写进视频端口的扫描地址寄存器。系统送来多个平面时改走[多平面叠加](mpo/README.md)：先核对平面能不能放，再每帧按平面写窗口。
5. [HDMI 输出通路](hdmi/README.md)按当前模式的时序从扫描缓冲取数，经[颜色与 Gamma](color/README.md)的查找表与[线路格式与 HDR](hdr/README.md)的线路格式，由 HDMI 控制器与 PHY 送到显示器。
6. 下一个帧开始中断里，[扫描与翻页](scanout/README.md)读回扫描地址，确认新地址已生效；DPC 向系统上报垂直同步，多平面时按平面上报。dxgkrnl 随后释放上一块缓冲，dwm 开始合成下一帧。

开机、停机与蓝屏时画面不经过这条路径，由[开机与蓝屏画面](boot-bugcheck/README.md)处理。

## 与 GPU 内核驱动其余部分的接口

| 接口 | 本大模块使用什么 | 归哪个模块 |
|---|---|---|
| 设备生命周期 | `StartDevice` 中建立显示上下文（`RkgDispCreate`）并接管第一个口；停止设备时交回固件帧缓冲，再拆除显示上下文（`RkgDispDestroy`） | [设备生命周期](../kmd/lifecycle/README.md)（`KMD-LC`） |
| 设备电源状态 | 适配器回到 D0 时，`SetPowerState` 在 GPU 部分之后调 `RkgDispAdapterPowerUp` 重新接管；显示器子设备的电源请求转给本大模块的显示器电源 | [设备电源状态](../kmd/power/device-power-states/README.md)（`KMD-PWR-DPWR`） |
| 适配器能力 | `SupportDirectFlip` 在 `vop_mmu` 就绪、光圈段可用时置 1；`SupportMultiPlaneOverlay` 与 `MaxOverlayPlanes` 在开关 `Mpo` 非 0、且至少一个口的窗口池有两个平面时置位 | [适配器能力报告](../kmd/lifecycle/adapter-caps/README.md)（`KMD-LC-CAPS`） |
| 光圈段映射 | 主表面等可上屏分配驻留到光圈段（段 1），经 `vop_mmu` 页表映射到物理内存；翻页接受光圈段内的 IOVA 地址 | [光圈段与 vop_mmu 映射](../kmd/memory/scanout-segment/README.md)（`KMD-MEM-SCAN`） |
| 中断与 DPC | 中断入口与 DPC 由内核驱动统一提供（`driver/hw.c`），其中调本大模块的 `RkgDispIsr` 与 `RkgDispDpc`：处理 VOP2 的帧开始中断与总线错误，上报垂直同步 | [中断与 DPC](../kmd/hw-access/interrupts/README.md)（`KMD-HW-IRQ`） |
| 诊断 Escape | 显示状态（扫描地址、翻页与垂直同步计数、叠加状态）经 0xE03 等诊断 Escape 读出，`gpudiag` 解码 | [诊断类 Escape](../kmd/diagnostics/diag-escapes/README.md)（`KMD-DIAG-DESC`） |

## 与安装与发布的接口

| 接口 | 内容 | 归哪个模块 |
|---|---|---|
| 显示路径的开关 | `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\GpuDisplay` 为 1（驱动缺省）时本驱动挂接显示 DDI；全局值 `DisableAutoAcpiPostDeivce` 为 0 时本驱动是开机的 POST 设备。常驻安装把两者写成这两个值。 | 安装脚本（`tools/install-gpu.ps1`） |
| 原地升级 | 升级后基本显示适配器留在主屏时，装包脚本多重启一次 GPU 设备 | [热更新流程与检查](../install/hot-update/procedure/README.md)（`INS-HU-PROC`） |
| 测试 ACPI 表 | HDMI 音频用的两个 I2S 节点（`\_SB.I2H0`、`\_SB.I2H1`）与 `\_SB.GPU0` 写在同一份 `acpi/gpu0-ssdt.asl` 里。包根的 `ACPITABL.DAT` 含这两个节点，是 `install-gpu.ps1` 的缺省；`-NoAudioNodes` 改装不含它们的 `ACPITABL-no-audio.DAT` | [ACPI 表](../install/acpi/README.md)（`INS-ACPI`） |
| 驱动参数 | `Mpo`、`HdrCaps`、`SetTimings`、`ColorTransform` 等开关在同一个 `Parameters` 键下，各开关的取值与缺省见所属中模块 | [多平面叠加](mpo/README.md)（`Mpo`）、[线路格式与 HDR](hdr/README.md)（`HdrCaps`、`ColorTransform`）、[显示骨架与拓扑](topology/README.md)（`SetTimings`） |

## 下级模块

<!-- docs-tree:begin -->
- [HDMI 音频](audio/README.md)（`DSP-AUD`）
- [开机与蓝屏画面](boot-bugcheck/README.md)（`DSP-BOOT`）
- [颜色与 Gamma](color/README.md)（`DSP-CLR`）
- [HDMI 输出通路](hdmi/README.md)（`DSP-HDMI`）
- [线路格式与 HDR](hdr/README.md)（`DSP-HDR`）
- [Miracast 无线投屏](miracast/README.md)（`DSP-MIRA`）
- [显示器管理](monitors/README.md)（`DSP-MON`）
- [多平面叠加](mpo/README.md)（`DSP-MPO`）
- [内核侧呈现](present/README.md)（`DSP-PRES`）
- [受保护内容](protected/README.md)（`DSP-PROT`）
- [扫描与翻页](scanout/README.md)（`DSP-SCAN`）
- [显示骨架与拓扑](topology/README.md)（`DSP-TOP`）
- [内置屏](panel/README.md)（`DSP-PNL`）
<!-- docs-tree:end -->
