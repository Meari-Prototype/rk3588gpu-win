---
id: D3D-PRES-CAPT
title: 截屏与录屏
paths:
  - driver/ddi.c
  - driver/ddi_disp.c
  - driver/dispout_blt.c
  - mesa/tests/d3d11probe/d3d11probe.c
  - tools/board/capture-check.ps1
  - tools/build.ps1
---
# 截屏与录屏

桌面复制与 Windows.Graphics.Capture 在直接翻转、独立翻转与多平面叠加打开时截到完整画面；测试程序与开发板判据。

三种截法（桌面复制、Windows.Graphics.Capture、屏幕 DC 的 `BitBlt`）的帧都由 dwm 渲染。驱动不另设截屏路径：dwm 把截屏画面交出来的那一次呈现是普通的位块呈现，驱动按位块呈现完成；系统准备独立翻转时的通知不带 DMA 缓冲，驱动返回成功。系统一侧的规则与依据见 [dwm › 截屏时系统怎样取得画面](../../../external/dwm/screen-capture.md)。

## 职责

| 项 | 做什么 |
|---|---|
| 输出复制的位块呈现 | dwm 的 DDA 交换链呈现时，内核在 dwm 的上下文上交来带 `Blt` 的 `DxgkDdiPresent`，驱动按登记的位块呈现模板做 GPU 拷贝，返回拷贝的结果 |
| 独立翻转令牌的通知 | dxgkrnl 不带上下文、带 `RedirectedFlip`（另可带 `0x100`、`0x200`、`0x400`、`0x1000`）调来的 `DxgkDdiPresent`：没有 DMA 缓冲，返回成功、不写 DMA。可带的位与依据见 [dwm › 截屏时系统怎样取得画面](../../../external/dwm/screen-capture.md#已判定) |
| 呈现入参的诊断 | `DxgkDdiPresent` 按"上下文种类 + 标志原值"分组，每组第一次写一整行入参，之后计数 |
| 测试程序 | `d3d11probe -dflip` 每段打一行合成方式的计数；`capprobe` 三种截法取帧与判读 |
| 开发板判据 | `tools\board\capture-check.ps1` 按场景 × 截法运行，收集两个进程的输出、内核与用户态日志增量；`board-checks.psd1` 的四个切片：AFBC 缺省时应用的翻页模型交换链缓冲按线性建并进入叠加层，合成窗口与整屏翻转场景的三种截法，独占全屏保持段的两种截法 |

- 不负责：dwm 是否为截屏重渲每一帧、GDI 读屏幕 DC 取哪一份画面。这些由 dwm 与 win32k 决定，驱动无从参与，见上文引的外部文档。
- 不负责：位块呈现的 GPU 拷贝程序与模板登记，见 [blit 交换链](../blt-swapchain/README.md)。
- 不负责：直接翻转与独立翻转的判定，见[直接翻转](../../../display/present/independent-flip/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi_disp.c` | `RkgDxgkPresentStub`：`DxgkDdiPresent` 的分路（翻页类返回成功，位块与填充走 GPU 拷贝或显示的位块路径）；`RkgPresentComboNote`：入参首见表 |
| `driver/dispout_blt.c` | 空上下文上的位块呈现 |
| `mesa/tests/d3d11probe/d3d11probe.c` | `run_dflip`、`dflip_segment`、`dflip_print_modes`：整屏翻转场景与合成方式计数 |
| `mesa/tests/capprobe/` | 三种截法的截屏程序与判读 |
| `tools/board/capture-check.ps1` | 场景 × 截法的运行脚本与自测；随驱动包进包根（`tools/build.ps1`，同时进包的还有 `capprobe.exe` 与 `probe-x64\capprobe.exe`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[直接翻转](../../../display/present/independent-flip/README.md)（`DSP-PRES-IFLIP`）、[多平面叠加](../../../display/mpo/README.md)（`DSP-MPO`）
所属中模块依赖：[资源与格式](../../resources/README.md)（`D3D-RES`）、[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）
被依赖：[呈现与全屏](../../../d3d9/present/README.md)（`D9-PRES`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）、[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：三种截法在本驱动上经过的入口与现行做法；判据脚本在会话 1 的运行身份与出错时的输出。
- [testing.md](testing.md)：开发板截屏判据的判读规则、开发板切片、判据汇总与自测。
- `board-checks.psd1`：开发板判据的切片（`dflip-overlay`、`window-capture`、`dflip-capture`、`fsfront-hold`），由 `tools\ci\board-run.ps1` 读取。
- [troubleshooting.md](troubleshooting.md)：截不到画面时的排查。
