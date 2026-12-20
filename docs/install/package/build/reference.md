# 构建的参数与判读

本文件列构建脚本的参数、档位与组件行、环境前提、增量构建，以及构建日志和输出行的含义。

## 环境前提

| 项 | 取值 |
|---|---|
| 外部源码根 | 优先读环境变量 `RK3588GPU_EXT_SRC`；不设时取仓库相邻的 `..\ext-src\`。见下文"目录约定" |
| 工具链根 | 优先读环境变量 `RK3588GPU_TOOLS_DL`；不设时取仓库相邻的 `..\tools-dl\` |
| NuGet 包根 | 优先读环境变量 `RK3588GPU_NUGET_ROOT`；不设时取仓库相邻的 `..\if_re\packages\` |
| MSBuild | VS2022 生成工具的 64 位 `MSBuild.exe`，路径写死 |
| `signtool.exe` | SDK NuGet 包里的 x64 版 |
| `inf2cat.exe` | ARM64 WDK NuGet 包里的 x86 版 |
| `infverif.exe` | x64 WDK 包里的主机版。ARM64 包只有 ARM64 版 |
| `dumpbin.exe` | MSVC 的 `Hostx64\x64` 版，用来核 x86 UMD 的导出名 |
| 测试证书 | `Cert:\CurrentUser\My` 中主题为 `CN=ROCK5T local driver test` 的一张，用 `tools\new-test-cert.ps1` 创建或核对 |
| 固件文件 | `firmware\mali_csffw.bin`，不存在就停 |
| ACPI 表工具 | `tools\build-ssdt.ps1`，用 WSL Ubuntu-24.04 里的 `iasl` 20230628 |
| 主机自测的头 | `ref\mesa\drm-uapi` 等被 git 忽略的目录 |
| Visual Studio 2022 生成工具 | MSVC 14.44.35207，脚本用固定路径 `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools` |
| clang-cl、lld-link、llvm-lib、llvm-rc | 19.1.5。MSVC 的 `cl` 无法编译 panfrost |
| Windows SDK | 10.0.26100.0 |
| WDK 头 | NuGet 包根下的 `Microsoft.Windows.WDK.x64.10.0.26100.6584`（编 D3D10/11 用户态驱动与探针）及 `Microsoft.Windows.SDK.CPP.10.0.28000.2526`、`Microsoft.Windows.WDK.ARM64.10.0.28000.2526`（编 D3D12 用户态驱动），编译时前插 `INCLUDE` |
| Python | 3.14.2，用 pip 装 meson 1.12.1、ninja 1.13.2、Mako 1.4.3、PyYAML 6.0.3、packaging 26.2 |
| meson、ninja | Python 用户目录的 `Scripts`，不在 PATH |
| win_flex、win_bison | `C:\winflexbison`，GL 档与 D3D 用户态驱动档要 |
| Vulkan SDK | 1.4.363.0。安装器设环境变量 `VULKAN_SDK` 并把 `%VULKAN_SDK%\Bin` 加进 `PATH`。PanVK 档的 meson 按 `PATH` 找 `glslangValidator`；`mesa\tools\d3d12-subprojects.ps1` 从 `%VULKAN_SDK%\Include\spirv\unified1` 取 SPIR-V 头，不设 `VULKAN_SDK` 时取 `C:\VulkanSDK\1.4.363.0`；`mesa\tests\build-tests.ps1` 的 `vkprofile` 与 `-Validate` 也用它 |
| `sccache`（可选） | 在 `PATH` 中、由 `RK_SCCACHE` 指定或放在工作区 `tools-ext\sccache\0.20.1\`；未安装时跳过缓存。缓存目录优先读环境变量 `SCCACHE_DIR`，不设时用 `%LOCALAPPDATA%\rk3588gpu\sccache` |
| `bindgen`（OpenCL 档） | `bindgen-cli`，按 `PATH` 查找（`mesa\build-opencl.ps1` 自动将 `%CARGO_HOME%\bin` 或 `%USERPROFILE%\.cargo\bin` 前插进 `PATH`） |

- 组包脚本用到的五个工具缺一个就停，报 `tool not found: <路径>`。

### 目录约定

构建脚本按下表的环境变量找仓库外的依赖。不设时取仓库父目录下的同名目录，即与仓库同级。

| 环境变量 | 放什么 | 不设时 |
|---|---|---|
| `RK3588GPU_EXT_SRC` | 外部源码根：翻译库原件、zlib 源码包与 meson 补丁、Agility SDK 的 nupkg | `<仓库根>\..\ext-src` |
| `RK3588GPU_TOOLS_DL` | 工具链根：下载的工具链（OpenCL 用的 LLVM、libclc 与 SPIR-V 库）与测试套件 | `<仓库根>\..\tools-dl` |
| `RK3588GPU_NUGET_ROOT` | NuGet 包根：Windows SDK 与 WDK 的 NuGet 包 | `<仓库根>\..\if_re\packages` |
| `VULKAN_SDK` | Vulkan SDK 目录，由 Vulkan SDK 安装器设置 | `C:\VulkanSDK\1.4.363.0` |
| `SCCACHE_DIR` | sccache 的缓存目录（可选） | `%LOCALAPPDATA%\rk3588gpu\sccache` |

按缺省布局放时不用设前三个变量：

```
<工作区>\
  gpu-win\          本仓库
  ext-src\          外部源码根
  tools-dl\         工具链根
  if_re\packages\   NuGet 包根
