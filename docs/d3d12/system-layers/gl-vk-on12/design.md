# GLOn12 与 Dozen 对驱动的要求

本文件写 GLOn12 与 Dozen 怎样使用 D3D12、它们对驱动的要求与每项要求在本驱动上的现状，以及脚本两项的判据与设计选择。运行方法、结果行与验证记录见 [testing.md](testing.md)，加载器与 OpenGL 的选路规则见 [platform.md](platform.md)。

## 概述

GLOn12 与 Dozen 是兼容包里的两个把别的图形接口翻译到 D3D12 的实现：GLOn12 把 OpenGL 调用翻译成 D3D12，Dozen 把 Vulkan 调用翻译成 D3D12。两者都来自 mesa 上游，由兼容包以二进制形式提供。

GLOn12 先试 `1_0_GENERIC`，不成功再建 `11_0` 设备 `[参考: ext-src\mesa-main\src\gallium\drivers\d3d12\d3d12_screen.cpp:890-904]`。Dozen 要求 11_0 及以上、着色器模型 6.0 起、根签名 1.1 起，任一不满足就不列这个适配器 `[参考: ext-src\mesa-main\src\microsoft\vulkan\dzn_device.c:447-450]`。

两者的存在不改变本项目的选路：Vulkan 加载器把同一 LUID 上底层是 D3D12 的设备排在原生驱动之后，OpenGL 的 `opengl32.dll` 按兼容数据库决定先试原生 ICD 还是 GLOn12。因此 Vulkan 与 OpenGL 应用缺省仍取到本项目的 PanVK 与 zink。

## 对驱动的要求

