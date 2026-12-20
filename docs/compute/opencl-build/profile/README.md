---
id: CMP-BLD-PROF
title: 构建档
paths:
  - mesa/build-opencl.ps1
  - mesa/cross/opencl-rust-arm64.txt
  - mesa/cross/opencl-rust-x64.ini
  - mesa/cross/opencl-rust-x86.txt
  - tools/opencl/selftest-x64.ps1
---
# 构建档

给出 mesa 的 OpenCL 档（rusticl 前端）的构建档：ARM64 交叉档给开发板用，x64 原生档电脑上自测用，x64 板用档出驱动包里的 x64 实体，x86 交叉档出驱动包里的 x86 实体。

## 职责

- 负责：四档的 meson 参数、环境准备与产物复制，都写在 `mesa/build-opencl.ps1`。
- 负责：每档在现有交叉/原生文件之上叠加一个机器文件——`mesa/cross/opencl-rust-arm64.txt`（arm64 交叉档）、`mesa/cross/opencl-rust-x64.ini`（两个 x64 档共用）、`mesa/cross/opencl-rust-x86.txt`（x86 交叉档）。叠加文件只放 rusticl 才需要的项，不改现有交叉文件。
- 不负责：Rust、bindgen、LLVM、libclc 与 SPIR-V 库的版本、位置与重做步骤，归[工具链](../toolchain/README.md)（CMP-BLD-TOOL）。
- 不负责：mesa 源码里为 Windows 收口的改动（POSIX 头、设备探测、导出），归 [rusticl Windows 移植](../../rusticl-win/README.md)（CMP-RCL）。
- 不负责：Vulkan、OpenGL、D3D10 档，由 `mesa/build.ps1` 与 `mesa/x4-panfrost.ps1` 处理，本档不改它们。
- 不负责：ICD 注册与驱动包，归 `docs/install/package/api-registration/`，本档不注册、不打包。

## 四档一览

| 档 | 用途 | 机器文件 | gallium 驱动 | Vulkan 档 | 产物 |
|---|---|---|---|---|---|
| arm64 | 开发板上运行 `clprobe` | `cross/aarch64-clangcl.txt` + `cross/opencl-rust-arm64.txt`（交叉）+ `cross/build-x64-clangcl.txt`（构建机） | panfrost（WDDM kmod 后端） | panfrost | `RusticlOpenCL.dll`（ARM64） |
| x64 | 电脑上自测，llvmpipe 软件设备 | `cross/win-x64-clangcl.ini` + `cross/opencl-rust-x64.ini`（原生） | llvmpipe | 空 | `RusticlOpenCL.dll`（x64） |
| x64-panfrost | 驱动包里的 x64 实体；电脑上没有本驱动的适配器，只做导出与依赖核对 | 同 x64 档 | panfrost（WDDM kmod 后端） | panfrost | `RusticlOpenCL.dll`（x64） |
| x86 | 驱动包里的 x86 实体，给 32 位（WOW64）进程用；电脑上同样只做导出与依赖核对 | `cross/i686-clangcl.txt` + `cross/opencl-rust-x86.txt`（交叉）+ `cross/build-x64-clangcl.txt`（构建机） | panfrost（WDDM kmod 后端） | panfrost | `RusticlOpenCL.dll`（x86） |

arm64、x64-panfrost 与 x86 三档用同一组 panfrost 参数，只有机器文件与编译器目标不同。x64-panfrost 档的产物进驱动包的 `wddm\`，见 [x64 与 x86](../../opencl-reg/multi-arch/README.md)（`CMP-REG-ARCH`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/build-opencl.ps1` | 四档的 meson 参数、环境准备与产物复制 |
| `mesa/cross/opencl-rust-arm64.txt` | ARM64 档叠加的机器文件 |
| `mesa/cross/opencl-rust-x64.ini` | 两个 x64 档叠加的机器文件 |
| `mesa/cross/opencl-rust-x86.txt` | x86 档叠加的机器文件 |
| `tools/opencl/selftest-x64.ps1` | x64 档的整链自测脚本 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）
<!-- docs-tree:deps:end -->

## 排障

| 现象（原文） | 原因 | 处理 |
|---|---|---|
| x64 档上 `clprobe` 偶尔不输出任何输出，退出码仍是 0：实测 60 次里有 17 次，两批各 30 次分别遇到 10 次与 7 次，成簇出现，最长连续 3 次。那时 `clprobe` 的标准输出是全缓冲，看不出停在哪一步；关掉缓冲后连续 60 次都有 `RESULT` 行，没有再出现 | 未查到，换 `LP_NUM_THREADS=1` 也一样；再出现时按留下的最后一行判断停在哪一步，见 [clprobe 的测试](../../opencl-testing/clprobe/testing.md) | 自测脚本遇到没有 `RESULT` 行就重新运行，最多 6 次，最终失败时输出每次尝试的退出码（见 `tools/opencl/selftest-x64.ps1`） |
| setup 输出 `WARNING: Cross file does not specify strip binary, result will not be stripped.` | arm64 档不需要 strip | 忽略 |
| x64 档配置停在 `Dependency "SPIRV-Tools" not found (tried pkg-config and cmake)` | 工具链以前只给 ARM64 目标装了 SPIRV-Tools，`install/x64/lib/pkgconfig` 下没有 `SPIRV-Tools.pc` | 按 [reference.md](reference.md) 的 x64 版 SPIRV-Tools 的补装编一份 x64 的 |
| arm64 或 x86 档配置停在 `ERROR: No build machine compiler for 'src/gallium/frontends/rusticl/proc/lib.rs'` | 构建机侧没有 Rust 编译器：mesa 顶层 `meson.build` 的 `add_languages('rust')` 写了 `native: false` 只给主机加，或构建机侧在 PATH 里找不到 `rustc` | `add_languages('rust', required: true)` 保持上游写法、不写 `native:`；用 `mesa/build-opencl.ps1` 配置，它把 `%USERPROFILE%\.cargo\bin` 前插 PATH。见 [design.md](design.md) 的构建机的 Rust |
| 配置在 `add_languages('rust')` 一行中断，输出 `UnicodeDecodeError: 'utf-8' codec can't decode byte …` 与 `ERROR: Unhandled python exception` | Python 处于 UTF-8 模式（`PYTHONUTF8=1`），meson 按 UTF-8 严格解码 `cl.exe /?` 按代码页 936 写出的输出 | 用 `mesa/build-opencl.ps1` 配置，它设 `PYTHONUTF8=0`；直接运行 `meson` 或 `ninja` 时不设 `PYTHONUTF8=1` |
| 本机没有 `pkg-config` 可执行文件 | 工具链只给了 `.pc` 文件，PATH、VS、Git、工具链目录里都没有 pkg-config | `mesa/build-opencl.ps1` 在构建目录生成一个最小替身并前插 PATH；装了真 pkg-config 的机器上脚本不生成它 |

## 本目录的文件

- [design.md](design.md)：meson 参数取值理由、新增交叉项的含义、构建机的 Rust、链接器与资源编译器、LLVM 与 pkg-config 的查找方式、依赖的原因。
- [reference.md](reference.md)：构建与自测命令、产物目录、脚本的环境准备、x64 版 SPIRV-Tools 的补装。
- [testing.md](testing.md)：四档构建现状、构建机的 Rust 核对与三项构建核对结果。
