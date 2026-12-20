# 构建档的参考

- 文档号：`CMP-BLD-PROF`。

本文件写构建与整链自测的命令、产物目录、脚本的环境准备，以及 x64 版 SPIRV-Tools 的补装。

## 构建与自测

1. 核对工具链：

   ```
   pwsh -NoProfile -File tools\opencl\check-toolchain.ps1
   ```

   结果：末行 `OPENCL-TOOLCHAIN: OK`，退出码 0。

2. 编 ARM64 档，给开发板用：

   ```
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch arm64 -Src mesa\src\mesa-s14cl -BuildDir mesa\build\s14cl-arm64
   ```

3. 编 x64 档，只在电脑上自测用：

   ```
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64 -Src mesa\src\mesa-s14cl -BuildDir mesa\build\s14cl-x64
   ```

4. 编 x64 的板用档，给驱动包里的 x64 实体用：

   ```
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64 -Gallium panfrost -Src mesa\src\mesa-s14cl -BuildDir mesa\build\s14cl-x64pan
   ```

5. 编 x86 档，给驱动包里的 x86 实体用：

   ```
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x86 -Src mesa\src\mesa-s14cl -BuildDir mesa\build\s14cl-x86
   ```

   结果：上面四条命令都退出码 0。

6. 在电脑上运行整链自测：

   ```
   pwsh -NoProfile -File tools\opencl\selftest-x64.ps1
   ```

   结果：末行 `OPENCL-SELFTEST: PASS`，退出码 0。

四档的产物与大小：

| 档 | 产物 | 大小 |
|---|---|---|
| arm64 | `mesa\build\s14cl-arm64\src\gallium\targets\rusticl\RusticlOpenCL.dll` | 106,945,536 字节（约 102 MiB） |
| x64 | `mesa\build\s14cl-x64\src\gallium\targets\rusticl\RusticlOpenCL.dll` | 144,524,288 字节（约 138 MiB） |
| x64-panfrost | `mesa\build\s14cl-x64pan\src\gallium\targets\rusticl\RusticlOpenCL.dll`，目录来自第 4 步显式给的 `-BuildDir` | 140,952,064 字节（约 134 MiB） |
| x86 | `mesa\build\s14cl-x86\src\gallium\targets\rusticl\RusticlOpenCL.dll`，目录来自第 5 步显式给的 `-BuildDir` | 97,912,832 字节（约 93.4 MiB） |

表里的字节数是实测的产物大小，量自 `mesa\out\<时间>-opencl\<档>\RusticlOpenCL.dll`。

两个 x64 档的产物同名，都叫 `RusticlOpenCL.dll`。`-BuildDir` 缺省时两档的构建目录也同名，都是 `mesa\build\s14cl-x64`。表里 `s14cl-x64pan` 来自第 4 步显式给的 `-BuildDir`。两档要各留一份构建目录与产物时，按第 4 步显式给 `-BuildDir`。

自测脚本按上表 x64 档的路径找 DLL，按 `mesa\tests\out\x64\clprobe.exe` 找探针。`-Dll`、`-Probe` 可以指定别处。判据只看 `clprobe` 的末行 `RESULT`：`fail=0` 且 `exit=0` 才视为通过。样例输出只列这两行：

```
   RESULT line: RESULT pass=6 fail=0 exit=0
OPENCL-SELFTEST: PASS
```

自测脚本另运行一次 `clprobe -loader`，结果只输出、不参与判据。它在自己的进程内设 `RUSTICL_ENABLE=llvmpipe`，不改用户 PATH 与系统设置。

