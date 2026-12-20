---
id: VK-WSI-APPS
title: 实际应用
paths:
  - docs/vulkan/wsi/apps/board-checks.psd1
---
# 实际应用

本模块用真实的 Vulkan 程序验证 Vulkan 驱动与窗口显示。

## 职责

- 负责：挑选 ARM64 原生的 Vulkan 程序，在开发板上运行，记录结论与证据。
- 负责：说明每个程序判什么，判据见[testing.md](testing.md)。
- 不负责：交换链与画面到窗口的实现，归[窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）、[桌面会话中的显示](../session-display/README.md)（`VK-WSI-SESS`）与[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）。
- 不负责：x64 程序需要的 x64 版 Vulkan 驱动与 ARM64X 转发 DLL，归[32 位程序](../../../opengl/loading/x86/README.md)（`GL-LOAD-X86`）。
- 本模块不写代码，产出是开发板上的验证记录。

## 候选

只选 ARM64 原生的程序。下表列出来源、许可与判据；表中没有运行记录的程序尚未验证。

| 序 | 应用 | 来源 | 许可 | 判什么 |
|---|---|---|---|---|
| 1 | Edge `--use-angle=vulkan` | 开发板已装 | Edge 专有；ANGLE 为 BSD-3-Clause | 真实的大程序与 WebGL 内容。2026-12-17 板上实测（`30.26.1217.1818`）：需配 `--disable-direct-composition`（Windows 默认 DirectComposition 与 ANGLE Vulkan Win32 交换链冲突致纯白）及测试签名下 `--disable-gpu-sandbox`，可正常画出界面并走原生 `panvk` |
| 2 | vkcube | LunarG 的 Windows ARM64 SDK，或 Vulkan-Tools 源码自编 | Apache-2.0 | 标准的最小窗口程序，能看到旋转的立方体 |
| 3 | vulkaninfo | 同上 | Apache-2.0 | 设备、表面能力、格式、呈现模式 |
| 4 | Sascha Willems 的 Vulkan 示例 | GitHub 源码自编 | MIT | 功能覆盖 |
| 5 | PPSSPP | 官方 Windows ARM64 构建 | GPL-2.0-or-later | 真实应用，程序自己显示帧率 |
| 6 | Godot 编辑器 | 官方 Windows ARM64 包 | MIT | 大型引擎 |
| 7 | Dolphin | 官方 Windows ARM64 构建 | GPL-2.0-or-later | 备选 |
| 8 | Mesa demos 的 `wglgears` | 源码自编 | MIT | 验 zink 窗口与系统 opengl32 |

本项目自己的测试程序 `vkswap`、`vkgfx`、`vkcompute`、`vkmini` 不需要下载，作为每轮的固定判据，见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）。

## x64 程序

x64 程序在开发板上以模拟方式运行。这类进程的 `IsWow64Process` 返回假，Vulkan 加载器因此读取名称中不含 `Wow` 的 `VulkanDriverName`，得到的是 ARM64 驱动，加载失败，规则见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md)（`EXT-VKL`）。

要让 x64 程序使用 GPU，需要 x64 版 Vulkan 驱动、`library_path` 指向 ARM64X 转发 DLL 的清单，以及 x64 进程能加载的 `vulkan-1.dll`。这一项归[32 位程序](../../../opengl/loading/x86/README.md)（`GL-LOAD-X86`）。在这之前只用 ARM64 原生的程序验证。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）
被依赖：[OpenGL 转换与窗口](../../../opengl/zink/README.md)（`GL-ZINK`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：测过的程序、运行做法、判据与验证记录。

## 与其他小模块的先后

帧率与每帧 CPU 时间的判据要等[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）可用之后才能判；在这之前只判启动、画面与连续运行三项。候选程序不在驱动包里，要自己下载并按各自的许可使用。