```

| 根目录 | 读它的脚本 |
|---|---|
| 外部源码根 | `mesa\tools\d3d12-subprojects.ps1`（`-DxilOrigin`、`-DxbcOrigin` 的缺省值）、`mesa\tools\zlib-packagecache.ps1`、`tools\build.ps1`（Agility SDK 的 nupkg） |
| 工具链根 | `mesa\build-opencl.ps1`；测试套件的构建与运行脚本 |
| NuGet 包根 | `tools\build.ps1`（含它调用的三个内核驱动 MSBuild 工程）、`mesa\build.ps1`、`mesa\x4-panfrost.ps1`、`tools\check-apivalidator.ps1` |
| Vulkan SDK | `mesa\tools\d3d12-subprojects.ps1`（SPIR-V 头）；PanVK 档的 meson 按 `PATH` 找 `%VULKAN_SDK%\Bin\glslangValidator.exe` |

- 变量的值写绝对路径。写相对路径时按运行脚本时的当前目录解析。
- meson 的机器文件不读环境变量。`mesa\build-opencl.ps1` 把工具链根写进构建目录的 `meson-private\opencl-toolchain.ini`，叠加在 `mesa\cross\opencl-rust-*` 之后。已配置的构建目录换工具链位置要加 `-Clean`。
- OpenCL 工具链里 `.pc` 文件的 `prefix` 是安装时的绝对路径。工具链换了位置，要在新位置重装，或改 `.pc` 里的 `prefix`。
- `mesa\tools\d3d12-subprojects.ps1` 把原件的位置与提交号记进源码树的 `SOURCE.txt`；`-Check` 核对记下的位置与本次取到的位置相同。换了外部源码根或 Vulkan SDK 后，不带 `-Check` 重新运行一次。

### 外部依赖清单

构建与打包要的仓库外的东西如下。"位置"一列里 `<外部源码根>`、`<工具链根>`、`<NuGet 包根>` 指上一节的三个根目录。

| 名称 | 用途 | 来源 | 版本或提交 | 位置 |
|---|---|---|---|---|
| mesa 源码 | 用户态驱动 | https://github.com/Meari-Prototype/rk3588gpu-mesa | `mesa\mesa-source.txt` 的 `commit` | `mesa\src\mesa-26.0.8\`，`mesa\fetch-mesa.ps1` 拉取 |
| DirectX-Headers | mesa 的 D3D 头（`subprojects\DirectX-Headers.wrap`） | https://github.com/microsoft/DirectX-Headers | 标签 `v1.618.1`，提交 `64c650b0c6642ab0f3cdf674e38401e02ccd2460` | mesa 源码树的 `subprojects\DirectX-Headers-1.0\` |
| dxil-spirv | D3D12 用户态驱动把 DXIL 翻成 SPIR-V | https://github.com/HansKristian-Work/dxil-spirv | 提交 `bb7e3607b8689d49faef6ee00277bf6184ad001f` | `<外部源码根>\dxil-spirv\`，git 克隆，不用初始化子模块 |
| dxbc-spirv | D3D12 用户态驱动把 DXBC 翻成 SPIR-V | https://github.com/doitsujin/dxbc-spirv | 提交 `76236b827e95381aa1b37bccfb31642896c427f8` | `<外部源码根>\dxbc-spirv\`，git 克隆，不用初始化子模块 |
| SPIR-V 头 | dxil-spirv 编译时用 | Vulkan SDK 自带 | Vulkan SDK 1.4.363.0（`SPV_VERSION 0x10600`、`SPV_REVISION 1`） | `%VULKAN_SDK%\Include\spirv\unified1\` |
| zlib 源码包 | 磁盘着色器缓存的 zlib（`subprojects\zlib.wrap`） | https://github.com/mesonbuild/wrapdb/releases/download/zlib_1.3.1-1/zlib-1.3.1.tar.gz | 1.3.1，SHA-256 `9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23` | `<外部源码根>\zlib-wrap\zlib-1.3.1.tar.gz` |
| zlib 的 meson 补丁 | 同上 | https://github.com/mesonbuild/wrapdb/releases/download/zlib_1.3.1-1/zlib_1.3.1-1_patch.zip | wrapdb `1.3.1-1`，SHA-256 `e79b98eb24a75392009cec6f99ca5cdca9881ff20bfa174e8b8926d5c7a47095` | `<外部源码根>\zlib-wrap\zlib_1.3.1-1_patch.zip` |
| DirectX 12 Agility SDK | 驱动包里 `d3d12probe-agility.exe` 旁的 `D3D12Core.dll` 与许可条款 | https://www.nuget.org/packages/Microsoft.Direct3D.D3D12/1.620.2 | 1.620.2，SHA-256 `70489669c2bbeaf318b62d72b0ac3e753d521387bfc848c9763791c4e920bfcc` | `<外部源码根>\ms-agility-sdk\microsoft.direct3d.d3d12.1.620.2.nupkg` |
| Windows SDK 与 WDK 的 NuGet 包 | 内核驱动、签名工具、D3D 与 D3D12 用户态驱动 | https://www.nuget.org/ | 7 个包，见下一节"WDK 与 SDK NuGet 包的取法" | `<NuGet 包根>\<包名>.<版本>\` |
| LLVM x64 | OpenCL 档：x64 档的 LLVM、bindgen 用的 libclang、各档链接 DLL 用的 `lld-link.exe` | https://github.com/llvm/llvm-project/releases/tag/llvmorg-20.1.8 的 `clang+llvm-20.1.8-x86_64-pc-windows-msvc.tar.xz` | 20.1.8 | `<工具链根>\opencl-toolchain\llvm-20.1.8-x64\` |
| LLVM ARM64 | OpenCL 档：ARM64 档的 LLVM 静态库与 cmake 包 | 同一发布页的 `clang+llvm-20.1.8-aarch64-pc-windows-msvc.tar.xz` | 20.1.8 | `<工具链根>\opencl-toolchain\llvm-20.1.8-arm64\` |
| LLVM 源码包 | OpenCL 档：编 libclc；x86 档的 LLVM 与 clang 由它自编 | 同一发布页的 `llvm-project-20.1.8.src.tar.xz` | 20.1.8 | `<工具链根>\opencl-toolchain\llvm-project-20.1.8-src\`，产物在 `install\libclc\`、`install\x86\` |
| SPIRV-LLVM-Translator | OpenCL 档：`LLVMSPIRVLib` | https://github.com/KhronosGroup/SPIRV-LLVM-Translator | 标签 `v20.1.18` | `<工具链根>\opencl-toolchain\spirv-llvm-translator\`，产物在 `install\<架构>\` |
| SPIRV-Tools | OpenCL 档：CLC 要的 SPIR-V 库 | https://github.com/KhronosGroup/SPIRV-Tools | 标签 `v2026.4` | `<工具链根>\opencl-toolchain\spirv-tools\`，产物在 `install\<架构>\` |
| SPIRV-Headers | 编上面两项 | https://github.com/KhronosGroup/SPIRV-Headers | 提交 `496543121ce6419f23d6fa5d7194ba66c36212d2` | `<工具链根>\opencl-toolchain\spirv-headers\` |
| Visual Studio 2022 生成工具 | MSVC、clang-cl、OpenCL 档用的 CMake 与 Ninja | https://visualstudio.microsoft.com/downloads/ | MSVC 14.44.35207，clang-cl 19.1.5，CMake 3.31.6-msvc6，Ninja 1.12.1 | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools`（脚本写死） |
| Windows SDK | 交叉文件链接的 SDK 库 | Visual Studio 安装器的组件 | 10.0.26100.0 | `C:\Program Files (x86)\Windows Kits\10` |
| Vulkan SDK | `glslangValidator`、SPIR-V 头、测试程序的 `vkprofile` 与 `-Validate` | https://vulkan.lunarg.com/sdk/home | 1.4.363.0 | `%VULKAN_SDK%` |
| Python 与 Python 包 | meson 1.12.1、ninja 1.13.2、Mako 1.4.3、PyYAML 6.0.3、packaging 26.2 | https://www.python.org/ 与 https://pypi.org/ | Python 3.14.2 | 包用 `pip install --user` 装进用户目录 |
| winflexbison | GL、D3D 与 OpenCL 档的 `win_flex` 2.6.4 与 `win_bison` 3.8.2 | https://github.com/lexxmark/winflexbison/releases/tag/v2.5.25 | 2.5.25 | `C:\winflexbison`（脚本写死） |
| Rust | OpenCL 档的 `rustc`，目标 `aarch64-pc-windows-msvc`、`i686-pc-windows-msvc`、`x86_64-pc-windows-msvc` | https://rustup.rs/ | 1.95.0（`stable-x86_64-pc-windows-msvc`） | `%CARGO_HOME%\bin`，缺省 `%USERPROFILE%\.cargo\bin` |
| bindgen-cli | OpenCL 档：生成 rusticl 的 OpenCL 绑定 | https://crates.io/crates/bindgen-cli | 0.73.2 | 同上 |
| iasl | 编测试 ACPI 表 | WSL Ubuntu-24.04 的 `acpica-tools` 包 | 20230628 | WSL 发行版 `Ubuntu-24.04` 里 |
| nuget.exe | 安装 NuGet 包 | https://www.nuget.org/downloads | 未知 | 任意位置 |
| Git | 拉取源码；`mesa\tools\d3d12-subprojects.ps1` 打补丁 | https://git-scm.com/ | 2.54.0 | `PATH` |
| PowerShell 7 | 全部构建脚本 | https://github.com/PowerShell/PowerShell | 7.6.10 | `PATH` |
| sccache（可选） | 缓存 C/C++ 编译结果 | https://github.com/mozilla/sccache/releases/tag/v0.20.1 | 0.20.1 | `PATH`、`RK_SCCACHE` 或工作区 `tools-ext\sccache\0.20.1\` |