- `-Src` 缺省 `mesa\src\mesa-s14cl`，`-BuildDir` 缺省 `mesa\build\s14cl-<架构>`。`<架构>` 有 `arm64`、`x64`、`x86` 三种取值，两个 x64 档的缺省目录都是 `mesa\build\s14cl-x64`。
- `-Gallium` 只对 x64 有效：`llvmpipe`（缺省）出电脑自测用的档，`panfrost` 出驱动包里的 x64 实体。`-Arch arm64` 与 `-Arch x86` 恒为 panfrost，显式传 `-Gallium llvmpipe` 时脚本报错退出。
- `-Jobs` 传并行编译数（转成 `meson compile -j`）；缺省 0 表示由 meson 按逻辑核数决定。多档同时编时用它把并行数压到逻辑核的一半以下。
- `-Src` 指向 mesa 源码树。winshim 目录不属于 mesa 源码树，脚本按源码树的位置取。源码树在 `<mesa>\src\<名字>` 下时取往上两级的 mesa 目录。取之前脚本还要求那个 mesa 目录下有 `winshim\include` 与 `pregen`，缺一个就改取脚本自己所在的 mesa 目录。理由见 [design.md](design.md) 的"源码树与 pregen、winshim 的位置"。
- `-PregenDir` 改用另一份预编译内核目录（`pan-precomp-dir`，只对 panfrost 档有效），例如另一棵工作树按新编译器重出的 `mesa\pregen`。不给时取脚本自己所在 mesa 目录的 `pregen`，与 `mesa\build.ps1` 相同。脚本每次都把这个值交给 `meson setup`，构建目录里存的值随之改。
- `-DriverDir` 指定共享契约头 `rk3588gpu_wddm.h`、`rk3588gpu_uapi.h` 所在的 `driver\` 目录，传给 mesa 的选项 `rk3588gpu-driver-dir`，用于按另一棵工作树的内核头编译。不给时不传，构建目录沿用存的值（新目录取 mesa 的缺省：源码树往上三级的 `driver\`）。已配置的目录早于这个选项或存的值不同时，脚本先运行一次 `meson configure` 设这一项：`meson setup` 的增量配置按构建目录里存的选项表核 `-D`，不认没存过的选项，`meson configure` 先重读 `meson.options`。
- `-NoTests` 供生成驱动包的构建使用：`-Dbuild-tests=false`，不编 mesa 单测程序，产物不变。不给时为 `true`。已配置的目录存的值不同时，与 `-DriverDir` 同样先运行一次 `meson configure` 改这一项，不要求 `-Clean`。
- 环境变量 `RK_SCCACHE` 设为 `sccache.exe` 的完整路径时，C/C++ 经 sccache 编译；做法与限制见 [构建的参数与判读](../../../install/package/build/reference.md) 中 `mesa\build.ps1` 一节的"编译缓存"一条。rustc 不经 sccache：meson 直接调用 rustc，`RUSTC_WRAPPER` 只由 cargo 读取。
- 加 `-ConfigureOnly` 只做 `meson setup`，不编译、不拷产物。
- 退出码取 `meson compile`（即 ninja）的退出码；`meson setup` 失败时立即退出并输出 `meson-log.txt` 的路径。
- 编译输出同时写进 `<BuildDir>\opencl-build.log`（UTF-8 无 BOM）。

## 产物目录

编译成功后，脚本把 `RusticlOpenCL*.dll` 拷到：

```
mesa\out\<yyyyMMdd-HHmmss>-opencl\<档>\
```

`<档>` 取 `arm64`、`x64`（llvmpipe 档）、`x64-panfrost`（x64 板用档）或 `x86`。四个档产物同名，目录分开，免得互相覆盖。

同一目录写 `source.txt`，六行，用来核对产物出自哪个提交：

| 行 | 内容 |
|---|---|
| `src` | 源码目录全路径 |
| `head` | `git rev-parse HEAD` |
| `dirty` | 未提交的已跟踪文件数 |
| `arch` | `arm64`、`x64` 或 `x86` |
| `gallium` | `panfrost` 或 `llvmpipe`，即本档编进去的 gallium 驱动 |
| `builddir` | 构建目录全路径 |

编译失败时不拷产物。DLL 名固定为 `RusticlOpenCL`，Windows 上 meson 不加版本后缀（见 `src/gallium/targets/rusticl/meson.build`）。

## 脚本做的环境准备

脚本在本进程内准备环境，不改用户 PATH 与系统设置：

1. 加载 `tools\env-dedup.ps1`，调 `Merge-DuplicateEnvironment` 合并重名的环境变量。
2. 用 `vcvarsall.bat` 导入 VS 环境：arm64 档用 `x64_arm64`，x64 档用 `x64`，x86 档用 `x64_x86`。
3. 把 Python 用户 Scripts 目录前插 PATH（`meson.exe` 在那里）。
4. 把 `%USERPROFILE%\.cargo\bin` 前插 PATH（`rustc.exe`、`bindgen.exe` 在那里，不在用户 PATH）。主机侧的 rustc 由叠加文件的 `rust` 一项按名字写出；arm64 与 x86 两个交叉档构建机侧的 rustc 由 meson 按缺省名 `rustc` 在 PATH 里找，用来编过程宏 `rusticl_proc_macros`，见 [design.md](design.md) 的构建机的 Rust。
5. 设 `LIBCLANG_PATH` 为 x64 LLVM 包的 `bin`。x86 档也用这一份：bindgen 是 x64 主机程序。不设时 bindgen 载入 VS 内置的 libclang 19.1.5，与 LLVM 20.1.8 的头不匹配（核对逻辑见 `tools\opencl\check-toolchain.ps1`）。
6. 把 VS BuildTools 内置的 CMake 与 Ninja 目录前插 PATH，并设 `CMAKE_PREFIX_PATH`、传 `-Dcmake_prefix_path`，都指到本架构的 LLVM cmake 包（x86 档指工具链的 `install\x86`）。理由见 [design.md](design.md) 的 LLVM 怎样找到。
7. 把 `C:\winflexbison` 加进 PATH：开任一 gallium 驱动（panfrost、llvmpipe）就要求 win_flex / win_bison（见 `meson.build`）。
8. 设 `PYTHONUTF8=0`，关掉 Python 的 UTF-8 模式。meson 探测 MSVC 目标的 Rust 时运行 `cl.exe /?`，UTF-8 模式下按 UTF-8 严格解码代码页 936 的输出，配置因 `UnicodeDecodeError` 中断。脚本里的 `meson compile` 按改动重新运行 meson 时继承这一设置；不经脚本、直接运行 `meson` 或 `ninja` 时，调用方同样不要设 `PYTHONUTF8=1`。见 [design.md](design.md) 的构建机的 Rust。
9. 本机没有 `pkg-config` 时，在构建目录生成一个最小替身并前插 PATH。见 [design.md](design.md) 的 pkg-config。

## x64 版 SPIRV-Tools 的补装

mesa 的 CLC 要 SPIRV-Tools 的静态库（见 `meson.build`）。工具链以前只给 ARM64 目标装了 SPIRV-Tools：`install/arm64/lib` 下有 `SPIRV-Tools.lib` 与同组的库，`install/x64/lib` 下只有 `LLVMSPIRVLib.lib`。x64 档的 `pkg_config_libdir` 指向 `install/x64/lib/pkgconfig`，那里没有 `SPIRV-Tools.pc`，因此配置停在 `Dependency "SPIRV-Tools" not found (tried pkg-config and cmake)`。

补装的做法是按[工具链 › ARM64 部分：SPIRV-Tools 与 LLVMSPIRVLib](../toolchain/reference.md#ARM64%20部分：SPIRV-Tools%20与%20LLVMSPIRVLib)的同一组 CMake 参数编一份 x64 的。参数改三处：去掉 `-DCMAKE_SYSTEM_NAME`、`-DCMAKE_SYSTEM_PROCESSOR` 与两个 `CMAKE_*_COMPILER_TARGET`；`-DCMAKE_INSTALL_PREFIX` 改指 `install/x64`。构建目录放在工具链目录之外。源目录与 SPIRV-Headers 都用工具链里已有的那份，不下载。

1. 打开一个 PowerShell 7 窗口，设好变量。构建目录按工作区的临时目录取，不要放进工具链目录。

   ```
   $T  = '<工具链根目录>'   # 例如 <工作区>\tools-dl\opencl-toolchain
   $VS = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
   $L  = "$VS\VC\Tools\Llvm\x64\bin"
   $B  = "$env:TEMP\spirv-tools-x64"
   ```

2. 导入 x64 的 VS 环境，并把 CMake、Ninja 与 clang-cl 所在目录前插 PATH：

   ```
   cmd /d /c "`"$VS\VC\Auxiliary\Build\vcvarsall.bat`" x64 >nul 2>&1 && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
   $env:PATH = "$VS\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;$VS\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;$L;$env:PATH"
   ```

