---
id: CMP-BLD
title: OpenCL 构建
paths: []
---
# OpenCL 构建

给 Mali-G610 上的 OpenCL 程序准备 Rust 与 LLVM 交叉编译环境，再用它编出 rusticl 的 Windows 产物。这里写[工具链](toolchain/README.md)（CMP-BLD-TOOL）与[构建档](profile/README.md)（CMP-BLD-PROF）怎样配合、共用哪些数据、边界在哪里。

## 两个小模块怎样配合

1. 工具链在 x64 主机上备齐交叉编译要用的工具与静态库：Rust、bindgen、meson、CMake、Ninja、两份 LLVM、libclc、SPIRV-Tools 与 LLVMSPIRVLib。
2. 工具链的检查脚本核对这些工具的版本、位置与机器类型，给出一个可运行的缺省路径。
3. 构建档调用检查脚本作为编译前的核对，再用检查脚本确认过的工具与库去配置和编译 mesa 的 OpenCL 档。
4. 构建档产出的 `RusticlOpenCL.dll` 交给 [rusticl Windows 移植](../rusticl-win/README.md)（CMP-RCL）。

## 共用什么

| 共用 | 内容 | 写在哪 |
|---|---|---|
| 工具链根目录 | `<工作区>\tools-dl\opencl-toolchain`，每个下载项占一个子目录，构建目录在 `build`、安装前缀在 `install` | [工具链 › 构建环境](toolchain/reference.md#构建环境) |
| 版本约束 | Rust、meson、bindgen、LLVM、LLVMSPIRVLib、SPIRV-Tools、libclc 的最低版本 | [工具链 › 版本约束](toolchain/reference.md#版本约束) |
| pkg-config 搜索目录 | `install\arm64\lib\pkgconfig` 与 `install\libclc\share\pkgconfig` 下的 `.pc` 文件 | [工具链 › 构建环境](toolchain/reference.md#构建环境) |
| 检查脚本 | `tools\opencl\check-toolchain.ps1`，构建档的两档都以它作前置核对 | [工具链 › 测试](toolchain/README.md#测试) |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 工具与库的版本、位置与重做步骤 | [工具链](toolchain/README.md)（CMP-BLD-TOOL） |
| mesa 构建脚本的 meson 参数、环境准备与产物复制 | [构建档](profile/README.md)（CMP-BLD-PROF） |
| rusticl 在 Windows 上收口的源码改动 | [rusticl Windows 移植](../rusticl-win/README.md)（CMP-RCL） |
| ICD 注册、驱动包 | [OpenCL 注册与多架构](../opencl-reg/README.md)（CMP-REG） |

## 下级模块

<!-- docs-tree:begin -->
- [工具链](toolchain/README.md)（`CMP-BLD-TOOL`）：Rust、bindgen、LLVM、libclc 与 SPIR-V 库的版本与只读检查脚本。
- [构建档](profile/README.md)（`CMP-BLD-PROF`）：mesa 构建脚本的 OpenCL 档：ARM64 用 panfrost，x64 用 llvmpipe。
<!-- docs-tree:end -->
