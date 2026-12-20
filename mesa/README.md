# mesa 构建区

本目录存放 mesa 26.0.8 的补丁、构建脚本、预生成产物与测试程序源码，用来构建本项目的 Vulkan 驱动、OpenGL 库与 D3D 用户态驱动。

## 1. 概述

- 仓库不保存 mesa 源码，只保存构建脚本、预生成文件与测试程序源码。源码由 `fetch-mesa.ps1` 按 `mesa-source.txt` 从派生仓库 `rk3588gpu-mesa` 取到 `mesa/src/<目录名>/`（缺省 `mesa/src/mesa-26.0.8/`）。
- `rk3588gpu-mesa` 以 `mesa-26.0.8` 为上游：标签提交之上按目录分成少量提交，重放本项目的改动（公开分支 `public/gpu-win`）。`mesa-source.txt` 的 `commit` 与 `tree` 钉住那一版；`fetch-mesa.ps1 -Check` 核对已检出树的根树与清单一致，相同即为同一份源码。
- `mesa/patches/` 是早期相对上游的补丁导出，编号到 `0319`，现已改用派生仓库的提交序列，补丁只作历史留档，不随公开仓库发布。

| 产物 | 构建脚本 | 输出位置 |
|---|---|---|
| Vulkan 驱动与 OpenGL 库 | `build.ps1`、`package.ps1` | `mesa/out/<时间戳>/` |
| D3D 用户态驱动（三种架构） | `x4-panfrost.ps1 -D3d10umd` | `mesa/out/<时间戳>-x4umd/<架构>/` |
| OpenCL 包 | `package-opencl.ps1` | `mesa/out/<时间戳>-clpkg/` |
| 测试程序 | `tests/build-tests.ps1`、`tests/d3d11probe/build-x86.ps1` | `mesa/tests/out/<架构>/` |

构建步骤、参数与判读见[构建与打包](../docs/install/package/build/README.md)。

## 2. 目录

| 路径 | 内容 | 入库 |
|---|---|---|
| `patches/` | 补丁 `0001`～`0319` | 是 |
| `cross/` | meson 的交叉构建与本机构建配置文件 | 是 |
| `pregen/` | 预生成产物：libpan 预编译着色器（8 种 GPU 架构共 40 个文件）与 libpoly（3 个文件），另有 `SHA256SUMS`、`pregen-info.txt` 和重新生成脚本 `regen.sh` | 是 |
| `winshim/` | `include/` 下 8 个 POSIX 与 libdrm 头文件替身，只有声明，没有实现 | 是 |
| `tools/` | `d3d12-subprojects.ps1`：把 D3D12 翻译库复制进源码树并打补丁；`zlib-packagecache.ps1`：把 zlib 源码包放进源码树；`pregen-libpan.sh`：旧的生成脚本 | 是 |
| `tests/` | 测试程序源码与构建脚本 | 是（`tests/out/` 除外） |
| `build.ps1`、`package.ps1`、`package-opencl.ps1`、`x4-panfrost.ps1` | 构建与打包脚本 | 是 |
| `dl/` | 源码包 `mesa-26.0.8.tar.xz` 与 `.sha256` | 否 |
| `src/` | 源码树 `mesa-26.0.8/`，以及功能开发用的 worktree | 否 |
| `build/` | meson 构建目录 | 否 |
| `out/` | 构建产物 | 否 |
| `tests/out/` | 测试程序产物 | 否 |

入库状态以 `.gitignore` 和 `git ls-files` 为准。

## 3. 准备工作

