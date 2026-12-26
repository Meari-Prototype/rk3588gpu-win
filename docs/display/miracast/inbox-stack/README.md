---
id: DSP-MIRA-STACK
title: 系统 Miracast 栈的接入
paths:
  - tools/kmtprobe.c
  - tools/board/mira-state.ps1
  - mesa/tests/castsim/castsim.c
  - mesa/tests/castsim/castmark.h
  - mesa/tests/castsim/castsim_core.h
  - mesa/tests/castsim/hlsl/castsim.hlsl
  - mesa/tests/castsim/castsim_dxbc.h
  - mesa/tests/castsim/gen-castsim-shaders.ps1
  - mesa/tests/castsim/castsim_test.c
  - driver/ddi_misc.c
state: 等系统开放
---
# 系统 Miracast 栈的接入

Windows 自带的 Miracast 栈是本驱动的投屏方案：系统认出显卡一侧支持之后，取帧、H.264 编码与投屏会话由系统完成；有硬件编码器时改用硬件编码。显卡一侧的判定缺省为"不支持"，原因见下。本模块的开发已暂停，等系统开放（见"结论"第一行）。

## 职责

- 负责：确认系统对本适配器的"无线显示"判定与 Miracast 驱动类型；确认系统栈的取帧与编码方式；投屏会话的开发板判据与测试用的接收端；投屏中查出的 GPU 驱动问题的定位。
- 不负责：Miracast 的 DDI。本驱动不实现 Windows 8.1 的 Miracast 显示接口，理由见 [design.md](design.md#设计选择)。
- 不负责：硬件 H.264 编码器与它的 Media Foundation 编码组件，归[硬件编码](../../../video/encode/README.md)（`VID-ENC`）。
- 不负责：Wi-Fi Direct 的发现与组建立，那部分在 Wi-Fi 驱动（另一个项目 `rtw89-win`）里做。
- 不负责：dwm 与应用的呈现路径本身，归[内核侧呈现](../../present/README.md)（`DSP-PRES`）。

## 结论

| 问题 | 结论 |
|---|---|
| 开发状态 | 暂停，等系统开放（维护者定）。开关 `PostComp` 置 1 后投屏能建立：在驱动包 30.0.1209.1239 上投屏，画面建立正常，资源占用不过度。但只要连上，接收端的鼠标就把开发板光标带得乱飘；在接收端按 Win 键还会与接收端电脑本机的热键争抢。鼠标错位的原因在 Windows 自带的接收端（见"已知限制"一行），本驱动一侧改不了。微软修好鼠标映射或有人接手维护后再继续：没做的有投屏流畅度的两个切片（`frames`、`recast`）、虚拟模式下折算的取证与 Wi-Fi Direct 联调。已写的代码与切片作为半成品保留；开关 `PostComp` 缺省保持 0，系统缺省判显卡一侧不支持无线显示，Win+K 列不出接收端 |
| 本 GPU 驱动要不要改动 | 不实现任何 Miracast DDI。系统判显卡一侧"不支持"的原因是本驱动缺省不报 `VirtualModeSupport`（虚拟拓扑不可用），与硬件编码组件无关；报它即判支持，但报它改变复制、缩放、模式列表与光标的全系统行为，因此放在开关 `PostComp` 之后，缺省为 0，模块暂停期间不改（恢复后何时改为缺省开见 [design.md](design.md#显卡一侧的判定)），见 [platform.md](platform.md#显卡一侧的判定)、[design.md](design.md#显卡一侧的判定) |
| 系统怎样判定显卡一侧 | 内核按三项条件回答：没有强制关闭值、驱动版本为 WDDM 2.0 及以上、虚拟拓扑可用；结果按全系统给出，不按适配器。`netsh` 的"支持无线显示"一行与 `D3DKMTQueryAdapterInfo` 的 Miracast 驱动类型查询是同一函数的结果（不支持、厂商栈、微软栈三种） |
| 取帧与编码由谁做 | 系统栈。编码经 Media Foundation 的 H.264 编码器：有经过认证的硬件编码器时用它，系统另有一个软件编码器 |
| 没有硬件编码器时能否投屏 | 未确认。微软的整机清单把硬件 H.264 编码列为必需项，但没有写系统栈在没有硬件编码器时的行为。由开发板上的投屏会话判定 |
| 分辨率与帧率上限 | 未查到微软的文档。接收端在 RTSP 能力协商中给出可接受的格式，系统按编码能力选择；由开发板上接收端显示的分辨率与会话日志读出 |
| 已知限制：在接收端用鼠标反向操作开发板时光标错位 | 原因在接收端，与本驱动无关；在接收端按 Win 键与接收端本机热键争抢的现象另记在"开发状态"一行，未取读数。Windows 的"无线显示器"接收端只协商 HIDC 一类反向输入（UIBC），给的鼠标描述符是 8 位相对鼠标（报告号 40，X、Y 取值 −127～127），填进去的位移却按 0～65535 归一化：X 每像素约 34、Y 每像素约 61，超出就截在 ±127。开发板的投屏宿主把这份描述符原样建成 VHF 虚拟 HID 鼠标，Windows 按相对位移加指针加速移动光标，接收端每移动 1 像素，开发板光标走几十到上百像素，很快就与接收端的指针对不上。开发板一侧的显示与光标回传正确：经 [MS-WDHCE] 发回的光标位置与开发板真实坐标逐点相同。读数见 [testing.md](testing.md#验证记录) |

依据见 [platform.md](platform.md)。

## 代码位置

本模块的代码只有读数工具与旁路探针，不在驱动中：

| 文件 | 内容 |
|---|---|
| `tools/kmtprobe.c` | `miracast` 子命令：对每个适配器查询 Miracast 驱动类型与配套驱动名，一行一个适配器；`-Want` 判本驱动那一行，不符时写结构化的错误行 |
| `tools/board/mira-state.ps1` | 投屏状态汇总：`netsh` 的判定行与能力行、视频编码器组件列表、网络类别、`WLAN*` 适配器状态、相关事件日志 |
| `mesa/tests/castsim/castsim.c` | 旁路探针：按投屏宿主的调用次序离屏重放取帧、BGRA 到 NV12 的转换、暂存资源的映射与 H.264 编码，逐帧核计数标记 |
| `mesa/tests/castsim/castmark.h` | 计数标记：画出与解出 12 位计数、两块灰阶与慢移方块，承受缩放与 JPEG、H.264 的噪声 |
| `mesa/tests/castsim/castsim_core.h` | 探针的纯逻辑：结构化错误行、映射判定、用户态驱动日志的读法、NV12 核对 |
| `mesa/tests/castsim/hlsl/castsim.hlsl`、`castsim_dxbc.h`、`gen-castsim-shaders.ps1` | 转换着色器的源码、预编译的 DXBC 与生成脚本 |
| `mesa/tests/castsim/castsim_test.c` | 计数标记与探针纯逻辑的电脑单测 |

GPU 驱动中与本模块有关的现有代码：`RkgDxgkQueryInterface`（`driver/ddi_misc.c`）对 Miracast 显示接口返回 `STATUS_NOT_SUPPORTED`，这是不实现厂商 Miracast 栈时的正确行为。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内核侧呈现](../../present/README.md)（`DSP-PRES`）、[硬件编码与 MFT](../../../video/encode/README.md)（`VID-ENC`）
被依赖：无
<!-- docs-tree:deps:end -->

- 内核侧呈现：系统为投屏显示器合成桌面时，dwm 的渲染与呈现仍然经过本驱动。
- 硬件编码：硬件编码器完成后，系统栈改用它编码。
- Wi-Fi Direct：没有发现与组建立，投屏会话无法开始，本模块的开发板判据要等 Wi-Fi 驱动的发现阶段完成。

## 本目录的文件

- [design.md](design.md)：投屏流程的分工、显卡一侧的判定、取帧与编码、开发板判据与接收端、设计选择。
- [platform.md](platform.md)：系统栈的外部规则，逐条标出处；未确认项与开发板上的确认方法。
- [reference.md](reference.md)：两个读数工具（`kmtprobe` 的 `miracast` 子命令与 `mira-state.ps1`）与旁路探针 `castsim` 的输出行与含义。
- [testing.md](testing.md)：本机测试、上板切片（`verdict`、`bypass`、`recast`、`frames`）的判据与判读、验证记录。