3. 配置。下面用的是 Visual Studio 内置的 clang-cl 19.1.5 与它的 lld-link、llvm-lib。

   ```
   $T_POSIX = $T -replace '\\', '/'
   cmake -G Ninja -S "$T/spirv-tools/SPIRV-Tools-2026.4" -B $B -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_COMPILER=$L/clang-cl.exe" "-DCMAKE_CXX_COMPILER=$L/clang-cl.exe" "-DCMAKE_LINKER=$L/lld-link.exe" "-DCMAKE_AR=$L/llvm-lib.exe" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded "-DSPIRV-Headers_SOURCE_DIR=$T_POSIX/spirv-headers/SPIRV-Headers-496543121ce6419f23d6fa5d7194ba66c36212d2" -DSPIRV_SKIP_EXECUTABLES=ON -DSPIRV_SKIP_TESTS=ON -DSPIRV_WERROR=OFF -DSPIRV_TOOLS_BUILD_STATIC=ON -DBUILD_SHARED_LIBS=OFF "-DCMAKE_INSTALL_PREFIX=$T/install/x64"
   ```

   > 注意：`-DSPIRV-Headers_SOURCE_DIR` 要用正斜杠。反斜杠路径会被 SPIRV-Tools 的 `add_custom_command` 当成转义符，配置报 `Invalid character escape '\F'`。