| 要求 | 来源 | 本驱动现在的回答 | 归属模块 |
|---|---|---|---|
| Dozen：11_0 及以上的功能等级 | `[参考: ext-src\mesa-main\src\microsoft\vulkan\dzn_device.c:447-450]` | 等级缺省上限就是 11_0，不设开关与设 `RK_D3D12_LEVEL=11_0` 都报 11_0，满足 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| Dozen：着色器模型 6.0 起 | `[参考: ext-src\mesa-main\src\microsoft\vulkan\dzn_device.c:422-433]` | 1012 报 5.1 与 6.0～6.8，满足 | [着色器模型报告](../../sm6/sm-caps/README.md)（`D12-SM6-CAPS`） |
| Dozen：根签名 1.1 起 | `[参考: ext-src\mesa-main\src\microsoft\vulkan\dzn_device.c:435-445]` | 根签名版本由 D3D12Core 回答，与驱动无关 | 第三方：D3D12Core |
| GLOn12：先建 `1_0_GENERIC`，失败再建 `11_0` | `[参考: ext-src\mesa-main\src\gallium\drivers\d3d12\d3d12_screen.cpp:890-904]` | `1_0_GENERIC` 缺省不回答，取 `RK_D3D12_LEVEL=generic` 时 1007 回答这一档；`11_0` 在不设 `RK_D3D12_LEVEL`（开发板上报 11_1）与 `RK_D3D12_LEVEL=11_0` 时都满足 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| 同一 LUID 上底层是 D3D12 的设备排在原生驱动之后 | `[参考: ext-src\khr-vulkan-loader-win\loader\loader_windows.c:891-947]` | 与驱动无关；开发板上的 `vulkan-1.dll` 是 `1.3.300.0`，含这条排序 | 第三方：Vulkan 加载器 |
| 图形管线、渲染目标、读回与呈现 | GLOn12 的建法 | 由 D3D12 前端提供；开发板上未验证 | [绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[flip 呈现](../../present/flip-present/README.md)（`D12-PRES-FLIP`） |
| 描述符、内存、队列与同步 | Dozen 的建法 | 由 D3D12 前端提供；开发板上未验证 | [绑定与描述符](../../binding/README.md)（`D12-BIND`）、[内存与缓冲资源](../../memory/README.md)（`D12-MEM`） |

## 脚本的判据

- `vk` 按加载器给出的次序取设备列表。第一个设备的 `driverName` 必须是 `panvk`（PanVK 报的是小写 `panvk`，比较不区分大小写）。第一台是 Dozen 时判失败，原因写第一台的设备名与驱动名。
- 本适配器的 Dozen 按设备名判：Dozen 的 `deviceName` 是 `Microsoft Direct3D12 (<D3D12 适配器描述>)`，描述里含 `driverName` 为 `panvk` 的那台设备的型号（开发板上是 `Mali-G610`）即视为列的是本适配器；描述是 `Microsoft Basic Render Driver` 的那一台不算。型号不取自第一台设备：第一台是 Dozen 时它的设备名以 `Microsoft` 开头，用这一段对照会把 WARP 那一台也计入。
- 没有 Dozen 设备时记 `dozen=0` 与读数，不判失败：兼容包为 Vulkan 列 Dozen 要 D3D12 打开，`RK_D3D12` 不设时这是预期。
- `gl`：渲染器含 `zink` 为通过；含 `D3D12` 为失败，即 GLOn12 盖过了原生 ICD；两者都不含时也是失败，原因写渲染器原文。渲染器含 `zink` 但退出码非 0 时判失败。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `vk` 按加载器次序判，不按 LUID 比较 | `vkmini` 不打印 `VkPhysicalDeviceIDProperties` 的 `deviceLUID`，没有 LUID 读数；加载器已按 LUID 排好，第一台是 PanVK 即同适配器的 Dozen 只能排在它之后 | 按 LUID 比较；按 DXGI 序号 | `vkmini` 的输出 |
| 本适配器的 Dozen 按设备名里的型号认 | Dozen 的设备名带 D3D12 适配器描述，型号取自 PanVK 那一台 | 按 LUID；按设备总数 | 开发板上 PanVK 的设备名含 `Mali-G610` |
| `gl` 一律经会话 1 的 `x8-run1.ps1` 运行 `wgltri` | 与本项目现有的 OpenGL 判据取同一个会话 | 在会话 0 运行 | [诊断与开发板辅助 › 会话 0 与会话 1](../../../testing/helpers/README.md#会话%200%20与会话%201) |
| `gl` 只运行一次 | 计划任务的环境变量只来自 `x8-run1.ps1` 的 `-SetEnv`，父进程的 `RK_D3D12` 不会带进会话 1；`opengl32` 的选路也不依 `RK_D3D12` | 设与不设 `RK_D3D12` 各运行一次 | 兼容包改变的是 `opengl32` 的选路 |
| 两项都打印兼容包版本与 `vulkan-1.dll` 的文件版本 | 排序规则只在较新的加载器里有，排错时先看版本 | 只打印探针读数 | `[参考: ext-src\khr-vulkan-loader-win\loader\loader_windows.c:891-947]` |
| 没有 Dozen 设备不判失败 | Dozen 只在运行时能建出 D3D12 设备时被列出；关掉 D3D12（`RK_D3D12=0` 或关闭文件）时不列本适配器的 Dozen，这是预期 | 没有 Dozen 即失败 | 见[开关与放行](../../loading/policy/README.md)：D3D12 缺省打开，三处关闭开关 |

## 已知限制

- 开发板上尚未运行两项：Dozen 是否列出本适配器、它的次序、`wgltri` 的渲染器都未验证。
- `vkmini` 不打印设备的 LUID，本适配器的 Dozen 只能按设备名认；设备名格式变化时判读要跟着改。
- 兼容包给每个 Vulkan 进程加载隐式层 `VK_LAYER_MSFT_driver_sorting`。设环境变量 `VK_DISABLE_VKON12_DRIVER_SORTING` 可关掉它；这一层的存在与关闭都不由本驱动控制。
- 等级开关只有环境变量的形式。Vulkan 与 OpenGL 程序由命令行直接启动时继承环境变量；其他启动方式是否继承未验证，等级的文件形式尚未实现，归[缺省开放与等级回退](../../integration/enablement/README.md)（`D12-INTG-ENBL`）。