- 工具链、Python 包与 WDK 头的版本与路径见[构建与打包 › 环境前提](../docs/install/package/build/reference.md#环境前提)。
- 仓库外的依赖放在三个根目录：外部源码根（环境变量 `RK3588GPU_EXT_SRC`）、工具链根（`RK3588GPU_TOOLS_DL`）、NuGet 包根（`RK3588GPU_NUGET_ROOT`）。不设时取与仓库同级的 `ext-src/`、`tools-dl/`、`if_re/packages/`。每一项的来源与版本见[构建与打包 › 外部依赖清单](../docs/install/package/build/reference.md#外部依赖清单)。
- 构建使用 `--wrap-mode=nodownload`，不下载子项目。DirectX-Headers 要自己放进源码树的 `subprojects/DirectX-Headers-1.0/`（`subprojects/DirectX-Headers.wrap` 写了它的仓库与版本）。dxil-spirv、dxbc-spirv 与 SPIR-V 头由 `tools/d3d12-subprojects.ps1` 从外部源码根与 Vulkan SDK 复制进源码树，D3D12 档构建之前运行一次。zlib 的源码包与 meson 补丁由构建脚本经 `tools/zlib-packagecache.ps1` 从外部源码根复制。
- 换工具链版本时同步 `cross/` 下各文件写死的版本。OpenCL 工具链的位置不写进 `cross/`：`build-opencl.ps1` 按 `RK3588GPU_TOOLS_DL` 生成一份叠加的机器文件。

## 4. 构建

构建步骤（各架构、D3D 用户态驱动、测试程序、OpenCL 包、组包）见[构建与打包](../docs/install/package/build/README.md)。脚本参数的逐项说明见[构建与打包 › 参考](../docs/install/package/build/reference.md)：各脚本的 `-Arch`、`-Src`、`-BuildDir`、`-D3d12` 等开关与完整命令都在那里。

- 独立源码工作树构建时，每条命令给同一个 `-Src`，并给独立的 `-BuildDir`。
- `tools/build.ps1` 要求 mesa 包带 `opengl32.dll` 与 `libgallium_wgl.dll`；打包时没给 `mesa/package.ps1 -WithGl` 的包无法用于生成驱动包。

## 5. 修改源码与导出补丁

在新分支上修改、构建并验证后把提交快进到 `public/gpu-win`（公开分支）：派生仓库里上游标签在底、本项目改动按目录分成少量提交，新的改动接在最后。改了源码树的提交之后同步 `mesa/mesa-source.txt` 的 `commit` 与 `tree`，`mesa/fetch-mesa.ps1 -Check` 会核对两者与检出树一致。

## 6. 测试程序

源码在 `mesa/tests/`，按架构由 `tests/build-tests.ps1` 构建。在电脑上运行 mesa 单元测试见[mesa 单元测试](../docs/testing/host/mesa-unit/README.md)；开发板上的图形测试程序见[图形测试程序](../docs/testing/board/graphics-probes/README.md)。

只改了个别程序时，用 `-Only` 只构建这几个，程序名是 `mesa/tests/` 下的目录名，多个用逗号分隔：

```
pwsh -File mesa\tests\build-tests.ps1 -Arch arm64 -Only d3d9probe,fl11probe
```

- 缺省增量：`<程序>.exe` 比程序目录里的 `.c` 与 `.h` 都新时不重编，打印 `== <程序> (<架构>) up to date`。
- 名字不在本架构的程序表里时退出码为 1，并列出可用的名字。x86 只编 `vkmini`、`vkgfx`、`wgltri`、`d3d9probe`、`clprobe`、`fl11probe`。
- 改了程序目录以外的输入（`-Src` 的 Vulkan 头、WDK 头、脚本里的编译参数）时加 `-Clean`，选中的程序全部重编。
- 参数见[构建与打包 › 参考](../docs/install/package/build/reference.md)的"`mesa\tests\build-tests.ps1` 的参数"与"增量构建"两节。

| 程序 | 用途 |
|---|---|
| `vkmini` | 列出 Vulkan 设备。`--load-icd <dll>` 不经加载器直接加载驱动。 |
| `vkcompute` | Vulkan 离屏计算，读回校验结果。 |
| `vkgfx` | Vulkan 离屏图形管线，逐像素比对。 |
| `vkswap` | Vulkan 窗口交换链探针，逐步打印 `VkResult`。 |
| `vkperf` | GPU 原始能力测量，每个测量值打一行 `RESULT`；不进驱动包。 |
| `wgltri` | OpenGL 冒烟测试：画一个三角形，读回判色。 |
| `d3d11probe` | D3D11 测试程序：绘制、窗口显示、跨进程共享、功能等级、几何着色器、流输出等。 |
| `fmtprobe` | DXGI 格式能力探针；`-smoke` 对关键格式做渲染与采样测试。 |
| `d3d11probe/appsel-procs.ps1` | 列出进程的架构和已加载的图形模块。 |
| `wddm_sync_test.c` | 电脑上的 x64 自测：Vulkan 驱动的 WDDM 同步对象。 |

- `tools/build.ps1` 把 `vkmini`、`vkcompute`、`vkgfx`、`wgltri`、`vkswap` 放入驱动包的 `vulkan\` 目录；`d3d11probe` 与 `fmtprobe` 不进驱动包。
- `d3d11probe` 的文件名必须是 `d3d11probe.exe`：D3D 用户态驱动内置的放行只识别这个名称。

## 7. 主要改动区域

各目录的改动与对应模块文档：

| 目录 | 组件 | 文档 |
|---|---|---|
| `src/gallium/frontends/d3d10umd/`、`src/gallium/targets/d3d10umd/` | D3D10 驱动前端与 D3D 用户态驱动 DLL | [D3D 用户态驱动](../docs/d3d-umd/README.md) |
| `src/gallium/auxiliary/nir/` | TGSI 到 NIR 的补充翻译 | [着色器模型 4.0 与 4.1](../docs/d3d-umd/shader-translation/sm4/README.md) |
| `src/gallium/drivers/panfrost/`、`src/gallium/winsys/panfrost/` | panfrost 后端、任务提交与同步 | [Gallium 后端与同步](../docs/d3d-umd/gallium/README.md)、[panfrost Windows 后端](../docs/d3d-umd/gallium/panfrost-win/README.md) |
| `src/panfrost/lib/kmod/` | kmod 的 Windows 后端，两种用户态驱动共用 | [kmod Windows 后端](../docs/umd-common/kmod-win/README.md) |
| `src/panfrost/vulkan/` | PanVK：经 WDDM 枚举适配器、自管 GPU 地址、监视围栏同步、窗口呈现 | [Vulkan 驱动](../docs/vulkan/README.md) |
| `src/panfrost/compiler/` | MSVC ABI 下的位域类型与 POSIX 可移植改动 | [Mali 编译器](../docs/umd-common/shader-compiler/compiler/README.md) |
| `meson.build`、`meson.options` | 构建选项 `panthor-win`、`pan-precomp-dir`、`panthor-win-shim-dir`、`rk3588gpu-driver-dir`（共享契约头目录，见[构建与打包 › 参考](../docs/install/package/build/reference.md)的 `-DriverDir`） | [预编译着色器](../docs/umd-common/shader-compiler/precompiled/README.md) |
| `src/vulkan/`、`src/util/` | 没有 libdrm 时的 Windows 构建；clang-cl 的原子操作 | [用户态公共层](../docs/umd-common/README.md) |

## 8. 不再使用的脚本与配置

| 名称 | 用途 |
|---|---|
| `build.ps1 -D3d10umd` | 只用软件渲染的 D3D 用户态驱动试编，产物进 `mesa\out\<时间戳>-d3d10umd\`。当前不用 |
| `x4-panfrost.ps1`（不带 `-D3d10umd`） | 统计 panfrost 在 Windows 上的编译错误，不出 UMD。当前不用 |
| `cross/aarch64-clangcl-fpoff.txt`、`cross/aarch64-clangcl-zfill.txt` | 排查 ARM64 单元测试差异，不用于生成驱动包 |
| `tests/package-tests.ps1`、`tests/tools/gen-unit-tests.py`、`tests/mesa-unit-tests.json`、`tests/README-board.txt` | 在开发板上运行 mesa 单元测试的测试包，配合 `tools/run-mesa-tests.ps1`。当前流程不用 |

## 9. 已知限制

D3D 的管线统计查询（`D3D10DDI_QUERY_PIPELINESTATS`）由 panfrost 的 `PIPE_QUERY_PIPELINE_STATISTICS` 实现。Mali 没有对应的硬件计数器，各字段按能取到的值填。字段来源、精度、被跳过的绘制与阻塞行为见[查询](../docs/d3d-umd/pipeline/queries/README.md)。

## 术语

| 术语 | 定义 |
|---|---|
| panfrost | mesa 中的 Mali Gallium 驱动。D3D 用户态驱动基于它。 |
| PanVK | mesa 中的 Mali Vulkan 驱动。 |
| D3D10 驱动前端 | mesa 中实现 D3D10 用户态驱动接口的组件（`d3d10umd`）。 |
| zink | mesa 中把 OpenGL 转换为 Vulkan 的组件。 |
| kmod | panfrost 和 PanVK 访问内核驱动的抽象层。本项目为它增加了 Windows 后端。 |
| 监视围栏 | WDDM 的 GPU 同步对象（monitored fence）。 |
| TGSI、NIR | mesa 的两种着色器中间表示。 |
| libpan | panfrost 的预编译着色器库。 |
| ICD | Vulkan 驱动。Vulkan 加载器按 ICD JSON 文件找到驱动 DLL。 |
| 混合 CRT | 静态链接 VC 运行库，UCRT 使用系统自带的 `ucrtbase.dll`。开发板无需安装 VC++ 运行库。 |
| worktree | git 的多工作目录功能。同一仓库的不同分支可以同时检出到不同目录。 |
