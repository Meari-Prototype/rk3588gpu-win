---
id: CMP-BLD-TOOL
title: 工具链
paths:
  - tools/opencl/check-toolchain.ps1
  - tools/opencl/build-toolchain-x86.ps1
---
# 工具链

为交叉编译 rusticl 的 ARM64 版与 32 位 x86 版准备并核对 Rust、bindgen、LLVM、clang、libclc 与 SPIR-V 库。这些工具运行在 x64 主机上，不上开发板。

## 职责

- 负责：列出编译 OpenCL 程序用的工具、版本、位置与重做命令；提供一个只读检查脚本核对它们；说明 Khronos ICD 加载器怎样找到驱动、本项目选用哪种候选实现。
- 不负责：mesa 的 OpenCL 构建档参数与产物，归[构建档](../profile/README.md)（CMP-BLD-PROF）。
- 不负责：rusticl 源码里为 Windows 收口的改动，归 [rusticl Windows 移植](../../rusticl-win/README.md)（CMP-RCL）。
- 不负责：ICD 注册值写进哪个 INF、何时迁移，归[图形接口注册迁移](../../../install/package/api-registration/README.md)。
- 不负责：DLL 进驱动包，归[构建与打包](../../../install/package/build/README.md)。
- 不负责：只计算变体下写 Khronos 全局键，归[首次安装](../../../install/setup/first-install/README.md)。
- 不负责：GPU 的算力、带宽与注册通则，归[计算接口](../../README.md)（`CMP`）。
- 不负责：计算调度、填充与拷贝，归[Vulkan 驱动 › 计算](../../../vulkan/commands/compute/README.md)（`VK-CMD-COMP`）。
- 不负责：着色器编译后端与任务提交，归[用户态公共层](../../../umd-common/README.md)（`UMC`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools/opencl/check-toolchain.ps1` | 只读检查脚本：核对工具与库的版本、位置和机器类型，用法见本文件的[测试](#测试)一节 |
| `tools/opencl/build-toolchain-x86.ps1` | 从 LLVM 源码包编 x86 的 LLVM、clang、LLVMSPIRVLib 与 SPIRV-Tools，装进 `install\x86`；用法见 [reference.md](reference.md) 的 x86 部分 |

驱动本身未有代码；候选实现见 [design.md](design.md) 的候选实现一节。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）
<!-- docs-tree:deps:end -->

## 平台

Windows on ARM 上的 OpenCL 应用：

| 用户 | 事实 | 依据 |
|---|---|---|
| Photoshop | 微软为 ARM 版 Photoshop 推出兼容包；有原生驱动时兼容包排在后面 | [网页: https://devblogs.microsoft.com/directx/announcing-the-opencl-and-opengl-compatibility-pack-for-windows-10-on-arm/] |
| llama.cpp 的 OpenCL 后端 | 面向 Adreno，验证过 Snapdragon X Elite；不列 Mali | [网页: https://raw.githubusercontent.com/ggml-org/llama.cpp/master/docs/backend/OPENCL.md] |
| clvk 的应用表 | clinfo、clpeak、CLBlast、BOINC、TFLite 可用；x264、hashcat 失败；DaVinci Resolve 不支持 | [网页: https://raw.githubusercontent.com/kpet/clvk/main/docs/supported-applications.md] |
| darktable、GIMP、LibreOffice、OpenCV | ARM64 Windows 版是否用 OpenCL：未查到 | 未查到 |

开发板上是否有 `OpenCL.dll`、是否装了微软兼容包：未查到。这一项要上板核对。

dxgkrnl 不缓存 OpenCL 值、加载器每次直接读注册表，以及 Khronos ICD 加载器读软件键的规则，属于几个模块共用的外部事实，应收在 [外部应用与 dwm](../../../external/apps-dwm/README.md)；本模块只在 [design.md](design.md) 里写出对本项目的结论。

## 测试

### 主机自测

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `CMP-BLD-TOOL` | 核对交叉编译要用的工具与库的版本、位置和机器类型 | `pwsh -NoProfile -File tools\opencl\check-toolchain.ps1` |
| `CMP-BLD-TOOL` x86 | 另核对 32 位构建要用的项：Rust 的 i686 目标、自编的 x86 LLVM 与 clang 静态库、x86 的 SPIR-V 库与 pkg-config 文件 | `pwsh -NoProfile -File tools\opencl\check-toolchain.ps1 -X86` |

1. 在仓库根目录运行检查脚本：

   ```
   pwsh -NoProfile -File tools\opencl\check-toolchain.ps1
   ```

   结果：每项一行版本与路径，末行是 `OPENCL-TOOLCHAIN: OK`，退出码 0。缺项、版本不够或机器类型不对时，该行输出 `MISSING (原因)`，末行是 `OPENCL-TOOLCHAIN: MISSING <个数> (<项名>)`，退出码 1。

2. 核对 32 位构建要用的项时加 `-X86`：

   ```
   pwsh -NoProfile -File tools\opencl\check-toolchain.ps1 -X86
   ```

   结果：在原来的行之后多出 14 行，末行同样是 `OPENCL-TOOLCHAIN: OK`。多出的项见本节后面的"`-X86` 核对哪些项"一表。

脚本的行为：

- 脚本只读，运行约 4 秒；带 `-X86` 时约 5 秒，多出的时间用在 `dumpbin` 核对静态库与 `llvm-spirv.exe` 的机器类型。
- `-Root` 指定根目录，`-LlvmVersion` 指定 LLVM 版本，缺省 20.1.8。
- 静态库的机器类型用 `dumpbin /headers` 核对。ARM64 的是 `AA64`，x86 的是 `14C`。
- 脚本把 `LIBCLANG_PATH` 设为 x64 LLVM 包的 `bin`，再让 bindgen 解析一个只含 `__clang_major__` 等宏的头文件，核对实际加载的 libclang 版本。
- 不给 `-X86` 时，x86 的项与判据都不参与，输出与只核对 ARM64、x64 时相同。

### `-X86` 核对哪些项

要求的产物由 `tools\opencl\build-toolchain-x86.ps1` 生成，缺项时的处理和重做步骤见 [reference.md](reference.md) 的 x86 部分。

| 项 | 判据 |
|---|---|
| `rust-target x86` | `rustc --print target-libdir --target i686-pc-windows-msvc` 的目录里有 `libstd-*.rlib` |
| `llvm-x86` | `install\x86\lib\cmake\llvm\LLVMConfig.cmake` 的 `LLVM_PACKAGE_VERSION` 等于 `-LlvmVersion`，且 `LLVMCore.lib` 是 `14C` |
| `x86 LLVMCore` 等 8 个静态库 | 文件在 `install\x86\lib`，机器类型 `14C` |
| `llvm-spirv x86` | `install\x86\bin\llvm-spirv.exe` 能运行，`--version` 有 `LLVM version` 行，机器类型 `14C` |
| `LLVMSPIRVLib.pc x86` | 大、小版本与 `-LlvmVersion` 相同 |
| `SPIRV-Tools.pc x86` | 版本 ≥ 2024.1 |

### 开发板测试

本模块是电脑上的工具，不上开发板。产物能否交叉编译出 `RusticlOpenCL.dll`，在[构建档](../profile/README.md)（CMP-BLD-PROF）与 [rusticl Windows 移植](../../rusticl-win/README.md)（CMP-RCL）里验证。

## 排障

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 链到 `LLVMDebugInfoPDB` 的程序失败，ninja 报 `diaguids.lib ... missing and no known rule to make it` | 两份 LLVM 包的 `LLVMExports.cmake` 写死了发布方构建机上 `diaguids.lib` 的路径 | 在包的 `lib\cmake\llvm\LLVMExports.cmake` 里搜 `diaguids.lib`，看路径指向的是不是发布方的 `2019\Professional` 或 `2022\Community` | 把 x64 与 ARM64 包的 `diaguids.lib` 路径改指本机 `<BuildTools>\DIA SDK\lib\amd64` 与 `\arm64`，原文件保留为 `LLVMExports.cmake.orig`；改法见 [reference.md](reference.md) 的改指 DIA SDK 一节 |
| 担心 DIA SDK 的运行库与 mesa 的 `/MT` 冲突：`diaguids.lib` 含 `/FAILIFMISMATCH:RuntimeLibrary=MD_DynamicRelease`，mesa 用 `/MT`，链接时是否报 LNK2038 | `FAILIFMISMATCH` 在参与链接的两边取值不一致时才报 LNK2038；只有一边含这条指令就不报 | 用 `dumpbin /directives` 看 `diaguids.lib` 与参与链接的目标文件各自含哪些 `/FAILIFMISMATCH`、`/DEFAULTLIB` 指令 | mesa 链接 rusticl 时不报 LNK2038，三项核对结果见[构建档 › 三项核对结果](../profile/testing.md#三项核对结果) |
| 配置 SPIRV-Tools 报 `Invalid character escape '\F'` | 传给 CMake 的路径用反斜杠，被当成转义符 | 看配置命令里 `-D` 之后的路径是否用了反斜杠 | 传给 CMake 的路径用正斜杠 |
| bindgen 加载的 libclang 是 19.1.5，与 LLVM 20.1.8 的头不匹配 | 不设 `LIBCLANG_PATH` 时，bindgen 加载 VS 内置的 libclang | 设好 `LIBCLANG_PATH` 后让 bindgen 解析一个只含 `__clang_major__` 等宏的头文件，看输出的版本 | 构建前把 `LIBCLANG_PATH` 设为 x64 LLVM 包的 `bin` |
| rustc 与 bindgen 找不到 | `%USERPROFILE%\.cargo\bin` 不在用户 PATH | 在新开的窗口里查用户 PATH 里有没有 `%USERPROFILE%\.cargo\bin` | 构建脚本在本进程前插这个目录，与 `mesa/build.ps1` 前插 Python Scripts 目录的做法相同 |
| meson 交叉构建调用 ARM64 的 `llvm-config.exe` 失败 | `llvm-config.exe` 是 ARM64 程序，x64 主机上无法运行 | 看配置日志里 LLVM 那几行是不是 `CMake:` 开头的（采用 cmake 包），有没有调用 `llvm-config` 失败的行 | meson 交叉构建采用 cmake 包 `lib\cmake\llvm` [推断] |
| 担心 LLVM 与 mesa 的 RTTI 设置不一致 | 三份 LLVM（x64 与 ARM64 的预编译包、自编的 x86 那份）都关了 RTTI（`llvm-config --has-rtti` 返回 `NO`）；mesa 只在非 Windows 上核对 RTTI 是否一致 | 运行 `llvm-config --has-rtti` | 不构成缺陷：Windows 上 mesa 不核对，两边都不启用 RTTI |
| 检查脚本带 `-X86` 时报 `llvm-x86 MISSING (not found: …\install\x86\lib\cmake\llvm\LLVMConfig.cmake)` | 32 位的 LLVM 未编；LLVM 发布页没有 x86 的开发包，只能从源码编 | 看工具链根目录下有没有 `install\x86` | 运行 `pwsh -NoProfile -File tools\opencl\build-toolchain-x86.ps1 -Step Llvm`，编完再运行一次 `check-toolchain.ps1 -X86` |
| 编 x86 的 LLVM 时报告某个头文件找不到或内容错乱，而同一个文件在 ARM64 的构建里没有问题 | 解包被中断时，最后一个文件只写了一半 | 重新解包一次，看 `logs\x86-extract.log` 的退出码是不是 0 | 运行 `pwsh -NoProfile -File tools\opencl\build-toolchain-x86.ps1 -Step Extract`；解包不删旧文件，重新解包把每个文件重新写一遍 |
| 担心 `LLVMWindowsManifest` 要的 LibXml2 缺失 | `LLVMWindowsManifest` 依赖 LibXml2，LLVM 包里没有 libxml2 库；翻译器和 libclc 用不到它 | 看包的 `LLVMExports.cmake` 里 `LLVMWindowsManifest` 的 `INTERFACE_LINK_LIBRARIES`，并看包里有没有 libxml2 库 | mesa 选的 LLVM 组件是否包含 `LLVMWindowsManifest`，在[构建档](../profile/README.md)（CMP-BLD-PROF）的核对结果里回答 |

## 本目录的文件

- [design.md](design.md)：需要的背景、ICD 加载器怎样找驱动、对本项目的含义、候选实现与设计选择。
- [reference.md](reference.md)：工具与版本、自编产物、版本约束、CMake 选项与重做步骤。