4. 编译：

   ```
   cmake --build $B
   ```

5. 安装：

   ```
   cmake --install $B
   ```

   结果：`install\x64\lib` 下新增 `SPIRV-Tools.lib`（14,246,970 字节）、`SPIRV-Tools-opt.lib`（23,907,592 字节）、`SPIRV-Tools-link.lib`（1,345,760 字节），以及 `SPIRV-Tools-diff.lib`、`SPIRV-Tools-lint.lib`、`SPIRV-Tools-reduce.lib`、`SPIRV-Tools-shared.lib`。同一次安装还写了 `install\x64\include\spirv-tools\` 的头文件、`install\x64\lib\pkgconfig\SPIRV-Tools.pc`（`Version: 2026.4.1`）、`install\x64\SPIRV-Tools*\cmake\` 的 CMake 包，以及 `install\x64\bin\SPIRV-Tools-shared.dll`。

6. 核对机器类型：

   ```
   dumpbin /headers $T\install\x64\lib\SPIRV-Tools.lib | Select-String 'machine'
   ```

   结果：`8664 machine (x64)`。`SPIRV-Tools-opt.lib` 与 `SPIRV-Tools-link.lib` 同为 `8664`。

这一步改动了工具链目录 `<工作区>\tools-dl\opencl-toolchain\`：只在 `install\x64` 下新增文件，没有改动已有的文件。原有的 `install\x64\lib\LLVMSPIRVLib.lib`、`install\x64\lib\pkgconfig\LLVMSPIRVLib.pc`、`install\x64\bin\llvm-spirv.exe` 内容不变。

补装后重新运行 `pwsh -NoProfile -File tools\opencl\check-toolchain.ps1`，末行仍是 `OPENCL-TOOLCHAIN: OK`。这个脚本核对的是 ARM64 的 SPIRV-Tools 静态库与 x64 的 `llvm-spirv.exe`，不查 x64 版 SPIRV-Tools，因此补装不改变它的结论。
