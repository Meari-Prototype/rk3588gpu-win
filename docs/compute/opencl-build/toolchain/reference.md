# 工具链的参考

- 文档号：`CMP-BLD-TOOL`。

本文件列出交叉编译 rusticl 用的工具、版本、位置、自编产物、版本约束、CMake 选项与重做步骤。

## 构建环境

电脑是 x64 主机，rusticl 的 ARM64 版要交叉编译。本节列出编译要用的工具、版本和位置，并写出重做命令。

- 工具链根目录（下称"根目录"）缺省在仓库同级的 `<工作区>\tools-dl\opencl-toolchain`。
- 根目录下每个下载项各占一个目录。构建目录在 `build\`，安装前缀在 `install\`，构建日志在 `logs\`。
- Rust 与 bindgen 装在用户目录。
- 下文的 `<BuildTools>` 指 `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools`。

## 工具与版本

下表中工具与 LLVM 包的版本、位置由 `tools\opencl\check-toolchain.ps1` 核对。下载文件的大小取自下载结果。

| 项 | 版本 | 来源 | 位置 |
|---|---|---|---|
| Rust | rustc 1.95.0，工具链 `stable-x86_64-pc-windows-msvc` | rustup，本机原有 | `%USERPROFILE%\.cargo\bin`，不在 PATH |
| Rust 的 ARM64 目标 | `aarch64-pc-windows-msvc` | `rustup target add` | `%USERPROFILE%\.rustup\toolchains\stable-x86_64-pc-windows-msvc\lib\rustlib\aarch64-pc-windows-msvc` |
| bindgen | 0.73.2 | crates.io 的 `bindgen-cli` | `%USERPROFILE%\.cargo\bin\bindgen.exe` |
| meson | 1.12.1 | pip，本机原有，未升级 | `%APPDATA%\Python\Python314\Scripts\meson.exe` |
| CMake | 3.31.6-msvc6 | VS 2022 BuildTools 内置 | `<BuildTools>\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin` |
| Ninja | 1.12.1 | VS 2022 BuildTools 内置 | `<BuildTools>\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja` |
| clang-cl | 19.1.5 | VS 2022 BuildTools 内置 | `<BuildTools>\VC\Tools\Llvm\x64\bin` |
| LLVM x64 | 20.1.8 | LLVM 发布页的 `clang+llvm-20.1.8-x86_64-pc-windows-msvc.tar.xz`，939,541,912 字节 | 根目录 `llvm-20.1.8-x64\clang+llvm-20.1.8-x86_64-pc-windows-msvc` |
| LLVM ARM64 | 20.1.8 | LLVM 发布页的 `clang+llvm-20.1.8-aarch64-pc-windows-msvc.tar.xz`，900,685,980 字节 | 根目录 `llvm-20.1.8-arm64\clang+llvm-20.1.8-aarch64-pc-windows-msvc` |
| LLVM x86 与 clang x86 | 20.1.8 | 从同一个 LLVM 源码包自编（`tools\opencl\build-toolchain-x86.ps1`）；LLVM 发布页没有 x86 的开发包 | 根目录 `install\x86` |
| libclc 源码 | 20.1.8 | LLVM 发布页的 `llvm-project-20.1.8.src.tar.xz`，147,242,952 字节；解出 `libclc` 与 `cmake` 两个目录供 libclc 用，`llvm`、`clang`、`third-party` 由 x86 的脚本解出 | 根目录 `llvm-project-20.1.8-src\llvm-project-20.1.8.src` |
| SPIRV-LLVM-Translator | 标签 `v20.1.18`，在 `llvm_release_200` 分支上 | GitHub 源码包，1,874,253 字节 | 根目录 `spirv-llvm-translator\SPIRV-LLVM-Translator-20.1.18` |
| SPIRV-Tools | 标签 `v2026.4`，pkg-config 报 2026.4.1 | GitHub 源码包，3,554,324 字节 | 根目录 `spirv-tools\SPIRV-Tools-2026.4` |
| SPIRV-Headers | 由 SPIRV-Tools v2026.4 的 `DEPS` 固定的提交 | GitHub 源码包，594,379 字节 | 根目录 `spirv-headers\SPIRV-Headers-<提交号>` |

ARM64 的 LLVM 包里有 621 个静态库，其中 `LLVM*.lib` 116 个、`clang*.lib` 85 个。cmake 包在 `lib\cmake\llvm` 与 `lib\cmake\clang`。

两份 LLVM 包的目标文件都是 COFF，不是 LTO 位码，VS 内置的 lld-link 19 能链接。机器类型分别是 AA64 和 8664。

x86 的那份从同一个源码包自编，产物在 `install\x86`：LLVM 与 clang 的静态库、头文件、`lib\cmake\llvm` 包、`llvm-config.exe`。它只含 X86 后端，运行库同样是 `/MT`，同样关 RTTI。与两份预编译包的区别是不链 DIA SDK，因此装的 `LLVMExports.cmake` 里没有 `diaguids.lib` 的路径，不用改那行。

自编的产物：

| 产物 | 架构 | 位置（相对根目录） | 大小（字节） |
|---|---|---|---|
| `llvm-spirv.exe` | x64 | `install\x64\bin\llvm-spirv.exe` | 11,538,432 |
| `LLVMSPIRVLib.lib` | ARM64（AA64） | `install\arm64\lib\LLVMSPIRVLib.lib` | 16,046,120 |
| `SPIRV-Tools.lib` | ARM64（AA64） | `install\arm64\lib\SPIRV-Tools.lib` | 13,321,226 |
| `SPIRV-Tools-opt.lib` | ARM64（AA64） | `install\arm64\lib\SPIRV-Tools-opt.lib` | 22,024,866 |
| `SPIRV-Tools-link.lib` | ARM64（AA64） | `install\arm64\lib\SPIRV-Tools-link.lib` | 1,234,096 |
| `llvm-spirv.exe` | x86（14C） | `install\x86\bin\llvm-spirv.exe` | 9,907,712 |
| `LLVMSPIRVLib.lib` | x86（14C） | `install\x86\lib\LLVMSPIRVLib.lib` | 14,467,750 |
| `SPIRV-Tools.lib` | x86（14C） | `install\x86\lib\SPIRV-Tools.lib` | 11,821,886 |
| `SPIRV-Tools-opt.lib` | x86（14C） | `install\x86\lib\SPIRV-Tools-opt.lib` | 19,483,182 |
| `SPIRV-Tools-link.lib` | x86（14C） | `install\x86\lib\SPIRV-Tools-link.lib` | 1,097,958 |
| `spirv-mesa3d-.spv` | 与架构无关 | `install\libclc\share\clc\spirv-mesa3d-.spv` | 2,812,488 |
| `spirv64-mesa3d-.spv` | 与架构无关 | `install\libclc\share\clc\spirv64-mesa3d-.spv` | 2,813,472 |

- pkg-config 文件：`install\arm64\lib\pkgconfig\` 下有 `LLVMSPIRVLib.pc`（报 20.1.0.0）与 `SPIRV-Tools.pc`，`install\libclc\share\pkgconfig\` 下有 `libclc.pc`。
- 编 ARM64 的翻译器时也链出了 ARM64 的 `llvm-spirv.exe`（`install\arm64\bin`）。这说明 ARM64 的 LLVM 静态库能链成可执行文件。
- 两个 `.spv` 能用 x64 的 `llvm-spirv -r` 转回 LLVM 位码，目标三元组分别是 `spir-unknown-unknown` 与 `spir64-unknown-unknown`。
- `install\x86` 还装 LLVM 与 clang 的静态库：`LLVM*.lib` 104 个、`clang*.lib` 43 个。两个 cmake 包在 `lib\cmake\llvm` 与 `lib\cmake\clang`，命令行程序在 `bin`，其中有 `llvm-config.exe`、`clang-cl.exe` 与 `llvm-spirv.exe`。
- x86 的 pkg-config 文件在 `install\x86\lib\pkgconfig\`：`LLVMSPIRVLib.pc`（报 20.1.0.0）、`SPIRV-Tools.pc`（报 2026.4.1）、`SPIRV-Tools-shared.pc`。
- `install\x86` 整个目录 2,039,743,371 字节（约 1.90 GiB）。

## 版本约束

| 约束 | 内容 | 依据 |
|---|---|---|
| Rust、meson、bindgen | rustc ≥ 1.82，meson ≥ 1.7.0，bindgen ≥ 0.71.1 | [参考: mesa/src/mesa-26.0.8/meson.build:804、812、820] |
| Rust 的 ARM64 目标 | `aarch64-pc-windows-msvc` 自 Rust 1.91 起是一级目标 | [网页: https://blog.rust-lang.org/2025/10/30/Rust-1.91.0/] |
| LLVM | CLC 要 LLVM ≥ 15；clc 代码对 LLVM 20、21、22 各有分支，20.1.x 在支持范围内 | [参考: mesa/src/mesa-26.0.8/meson.build:1869；src/compiler/clc/clc_helpers.cpp] |
| x86 与 ARM64 用同一份 LLVM | 32 位与 ARM64 的 rusticl 用同一个 LLVM 版本 20.1.8；x86 的那份从同一个源码包编出，选项除目标架构外与 ARM64 相同 | 本文件的 [x86 部分](#x86%20部分：LLVM、clang%20与%20SPIR-V%20库) |
| LLVM 的链接方式 | Windows 上缺省静态链接 LLVM；查找方式是 `auto`，可以采用 cmake 包 | [参考: mesa/src/mesa-26.0.8/meson.build:1880、1885] |
| LLVMSPIRVLib | 大、小版本要与所用 LLVM 相同，即 ≥ 20.1 且 < 20.2 | [参考: mesa/src/mesa-26.0.8/meson.build:1948-1956] |
| SPIRV-Tools | ≥ 2024.1 | [参考: mesa/src/mesa-26.0.8/meson.build:1967] |
| libclc | 从 pkg-config 的 `libexecdir` 读 `spirv-mesa3d-.spv` 与 `spirv64-mesa3d-.spv` | [参考: mesa/src/mesa-26.0.8/meson.build:915；src/compiler/clc/meson.build:44、58] |
| C 运行库 | mesa 的 ARM64 交叉构建用 `/MT`；两份 LLVM 包也是 `/MT`（`libcmt`、`MT_StaticRelease`）；自编的库都用 `/MT` | 见 `mesa/cross/aarch64-clangcl.txt`，运行库标志取自 `dumpbin /directives` 输出 |
| SPIRV-Headers | 用 SPIRV-Tools v2026.4 的 `DEPS` 固定的提交。翻译器固定的提交比它早 13 个提交，差别是新增扩展与文档 | [网页: https://github.com/KhronosGroup/SPIRV-Headers/compare/575b6512579ebde466ed3dfc04e413439d14d95d...496543121ce6419f23d6fa5d7194ba66c36212d2] |

## 重做步骤

> 注意：x64 与 ARM64 的构建要在两个 PowerShell 7 窗口里分别做。同一个窗口导入两次 vcvars 时，`LIB` 会同时含 x64 与 ARM64 的库目录。x86 的构建由 [x86 部分](#x86%20部分：LLVM、clang%20与%20SPIR-V%20库)的脚本自己导入 vcvarsall `x64_x86`，不用手工准备窗口。

### 准备变量

每个新开的 PowerShell 7 窗口都先运行这几步。

1. 设根目录。CMake 要求正斜杠：

   ```
   $T = '<工具链根目录>'   # 正斜杠写法，例如 D:/work/tools-dl/opencl-toolchain
   ```

2. 设 VS BuildTools 目录：

   ```
   $VS = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
   ```

3. 设 clang-cl 所在目录：

   ```
   $L = 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/Llvm/x64/bin'
   ```

4. 设 x64 LLVM 包目录：

   ```
   $XL = "$T/llvm-20.1.8-x64/clang+llvm-20.1.8-x86_64-pc-windows-msvc"
   ```

5. 设 ARM64 LLVM 包目录：

   ```
   $AL = "$T/llvm-20.1.8-arm64/clang+llvm-20.1.8-aarch64-pc-windows-msvc"
   ```

6. 设 SPIRV-Headers 目录：

   ```
   $H = "$T/spirv-headers/SPIRV-Headers-496543121ce6419f23d6fa5d7194ba66c36212d2"
   ```

### Rust、bindgen 与 meson

1. 本机没有 rustup 时，建下载目录：

   ```
   New-Item -ItemType Directory "$T/rust"
   ```

2. 下载 rustup-init：

   ```
   curl.exe -L --fail -o "$T/rust/rustup-init.exe" https://static.rust-lang.org/rustup/dist/x86_64-pc-windows-msvc/rustup-init.exe
   ```

3. 安装 Rust。它会把 `%USERPROFILE%\.cargo\bin` 加进用户 PATH：

   ```
   & "$T/rust/rustup-init.exe" -y --profile minimal --default-toolchain stable
   ```

4. 加 ARM64 目标：

   ```
   & "$env:USERPROFILE\.cargo\bin\rustup.exe" target add aarch64-pc-windows-msvc
   ```

5. 安装 bindgen：

   ```
   & "$env:USERPROFILE\.cargo\bin\cargo.exe" install bindgen-cli --locked
   ```

   结果：生成 `%USERPROFILE%\.cargo\bin\bindgen.exe`。

6. meson 低于 1.7 时升级：

   ```
   python -m pip install --user --upgrade meson
   ```

### 下载与解包

1. 建下载目录：

   ```
   New-Item -ItemType Directory "$T/llvm-20.1.8-x64", "$T/llvm-20.1.8-arm64", "$T/llvm-project-20.1.8-src", "$T/spirv-llvm-translator", "$T/spirv-tools", "$T/spirv-headers"
   ```

2. 下载 x64 LLVM 包：

   ```
   curl.exe -L --fail -o "$T/llvm-20.1.8-x64/clang+llvm-20.1.8-x86_64-pc-windows-msvc.tar.xz" https://github.com/llvm/llvm-project/releases/download/llvmorg-20.1.8/clang%2Bllvm-20.1.8-x86_64-pc-windows-msvc.tar.xz
   ```

3. 下载 ARM64 LLVM 包：

   ```
   curl.exe -L --fail -o "$T/llvm-20.1.8-arm64/clang+llvm-20.1.8-aarch64-pc-windows-msvc.tar.xz" https://github.com/llvm/llvm-project/releases/download/llvmorg-20.1.8/clang%2Bllvm-20.1.8-aarch64-pc-windows-msvc.tar.xz
   ```

4. 下载 LLVM 源码包：

   ```
   curl.exe -L --fail -o "$T/llvm-project-20.1.8-src/llvm-project-20.1.8.src.tar.xz" https://github.com/llvm/llvm-project/releases/download/llvmorg-20.1.8/llvm-project-20.1.8.src.tar.xz
   ```

5. 下载 SPIRV-LLVM-Translator：

   ```
   curl.exe -L --fail -o "$T/spirv-llvm-translator/SPIRV-LLVM-Translator-v20.1.18.tar.gz" https://github.com/KhronosGroup/SPIRV-LLVM-Translator/archive/refs/tags/v20.1.18.tar.gz
   ```

6. 下载 SPIRV-Tools：

   ```
   curl.exe -L --fail -o "$T/spirv-tools/SPIRV-Tools-v2026.4.tar.gz" https://github.com/KhronosGroup/SPIRV-Tools/archive/refs/tags/v2026.4.tar.gz
   ```

7. 下载 SPIRV-Headers：

   ```
   curl.exe -L --fail -o "$T/spirv-headers/SPIRV-Headers-496543121ce6419f23d6fa5d7194ba66c36212d2.tar.gz" https://github.com/KhronosGroup/SPIRV-Headers/archive/496543121ce6419f23d6fa5d7194ba66c36212d2.tar.gz
   ```

8. 核对 sha256：

   ```
   Get-FileHash "$T/*/*.tar.xz", "$T/*/*.tar.gz" | Format-Table Hash, Path
   ```

   结果：与下表一致。三个 LLVM 包的值与 LLVM 发布页公布的一致。

   | 文件 | sha256 |
   |---|---|
   | `clang+llvm-20.1.8-x86_64-pc-windows-msvc.tar.xz` | `f229769f11d6a6edc8ada599c0cda964b7dee6ab1a08c6cf9dd7f513e85b107f` |
   | `clang+llvm-20.1.8-aarch64-pc-windows-msvc.tar.xz` | `0df3e81e8fe26370dd2b60b9e009d81cd130d3fdc41b257434aa663c5d9f0c13` |
   | `llvm-project-20.1.8.src.tar.xz` | `6898f963c8e938981e6c4a302e83ec5beb4630147c7311183cf61069af16333d` |
   | `SPIRV-LLVM-Translator-v20.1.18.tar.gz` | `6704bef05b20ca52afd0fb134876959a8f63ed7a70829a1cbc04e70ea719635b` |
   | `SPIRV-Tools-v2026.4.tar.gz` | `92df4c377603f086c3d2a1eb2bd9b8f883a73ca890fb939d78a0cecdcc01686c` |
   | `SPIRV-Headers-496543121ce6419f23d6fa5d7194ba66c36212d2.tar.gz` | `a9bb9c48713245eacf97cc539b6f1d45405a92d8813f8b82e635f0a085ee9898` |

9. 解包 x64 LLVM 包：

   ```
   tar -xf "$T/llvm-20.1.8-x64/clang+llvm-20.1.8-x86_64-pc-windows-msvc.tar.xz" -C "$T/llvm-20.1.8-x64"
   ```

10. 解包 ARM64 LLVM 包：

    ```
    tar -xf "$T/llvm-20.1.8-arm64/clang+llvm-20.1.8-aarch64-pc-windows-msvc.tar.xz" -C "$T/llvm-20.1.8-arm64"
    ```

11. 从源码包解出 `libclc` 与 `cmake`：

    ```
    tar -xf "$T/llvm-project-20.1.8-src/llvm-project-20.1.8.src.tar.xz" -C "$T/llvm-project-20.1.8-src" llvm-project-20.1.8.src/libclc llvm-project-20.1.8.src/cmake
    ```

12. 解包 SPIRV-LLVM-Translator：

    ```
    tar -xf "$T/spirv-llvm-translator/SPIRV-LLVM-Translator-v20.1.18.tar.gz" -C "$T/spirv-llvm-translator"
    ```

13. 解包 SPIRV-Tools：

    ```
    tar -xf "$T/spirv-tools/SPIRV-Tools-v2026.4.tar.gz" -C "$T/spirv-tools"
    ```

14. 解包 SPIRV-Headers：

    ```
    tar -xf "$T/spirv-headers/SPIRV-Headers-496543121ce6419f23d6fa5d7194ba66c36212d2.tar.gz" -C "$T/spirv-headers"
    ```

> 注意：`tar` 指 Windows 内置的 `C:\Windows\System32\tar.exe`（bsdtar 3.8.9，支持 xz）。两个 LLVM 包用 Git 内置的 GNU tar 解包，结果相同。

### 改指 DIA SDK

1. 备份 x64 包的导出文件：

   ```
   Copy-Item "$XL/lib/cmake/llvm/LLVMExports.cmake" "$XL/lib/cmake/llvm/LLVMExports.cmake.orig"
   ```

2. 把 x64 包的 `diaguids.lib` 路径改成本机的：

   ```
   (Get-Content -Raw "$XL/lib/cmake/llvm/LLVMExports.cmake.orig").Replace('C:/Program Files (x86)/Microsoft Visual Studio/2019/Professional/DIA SDK/lib/amd64/diaguids.lib', 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/DIA SDK/lib/amd64/diaguids.lib') | Set-Content -NoNewline "$XL/lib/cmake/llvm/LLVMExports.cmake"
   ```

3. 备份 ARM64 包的导出文件：

   ```
   Copy-Item "$AL/lib/cmake/llvm/LLVMExports.cmake" "$AL/lib/cmake/llvm/LLVMExports.cmake.orig"
   ```

4. 把 ARM64 包的 `diaguids.lib` 路径改成本机的：

   ```
   (Get-Content -Raw "$AL/lib/cmake/llvm/LLVMExports.cmake.orig").Replace('C:/Program Files/Microsoft Visual Studio/2022/Community/DIA SDK/lib/arm64/diaguids.lib', 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/DIA SDK/lib/arm64/diaguids.lib') | Set-Content -NoNewline "$AL/lib/cmake/llvm/LLVMExports.cmake"
   ```

结果：检查脚本的 `llvm-x64 dia` 与 `llvm-arm64 dia` 两行打印本机路径。

### x64 部分：llvm-spirv 与 libclc

libclc 用 x64 LLVM 包里的 `clang`、`llvm-as`、`llvm-link`、`opt` 编译 OpenCL C 源码，再用 x64 的 `llvm-spirv` 转成 SPIR-V。

1. 在仓库根目录加载环境变量去重函数：

   ```
   . .\tools\env-dedup.ps1
   ```

2. 合并重名的环境变量：

   ```
   Merge-DuplicateEnvironment
   ```

3. 导入 x64 的 VS 环境：

   ```
   cmd /d /c "`"$VS\VC\Auxiliary\Build\vcvarsall.bat`" x64 >nul 2>&1 && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
   ```

4. 把 CMake 与 Ninja 加进 PATH：

   ```
   $env:PATH = "$VS\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;$VS\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;$env:PATH"
   ```

5. 配置 x64 的翻译器：

   ```
   cmake -G Ninja -S "$T/spirv-llvm-translator/SPIRV-LLVM-Translator-20.1.18" -B "$T/build/llvm-spirv-x64" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_COMPILER=$L/clang-cl.exe" "-DCMAKE_CXX_COMPILER=$L/clang-cl.exe" "-DCMAKE_LINKER=$L/lld-link.exe" "-DCMAKE_AR=$L/llvm-lib.exe" -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded "-DLLVM_DIR=$XL/lib/cmake/llvm" "-DLLVM_EXTERNAL_SPIRV_HEADERS_SOURCE_DIR=$H" -DLLVM_SPIRV_INCLUDE_TESTS=OFF "-DCMAKE_INSTALL_PREFIX=$T/install/x64"
   ```

6. 编译：

   ```
   cmake --build "$T/build/llvm-spirv-x64"
   ```

7. 安装：

   ```
   cmake --install "$T/build/llvm-spirv-x64"
   ```

   结果：生成 `install\x64\bin\llvm-spirv.exe`。

8. 配置 libclc：

   ```
   cmake -G Ninja -S "$T/llvm-project-20.1.8-src/llvm-project-20.1.8.src/libclc" -B "$T/build/libclc" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_COMPILER=$L/clang-cl.exe" "-DCMAKE_CXX_COMPILER=$L/clang-cl.exe" "-DCMAKE_LINKER=$L/lld-link.exe" "-DCMAKE_AR=$L/llvm-lib.exe" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded "-DLLVM_DIR=$XL/lib/cmake/llvm" "-DLLVM_SPIRV=$T/install/x64/bin/llvm-spirv.exe" "-DLIBCLC_TARGETS_TO_BUILD=spirv-mesa3d-;spirv64-mesa3d-" "-DCMAKE_INSTALL_PREFIX=$T/install/libclc"
   ```

9. 编译：

   ```
   cmake --build "$T/build/libclc"
   ```

10. 安装：

    ```
    cmake --install "$T/build/libclc"
    ```

    结果：生成 `install\libclc\share\clc\spirv-mesa3d-.spv` 与 `spirv64-mesa3d-.spv`。

### ARM64 部分：SPIRV-Tools 与 LLVMSPIRVLib

另开一个 PowerShell 7 窗口，先运行"准备变量"的 6 步，再按以下步骤做。

1. 在仓库根目录加载环境变量去重函数：

   ```
   . .\tools\env-dedup.ps1
   ```

2. 合并重名的环境变量：

   ```
   Merge-DuplicateEnvironment
   ```

3. 导入 x64 主机、ARM64 目标的 VS 环境：

   ```
   cmd /d /c "`"$VS\VC\Auxiliary\Build\vcvarsall.bat`" x64_arm64 >nul 2>&1 && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
   ```

4. 把 CMake 与 Ninja 加进 PATH：

   ```
   $env:PATH = "$VS\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;$VS\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;$env:PATH"
   ```

5. 配置 SPIRV-Tools：

   ```
   cmake -G Ninja -S "$T/spirv-tools/SPIRV-Tools-2026.4" -B "$T/build/spirv-tools-arm64" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=ARM64 "-DCMAKE_C_COMPILER=$L/clang-cl.exe" "-DCMAKE_CXX_COMPILER=$L/clang-cl.exe" -DCMAKE_C_COMPILER_TARGET=aarch64-pc-windows-msvc -DCMAKE_CXX_COMPILER_TARGET=aarch64-pc-windows-msvc "-DCMAKE_LINKER=$L/lld-link.exe" "-DCMAKE_AR=$L/llvm-lib.exe" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded "-DSPIRV-Headers_SOURCE_DIR=$H" -DSPIRV_SKIP_EXECUTABLES=ON -DSPIRV_SKIP_TESTS=ON -DSPIRV_WERROR=OFF -DSPIRV_TOOLS_BUILD_STATIC=ON -DBUILD_SHARED_LIBS=OFF "-DCMAKE_INSTALL_PREFIX=$T/install/arm64"
   ```

6. 编译：

   ```
   cmake --build "$T/build/spirv-tools-arm64"
   ```

7. 安装：

   ```
   cmake --install "$T/build/spirv-tools-arm64"
   ```

   结果：生成 `install\arm64\lib\SPIRV-Tools.lib`、`SPIRV-Tools-opt.lib`、`SPIRV-Tools-link.lib` 等静态库。

8. 配置 ARM64 的翻译器：

   ```
   cmake -G Ninja -S "$T/spirv-llvm-translator/SPIRV-LLVM-Translator-20.1.18" -B "$T/build/llvm-spirv-arm64" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=ARM64 "-DCMAKE_C_COMPILER=$L/clang-cl.exe" "-DCMAKE_CXX_COMPILER=$L/clang-cl.exe" -DCMAKE_C_COMPILER_TARGET=aarch64-pc-windows-msvc -DCMAKE_CXX_COMPILER_TARGET=aarch64-pc-windows-msvc "-DCMAKE_LINKER=$L/lld-link.exe" "-DCMAKE_AR=$L/llvm-lib.exe" -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded "-DLLVM_DIR=$AL/lib/cmake/llvm" "-DLLVM_EXTERNAL_SPIRV_HEADERS_SOURCE_DIR=$H" -DLLVM_SPIRV_INCLUDE_TESTS=OFF "-DCMAKE_INSTALL_PREFIX=$T/install/arm64"
   ```

9. 编译：

   ```
   cmake --build "$T/build/llvm-spirv-arm64"
   ```

10. 安装：

    ```
    cmake --install "$T/build/llvm-spirv-arm64"
    ```

    结果：生成 `install\arm64\lib\LLVMSPIRVLib.lib` 与 `install\arm64\include\LLVMSPIRVLib\`。

11. 回到仓库根目录运行检查脚本：

    ```
    pwsh -NoProfile -File tools\opencl\check-toolchain.ps1
    ```

    结果：末行是 `OPENCL-TOOLCHAIN: OK`。

### x86 部分：LLVM、clang 与 SPIR-V 库

32 位的 LLVM、clang、LLVMSPIRVLib 与 SPIRV-Tools 由 `tools/opencl/build-toolchain-x86.ps1` 按顺序做完，不用逐条输入命令。脚本自己导入 VS 环境、加 CMake 与 Ninja 的 PATH，日志写在根目录的 `logs\x86-<步>-<阶段>.log`。

| 参数 | 作用 |
|---|---|
| `-Step All`（缺省） | 依次做 Extract、Llvm、Translator、SpirvTools，最后核对一遍装好的东西 |
| `-Step Extract` | 从源码包解出 `llvm`、`clang`、`third-party`，解之前核对源码包的 sha256 |
| `-Step Llvm` | 编 LLVM 与 clang，装进 `install\x86` |
| `-Step Translator` | 编 SPIRV-LLVM-Translator，装出 `LLVMSPIRVLib.lib`、`llvm-spirv.exe` 与 `LLVMSPIRVLib.pc` |
| `-Step SpirvTools` | 编 SPIRV-Tools，装出 `SPIRV-Tools*.lib` 与 `SPIRV-Tools.pc` |
| `-Step Verify` | 只核对 `install\x86` 里的产物，末行 `BUILD-TOOLCHAIN-X86: OK`，缺项时末行 `BUILD-TOOLCHAIN-X86: MISSING <个数>` |
| `-Root` | 工具链根目录，缺省 `<工作区>\tools-dl\opencl-toolchain` |
| `-Jobs` | 并行数，缺省逻辑核的一半 |
| `-ConfigureOnly` | 只做 CMake 配置，不编译不安装 |

- 单独给 `-Step Extract` 时仍按原样解一遍。解包不删旧文件，被打断后重新解包一次就把每个文件重写一遍。
- LLVM、翻译器与 SPIRV-Tools 的构建目录分别是 `build\llvm-x86`、`build\llvm-spirv-x86`、`build\spirv-tools-x86`。
- meson 在 Windows 上按 cmake 包找 LLVM，因此 `install\x86` 里必须有 `lib\cmake\llvm`。脚本装完 LLVM 会打印 `llvm-config --version --host-target --targets-built`，核对时直接用这个 32 位程序，它经 WoW64 在 x64 主机上运行。
- 编 x86 时没有编的两样东西：DIA SDK 支持（省掉改 `LLVMExports.cmake` 里 `diaguids.lib` 路径这一步）与 LLVM 的 Python 绑定（要额外的依赖）。mesa 都用不到。
- 这台电脑上各步的耗时，从解包到装完共 45 分 34 秒：

  | 步 | 配置 | 编译 | 安装 |
  |---|---|---|---|
  | Extract | — | 3 分 46 秒 | — |
  | Llvm | 1 分 09 秒 | 35 分 48 秒 | 1 分 35 秒 |
  | Translator | 18 秒 | 41 秒 | 1 秒 |
  | SpirvTools | 9 秒 | 1 分 43 秒 | 不到 1 秒 |

- 装完之后在仓库根目录核对，判据见 [README.md](README.md) 的"`-X86` 核对哪些项"一表：

  ```
  pwsh -NoProfile -File tools\opencl\check-toolchain.ps1 -X86
  ```

  结果：末行是 `OPENCL-TOOLCHAIN: OK`。

## CMake 选项的用途

| 选项 | 用途 |
|---|---|
| `-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded` | 用 `/MT`，与 mesa 和 LLVM 包一致 |
| `-DCMAKE_POLICY_DEFAULT_CMP0091=NEW` | 翻译器声明的 CMake 最低版本是 3.13.4，不开这条策略时上一项被忽略 |
| `-DLLVM_EXTERNAL_SPIRV_HEADERS_SOURCE_DIR` | 不给时，翻译器在配置阶段从 GitHub 拉取 SPIRV-Headers |
| `-DSPIRV_SKIP_EXECUTABLES=ON` | 只编库。SPIRV-Tools 的测试要 abseil、re2、effcee，跳过后不用下载 |
| `-DCMAKE_C_COMPILER_TARGET=i686-pc-windows-msvc`、`-DCMAKE_CXX_COMPILER_TARGET` | clang-cl 的缺省目标是 x64 主机架构；不给 `--target` 时编出来的目标文件是 8664，不是 14C |
| `-DLLVM_ENABLE_PROJECTS=clang` | mesa 的 CLC 要 clang 的前端库（`clangBasic`、`clangFrontend` 等），因此 clang 与 LLVM 一起编 |
| `-DLLVM_TARGETS_TO_BUILD=X86` | 32 位的代码生成只用到 X86 后端，少编两个后端省掉大量编译时间 |
| `-DLLVM_ENABLE_DIA_SDK=OFF` | 不链 DIA SDK，装的 `LLVMExports.cmake` 里就没有 `diaguids.lib` 的路径，省掉改那行；mesa 不用 PDB 调试信息 |
| `-DLLVM_ENABLE_BINDINGS=OFF`、`-DLLVM_ENABLE_PLUGINS=OFF` | 不建 Python 绑定与插件，两者都要额外的依赖 |
| `-DLLVM_INCLUDE_TESTS=OFF`、`-DCLANG_INCLUDE_TESTS=OFF` 等 | 不编测试、示例、文档与基准；跳过后 install 里也没有对应的内容 |
| `-DLIBCLC_TARGETS_TO_BUILD` | mesa 只用 `spirv-mesa3d-` 与 `spirv64-mesa3d-` 两个产物 |
