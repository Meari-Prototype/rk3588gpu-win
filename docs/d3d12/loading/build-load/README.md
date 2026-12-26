---
id: D12-LOAD-BUILD
title: 构建与装载
paths:
  - mesa:meson.options
  - mesa:src/panfrost/meson.build
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/panfrost/d3d12/d3d12umd.def.in
  - mesa:src/panfrost/d3d12/rk3588gpu_umd12.rc.in
  - mesa/build.ps1
  - umdfwd/d3d12shim.c
  - umdfwd/build-umdfwd.ps1
  - umdfwd/shimcheck.c
  - tools/build.ps1
  - mesa:meson.build
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
---
# 构建与装载

本模块把 D3D12 用户态驱动编成 DLL，并经一个 ARM64X 垫片 DLL 注册为 `UserModeDriverName` 的第 4 项，使 D3D12 运行时在本项目的适配器上装载它。x86 实体不经垫片，由 32 位进程按 `UserModeDriverNameWow` 的第 4 项直接装载。

## 职责

- 负责：mesa 的构建开关、DLL 目标、导出表与版本资源；mesa 构建脚本的 `-D3d12` 档；D3D12 垫片 `rk3588gpu_umd12.dll` 的构建；驱动包里的四件 D3D12 文件与 INF 里的 D3D12 各行。
- 不负责：`OpenAdapter12` 被调用后做什么，归[适配器入口](../adapter/README.md)（`D12-LOAD-ADPT`）。
- 不负责：垫片的公共代码（`umdfwd/shimcore.h`）与垫片构建脚本的通用部分，归[转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md)（`D3D-LOAD-FWD`）。
- 不负责：驱动包的签名、安装与升级，归[驱动包](../../../install/package/README.md)（`INS-PKG`）。
- 不负责：DDI 入口的调用约定与 32 位下的句柄、结构布局，归 [x64 与 x86](../../integration/multi-arch/README.md)（`D12-INTG-ARCH`）。
- 不负责：D3D12 缺省打开与等级回退，归[缺省开放与等级回退](../../integration/enablement/README.md)（`D12-INTG-ENBL`）。

## 文件与注册

| 文件 | 映像 | 来源 | 谁装载它 |
|---|---|---|---|
| `rk3588gpu_umd12.dll` | ARM64X 垫片 | `umdfwd/build-umdfwd.ps1` 以 `umdfwd/d3d12shim.c` 编出 | D3D12 运行时按 `UserModeDriverName` 的第 4 项装载 |
| `rk3588gpu_umd12_arm64.dll` | ARM64 | mesa ARM64 产物 `rk3588gpu_umd12.dll`，打包时改名 | 垫片的原生视图，供原生 ARM64 进程 |
| `rk3588gpu_umd12_x64.dll` | x64 | mesa x64 产物 `rk3588gpu_umd12.dll`，打包时改名 | 垫片的 ARM64EC 视图，供 x64 模拟进程 |
| `rk3588gpu_umd12_x86.dll` | x86 | mesa x86 产物 `rk3588gpu_umd12.dll`，打包时改名 | 32 位进程按 `UserModeDriverNameWow` 的第 4 项直接装载，不经垫片 |

- 四件文件与 D3D 用户态驱动放在同一个 `%13%` 目录（驱动库的 FileRepository 目录）。
- 注册值：`UserModeDriverName` 增加第 4 项 `%13%\rk3588gpu_umd12.dll`。前 3 项仍是 D3D 用户态驱动的垫片 `rk3588gpu_umd.dll`，不变。
- 注册值：`UserModeDriverNameWow` 增加第 4 项 `%13%\rk3588gpu_umd12_x86.dll`。前 3 项仍是 D3D 用户态驱动的 x86 实体 `rk3588gpu_umd_x86.dll`，不变；32 位进程读这个值，直接装载 x86 实体。
- 缺省驱动包带这四件文件；仓库里的 `driver\rk3588gpu.inf` 已写入它们与两个注册值的第 4 项，盖章的 INF 只改 `DriverVer`。`-WithD3d12` 不再需要，给出时只写一行说明。原文见 [reference.md](reference.md#INF%20里的%20D3D12%20各行)。

## 为什么是第 4 项

- 运行时向 dxgkrnl 查询用户态驱动的文件名时，按接口取 `UserModeDriverName` 的一项：D3D9、D3D10、D3D11、D3D12 依次是第 1～4 项 [SDK: shared/d3dkmthk.h:1830-1839]。
- 32 位进程读的是 `UserModeDriverNameWow`，按同样的接口取第 4 项。本项目在这个值里写第 4 项，32 位进程才能装载 x86 实体；外部规则见 [platform.md](platform.md)。
- 开发板实测：本项目适配器的 D3D10、D3D11 两项返回垫片的全路径，D3D12 一项返回 `0xC000000D`；Microsoft Basic Render Driver 的 D3D12 一项返回 `d3d10warp.dll`。
- 外部规则的全文与依据见 [platform.md](platform.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `meson.options` | 选项 `panfrost-d3d12`，缺省关 |
| mesa 的 `src/panfrost/meson.build` | 选项打开时进入 `d3d12` 子目录 |
| mesa 的 `src/panfrost/d3d12/meson.build` | DLL 目标 `rk3588gpu_umd12`、导出表、版本资源 |
| mesa 的 `src/panfrost/d3d12/tests/meson.build` | 单测登记（`D12-LOAD-ADPT` 等） |
| mesa 的 `src/panfrost/d3d12/d3d12umd.def.in` | 导出表，仅 `OpenAdapter12` |
| mesa 的 `src/panfrost/d3d12/rk3588gpu_umd12.rc.in` | 版本资源模板 |
| `mesa/build.ps1` | `-D3d12` 档：打开选项、WDK 头进 `INCLUDE`、复制产物 |
| `umdfwd/d3d12shim.c` | D3D12 垫片的源码：一个导出 `OpenAdapter12` |
| `umdfwd/build-umdfwd.ps1` | 通用垫片构建的 `-Kind d3d12` |
| `umdfwd/shimcheck.c` | `-d3d12`：电脑上演练装载时调用的导出 |
| `tools/build.ps1` | 缺省打包：编垫片、复制四件文件（INF 的四件与两个第 4 项在仓库 INF 里） |

- mesa 的路径相对 mesa 源码树的根目录。
- 表中的各行都已有代码：mesa 构建的各行在 mesa 源码树（`meson.options`、`src/panfrost/meson.build` 的子目录入口、`src/panfrost/d3d12/` 的 `meson.build`、`d3d12umd.def.in`、`rk3588gpu_umd12.rc.in`、`d3d12_adapter.c`、`tests/`、`mesa\build.ps1` 的 `-D3d12` 档）；垫片与打包的各行在主仓库（`umdfwd\d3d12shim.c`、`umdfwd\build-umdfwd.ps1` 的 `-Kind d3d12`、`umdfwd\shimcheck.c` 的 `-d3d12`、`tools\build.ps1` 的缺省打包）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：装载链、方案比较、mesa 构建、D3D12 垫片、驱动包与 INF 里的 D3D12 各行、设计选择。
- [platform.md](platform.md)：D3D12 运行时怎样找到用户态驱动、各架构读哪个注册值、`DXAttributes`。
- [reference.md](reference.md)：构建命令、打包参数、INF 里的 D3D12 各行、产物目录。
- [testing.md](testing.md)：电脑上的检查、开发板上的判据与验证记录。
