---
id: D12-INTG-ARCH
title: x64 与 x86
paths:
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/panfrost/d3d12/d3d12umd.def.in
  - mesa:src/panfrost/d3d12/d3d12_panvk_backend.h
  - mesa/build.ps1
  - tools/build.ps1
  - driver/rk3588gpu.inf
  - tools/install-resident.ps1
  - tools/install-gpu.ps1
  - mesa/tests/build-tests.ps1
---
# x64 与 x86

D3D12 用户态驱动在 x64 与 x86 两个架构上的做法：DDI 入口的调用约定、32 位下的句柄与结构布局、x86 档的构建与单测、驱动包里的 x86 实体与注册值。三个架构各装载哪个文件、ARM64X 垫片怎样组成，见[构建与装载](../../loading/build-load/README.md)（`D12-LOAD-BUILD`）。

## 职责

- 负责：D3D12 用户态驱动在 x64 与 x86 上的实体与调用方式——DDI 入口的调用约定、32 位下的句柄换算与结构布局、x86 档的构建与单测、驱动包里 x86 实体对应的第四个注册项。
- 不负责：ARM64 实体与 ARM64X 垫片的构建、装载链，以及驱动包里四件文件与 INF 里的 D3D12 各行，归[构建与装载](../../loading/build-load/README.md)（`D12-LOAD-BUILD`）。
- 不负责：驱动包的签名、安装与升级，归[驱动包](../../../install/package/README.md)（`INS-PKG`）。
- 不负责：后端表与 PanVK 一侧的接口本身；只在 32 位编译指出句柄或格式串问题时改换算与格式串，归[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）。
- 不负责：把 D3D12 文件写进缺省驱动包与仓库里的 INF，归[缺省开放与等级回退](../enablement/README.md)（`D12-INTG-ENBL`）。

## 三个架构各装载什么

| 进程 | 装载的文件 | 读的注册值 |
|---|---|---|
| 原生 ARM64 | `rk3588gpu_umd12_arm64.dll`，经 ARM64X 垫片 `rk3588gpu_umd12.dll` | `UserModeDriverName` 的第 4 项 |
| x64 模拟 | `rk3588gpu_umd12_x64.dll`，经同一个垫片的 ARM64EC 视图 | `UserModeDriverName` 的第 4 项 |
| 32 位 x86 | `rk3588gpu_umd12_x86.dll`，不经垫片 | `UserModeDriverNameWow` 的第 4 项 |

- 三个实体都只导出 `OpenAdapter12`；x86 实体的机器类型是 `14C`。
- 32 位进程直接装载 x86 映像，因此 DDI 入口的调用约定与结构布局必须按 32 位写：上表的前两种架构由 x64 与 ARM64 的编译器核对，x86 只有 x86 档的编译能核对。

## 调用约定

- 装进十张 DDI 表、扩展特性表与适配器函数表的每个函数，在声明与定义处都写 `APIENTRY`；装表处直接赋值，不用强制转换。
- `APIENTRY` 是 `WINAPI`：x86 上是 `__stdcall`，x64 与 ARM64 上调用约定被编译器忽略 [SDK: shared/minwindef.h:126-130]。漏写时 x86 档编译报 `incompatible-function-pointer-types`，x64 与 ARM64 的产物逐字节不变。
- 规则的原因、另一种做法与核对手段见 [design.md](design.md#调用约定)。

## 代码位置

路径相对 mesa 源码树的根目录，主仓库的路径相对仓库根目录。

| 文件 | 内容 |
|---|---|
| `src/panfrost/d3d12/*.c`、`*.h` | DDI 入口的声明与定义，`APIENTRY` 写在返回类型之后 |
| `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | x86 档的构建条件、导出表与版本资源（父级）；单测登记的架构（`tests/meson.build`） |
| `src/panfrost/d3d12/d3d12umd.def.in` | 导出表模板，仅 `OpenAdapter12` |
| `src/panfrost/d3d12/d3d12_panvk_backend.h` | 32 位下 `void *` 与 Vulkan 非分派句柄的换算宏；间接执行的补丁描述换成 PanVK 结构的换算函数 `d3d12_panvk_istat_desc` |
| `src/panfrost/d3d12/*_panvk.c`、`vulkan/panvk_d3d12*.c` | 后端边界：句柄换算与格式串 |
| `src/panfrost/d3d12/tests/` | 结构核对与单测；32 位下的期望取值与实测记录 |
| `mesa/build.ps1` | `-D3d12 -Arch x86` 档 |
| `tools/build.ps1` | 缺省打包：把 x86 实体复制进 `wddm\`；`UserModeDriverNameWow` 的第 4 项在仓库的 `driver\rk3588gpu.inf` 里 |
| `tools/install-resident.ps1`、`tools/install-gpu.ps1` | 两个注册值的核对 |
| `mesa/tests/build-tests.ps1`、`mesa/tests/d3d12probe/` | x86 版探针 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：DDI 入口的调用约定。
- [reference.md](reference.md)：驱动包里的文件名、打包参数与 INF 里的 D3D12 各行。
- [platform.md](platform.md)：三种进程读哪个注册值、32 位运行时、`IOCoherent` 的架构差异。
- [testing.md](testing.md)：x64 与 x86 在电脑上的检查与验证记录。
