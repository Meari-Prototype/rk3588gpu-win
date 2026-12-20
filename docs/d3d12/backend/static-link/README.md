---
id: D12-PVK-LINK
title: 静态链接
paths:
  - mesa:src/panfrost/vulkan/meson.build
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/d3d12_arch.h
  - mesa:src/panfrost/d3d12/d3d12_vX_arch.c
  - mesa:src/panfrost/d3d12/d3d12_vX_views.c
  - mesa:src/panfrost/d3d12/d3d12_vX_sampler.c
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/tests/d3d12_arch_test.c
  - mesa:src/panfrost/vulkan/panvk_dllmain.c
  - mesa:src/panfrost/d3d12/d3d12_dllmain.c
  - mesa:src/util/u_win32_crt.c
  - mesa:src/util/u_win32_crt.h
  - mesa:src/util/meson.build
  - mesa:src/util/tests/u_win32_crt_test.c
---
# 静态链接

PanVK 编成静态库，供 Vulkan 驱动与 D3D12 驱动共用。

## 职责

- 负责：把架构无关的 PanVK 源文件编成静态库 `libpanvk`；Vulkan 驱动 `vulkan_panfrost.dll` 整库链接它；D3D12 驱动 `rk3588gpu_umd12.dll` 链接它，且不导出 PanVK 的任何符号。
- 负责：两个 DLL 各自的 DllMain：装载时把 DLL 私有 CRT 实例的错误输出改为标准错误（只在 UCRT 静态链接时）。
- 负责：D3D12 前端按 GPU 架构编译的模板：`d3d12_vX_*.c` 按 CSF 的 v10、v12、v13 各编一份，建设备时按 GPU 的架构选出对应的函数表。
- 不负责：D3D12 前端调用哪些 PanVK 函数、哪些 PanVK 对象只读，归[内部接口](../internal-api/README.md)（`D12-PVK-API`）。
- 不负责：按架构的文件里放什么。描述符编码归[绑定](../../binding/README.md)（`D12-BIND`），CSF 指令流归[队列与同步](../../queues/README.md)（`D12-QUE`）；本模块只管这些文件怎样编出三份、怎样选表。
- 不负责：由 D3D12 运行时的句柄建内核设备与内部的 PanVK 设备，归[内部设备](../device-mode/README.md)（`D12-PVK-DEV`）。
- 不负责：分配、上下文、驻留与让出改走哪套回调，归[D3D12 回调传输](../transport/README.md)（`D12-PVK-XPORT`）。
- 不负责：DLL 的目标名、导出表、打包与注册，归[构建与装载](../../loading/build-load/README.md)（`D12-LOAD-BUILD`）。
- 不负责：Vulkan 驱动自身的装载、能力报告与呈现，归[Vulkan 驱动](../../../vulkan/README.md)（`VK`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/meson.build` | 静态库 `libpanvk`；链接它要一并链接的依赖 `libpanvk_link_deps`；共享库 `vulkan_panfrost` 的整库链接 |
| mesa 的 `src/panfrost/d3d12/meson.build` | DLL `rk3588gpu_umd12` 链接 `libpanvk`；按架构的三份静态库 `d3d12umd_arch_v10`、`_v12`、`_v13` |
| mesa 的 `src/panfrost/d3d12/d3d12_arch.h` | 按架构的模板的接口：架构号、函数表 `struct d3d12_arch_funcs`、`d3d12_per_arch()` 宏、取表的 `d3d12_arch_get()` 与 GPU 号换算 |
| mesa 的 `src/panfrost/d3d12/d3d12_vX_arch.c` | 按 `-DPAN_ARCH=10`、`12`、`13` 各编一份，把 `name` 与五项描述符编码（四项缓冲与采样器）填进函数表 |
| mesa 的 `src/panfrost/d3d12/d3d12_vX_views.c` | 四项缓冲描述符编码，与 `d3d12_vX_arch.c` 按同样的三个架构各编一份 |
| mesa 的 `src/panfrost/d3d12/d3d12_vX_sampler.c` | 采样器描述符编码（`pack_sampler`），与 `d3d12_vX_arch.c` 按同样的三个架构各编一份 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.c` | 建设备时选表（`pfnCreateDevice`），表存进设备对象 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_arch_test.c` | 按架构的模板的单测（`D12-PVK-LINK`） |
| mesa 的 `src/panfrost/vulkan/panvk_dllmain.c`、`src/panfrost/d3d12/d3d12_dllmain.c` | 两个 DLL 各自的 DllMain |
| mesa 的 `src/util/u_win32_crt.c`、`u_win32_crt.h`、`src/util/meson.build` | 私有 CRT 的错误输出设置，与"UCRT 是否私有"的构建时判定（编译宏 `MESA_WIN32_PRIVATE_UCRT`） |
| mesa 的 `src/util/tests/u_win32_crt_test.c` | 设置函数的单测：读取并核对错误模式与 abort 行为 |

- 表中路径相对 mesa 源码树的根目录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）、[Vulkan 设备与内存](../../../vulkan/device-memory/README.md)（`VK-DEV`）
被依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）、[队列与同步](../../queues/README.md)（`D12-QUE`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：静态库的划分、两侧的链接方式与设计选择。
- [testing.md](testing.md)：电脑上的检查与验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| 静态库 | 编译好的目标文件的档案，链接时才取用其中的成员。扩展名 `.a`，写法与路径同其它 mesa 目标。 |
| 整库链接 | 链接时取用静态库的全部成员，不按引用挑选。meson 里写 `link_whole`，Windows 上展开成 `lld-link` 的 `/WHOLEARCHIVE`。 |
| 成员 | 静态库里的一个目标文件，通常对应一个源文件。 |
| 按架构的模板 | 同一份源文件按 `-DPAN_ARCH=<版本>` 各编一次的写法。文件里的 `d3d12_per_arch()` 把标识符展开成带架构后缀的名字，三份因此互不冲突。 |
| 函数表 | `struct d3d12_arch_funcs`：一个架构一份，表里的项按架构各实现一次。架构无关的代码经指针调用，不引用带架构后缀的名字。 |
