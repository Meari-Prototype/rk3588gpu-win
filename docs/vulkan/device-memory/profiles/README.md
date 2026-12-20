---
id: VK-DEV-PROF
title: 版本与档案核对
paths:
  - mesa/tests/vkprofile/vkprofile.cpp
  - mesa/tests/build-tests.ps1
---
# 版本与档案核对

本模块按 Khronos 的三份 Roadmap 档案核对物理设备的能力：判定 Vulkan Roadmap 2022、2024、2026，写明设备达到的档与每一项缺项。

核对由探针 `vkprofile` 完成。它只读物理设备的能力，不建逻辑设备、不开窗口、不在屏幕上绘制任何内容。

## 职责

- 负责：三份档案的判定方法与判定口径；探针 `vkprofile` 的输出格式与退出码；在电脑与开发板上取判定结果。
- 不负责：补完缺项。缺项是各模块要实现的特性、限值或扩展，归对应模块；本模块只列出缺什么。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/vkprofile/vkprofile.cpp` | 探针：运行时加载 `vulkan-1.dll`，用 SDK 的 Vulkan Profiles 库逐份判定三份档案，打印 `PROFILE`、`MISSING`、`BLOCK` 与 `RESULT` 行 |
| `mesa/tests/build-tests.ps1` | 登记 `vkprofile`（x64 与 ARM64）；这一个程序的 include 路径把 SDK 的 `Include` 放在源码树的 `include` 之前；SDK 目录不存在时只跳过这一个程序并打印一行原因 |

路径相对仓库根目录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../../d3d12/backend/README.md)（`D12-PVK`）、[Linux 来宾](../../../virtualization/linux-guest/README.md)（`VRT-LNX`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：为什么用 Khronos 的库、三份档案的来源与版本、判定与输出格式、头文件版本差、Roadmap 2026 的实现与缺项。
- [testing.md](testing.md)：构建、电脑上两台设备的结果、开发板切片 `roadmap` 的步骤与期望、验证记录。
- [board-checks.psd1](board-checks.psd1)：开发板切片 `VK-DEV-PROF:roadmap` 的判据。

## 术语

| 术语 | 定义 |
|---|---|
| 档案（profile） | Khronos 用 JSON 描述的一组特性、限值、扩展与 API 版本要求 |
| Roadmap 档案 | Vulkan Roadmap 2022、2024、2026，按年份列出设备应达到的能力档 |
| 块（block） | 档案里的一个能力组，例如 Vulkan 1.1 的要求、Roadmap 2024 的 `line0` |
| 缺项 | 库判定为不满足的条件，逐条以原文交出 |