- 版本一列是实测的版本。"未知"表示没有记录。
- DirectX-Headers、dxil-spirv、dxbc-spirv 与 zlib 不进 mesa 源码树的 git：构建用 `--wrap-mode=nodownload`，meson 不会自己下载。DirectX-Headers 在源码树里运行 `git clone --depth 1 --branch v1.618.1 https://github.com/microsoft/DirectX-Headers.git subprojects\DirectX-Headers-1.0` 取得。两个翻译库与 SPIR-V 头由 `mesa\tools\d3d12-subprojects.ps1 -Src <源码树>` 复制进源码树并打补丁，D3D12 档构建之前运行一次。zlib 的两份文件由 mesa 的三个构建脚本在配置前经 `mesa\tools\zlib-packagecache.ps1` 复制进 `subprojects\packagecache\`。
- OpenCL 工具链的下载、自编命令与产物清单见 [OpenCL 工具链的参考](../../../compute/opencl-build/toolchain/reference.md)的"重做步骤"；`tools\opencl\check-toolchain.ps1` 核对装好的工具链。
- `mesa\pregen\` 的预编译着色器已入库，构建不重新生成。重出用的 Docker 镜像 `rock5t-accel-build` 来源未知（未公开），见 `mesa\pregen\regen.sh` 的文件头。

### 测试套件

测试套件不参与构建驱动包，放在工具链根下。构建与运行方法见[测试与诊断工具](../../../testing/README.md)。

| 名称 | 来源 | 版本或提交 | 位置 |
|---|---|---|---|
| VK-GL-CTS | https://github.com/KhronosGroup/VK-GL-CTS | 提交 `aa481ab6eb66a1c74768fabec453ea6e60f0ee0e` | `<工具链根>\vk-gl-cts\src\` |
| vkd3d-proton | https://github.com/HansKristian-Work/vkd3d-proton | 提交 `8293130ebe370b1deb761898ae0d397d680837de` | `<工具链根>\vkd3d-proton\src\` |
| OpenCL-CTS | https://github.com/KhronosGroup/OpenCL-CTS | 提交 `43111c0c7c7ffcdbacc5775a6baff8016bada9e2` | `<工具链根>\opencl-cts\` |
| OpenCL-ICD-Loader 与 OpenCL-Headers | https://github.com/KhronosGroup/OpenCL-ICD-Loader 、https://github.com/KhronosGroup/OpenCL-Headers | 标签 `v2026.05.29` | `<工具链根>\opencl-icd-loader\` |
| piglit | https://gitlab.freedesktop.org/mesa/piglit | 提交 `715bb8dd01bc7a3eb2cc76d8f12851bc787116df` | `<工具链根>\piglit\` |
| WebGL CTS | https://github.com/KhronosGroup/WebGL | 提交 `39443210f7f81db4773eb104facadfb85d05dfa4` | `<工具链根>\webgl-cts\` |
| WebGPU CTS | https://github.com/gpuweb/cts（`gh-pages` 分支） | 提交 `6d0ca89e92bc145a614b3f46eb1f0d3c06c78d07` | `<工具链根>\webgpu-cts\` |

### WDK 与 SDK NuGet 包的取法

构建内核驱动、签名工具与 D3D 用户态驱动所需的 NuGet 包统一放在同一个 NuGet 包根目录下，每个包以 `<包名>.<版本>` 目录展开（不要给 `nuget install` 加 `-ExcludeVersion`）：

| 包名 | 版本 | 用途 |
|---|---|---|
| `Microsoft.Windows.SDK.CPP` | `10.0.26100.1` | Windows SDK 公共头与 x64 `signtool.exe` |
| `Microsoft.Windows.SDK.CPP.arm64` | `10.0.26100.1` | ARM64 Windows SDK 库 |
| `Microsoft.Windows.SDK.CPP.x64` | `10.0.26100.1` | x64 Windows SDK 库 |
| `Microsoft.Windows.WDK.ARM64` | `10.0.26100.6584` | ARM64 WDK 内核头、MSBuild 工具集与 `inf2cat.exe` |
| `Microsoft.Windows.WDK.x64` | `10.0.26100.6584` | x64 主机版 `infverif.exe`；D3D10/11 用户态驱动与探针用到的 WDK 头 |
| `Microsoft.Windows.SDK.CPP` | `10.0.28000.2526` | 仅 `mesa\build.ps1 -D3d12` 用到，与 WDK 28000 配套的 `shared\d3dukmdt.h` 等头 |
| `Microsoft.Windows.WDK.ARM64` | `10.0.28000.2526` | 仅 `mesa\build.ps1 -D3d12` 用到的 WDK 28000 头 |

用 `nuget.exe` 安装到选定的包根目录 `<NuGet 包根>`：

```
nuget install Microsoft.Windows.SDK.CPP -Version 10.0.26100.1 -OutputDirectory <NuGet 包根>
nuget install Microsoft.Windows.SDK.CPP.arm64 -Version 10.0.26100.1 -OutputDirectory <NuGet 包根>
nuget install Microsoft.Windows.SDK.CPP.x64 -Version 10.0.26100.1 -OutputDirectory <NuGet 包根>
nuget install Microsoft.Windows.WDK.ARM64 -Version 10.0.26100.6584 -OutputDirectory <NuGet 包根>
nuget install Microsoft.Windows.WDK.x64 -Version 10.0.26100.6584 -OutputDirectory <NuGet 包根>
nuget install Microsoft.Windows.SDK.CPP -Version 10.0.28000.2526 -OutputDirectory <NuGet 包根>
nuget install Microsoft.Windows.WDK.ARM64 -Version 10.0.28000.2526 -OutputDirectory <NuGet 包根>
```

- 设环境变量 `RK3588GPU_NUGET_ROOT=<NuGet 包根>` 时，`tools\build.ps1`（含其调用的三个内核驱动 MSBuild 工程）、`mesa\build.ps1`、`mesa\x4-panfrost.ps1` 与 `tools\check-apivalidator.ps1` 从该目录查找上述包；不设时沿用仓库相邻目录 `..\if_re\packages\`。
- `idd\build.ps1`、`mesa\tests\build-tests.ps1`、`mesa\tests\d3d11probe\build-x86.ps1` 等其它脚本只读相邻目录 `..\if_re\packages\`，其中前三个在生成驱动包的步骤里运行。包放在别处时，在相邻目录建一个指向 NuGet 包根的目录连接：在仓库根先建目录 `..\if_re`，再运行 `New-Item -ItemType Junction -Path ..\if_re\packages -Target <NuGet 包根>`。直接对 `.vcxproj` 调用 MSBuild 时，也可以传入 `/p:R5tPkg=<NuGet 包根>/`。
- 若 `10.0.28000.2526` 属于预发布版本通道，按 nuget 源提示附加 `-Prerelease`。

### sccache 与 bindgen 的准备

- `sccache`（可选）：将 `sccache.exe` 安装到 `PATH`（或将环境变量 `RK_SCCACHE` 设为 `sccache.exe` 的完整路径）。缓存目录优先读环境变量 `SCCACHE_DIR`；不设时缺省使用 `%LOCALAPPDATA%\rk3588gpu\sccache`（若使用工作区自带的 `tools-ext\sccache` 且存在 `cache\sccache`，则沿用工作区目录）。未安装 `sccache` 时，`mesa\build.ps1` 打印一行 `INFO` 提示并直接调用编译器，不中断构建；设 `GPUWIN_SCCACHE=0` 可显式关闭。
- `bindgen`（仅 OpenCL 档）：安装 Rust 工具链与 `bindgen-cli`（`cargo install bindgen-cli`），确保 `rustc.exe` 与 `bindgen.exe` 位于 `%CARGO_HOME%\bin`（缺省 `%USERPROFILE%\.cargo\bin`）或 `PATH` 中。`mesa\cross\opencl-rust-arm64.txt`、`opencl-rust-x64.ini` 与 `opencl-rust-x86.txt` 的 `bindgen` 项均按 `PATH` 查找，`mesa\build-opencl.ps1` 启动时会自动将 `%CARGO_HOME%\bin`（或 `%USERPROFILE%\.cargo\bin`）前插进 `PATH`，不需要修改交叉文件。

## `infverif` 的模式

`tools\build.ps1` 与 `idd\build.ps1` 各有一份 `Get-InfVerifMode`（两份逐字相同，单测核对），按 INF 的文件名给参数与理由。

| INF | 参数 | 理由 |
|---|---|---|
| `rk3588gpu.inf`、`rk3588gpu-mcdm.inf`、`rk3588hdmirx.inf`、`rk3588hdmirxaud.inf`、`rk3588idd.inf`、`rk3588idd-ext.inf`、`rk3588usbc.inf`、`rk3588regpeek.inf` | `/w /v` | 通用驱动的要求：声明式与驱动包隔离 |
| `pl330dma.inf`、`rk3xi2c.inf` | `/v`（缺省要求） | 第三方社区驱动的 INF 把 `.sys` 装进 `DIRID 12`，`/w` 报 `ERROR(1322)` |

- 表外的名字抛异常并写出名字，新加的 INF 先加进表。
- 只按文件名匹配，给完整路径或扩展名大写都认。
- `tools\build-usbc.ps1` 与 `tools\build-regpeek.ps1` 各只有本项目的一份 INF，盖章之后直接运行 `infverif /w /v`。
- 判据：退出码 0；本项目的 INF（`/w /v` 一类）另要求 0 条 `WARNING`，有警告即停，失败行写 INF 名、模式、警告条数与日志路径。`infverif` 遇到警告仍以 0 退出，只看退出码查不出警告。社区驱动的 INF 的 `WARNING` 只计数。
- 每份 INF 核完，屏幕与生成驱动包的日志各一行 `infverif ok (<INF 名>, <模式>, <n> warning(s))`，例如 `infverif ok (rk3588gpu.inf, /w /v, 0 warning(s))`；`tools\build.ps1` 与 `idd\build.ps1` 同一格式。
- `build-info.txt` 的 `infverif` 一行按核对的次序逐份列出 `<INF 名> <模式> <n> warning(s)`，分号分隔，社区驱动的后面标 `(third-party)`；虚拟显示器的两份取自 `idd\build.ps1` 的两行结论。

## `tools\build.ps1` 的参数

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Version` | `<DDI 级别>.<两位年份>.<月日>.<时分>`，例如 `30.26.1215.1830` | 驱动版本，四段各不超过 65535 且无前导零。第一段由 `-DdiLevel` 得出（接口级别 30 是 WDDM 3.0），第二段是两位年份（跨年单调递增），后两段是月日与时分，前导零去掉（例如 `00:21` 写 `21`）。显式给出 `-Version` 时第二段允许任意合法数值（含 `0`，兼容旧格式） |
| `-SkipSsdt` | 不跳过 | 不编测试 ACPI 表。不给时也只在输入变化时重新生成，见[ACPI 表只在输入变化时生成](design.md#acpi-表只在输入变化时生成) |
| `-SkipTest` | 不跳过 | 不运行主机自测 |
| `-FullTest` | 不给 | 主机自测运行整套 `test\run.ps1`；不给时运行 `test\run-changed.ps1 -Skip tool,check`，只运行相对 `main` 的改动选中的编译检查与主机自测（工作树里没有 `test\run-changed.ps1` 时直接运行整套 `test\run.ps1`） |
| `-TestSincePass` | 不给 | `test\run-changed.ps1` 以上一次自测通过的提交为起点选测，不以 `main` 为起点，见[主机自测的起点](#主机自测的起点)。与 `-FullTest` 或 `-SkipTest` 同给时不起作用 |
| `-VulkanPkg` | `mesa\out` 下名字形如 `yyyyMMdd-HHmmss` 的最新目录 | mesa 包目录，必须有 `SHA256SUMS` 与整套多架构 ICD 件（`mesa\package.ps1 -WithGl -WithX64 -WithX86` 出的包），缺一件就停 |
| `-NoVulkan` | 不给 | 已不支持，给了即停 |
| `-VulkanPdb` | 不给 | 连 `vulkan_panfrost.pdb`（约 31 MB）一起拷进 `vulkan\`，包随之变大；不给时 `vulkan\` 里没有它 |
| `-UmdDll` | `mesa\out` 下最新 `*-x4umd\arm64\rk3588gpu_umd.dll` | ARM64 UMD。可给文件、目录或 `*-x4umd` 目录 |
| `-UmdX64Dll` | 最新 `*-x4umd\x64\rk3588gpu_umd_x64.dll` | x64 UMD |
| `-UmdX86Dll` | 最新 `*-x4umd\x86\rk3588gpu_umd_x86.dll` | 32 位 UMD，导出名要与 ARM64 版逐条相同 |
| `-WithD3d12` | 开关（已不再需要） | 驱动包总是带 D3D12 用户态驱动的四件文件；D3D12 四行与两个第 4 项在仓库的 `driver\rk3588gpu.inf` 里。探针 `d3d12probe.exe`、`d3d12probe-agility.exe` 与 Agility SDK 运行时 `D3D12\D3D12Core.dll` 总是进包（见下文"包里的清单"的 `agility` 一行）。参数见[构建与装载的参考](../../../d3d12/loading/build-load/reference.md#打包) |
| `-D3d12Dll` | `mesa\out` 下最新 `*-d3d12\arm64\rk3588gpu_umd12.dll` | D3D12 的 ARM64 实体 |
| `-D3d12X64Dll` | 同上，取 `x64\` | D3D12 的 x64 实体 |
| `-D3d12X86Dll` | 同上，取 `x86\` | D3D12 的 x86 实体，注册为 `UserModeDriverNameWow` 的第 4 项，32 位进程直接装载 |
| `-NoIdd` | 不给 | 缺省编虚拟显示器驱动并把整包放进 `idd\`；给 `-NoIdd` 才不带 |
| `-ApiValidate` | 不给 | 生成驱动包之后用 `tools\check-apivalidator.ps1` 对包内全部用户态 DLL 运行 ApiValidator：按 PE 头的机器类型分架构各调用一次，按例外表判定，失败即停。日志写包目录的 `logs\`，末行 `APIVALIDATOR PASS` 或 `APIVALIDATOR FAIL`，`build-info.txt` 增加一行 `apivalidator`。整包 21 份 DLL 一次约 5～12 分钟 |
| `-DdiLevel` | `30`（包档位表 `base` 档的级别） | 接口级别，27、29、30、31、32 五档（2.8 不提供）。透传成 `/p:RkgDdiLevel`，决定驱动声明的 WDDM 版本与初始化表布局；其它值在脚本开头就停。缺省值与 `$PackageVariants` 的 `base` 档取自同一个变量，见[包档位](#包档位接口级别的变体) |
| `-OpenClPkg` | `mesa\out` 下最新的 `*-clpkg` | OpenCL 包目录，缺件或没有 `SHA256SUMS` 就停 |
| `-Pl330Dir` | 不给 | 补丁版 `pl330dma` 随包：给从维护者 fork 的 `rock5t` 分支构建后的 `build\ARM64\Release\Output\pl330dma` 目录（`.sys`、`.inf`，缺一件或找不到 `LICENSE.txt` 就停），打包进 `pl330dma\` 并按本包版本重新盖章、重新签名；不给时不打包，日志写一行说明，不算失败 |
| `-RkI2cDir` | 不给 | 补丁版 `rk3xi2c` 的输出目录：从维护者 fork 的 `rock5t` 分支构建后的 `build\ARM64\Release\Output\rk3xi2c`。目录须含 `.sys` 与 `.inf`。许可证优先取输出目录，其次取同一源码树的 `drivers\i2c\rk3xi2c\LICENSE.txt`。缺件时停止并报告缺失文件 |
| `-Clean` | 不给 | 全量构建：两个驱动变体、采集驱动与输入音频驱动用 `/t:Rebuild`，ACPI 表重新生成，并把 `-Clean` 传给 `idd\build.ps1`。不给时用 `/t:Build` 增量编译 |
| `-Profile` | `release` | 档位。`release` 包含档位表的全部部分，是完整的驱动包；`dev` 缺省不含档位表的任何部分，`-PkgInclude` 点名时才包含。各部分与改写见下文"档位" |
| `-PkgInclude` | 空 | `dev` 档另外包含的部分，逗号分隔。写部分名（`opencl`、`linux`、`mcdm`），或写组件名：组件是某部分的带入组件时，包含该部分。名字既不是部分名也不是组件名时，脚本在构建之前停止并列出可用的名字。`release` 档只核对名字 |
| `-ListParts` | 不给 | 只打印按 `-Profile` 与 `-PkgInclude` 包含的部分名，每行一个，退出码 0。不构建、不建目录、不写文件 |
| `-TablesJson` | 不给 | 只打印组件表与两张档位表的 JSON（一行），退出码 0。组件一项写名字、按改动选组件用的路径、计入内容标识的源码路径与选项、标志文件；部分一项写带入组件、按 `-Profile` 与 `-PkgInclude` 是否包含；`variants` 一项写包档位表每个档位的 `name`、`ddi_level` 与 `what`，见[包档位](#包档位接口级别的变体)。不构建、不写文件 |
| `-ComponentTableOnly` | 不给 | 只打印组件表：读 `-ComponentPackage` 指定的已生成的驱动包，按本工作树的 `HEAD` 与工作区计算每个组件的内容标识，打印与 `build-info.txt` 相同的 `component` 行，再打印同样的 `commit` 行（见[包的提交](#包的提交)），末行 `COMPONENTS: <n> component(s) ...`，退出码 0。不构建、不写文件。包含社区驱动的包另给 `-Pl330Dir`、`-RkI2cDir`，否则这两个组件的标识为 `unknown` |
| `-ComponentPackage` | 无 | `-ComponentTableOnly` 读取的包目录 |
| `-ComponentRef` | 不给：取 `HEAD` 与工作区 | `-ComponentTableOnly` 的源码路径改取该提交（分支名或提交号）的对象哈希，不读工作区。用于按生成旧包时的提交重算组件行，再与旧包 `build-info.txt` 里的组件行逐行比较。不与 `-ComponentTableOnly` 同给时停止 |
| `-Probes` | 空 | 探针名单：逗号分隔的 `mesa\tests\build-tests.ps1` 程序名。名单里的每个程序从 `mesa\tests\out\arm64\` 放进包根、从 `mesa\tests\out\x64\` 放进 `probe-x64\`，即板上 `{probe}` 在各架构指向的目录；文件取 `<程序>.exe`，没有时取 `<程序>.dll`，过 PE 架构检查。本脚本固定放好的同名文件（`d3d12probe.exe` 等）不重复复制。某个程序在某架构没有产物时停止，原因写程序、名单、架构与目录 |
| `-ProbesX86` | 空 | x86 的探针名单：从 `mesa\tests\out\x86\` 放进 `probe-x86\`，其余同 `-Probes` |
| `-Release` | 不给 | 生成发布版驱动包（要求 `-Profile release`）：包里不放只给开发用的件（`build-ssdt.log`、`probe-x86\d3d11probe-build-info.txt`），并把 `build-info.txt`（含 `vulkan\build-info.txt` 与 `idd\build-info.txt`）与包内 `logs\`（`-ApiValidate` 的日志）里的本机绝对路径改写成相对仓库的路径，同步更新子目录 `SHA256SUMS`。包里的 PE 只嵌 PDB 文件名：三个驱动与 IDD 的 `.vcxproj`、`mft\build-mft.ps1`、`mesa\tests\build-tests.ps1`、`mesa\tests\d3d11probe\build-x86.ps1` 与 `tools\d12apps\build-d12-samples.ps1` 链接时都加 `/PDBALTPATH:%_PDB%`（两档相同，WinDbg 按符号路径与 PDB 的 GUID 找符号）。出包的最后一步是隐私扫描：对包目录运行 `tools\release\privacy-scan.py`，报告写 `logs\build\<时间>\privacy-scan.txt`；`RESULT: PASS` 时结果行作为 `privacy-scan` 一行追加到 `build-info.txt` 并重写 `SHA256SUMS`，有阻断项、脚本出错或没有结果行时在包根写 `NOT-RELEASABLE.txt` 并失败退出；工作树里没有该脚本（公开仓库不导出 `tools\release\`）时打印一行跳过说明，不算失败。mesa 的来源写公开提交：`vulkan\build-info.txt` 的 `[source]` 段不列 mesa 开发分支的提交标题、补丁文件名与本机源码树和分支名，改写 `mesa\mesa-source.txt` 的 `url`、`branch`、`commit`、`tree` 与"由 `mesa\fetch-mesa.ps1` 取得对应源码"一行，包根 `build-info.txt` 的 `mesa HEAD` 一行换成同样内容的 `mesa source` 一行。改写前核对：包里各 mesa 组件构建时记下的提交（产物旁 `source.txt` 与 mesa 包 `build-info.txt` 的 `git` 一行）都读得到；开发仓库（有 `tools\release\mesa-sync.py`）还要求它们相同、构建时没有未提交的已跟踪改动，且等于清单的 `commit`（源码树就是 `fetch-mesa` 拉的公开树），或等于 mesa 仓库（`mesa\src\<dir>`）的 `refs/rk3588/public-synced` 并且公开分支的头等于清单的 `commit`；公开仓库只要求等于清单的 `commit` 或是它的后代（是后代时另写一行本地提交）。不满足时在包根写 `NOT-RELEASABLE.txt`（原因与补救命令 `python -I tools/release/mesa-sync.py --mesa mesa/src/<dir> --source mesa/mesa-source.txt`，之后按路径提交清单）并失败退出。不给时包的内容与行为不变 |

- 级别与版本值的对照见[接口版本升级与特性接口](../../../kmd/lifecycle/ddi-upgrade/reference.md)。
- `-DdiLevel` 五档各出一包是上板二分的手段：同一组输入按 27、29、30、31、32 各运行一次，看哪一级引入问题。
- 包版本号的约束：四段各不超过 65535、不带前导零，第一段等于 `-DdiLevel`；缺省第二段为两位年份、后两段为月日与时分，跨年单调递增。显式给 `-Version` 时允许第二段为任意合法数值（兼容早期第二段为 `0` 的包）；第一段与 `-DdiLevel` 不一致、段数不对、超限或带前导零时脚本在开头即停止。
- wddm、mcdm、hdmirx、hdmirxaud 的 INF 与 `.rc`、虚拟显示器驱动及转发层 DLL 取同一个版本号。版本资源的规则见[包内文件的版本资源](design.md#为什么包内文件的版本资源等于-driverver)。
- 包含补丁版 `pl330dma` 或 `rk3xi2c` 时，其 INF 的 `DriverVer` 也按本包版本盖章。
- 三份 UMD 都要过 PE 架构检查，不符就停。两份 `source.txt` 的提交不同只警告，不停。
- D3D12 的三份实体同样过 PE 架构检查（ARM64、x64、x86），导出与 ARM64 实体逐条相同；找不到产物或 x86 实体的导出与 ARM64 不同就停，`source.txt` 的提交不同只警告。

### 档位

档位表（`tools\build.ps1` 的 `$ProfileParts`）列出三个可以不进包的部分。`release` 档包含全部部分；`dev` 档缺省都不包含，`-PkgInclude` 写出部分名或它的带入组件时才包含。

| 部分 | 带入组件 | 不包含时包里缺少的内容 |
|---|---|---|
| `opencl` | `umd-cl` | `wddm\` 的 `RusticlOpenCL.dll` 与三份实体，包根的 `opencl\`。脚本不定位 OpenCL 包，给了 `-OpenClPkg` 也不使用 |
| `linux` | 无 | `wddm\` 里 Linux 来宾的 ICD 与 GL 载荷，包根的 `vkcompute-linux` |
| `mcdm` | 无 | `mcdm\` 变体：不编译、不打包 |

- 不包含 `opencl` 或 `linux` 时，盖章之后改写 `wddm\rk3588gpu.inf`：每个不进包的文件在 `[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 各去掉一行。某个文件名在两处不是各恰好一行时停止，不留半改写的 INF。
- 不包含 `opencl` 时，另去掉 `OpenCLDriverName`、`OpenCLDriverNameWow` 两个 `AddReg` 行，在 `[Gpu_Device.NT]` 一节末尾加 `DelReg = OpenCl_Device_DelReg`，并在文件末尾追加 `[OpenCl_Device_DelReg]` 一节，删除这两个值。
- 删除这两个值的原因：覆盖安装保留旧包写下的 `AddReg` 值。当旧包含 OpenCL 时，留下的值指向旧包驱动库目录里的 `RusticlOpenCL.dll`。因此，不含 OpenCL 的包在 `[OpenCl_Device_DelReg]` 删除它们。
- 改写后的日志行：`wddm inf (-Profile dev): dropped <文件…> from [SourceDisksFiles] and [Gpu_CopyFiles]`；不包含 `opencl` 时行末另有 `; OpenCLDriverName and OpenCLDriverNameWow replaced by [OpenCl_Device_DelReg]`。
- 不包含 `opencl` 时，包里出现这四件或 `opencl\` 即停止。
- `dev` 档的 `vulkan\vulkan_panfrost.dll` 与 `vulkan\libgallium_wgl.dll` 建成 `wddm\` 里 `vulkan_panfrost_arm64.dll`、`libgallium_wgl_arm64.dll` 的 NTFS 硬链接，不另存一份。链接前逐件核对 `wddm\` 那份与 mesa 包里源件的 SHA256，不同时停止。因此，两个档位的 `vulkan\` 文件内容相同。
- `build-info.txt` 的 `profile` 一行写档位、包含的部分与原因、缺少的内容：`profile <档位>  parts <部分,…|none>; why: <部分> = <原因>, …; left out: <部分> = <缺少的内容>; …`。原因取 `release`、`-PkgInclude <部分>` 或 `component <组件,…>`。`dev` 档行末另写 `vulkan\` 两件是硬链接。
- 不包含 `opencl` 时，`build-info.txt` 的 `opencl` 一行写 `not in the package (-Profile <档位> without the opencl part; ...)`。

### 组件行

`build-info.txt` 在 `version` 一行之后有 16 行组件行，格式为 `component <名> <内容标识> <说明>`。常驻安装脚本 `install-resident.ps1` 按 `^component\s+(\S+)\s+(\S+)` 读取，判断哪些组件无需再装。

- 内容标识：组件的输入写成规范行，排序后取 SHA256 的前 16 位小写十六进制。输入有四类：源码路径在 `HEAD` 的 git 对象哈希；包里属于该组件的文件的 SHA256；影响该组件的构建选项；社区驱动产物目录里原件的 SHA256。
- 每包的版本号都不同，版本号相同不能说明内容相同。因此，`.inf`、`.cat` 与文件版本等于包版本的 PE 不计入标识，它们的内容由源码路径与选项决定。
- 标识的特殊取值：`not-in-package`，包里没有该组件的标志文件；`dirty`，源码路径有未提交的改动或未跟踪的文件；`unknown`，输入无法读出，例如社区驱动没给产物目录。
- 工具链（MSVC、WDK）的版本不计入标识。换工具链后的第一个包用 `install-resident.ps1 -Force` 全装。

| 组件 | 内容 | 标志文件 |
|---|---|---|
| `kmd` | GPU 内核驱动，以及 `wddm\`、`vulkan\` 的全部文件（`vulkan\` 的测试程序与符号文件除外）；选项 `DdiLevel`、`WithD3d12`、`WithHmft`、`WithMjpegMft`（最后一项是包的内容标识：MJPEG 解码 MFT 随每个包，恒为 1） | `wddm\rk3588gpu.inf` |
| `acpi` | 测试 ACPI 表 | `ACPITABL.DAT` |
| `vmon` | 虚拟显示器驱动（`idd\`） | `idd\idd\rk3588idd.inf` |
| `hdmirx` | 采集驱动 | `hdmirx\rk3588hdmirx.inf` |
| `hdmirxaud` | 输入音频驱动 | `hdmirxaud\rk3588hdmirxaud.inf` |
| `pl330dma` | 补丁版 DMA 驱动，取 `-Pl330Dir` 里的原件 | `pl330dma\pl330dma.inf` |
| `rk3xi2c` | 补丁版 I2C 驱动，取 `-RkI2cDir` 里的原件 | `rk3xi2c\rk3xi2c.inf` |
| `umd-d3d` | D3D10/11 用户态驱动：垫片、三份实体与拒绝名单 | `wddm\rk3588gpu_umd.dll` |
| `umd-d3d12` | D3D12 用户态驱动：垫片与三份实体 | `wddm\rk3588gpu_umd12.dll` |
| `umd-vk-gl` | Vulkan 与 OpenGL：`wddm\` 的多架构组与清单、Linux 来宾的载荷、`vulkan\` 的文件（测试程序与符号文件除外） | `wddm\vulkan_panfrost.dll` |
| `umd-cl` | OpenCL：`wddm\` 的垫片与三份实体、`opencl\` 的三个 `clprobe` | `wddm\RusticlOpenCL.dll` |
| `hmft` | 硬件编码 MFT | `wddm\rk3588gpu_hmft_h264.dll` |
| `mjmft` | MJPEG 解码 MFT | `wddm\rk3588gpu_mjpgdec.dll` |
| `usbc` | USB-C 驱动，另行生成驱动包 | `usbc\rk3588usbc.inf` |
| `regpeek` | 寄存器读取驱动，另行生成驱动包 | `regpeek\rk3588regpeek.inf` |
| `probes` | 包里全部 `.exe` | `kmtprobe-arm64.exe` |

- 前 7 行的名字与输入保持不变：板上已装的旧包按它们比较。
- 后 9 行是细分组件，供按组件同步与按改动选编。细分组件的文件同样计入 `kmd` 一行，因为 `wddm\` 的全部文件由同一份 INF 安装。
- 本脚本现编并盖上包版本的文件（垫片、MJPEG 解码 MFT 的实体）不计文件哈希，由源码路径代表。因此，细分组件的源码路径写全这些文件的源码，并包含 `tools/build.ps1` 与 `driver/rk3588gpu.inf`（`usbc`、`regpeek` 除外）。
- 档位改变包里的文件组成与盖章的 INF。因此，除 `usbc`、`regpeek` 外，细分组件另计入选项 `Profile=<档位>:<部分,…|none>`，值与 `profile` 一行相同。`-ComponentTableOnly` 从包里的 `profile` 一行读回该值；没有这一行的包早于档位，按 `release` 档全部部分计。

### 包档位（接口级别的变体）

包档位表 `$PackageVariants` 列出可以出的两种包。同一次出包的用户态产物与各组件相同，两档只差 GPU 内核驱动的接口级别（`-DdiLevel`），因此版本号的第一段就是级别，板上按 `package.version` 的第一段认出装的是哪一档。

| 档位 | 接口级别 | 包 |
|---|---|---|
| `base` | `30` | 缺省档，版本 `30.*` |
| `wddm32` | `32` | 变体档，版本 `32.*`，只在需要接口级别 3.2 时使用 |

- `base` 的级别与 `-DdiLevel` 的缺省值是同一个变量（`$DdiLevelDefault`），不各写一处；档位名只由小写字母与数字组成。
- 档位名写错或级别不在五档里时，脚本在开头停止并列出写错的那一项。
- `-Profile` 与包档位是两件事：`-Profile` 的 `release`、`dev` 选包里带哪些部分，包档位选接口级别。

### 包的提交

`build-info.txt` 在 16 行组件行之后另记两棵树的提交，用于判断开发板上的读数是否出自当前代码：

- `commit gpu-win <40 位小写十六进制>` 一行；本仓库的工作区有未提交的改动或未跟踪的文件时行末另写 ` dirty`（`driver\gpuversion.h` 不计，旧版脚本出包时改写它）。
- 每个不同的 mesa 头一行 `commit mesa <40 位> <架构,…>`，架构按 `arm64`、`x64`、`x86` 的次序、逗号分隔。头取各架构用户态产物旁 `source.txt` 的 `head`：各架构编自不同提交时头不同，各写一行。某一架构旁没有 `source.txt` 时它不出现在任何一行，出包日志写一行 `NOTE commit mesa not recorded for <架构>: <原因>`。
- `commit mesa` 一行只取 D3D10/11 用户态驱动旁的 `source.txt`。同一包里各用户态组件可以编自不同的 mesa 提交：各组件分别编译、`mesa\out` 里留着更早的产物时，它们的头不同。因此另按组件各写 `commit mesa-of <组件> <40 位> <架构,…>`，组件内头相同的架构并成一行，有未提交的改动时行末写 ` dirty`：
  - `umd-d3d`、`umd-d3d12`、`hmft`（带 `-WithHmft` 时）取三个架构实体旁的 `source.txt`；
  - `umd-vk-gl` 取 ICD 包 `build-info.txt` 的 `git` 一行（`HEAD <40 位>`，`工作区干净` 以外记 `dirty`）。这个包只记出包时的一个头，三个架构同记；
  - `umd-cl`（档位带 `opencl` 时）取 OpenCL 包 `build-info.txt` 里各架构的 `[source.txt <架构>]` 一节。
  - 包里不带的组件不写。某一组件的某一架构读不到头时不进任何一行，出包日志写 `NOTE commit mesa-of <组件> not recorded for <架构>: <原因>`。
- 这些行不进组件的内容标识；`install-resident.ps1` 按 `^component` 读组件表，不受它们影响。
- `-ComponentTableOnly` 打印同样的行：本仓库取 `-ComponentRef` 或 `HEAD`，mesa 抄 `-ComponentPackage` 的包里已有的 `commit mesa` 与 `commit mesa-of` 行（旧包没有这些行时只打印 `commit gpu-win`）。给 `-ComponentRef` 时源码取自那个提交、不读工作区，因此不写 `dirty`。

## 只编内核驱动

`tools\build.ps1` 没有只编内核驱动的选项：它缺省运行主机自测（`-SkipTest` 跳过）、编两个变体并组包。只检查内核驱动能否编译时，用 64 位 MSBuild 直接编工程：

```
MSBuild.exe driver\rk3588gpu.vcxproj /t:Build /p:Configuration=Release /p:Platform=ARM64 /p:SignMode=Off /p:SpectreMitigation=false /p:RkgMcdm=0
```

结果：生成未签名的 `rk3588gpu.sys`，在 `driver\build\ARM64\Release\`；`/p:RkgMcdm=1` 时在 `driver\build\ARM64\Release-Mcdm\`。

- `/t:Build` 只重编改过的源文件；要全量重编时换成 `/t:Rebuild`。
- 接口级别用 `/p:RkgDdiLevel` 选，取值与缺省同 `-DdiLevel`；不给时工程按 30 编。
- 这条命令不盖章、不签名、不组包，产物不能装。

## `mesa\build.ps1` 的参数

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Arch` | `x64` | 目标架构。`x64` 产物只用于电脑上验证与运行单元测试 |
| `-Gl` | 不给 | 编 OpenGL 库，构建目录 `build\gl-<架构>` |
| `-D3d10umd` | 不给 | 编软件版 D3D 用户态驱动，产物进 `mesa\out\<时间戳>-d3d10umd\<架构>\`，不进驱动包 |
| `-D3d12` | 不给 | 编 D3D12 用户态驱动：meson 参数与主档相同，另加 `-Dpanfrost-d3d12=true`，并把 WDK 与 SDK `10.0.28000.2526` 的头前插进 `INCLUDE`。构建目录 `build\d3d12-<架构>`，产物进 `mesa\out\<时间戳>-d3d12\<架构>\`（`rk3588gpu_umd12.dll`，有 `.pdb` 时一并），另写 `source.txt`。与 `-Gl`、`-D3d10umd`、`-Hmft` 不能同给 |
| `-Clean` | 不给 | `meson setup --wipe`，只清构建目录里 meson 生成的东西，之后全量编译。不给时增量：构建目录已配置就不再配置，只重编改过的源文件 |
| `-Test` | 不给 | 编完运行 `meson test`，只支持 `-Arch x64` |
| `-NoTests` | 不给 | 生成驱动包的构建用：`-Dbuild-tests=false`，不编 mesa 单测程序（`nir_tests` 等），驱动产物不变。已配置的目录存的值不同时，脚本运行一次 `meson configure` 只改这一项，不要求 `-Clean`；之后不给本开关的构建改回 `true`。不能与 `-Test` 同给。`mesa\build-opencl.ps1` 有同名开关 |
| `-Release` | 不给 | 生成驱动包档的用户态驱动：`--buildtype=release` 与 `-Db_ndebug=true`，NDEBUG 同时关掉 assert 与 NIR 每个 pass 之后的校验。`dev` 档不给，保持 `--buildtype=debugoptimized`。已配置的目录存的 `buildtype`/`b_ndebug` 不同时，脚本运行一次 `meson configure` 只改这两项，不要求 `-Clean`（整目录会因编译命令行变化重编）。`-Hmft` 档本来就是 release + `b_ndebug=true`。`mesa\build-opencl.ps1` 与 `mesa\x4-panfrost.ps1` 有同名开关 |
| `-Suites` | 空（全部） | 只运行这些 suite，逗号分隔 |
| `-Target` | 空（全部） | 只编这些目标，空格分隔，传给 `meson compile` |
| `-Src` | `mesa\src\mesa-26.0.8` | 源码树。分支在独立工作树里做时指向那个工作树 |
| `-Hmft` | 不给 | 用 MSVC 编上游 Media Foundation 编码 MFT `msh264enchmft.dll`、`msh265enchmft.dll`，仅支持 `-Arch arm64` 与 `x64`，产物进 `mesa\out\<时间戳>-hmft\<架构>\`，由 `tools\build.ps1 -WithHmft` 打包。构建档与理由见 [硬件 MFT 的设计](../../../video/encode/hmft/design.md) |
| `-BuildDir` | `build\<架构>`；`-Gl` 档 `build\gl-<架构>`；`-D3d10umd` 档 `build\d3d10umd-<架构>`；`-Hmft` 档 `build\hmft-<架构>` | 构建目录，与源码树绑定 |
| `-DriverDir` | 不给 | 共享契约头 `rk3588gpu_wddm.h`、`rk3588gpu_uapi.h` 所在的 `driver\` 目录，传给 mesa 的选项 `rk3588gpu-driver-dir`；用于按另一棵工作树（例如未并入 `main` 的分支）的内核头编译。不给时不传：新建的构建目录取 mesa 的缺省（源码树往上三级的 `driver\`，即 `mesa\src\<名字>` 所在仓库的 `driver\`），已配置的目录沿用存的值。已配置的目录存的值与本次不同时，脚本运行一次 `meson configure`，只改这一项（`meson setup --reconfigure` 先按构建目录里存的选项表核命令行的 `-D`，不认没存过的选项） |

- 交叉与本地构建配置在 `mesa\cross\`：`aarch64-clangcl.txt`（ARM64 交叉）、`i686-clangcl.txt`（32 位 x86 交叉）、`win-x64-clangcl.ini`（x64 本地）、`build-x64-clangcl.txt`（交叉构建时构建机的配置）、`opencl-rust-arm64.txt`、`opencl-rust-x64.ini`、`opencl-rust-x86.txt`（OpenCL 档三个架构的叠加配置文件；工具链根的取法见"环境前提"的"目录约定"）、`aarch64-msvc.txt`、`win-x64-msvc.ini`、`build-x64-msvc.txt`（`-Hmft` 档用 MSVC 的 ARM64 交叉、x64 本地与交叉构建时构建机的配置）。`aarch64-clangcl-fpoff.txt`、`aarch64-clangcl-zfill.txt` 只用于排查单元测试差异，不用于生成驱动包。
- 编译缓存：`mesa\build.ps1` 支持 sccache 编译缓存，开启后打印 `sccache: on (<路径>, dir <目录>)`；未安装或设 `GPUWIN_SCCACHE=0` 时不经缓存直接构建。

  | 环境变量 | 读取的脚本 | `sccache.exe` 的来源 | 缓存上限 |
  |---|---|---|---|
  | `RK_SCCACHE=<sccache.exe 的完整路径>` | `mesa\build.ps1`、`mesa\build-opencl.ps1` | 变量的值，文件不在时停止 | 50 GB |
  | 未设 `RK_SCCACHE` 且 `GPUWIN_SCCACHE` 不为 `0` | `mesa\build.ps1`、`mesa\build-opencl.ps1` | 先查工作区 `tools-ext\sccache\0.20.1\`，再按 `PATH` 查找 `sccache`；都找不到时不经 sccache 构建，`mesa\build.ps1` 另打印一行 `INFO` | 50 GB |
  | `GPUWIN_SCCACHE=1` | 主机单测的编译 `test\hostcl.ps1` | 工作区 `tools-ext\sccache\0.20.1\` 下查找；找不到时打印一行 `INFO`，不经 sccache 构建 | 20 GB |

- 缓存目录优先读环境变量 `SCCACHE_DIR`；`mesa\build.ps1` 与 `mesa\build-opencl.ps1` 在未设 `SCCACHE_DIR` 时缺省用 `%LOCALAPPDATA%\rk3588gpu\sccache`（使用工作区自带 `tools-ext\sccache` 且工作区 `cache\sccache` 已存在时沿用工作区目录）。
- 缓存上限由 sccache 服务进程启动时读到的 `SCCACHE_CACHE_SIZE` 决定，此后的编译沿用这个服务进程。因此，先启动服务进程的一方决定上限：先运行设 `RK_SCCACHE` 的构建时为 50 GB，先运行设 `GPUWIN_SCCACHE=1` 的构建或主机单测时为 20 GB。
- `mesa\build.ps1` 与 `mesa\build-opencl.ps1` 的接入方式：脚本把本次用到的机器文件复制到构建目录的 `meson-private\sccache-<原名>.ini`，在 `[binaries]` 的 `c`、`cpp` 两项的命令最前插入 `sccache.exe` 的完整路径，`mesa\cross\` 下的文件不改。不用 meson 的 `'sccache'` 名字写法：meson 1.12 识别出 clang-cl 后不接入编译器缓存。meson 只在第一次配置时登记编译器命令，已配置的目录在开与不开之间切换要加 `-Clean`。meson 对 clang-cl 与 cl 给 `/Z7`（调试信息写进 `.obj`），sccache 能缓存，不改调试信息格式。OpenCL 档的 rustc 不经 sccache。
- 构建不需要 LLVM 运行库。libpan 与 libpoly 使用 `pregen/` 中的预生成产物。
- 更换 mesa 版本，或修改 `src/panfrost/libpan/`、`src/poly/` 下的 CL 源码时，必须重新生成 `pregen/`。方法见 `mesa/pregen/regen.sh` 的文件头，需要相邻项目 `rock5t-accel` 的 Docker 镜像 `rock5t-accel-build`。

## `mesa\package.ps1` 的参数

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-WithGl` | 不给 | 把 OpenGL 库加入包 |
| `-WithX64` | 不给 | 加入 x64 Vulkan 实体；与 `-WithGl` 同用时加入 x64 OpenGL 实体。两个注册文件名改为 ARM64X 垫片 |
| `-WithX86` | 不给 | 加入 x86 Vulkan 实体（改名 `vulkan_panfrost_x86.dll`）与 i686 ICD 清单；与 `-WithGl` 同用时加入 `libgallium_wgl_x86.dll`。x86 `opengl32.dll` 只核对，不进包 |
| `-Stamp` | 当前时间 | 包目录名 |
| `-OutRoot` | `mesa\out` | 包的父目录 |
| `-Src` | `mesa\src\mesa-26.0.8` | 源码树，写入 `build-info.txt` 并读取提交信息 |
| `-BuildDir`、`-GlBuildDir`、`-X64BuildDir`、`-X64GlBuildDir`、`-X86BuildDir`、`-X86GlBuildDir` | `mesa\build\arm64`、`mesa\build\gl-arm64`、`mesa\build\x64`、`mesa\build\gl-x64`、`mesa\build\x86`、`mesa\build\gl-x86` | 各架构的构建目录 |

- ARM64 与 x64 的 `vulkan_panfrost.dll` 分别必须是 AA64、8664，恰好 3 个 `vk_icd*` 导出，只依赖系统 DLL。
- OpenGL 库按架构核对 machine 与依赖。依赖只能是系统 DLL、`vulkan-1.dll` 或包内 GL DLL。
- `-WithX64` 调 `umdfwd\build-umdfwd.ps1` 生成两个 ARM64X 垫片。脚本核对两个视图的导出目标，并在电脑上演练 x64 加载。
- `-WithX86` 核对 x86 实体是 14C、Vulkan 恰好 3 个 `vk_icd*` 导出、依赖同上。
- 包里的 aarch64 清单 `library_path` 写开发板路径 `C:\rock5t\gpu\vulkan\vulkan_panfrost.dll`；i686 清单写 `vulkan_panfrost_x86.dll`。
- `build-info.txt` 记录源码提交、各架构的构建目录与 meson 选项、补丁列表、工具链版本和垫片哈希。

## `mesa\x4-panfrost.ps1` 的参数

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Src` | `mesa\src\mesa-x4` | 源码树。生成驱动包要用 `gpu-win` 分支的树 |
| `-BuildDir` | `build\x4-panfrost-arm64`；带 `-D3d10umd` 时 `build\x4-d3d10-<架构>` | 构建目录，与源码树绑定 |
| `-Clean` | 不给 | 清空并重新配置构建目录，目录里的日志一并删除 |
| `-ConfigureOnly` | 不给 | 只配置，不编 |
| `-D3d10umd` | 不给 | 编 D3D 用户态驱动。不给时只做试编与报错归类 |
| `-Arch` | `arm64` | `x64`、`x86` 只能与 `-D3d10umd` 一起给 |
| `-DriverDir` | 不给 | 共享契约头 `rk3588gpu_wddm.h`、`rk3588gpu_uapi.h` 所在的 `driver\` 目录，传给 mesa 的选项 `rk3588gpu-driver-dir`；用于按另一棵工作树（例如未并入 `main` 的分支）的内核头编译。不给时不传：新建的构建目录取 mesa 的缺省（源码树往上三级的 `driver\`，即 `mesa\src\<名字>` 所在仓库的 `driver\`），已配置的目录沿用存的值。已配置的目录存的值与本次不同时，脚本运行一次 `meson configure`，只改这一项 |

- 退出码等于 ninja 的退出码。
- 完整编译输出保存在 `<构建目录>\x4-build.log`；编译结束后脚本输出报错分类统计与 `FAILED 行：共 N`，构建成功时 N 为 0。
- x64 版的交叉配置文件由脚本生成，位于 `<构建目录>.x86_64-cross.txt`；x86 版位于 `<构建目录>.i686-cross.txt`。
- 不带 `-D3d10umd` 时不出 UMD，产物只有构建目录与报错统计。

## `mesa\tests\build-tests.ps1` 的参数

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Arch` | `arm64` | 目标架构。`x64` 生成在电脑上运行的版本 |
| `-Validate` | 不给 | 只与 `-Arch x64` 一起用；构建后用 Vulkan 校验层运行 `vkmini`、`vkcompute`、`vkgfx`、`vkgeom` |
| `-Src` | `mesa\src\mesa-26.0.8` | 源码树；独立工作树时指过去 |
| `-Only` | 空（本架构的全部程序） | 只处理列出的程序，逗号分隔，例如 `-Only d3d9probe,fl11probe`。程序名一般是 `mesa\tests\` 下的目录名（`d3d12probe-agility` 与 `d3d12probe` 同一目录、同一源文件，编译时多一个宏 `D12P_AGILITY=620`，编完核对恰好导出 `D3D12SDKVersion` 与 `D3D12SDKPath`），须在本架构的程序表里；名字不对时退出码为 1，并列出可用的名字 |
| `-Clean` | 不给 | 不比较时间，选中的程序全部重编 |

- 缺省增量：`<程序>.exe`（DLL 程序为 `<程序>.dll`）比下列文件都新时不重编，打印 `== <程序> (<架构>) up to date`，仍核对架构与依赖：
  - 程序目录里的 `.c`、`.cpp`、`.h` 与 `.def`；
  - 程序表 `InputDirs` 所列目录里的同类文件；
  - 程序表 `ExtraSources` 所列的源文件。
- 程序表的 `InputDirs` 列出程序经 `#include`（含传递包含）读到的、程序目录以外的 `mesa\tests\` 目录，`common\` 除外。`ExtraIncludes` 里已有的 `mesa\tests\` 目录也写进 `InputDirs`。`InputDirs` 不进编译命令行，只用于判断是否重编。例如 `d3d12probe` 读 `vdecprobe\` 与 `vencprobe\` 的头，`mjpgprobe` 读 `vdecprobe\` 的头。新增一条读别的程序目录的 `#include` 时要把那个目录写进 `InputDirs`，否则改它不触发重编。
- 以下输入改了不会触发重编，这时给 `-Clean`：`common\` 的公共头、`driver\` 与 `mft\` 的头、`-Src` 的 Vulkan 头与寄存器库的头、WDK 头、脚本里的编译参数。
- 倒数第 2 行 `Built: <重编的程序>; up to date: <跳过的程序>`，末行 `BUILD-TESTS PASS arch=<架构> programs=<选中的程序数> warnings=0 machine=<架构>`。
- 给 `-Only` 时只核对这些程序的着色器；`build-info.txt` 里其余程序只记现有 exe 的大小与 SHA256。
- 脚本核对着色器头文件中记录的 SHA256、程序架构和依赖的 DLL，任一项不符时退出码为 1。
- 32 位 x86 版 `d3d11probe` 另由 `mesa\tests\d3d11probe\build-x86.ps1` 编，产物在 `mesa\tests\out\x86\`；ARM64 版由本脚本编，与其余 ARM64 测试程序同一处，产物在 `mesa\tests\out\arm64\`。

## `umdfwd\build-umdfwd.ps1` 的参数

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Arm64Umd` | 必填 | 纯 ARM64 的 UMD，作为垫片原生视图的装载目标 |
| `-X64Umd` | 必填 | 纯 x64 的 UMD，作为 ARM64EC 视图的装载目标 |
| `-OutDir` | 空 | 给定时把三件拷进去并复核哈希 |
| `-WorkDir` | `out\umdfwd\<时间戳>` | 工作目录，日志 `build-umdfwd.txt` 在这里 |

- 两份 UMD 的导出名必须逐条相同，且不含转发项。
- 电脑上只能演练 x64 一侧；ARM64X 的两个视图在板上用包里的 `fwdcheck-*.exe` 与 `shimcheck-*.exe` 核。
- 每次在新的工作目录里编全部文件（垫片两个视图与四个核对程序），没有增量，也没有 `-Clean`。

## 增量构建

### 各脚本的增量与全量

| 脚本 | 缺省（增量） | 全量 |
|---|---|---|
| `tools\build.ps1` | 两个驱动变体、采集驱动与输入音频驱动用 `/t:Build`。版本号经 `/p:Rk3588GpuVersion`、`/p:Rk3588HdmiRxVersion`、`/p:Rk3588HdmiRxAudVersion` 传入：工程按它编 `.rc` 的版本资源，并在编译之前写中间目录里的生成版本头（内容不变时不写，不纳入版本管理）；版本号变化只重编包含生成头的源文件（报告版本的五个文件与 `hrx_diag.c`）与各工程的 `.rc`，给同一个 `-Version` 时只重编改过的文件。ACPI 表只在输入变化时重新生成。虚拟显示器驱动增量编译 | `-Clean`：四个内核工程用 `/t:Rebuild`，ACPI 表重新生成，并把 `-Clean` 传给 `idd\build.ps1` |
| `mesa\build.ps1` | 构建目录已配置时不再配置，只重编改过的源文件 | `-Clean`：`meson setup --wipe` 后全量编译 |
| `mesa\build-opencl.ps1` | 构建目录已配置时，`meson setup` 只把本次的 `-D` 选项交给 `meson configure`，不清空目录 | `-Clean`：删掉整个构建目录（目录里须有 `meson-private\`）后重新配置、全量编译。不用 `--wipe`：它连同配置要用的 pkg-config 替身一起删掉 |
| `mesa\tests\build-tests.ps1` | `<程序>.exe` 比程序目录与 `InputDirs` 所列目录里的源文件与头、`ExtraSources` 都新时跳过，见上文"`mesa\tests\build-tests.ps1` 的参数"一节 | `-Clean`：选中的程序全部重编 |
| `idd\build.ps1` | `/t:Build` | `-Clean`：`/t:Rebuild` |
| `umdfwd\build-umdfwd.ps1` | 没有增量：每次在新的工作目录里编全部文件 | 不需要参数 |

- 按 Ctrl+C 中断的 `pwsh -File` 进程退出码为 0，这是 PowerShell 本身的行为。判断构建是否完成看末行（例如 `output: <包目录>`、`BUILD-TESTS PASS`），不看退出码。

## 构建日志

`logs\build\<时间戳>\` 下的文件：

| 文件 | 内容 |
|---|---|
| `build.txt` | 控制台全文 |
| `selftest.txt`、`selftest-*.txt` | 主机自测输出；`selftest-*.txt` 是各测试组的原始文件，只复制本次自测写过的（`test\out\` 里以前留下的同名文件不复制） |
| `build-arm64.log`、`build-arm64-mcdm.log` | 两个变体的 MSBuild 日志 |
| `build-hdmirx.log`、`build-hdmirxaud.log` | 采集驱动与输入音频驱动的 MSBuild 日志 |
| `infverif-<变体>.txt` | 每份 INF 的 `infverif` 输出；第一行是 `mode: <参数> (<理由>)`，参数取 `Get-InfVerifMode` 的模式表 |
| `build-umdfwd.txt` | 垫片的编译与核对输出 |
| `build-ssdt.txt` | ACPI 表的编译输出；复用已有的表时是一行 `build-ssdt.ps1 not run: inputs and tables unchanged ...`、三项输入与两份表的哈希 |
| `build-kmtprobe.txt`、`build-kmtsmoke.txt`、`build-probe-x86.txt` | 三个板上程序的编译输出 |
| `build-idd.txt` | 虚拟显示器驱动的编译输出（缺省编；`-NoIdd` 时没有） |
| `<包>\logs\apivalidator.txt` | 给 `-ApiValidate` 时 ApiValidator 的汇总：逐文件行、放过的理由与末行 |
| `<包>\logs\apivalidator-<架构>.txt` | 给 `-ApiValidate` 时该架构一次调用的命令行、退出码与工具输出原文 |

## 主机自测的起点

- `test\run-changed.ps1` 按改动的文件选测。`tools\build.ps1` 缺省让它以 `main` 为起点，并给 `-Skip tool,check`：只运行编译检查与主机自测，工具自测与文档检查不运行（原因见 [README.md](README.md) 的"增量构建"）。打包工作树长期不合入 `main` 时，相对 `main` 的改动覆盖全部测试项，每一包都整套运行。
- `-TestSincePass` 把起点换成通过记录 `test\out\selftest-pass.txt` 的 `head` 一行。依据：一项测试的输入自通过记录的提交以来没有改动时，重新运行的结果与记录的结果相同。
- 通过记录只由 `tools\build.ps1` 写，条件有两个：`test\run-changed.ps1` 通过；工作区除 `driver\gpuversion.h` 之外没有改动与未跟踪的文件。带 `-SkipTest` 或 `-FullTest` 的运行不写。记录六行：`head`（当时的 `HEAD`）、`base`（选测的起点）、`skip`（跳过的类，`tool,check`）、`result`（结果行）、`time`、`log`（`selftest.txt` 的路径）。
- 记录的含义是"在 `head` 提交上，跳过 `skip` 一行的几类之后选中的项全部通过"。跳过的类不同时，记录说明不了本次要运行的项，不能作起点。
- 以下情况起点退回 `main`，标题行 `=== host self-test (...)` 写明原因：没有通过记录（`no pass record`）；记录跳过的类与本次不同（`pass record skips <类>, this run skips tool,check`；比较时不计次序、大小写与空白）；记录没有 `skip` 一行，即写于出包自测不跳过任何类时（`pass record has no skip line, this run skips tool,check`）；记的提交不是当前 `HEAD` 的祖先。
- 编译器、SDK、PowerShell 等工具有变动后，第一包不给 `-TestSincePass`，按相对 `main` 整套运行一次。原因：通过记录只说明源码的改动，不说明工具的改动。
- 包的 `build-info.txt` 的 `self-test` 一行在结果之后写 `(base <提交>)`；起点是 `main` 时不写。

## 输出行的含义

| 行 | 含义 |
|---|---|
| `SELFTEST: PASS` | `test\run.ps1` 全过（`-FullTest`） |
| `RUN-CHANGED: PASS (<n> item(s))` | `test\run-changed.ps1` 选中的 `<n>` 项全过 |
| `run-changed: nothing to run` | 相对起点的改动没有选中任何自测，结果行写 `nothing to run (no host-test input changed since <起点>)`，起点是 `main` 或通过记录里的提交 |
| `=== host self-test (test\run-changed.ps1, -Skip tool,check: …)` | 第 1 步的标题行：运行的脚本与跳过的类，给 `-TestSincePass` 时另写起点或退回 `main` 的原因 |
| `run-changed: <n> changed file(s) (base <起点>, …); skip tool,check` | `test\run-changed.ps1` 的首行，写在 `selftest.txt` 开头：改动数、起点与跳过的类 |
| `self-test pass record: <文件> (head <提交>, base <起点>, skip tool,check)` | 自测通过且工作区干净，已写通过记录 |
| `self-test pass record not written: ...` | 自测通过，但工作区有改动或未跟踪的文件，不写通过记录 |
| `msbuild (<变体>) ok: 0 errors, 0 warnings -> <路径>` | 该变体编译过关，`.sys` 在这里 |
| `msbuild (hdmirx capture driver, ARM64 Release, <Build 或 Rebuild>)` 与 `msbuild (hdmirx) ok: 0 errors, 0 warnings -> <路径>` | 采集驱动编译过关，`.sys` 在这里 |
| `<工程> version: FileVersion <版本>, embedded string <版本>` | 该工程的 `.sys` 通过版本核对（`wddm`、`mcdm`、`hdmirx`；`hdmirxaud` 的 C 代码不用版本号，只核 `FileVersion`）。不符时组包停在 `<工程> sys FileVersion is ...`、`<工程> sys carries no ASCII version string ...` 或 `<工程> sys carries the ASCII version string(s) ...` |
| `FAILED: <原因>` | 脚本停在这一步，命令以非 0 退出 |
| `FAILED: board scripts not packaged (missing): <清单>. ...` | 有板上脚本或测试程序没进包，生成驱动包停下；行内写每项的源目录与补法 |
| `output: <包目录>` | 组包结束，末行 |
| `profile <档位>  parts <部分,…\|none>; why: ...; left out: ...` | 紧跟 `rk3588gpu build <版本> (...)` 一行输出，内容与 `build-info.txt` 的 `profile` 一行相同 |
| `=== opencl: not in the package (-Profile <档位> without the opencl part)` | 本档位不包含 `opencl` 部分，不定位 OpenCL 包 |
| `  wddm linux-guest ICD and GL: not in the package (-Profile <档位> without the linux part)` | 本档位不包含 `linux` 部分 |
| `=== components (content ids for install-resident.ps1)` | 其后每个组件一行，与 `build-info.txt` 的组件行相同 |
| `env dedup: merged duplicates: <变量 x份数>` | 合并过重名环境变量 |
| `UMDFWD shim <名> sha256 <哈希> version <版本>` | 垫片的核对结果，组包脚本从这里取版本与哈希 |
| `icd entity: <注册名> = ARM64, <N> exports (none forwarded), dependencies are system DLLs only` | `vulkan\` 里注册名的可解析性自检：machine 是 AA64、导出由本模块实现、依赖只有系统 DLL |
| `icd check: wddm\ carries ...` | `wddm\` 的多架构 ICD 件与两份清单的 `library_path` 自检 |
| `opencl check: wddm\ carries ...` | `wddm\` 的 OpenCL 四件与包根三个探针的自检 |
| `  probe list (-Probes '<名单>', -ProbesX86 '<名单>'): added <包内路径,…>` 或 `...: added none, all were already in the package` | 探针名单里的程序已按 `{probe}` 的布局进包，列出本步新放的文件。名单里的程序缺产物时组包停在 `FAILED: test program <程序> is on the probe list (<参数>) for <架构>, but <目录> has neither <程序>.exe nor <程序>.dll ...` |
| `sh check: <N> script(s), no CR byte: <清单>` | 包里每一份 `.sh` 都核过没有 CR 字节。任一份有 CR 时报 `FAILED: package script has a CR byte: <包内相对路径> (CR byte at line <行号>) ...`，组包停在这一步，不转换换行 |

## 包里的清单

`build-info.txt` 记当次组包的输入与结果，常用的行：

| 行 | 内容 |
|---|---|
| `version` | 驱动版本 |
| `component` | 16 行，每个组件一行：组件名、内容标识与说明，见[组件行](#组件行) |
| `commit` | 两棵树的提交，见[包的提交](#包的提交)：一行 `commit gpu-win <40 位>`，本仓库有未提交的改动或未跟踪的文件时行末写 `dirty`；每个不同的 mesa 头一行 `commit mesa <40 位> <架构,…>`，架构按 `arm64`、`x64`、`x86` 的次序；按用户态组件各写 `commit mesa-of <组件> <40 位> <架构,…>`。旧包没有这些行 |
| `profile` | 档位、包含的部分与原因、缺少的内容，见[档位](#档位) |
| `rollback` | 回退包的固定路径 |
| `DriverVer` | 盖章写入的日期与版本，日期是前一天 |
| `certificate` | 证书主题与指纹 |
| `umd`、`umd arm64`、`umd x64`、`umd x86` | 三份 UMD 与垫片的哈希和来源 |
| `probe d3d11`、`probe x86`、`probe fl11`、`probe d3d9`、`idd` | 探针与虚拟显示器驱动包的结果。`probe d3d11`：包根 `d3d11probe.exe`（ARM64）的 SHA256 与版本；缺了生成驱动包停下，不写这一行。`probe x86`：`probe-x86\d3d11probe.exe`（x86）的 SHA256 与版本 |
| `probe d3d12`、`agility` | 总是有。`probe d3d12`：三个架构的 `d3d12probe.exe` 与 `d3d12probe-agility.exe` 的 SHA256（ARM64 在包根，x64、x86 在 `probe-x64\`、`probe-x86\`）。`agility`：Agility SDK 运行时的包名与版本（`microsoft.direct3d.d3d12` 1.620.2，`D3D12SDKVersion` 620）、本机 nupkg 的路径与 SHA256，以及每份 `D3D12Core.dll`（放在探针同目录的 `D3D12\` 下）的位置、文件版本与 SHA256。nupkg 取自外部源码根的 `ms-agility-sdk\`，生成时只复制 DLL；nupkg 不在或其中 `d3d12.h` 的 `D3D12_SDK_VERSION` 不是 620 时停止 |
| `infverif` | 每份 INF 的名字、`infverif` 的模式与警告条数，分号分隔，例如 `rk3588gpu.inf /w /v 0 warning(s); …; rk3xi2c.inf /v 0 warning(s) (third-party)` |
| `pl330dma`、`rk3xi2c` | 补丁版社区驱动：包内签名后 `.sys` 的 SHA256、补丁所在分支、补丁的说明与来源目录。`-Pl330Dir`、`-RkI2cDir` 给了哪个就有哪个驱动的一行，没给的驱动没有这一行 |
| `msbuild` | 编译器的路径与开关，含接口级别（`-DdiLevel`） |
| `self-test`、`ssdt`、`vulkan` | 三步的结果，跳过的写明原因 |
| `scripts` | 进了包的文件清单 |
| `sh scripts` | 包内每份 `.sh` 的换行核对结果；列出文件名时都是 LF |

`SHA256SUMS` 每行是 `<小写哈希>  <相对路径>`，递归包含子目录；按文件名排除所有 `SHA256SUMS`，含 `vulkan\` 与缺省带的 `idd\` 各自的清单。

- 子目录的两份清单是这两个组件的安装脚本核包的依据：`idd\SHA256SUMS` 由 `idd\build.ps1` 写，`idd\install-idd.ps1` 按它核包；`vulkan\SHA256SUMS` 由 `mesa\package.ps1` 写、本脚本滤掉没有复制的行，`vulkan\install-vulkan.ps1` 按它核包。
- 子目录清单的每一行都应在包根的 `SHA256SUMS` 里、哈希相同。安装入口 `install-resident.ps1` 在第 1 步核对这两份清单在场，见[常驻安装的参考](../../setup/resident/reference.md)。
