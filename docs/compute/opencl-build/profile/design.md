# 构建档的设计

- 文档号：`CMP-BLD-PROF`。

本文件写四档 meson 参数的取值理由、叠加机器文件新增的交叉项、链接器与资源编译器的换法，以及 LLVM 与 pkg-config 的查找方式。

## 概述

四档共用 `mesa/build-opencl.ps1`：脚本按 `-Arch` 与 `-Gallium` 选档（arm64、x64 的 llvmpipe 档、x64 的 panfrost 档、x86 的 panfrost 档），准备环境、拼 meson 参数、编译并把产物拷到输出目录。rusticl 需要的工具与库由[工具链](../toolchain/README.md)（CMP-BLD-TOOL）在电脑上备齐，脚本用检查脚本核对后调用。

选档规则：`-Arch arm64` 恒为 panfrost（板上的设备靠它，显式传别的 gallium 驱动时脚本报错）；`-Arch x64` 用 `-Gallium` 选，缺省 `llvmpipe`，`panfrost` 是板用档；`-Arch x86` 也恒为 panfrost（32 位进程用的实体，与 arm64 同一个理由）。两个 x64 档共用同一份原生机器文件，只差 meson 的驱动参数。

## meson 参数为什么这么取

表中的取值按档列出：arm64 / x64（llvmpipe）/ x64-panfrost。x86 档的取值与 arm64 档逐项相同（两者都是 panfrost 板用档），表里不单列。

| 参数 | 取值（arm64 / x64 / x64-panfrost） | 理由 |
|---|---|---|
| `-Dgallium-rusticl` | `true` / `true` / `true` | 编 rusticl 前端本体 |
| `-Dllvm` | `enabled` / `enabled` / `enabled` | 开 rusticl 就有 CLC，CLC 强制要 LLVM；LLVM 不开时 mesa 直接报错 |
| `-Dshared-llvm` | `disabled` / `disabled` / `disabled` | Windows 上缺省静态链接 LLVM；显式关掉动态 LLVM，免得找 `LLVM-C.dll` |
| `-Dspirv-tools` | `enabled` / `enabled` / `enabled` | CLC 要 SPIRV-Tools（≥ 2024.1）；不开时选项被强制打开 |
| `-Dstatic-libclc` | `all` / `all` / `all` | 把 libclc 的两个 `.spv` 编进 DLL，运行时不找外部 `.spv` 文件 |
| `-Dmesa-clc` | `system` / `auto` / `system` | arm64 与 x64-panfrost 档同时给了 `pan-precomp-dir`，`system` 下不再强求系统的 `mesa_clc` 与 `vtn_bindgen2`；x64 的 llvmpipe 档没有那两项，`system` 会报 `Program 'mesa_clc' not found`，因此用 `auto`——`auto` 下 rusticl 一样把 CLC 打开 |
| `-Dgallium-drivers` | `panfrost` / `llvmpipe` / `panfrost` | arm64 与 x64-panfrost 档采用 Mali-G610 的 gallium panfrost；x64 的 llvmpipe 档没有硬件，用软件驱动自测 |
| `-Dvulkan-drivers` | `panfrost` / 空 / `panfrost` | 板用档必须留着 panfrost：`panthor-win` 要求同时开 PanVK，空着会丢 winshim include、WDDM kmod 后端与 `HAVE_LIBDRM`，gallium 侧编不过；x64 的 llvmpipe 档不用 Vulkan |
| `-Dpanthor-win` | `enabled` / `disabled` / `enabled` | 只服务 PanVK 的 WDDM 后端，板用档要它，llvmpipe 档不要 |
| `-Dpan-precomp-dir` | `mesa\pregen` / 不传 / `mesa\pregen` | 用仓库里预生成的 libpan/libpoly 产物，免得构建期找 `mesa_clc` 与 `panfrost_compile` |
| `-Dpanthor-win-shim-dir` | `mesa\winshim` / 不传 / `mesa\winshim` | PanVK 与 panfrost 用的 POSIX/libdrm 头替身目录 |
| `-Dgallium-rusticl-enable-drivers` | `auto,panfrost` / 不传 / `auto,panfrost` | 板上的设备由 pipe-loader 的 WDDM 后端报成 panfrost，rusticl 的缺省名单 `auto` 里没有它，点名启用 |
| `-Dmicrosoft-clc` / `-Dspirv-to-dxil` | `disabled` / `false` | 与现有 Vulkan 档同口径，不用微软的 DXC |
| `-Dbuild-tests` | `true` / `true` / `true` | 与现有档一致，保留 mesa 单元测试目标 |
| `-Dshader-cache` | `enabled` / `enabled` / `enabled` | 打开 mesa 的磁盘着色器缓存：rusticl 自己的缓存（OpenCL C 到 SPIR-V）与屏的缓存（SPIR-V 到 NIR、GPU 二进制）都要它；关掉时 `disk_cache_create` 是回空的桩函数，两份缓存都不建。屏的缓存的打开时机见 [rusticl 的磁盘着色器缓存](../../rusticl-win/disk-cache/design.md) |
| `-Dzlib` | `enabled` / `enabled` / `enabled` | 开 `shader-cache` 时 mesa 要求至少一个压缩库，没有时配置报 `Shader Cache requires compression`（`meson.build`）；取 zlib 与 `mesa/build.ps1` 的主档相同，`-Dzstd` 仍关。构建用 `--wrap-mode=nodownload`，zlib 由 `subprojects\zlib.wrap` 与源码树 `subprojects\packagecache` 里的源码包解出，脚本在 `meson setup` 之前用 `mesa/tools/zlib-packagecache.ps1` 核对这两个文件 |

这些参数的缺省与取值范围见 mesa 的 `meson.options` 与 `meson.build`；`-Dmicrosoft-clc`、`-Dbuild-tests` 的口径取自 `mesa/build.ps1`。

其余参数（`-Dopengl=false`、`-Dgles*`、`-Dgbm`、`-Dglx`、`-Dzstd`、`-Dexpat`、`-Dxmlconfig`、`-Dvalgrind`、`-Dlibunwind`、`-Dperfetto`、`-Dvulkan-layers`、`-Dtools`、`-Dvideo-codecs`、`-Dgallium-va`）的取值与 `mesa/x4-panfrost.ps1` 的 panfrost 主档相同，写在 `mesa/build-opencl.ps1`。取值理由与 Vulkan 档同口径：这些都是本档不用的组件（OpenGL、EGL、GBM、GLX、zstd、Vulkan 层与工具），关掉可减少依赖与构建时间。

早先配置的构建目录把 `shader-cache` 与 `zlib` 存成 `disabled`。构建目录里有 `build.ninja`（已配置）时，脚本读 `meson-info\intro-buildoptions.json` 里这两项与 `rk3588gpu-driver-dir`（给了 `-DriverDir` 时）的存值；`shader-cache` 或 `zlib` 不是 `enabled`、或 `rk3588gpu-driver-dir` 与本次不同的，在 `meson setup` 之前合成一次 `meson configure` 只改这几项，其余存的选项不动。该文件缺失或读不出时按"没存过"处理，同样改。存值都已符合时不运行 `meson configure`。做法与 `mesa/build.ps1` 相同。

## 叠加机器文件新增的交叉项

三个叠加文件写下面五项，另加链接器与资源编译器两项，见[链接器与资源编译器](#链接器与资源编译器)。其余项仍由 `cross/aarch64-clangcl.txt`、`cross/win-x64-clangcl.ini`、`cross/i686-clangcl.txt` 决定。

| 项 | 位置 | 含义与理由 |
|---|---|---|
| `rust` | `[binaries]` | `['rustc', '--target', <三元组>, '-C', 'target-feature=+crt-static']`。rustc 在 `%USERPROFILE%\.cargo\bin`，写名字靠脚本前插的 PATH 找到。`--target` 是交叉目标（arm64 档 `aarch64-pc-windows-msvc`，两个 x64 档 `x86_64-pc-windows-msvc`，x86 档 `i686-pc-windows-msvc`）。`-C target-feature=+crt-static` 把 Rust 的 msvc 目标从动态 CRT 改成静态 CRT，理由见 [testing.md](testing.md) 的三项核对结果。 |
| `bindgen` | `[binaries]` | 只写名字 `bindgen`（`build-opencl.ps1` 把 `%USERPROFILE%\.cargo\bin` 或 `%CARGO_HOME%\bin` 前插进 PATH，与 `rustc` 同口径）。rusticl 用 meson 的 `rust.bindgen()` 生成 OpenCL 绑定，mesa 用 `find_program('bindgen')` 找它并要求 ≥ 0.71.1（本机 0.73.2）。见 `meson.build` 与 `src/gallium/frontends/rusticl/meson.build`。 |
| `pkg-config` | `[binaries]` | 只写名字 `pkg-config`。交叉构建时 meson 只在机器文件里写了名字才去 PATH 找 pkg-config；x64 档写它是为了四档口径一致。 |
| `cmake` | `[binaries]` | VS BuildTools 内置的 `cmake.exe` 全路径。mesa 在 Windows 上经 cmake 包找 LLVM（见 `meson.build`），而交叉构建时 meson 也不在 PATH 里找 cmake。 |
| `pkg_config_libdir` | `[properties]` | pkg-config 的 `.pc` 搜索目录，meson 把它设成 `PKG_CONFIG_LIBDIR`。arm64 档两个目录：`install/arm64/lib/pkgconfig`（LLVMSPIRVLib、SPIRV-Tools）、`install/libclc/share/pkgconfig`（libclc）。x86 档同形，把 arm64 换成 `install/x86`。两个 x64 档：`install/x64/lib/pkgconfig`、`install/libclc/share/pkgconfig`。机器文件逐行解析，数组写在一行里。 |
| `bindgen_clang_arguments`（只有 x86 档） | `[properties]` | `['--target=i686-pc-windows-msvc']`。bindgen 用 clang 解析头文件，不写这一项时按主机的 x64 目标解析，生成的类型宽度与对齐是 64 位的，编 32 位目标时布局全错。meson 在机器文件里给了 `--target` 时不再从 rustc 的命令行推断（见 meson 的 `modules/rust.py`），因此这一项直接决定 bindgen 看到的目标。 |

## 构建机的 Rust

rusticl 的过程宏 `rusticl_proc_macros`（`src/gallium/frontends/rusticl/meson.build` 的 `rust.proc_macro`）在构建机上编译：编出的 DLL 由 rustc 在构建机上加载运行。因此除主机的 Rust 外，还要构建机的 Rust 编译器。

- mesa 顶层 `meson.build` 照上游写 `add_languages('rust', required: true)`，不写 `native:` [参考: 上游 mesa meson.build:946]。meson 把不写 `native:` 的 `add_languages` 当作主机与构建机都加：主机侧必须找到，构建机侧找不到时只记一行日志、配置继续 [参考: mesonbuild/interpreter/interpreter.py:1459-1468]。setup 因此输出一行 `WARNING: add_languages is missing native:, assuming languages are wanted for both host and build.`，上游同样有这一行，忽略。
- 只给主机加（写 `native: false`），或构建机侧找不到 rustc 时，arm64 与 x86 两个交叉档的配置停在 `ERROR: No build machine compiler for 'src/gallium/frontends/rusticl/proc/lib.rs'` [参考: mesonbuild/build.py:1240]。
- 交叉档的构建机文件 `cross/build-x64-clangcl.txt` 不写 `rust`。meson 在构建机上按缺省名 `rustc` 到 PATH 里找 [参考: mesonbuild/compilers/detect.py:73]，找到脚本前插的 `%USERPROFILE%\.cargo\bin\rustc.exe`。命令不带 `--target`，编出 rustc 的缺省目标 `x86_64-pc-windows-msvc`；链接器取构建机 C 编译器的链接器，即该文件 `c_ld` 写的 VS 内置 `lld-link.exe`。
- 构建机文件不加 `rust` 一项：值与缺省名相同；机器文件是 `build.ninja` 的重新生成依赖，改它会使引用它的全部构建目录（含 `mesa/build.ps1` 的 ARM64 各档）在下次编译时重新运行 meson。
- 两个 x64 档是原生构建，构建机就是主机，构建机侧与主机侧用叠加文件 `cross/opencl-rust-x64.ini` 的同一个 `rust`。
- meson 探测 `*-pc-windows-msvc` 目标的 Rust 时，为取链接器先运行 PATH 上的 `cl.exe /?` [参考: mesonbuild/compilers/detect.py:1121-1125]。主机侧每档都走这一步，x64 档的构建机侧也走。cl.exe 按控制台代码页写输出，中文系统是 936；Python 处于 UTF-8 模式（`PYTHONUTF8=1`）时 meson 按 UTF-8 严格解码这段输出 [参考: mesonbuild/utils/universal.py:1955]，配置在 `add_languages('rust')` 一行因 `UnicodeDecodeError` 中断；不处于 UTF-8 模式时按替换字符解码 [参考: mesonbuild/utils/universal.py:1986]，探测照常。因此脚本固定设 `PYTHONUTF8=0`。主机侧在构建机侧之前探测，写 `native: false` 去掉构建机侧的探测避不开这一中断。

## 链接器与资源编译器

四档都要换掉 VS 内置的链接器，x64 与 x86 档还要指定资源编译器。三项都写在叠加文件里：

| 项 | 取值（四档） | 为什么 |
|---|---|---|
| `c_ld`、`cpp_ld` | 工具链里 LLVM 20.1.8 x64 包的 `bin\lld-link.exe` | VS 2022 内置的 lld 是 19，解不了 rustc 打进 `librusticl.a` 的 raw-dylib 导入成员（成员名形如 `bcryptprimitives.dll`），链接报 `lld-link: error: librusticl.a(bcryptprimitives.dll): .idata$4 should not refer to special section 0`。LLVM 20 的 lld-link 修掉了这个缺陷（llvm-project #122811、#123916），因此四档都改用工具链内置的 lld-link，不另装。这一项必须写单个程序路径：写成包含 `-flavor` 的数组时，meson 把整个列表写进 CMake 的 `CMAKE_LINKER`，LLVM 的 cmake 查找因此失败。 |
| `windres`（x64 与 x86 档） | x64 档是 VS 内置的 `VC\Tools\Llvm\x64\bin\llvm-rc.exe`，x86 档是工具链 LLVM 20.1.8 x64 包的 `bin\llvm-rc.exe` | 版本资源 `RusticlOpenCL.rc` 要资源编译器。不写这一项时 meson 退到 PATH 里先找到的 SDK `rc.exe`，它的包装把 clang-cl 的 `--target=...` 当成 rc.exe 的参数，报 `RC1106 invalid option`。x64 档的值与 ARM64 交叉档已有的 `windres` 是同一个程序；x86 档的 `cross/i686-clangcl.txt` 写的是 VS 自带的那份（LLVM 19），叠加文件把它换成与 `c_ld` 同版本的 20.1.8。四档都落在同一条资源编译路径上。 |

理由写在 `mesa/cross/opencl-rust-arm64.txt` 的 `c_ld` 注释与 `mesa/cross/opencl-rust-x64.ini`、`mesa/cross/opencl-rust-x86.txt` 的 `c_ld`、`windres` 注释里。

x86 档另有一个只属于 32 位的链接参数，写在 mesa 的 rusticl 目标里，不写在叠加文件里：`/safeseh:no`。原因：x86 的 lld-link 见到 `/dynamicbase`（`meson.build` 加的工程级链接参数）就默认打开 `/safeseh`，而 rustc 打进 `librusticl.a` 的 raw-dylib 导入成员没有 SEH 记录，链接报

```
lld-link: error: /safeseh: bcryptprimitives.dll is not compatible with SEH
lld-link: error: /safeseh: api-ms-win-core-synch-l1-2-0.dll is not compatible with SEH
```

这些成员只是导入描述，不含代码；关掉 `/safeseh` 只是不写安全异常处理表，异常仍按 SEH 展开。放在 `src/gallium/targets/rusticl/meson.build` 里而不写进叠加文件，是因为叠加文件的多份叠加是整项覆盖而不是追加：写 `c_link_args` 要把 `cross/i686-clangcl.txt` 的四项原样抄一遍，改一处就要改两个地方。目标里的条件限定 `host_machine.system() == 'windows' and host_machine.cpu_family() == 'x86' and cc.get_argument_syntax() == 'msvc'`，arm64、两个 x64 档与其它平台的链接参数不受影响。

## LLVM 怎样找到

- Windows 上 mesa 用 `method: 'auto'` 查 LLVM，可以采用 cmake 包（见 `meson.build`）。
- ARM64 包的 `llvm-config.exe` 是 ARM64 程序，x64 主机上不能运行，因此交叉档只能采用 cmake 包 `lib\cmake\llvm`。
- meson 的 cmake 依赖只从 `-Dcmake_prefix_path` 拿 `CMAKE_PREFIX_PATH`，不读同名环境变量，因此脚本传 `-Dcmake_prefix_path=<本架构 LLVM 包>`，同时把同名环境变量设上。
- 四档配置成功后都输出 `Run-time dependency LLVM (modules: …) found: YES 20.1.8`，模块表里含 CLC 需要的 `all-targets`、`windowsdriver`、`frontendhlsl`、`libdriver`、`lto` 等。x86 档的 cmake 包来自工具链自编的 `install\x86`，不是 LLVM 的发布包。
- setup 阶段会出现成串的 `WARNING: CMake: Dependency -delayload:shell32.dll for LLVM was not found`。原因是 LLVM 包把 `/DELAYLOAD` 写进了 INTERFACE 链接库，meson 当依赖名解析。mesa 已经给 MSVC 链接加了 `/ignore:4199` 压掉对应的警告，这两条不影响配置结果。

## pkg-config

- mesa 的 CLC 依赖里，LLVMSPIRVLib、SPIRV-Tools、libclc 都只有 `.pc` 文件，用 pkg-config 查（见 `meson.build`）。
- 本机没有 `pkg-config` 可执行文件（PATH、VS、Git、工具链目录里都没有），工具链只给了 `.pc` 文件。
- 脚本在这种情况下于 `<BuildDir>\pkgconfig-shim\` 生成两个文件：`pkg-config.py` 是只实现 meson 用到的那几条命令的最小替身（`--version`、`--modversion`、`--cflags`、`--libs`、`--variable`、`--print-variables`、`--exists`），`pkg-config.cmd` 用固定的 python 路径调它；然后把该目录前插 PATH。
- 装了真 pkg-config 的机器上脚本跳过这一步，`[binaries]` 里的名字会找到真程序。
- 替身只解析 `.pc` 的字段与 `${var}` 替换，不实现版本约束语法（`>= 1.2` 之类由 meson 自己比较 Version 字段），也不做 sysroot。

## 依赖的原因

- 四档的参数取值要按[工具链](../toolchain/README.md)（CMP-BLD-TOOL）备齐的库来填：两份 LLVM 发布包的 cmake 包、工具链自编的 `install\x86` LLVM 包、libclc 与 SPIRV-Tools 的 `.pc` 目录、`llvm-spirv.exe` 的位置都由工具链决定。当工具链没有备齐这些库时，四档的 `meson setup` 停在对不上依赖，本模块的参数与机器文件也无从取值。因此本模块在工具链完成之前无法实现，也无法上板验证。
- 四档的构建结论取决于 [rusticl Windows 移植](../../rusticl-win/README.md)（CMP-RCL）能不能编出完整的静态库。当移植未编通时，`librusticl.a` 是不完整的，DLL 链接失败，四档的构建通过与否没有可判定的结果。因此在移植完成之前，本模块只能核对配置阶段，无法给出四档的上板验证结论。

## 源码树与 pregen、winshim 的位置

rusticl 的 C 绑定由 bindgen 生成。`rust.bindgen` 用 `output_inline_wrapper` 把头文件 `rusticl_mesa_bindings.h` 生成一对文件：`.rs` 与 `.c`。生成的 `.c` 第 1 行按"构建目录到源码树"的相对路径 include 源目录里的同名头，形如 `../../src/<名字>/src/gallium/frontends/rusticl/rusticl_mesa_bindings.h`。路径里的两个 `..` 从构建目录回到 mesa 目录。

编译这个 `.c` 时，搜索路径里必须有一个目录，它的"往上两级"正好是同一个 mesa 目录，这个 include 才解得开。板用档的 `-Dpanthor-win-shim-dir` 就是这样一个目录：winshim 在 `<mesa>\winshim`，传进 `-I` 的是 `<mesa>\winshim\include`，它的 `..\..` 就是那个 mesa 目录。

因此 winshim 要和源码树同属一个 mesa 目录。脚本按源码树的位置取 winshim：源码树在 `<mesa>\src\<名字>` 下时取往上两级的 mesa 目录，其余情况取脚本自己所在的 mesa 目录。取往上两级之前，脚本还要求那个目录下有 `winshim\include` 与 `pregen`；缺一个就改取脚本自己所在的 mesa 目录。构建脚本可能在主仓库的工作树里运行，而 `-Src` 指向主仓库的 `mesa\src\` 下的源码树（工作树里没有 `mesa\src\`），这一条就决定取值。

pregen 没有这条约束，`-PregenDir` 不给时取脚本自己所在 mesa 目录的 `pregen`，与 `mesa\build.ps1` 相同。pregen 由 mesa 源码里的 libpan 内核生成，随本仓库这条分支与配对的 mesa 分支一起更新；在另开的 git 工作树里运行脚本时，取源码树往上两级的那一份会取得主仓库工作区的 pregen，它可能早于这棵工作树配对的 mesa 分支，编 PanVK 时报 `invalid application of 'sizeof' to an incomplete type 'struct panlib_istat_instance_offsets_args'` 一类错误。

取错时构建停在：

```
src/gallium/frontends/rusticl/rusticl_mesa_bindings.c(1,10): fatal error: '../../src/<名字>/src/gallium/frontends/rusticl/rusticl_mesa_bindings.h' file not found
```

而这个头文件在源码树里是存在的。llvmpipe 档不传 `-Dpanthor-win-shim-dir`，只有板用档（arm64 档与 x64 板用档）受这条约束。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 四档都改用工具链内置的 lld-link 20 | 当链接 `librusticl.a` 里的 raw-dylib 导入成员时，VS 内置的 lld 19 报 `.idata$4 should not refer to special section 0`。因此换用修掉了该缺陷（llvm-project #122811、#123916）的 lld-link 20，不另装。 | 用 VS 内置 lld 19：链接失败。 | 见 `mesa/cross/opencl-rust-arm64.txt` 的 `c_ld` 注释 |
| `c_ld` 写单个程序路径 | 当 `c_ld` 写成包含 `-flavor` 的数组时，meson 把整个列表写进 CMake 的 `CMAKE_LINKER`，LLVM 的 cmake 查找因此失败。因此只写 `lld-link.exe` 一个路径。 | 写成数组：LLVM cmake 查找失败。 | 见 `mesa/cross/opencl-rust-x64.ini` 的 `c_ld` 注释 |
| 交叉档采用 cmake 包找 LLVM | 当用交叉档时，ARM64 的 `llvm-config.exe` 在 x64 主机上不能运行。因此配置采用 cmake 包 `lib\cmake\llvm`，并传 `-Dcmake_prefix_path`。x86 档同理，它的包在工具链的 `install\x86\lib\cmake\llvm`。 | 用 `llvm-config`：x64 主机无法运行 ARM64 程序。 | 见 `meson.build` 的 LLVM 查找 |
| x64 与 x86 档在叠加文件里指定 `windres` | 不指定时 meson 退到 PATH 里先找到的 SDK `rc.exe`，它的包装把 clang-cl 的 `--target=...` 当成 rc.exe 的参数，报 `RC1106 invalid option`。因此指定 `llvm-rc.exe`，与 ARM64 档同一条资源编译路径。 | 不指定 `windres`：资源编译报 `RC1106`。 | 见 `mesa/cross/opencl-rust-x64.ini`、`mesa/cross/opencl-rust-x86.txt` 的 `windres` 注释 |
| x86 档在叠加文件里指定 bindgen 的 clang 目标 | bindgen 用 clang 解析头，不给 `--target` 时按主机的 x64 解析，生成的 `usize`、指针宽度与对齐都是 64 位的，编 32 位目标时布局全错。因此在 `[properties]` 写 `bindgen_clang_arguments = ['--target=i686-pc-windows-msvc']`。 | 不写这一项：bindgen 按 x64 目标生成，32 位编不过。 | 见 `mesa/cross/opencl-rust-x86.txt` 的注释 |
| Rust 加 `-C target-feature=+crt-static` | 不加开关时 rustc 链出的 ARM64 DLL 依赖 `VCRUNTIME140.dll` 与 `api-ms-win-crt-*`，与 mesa 的 `/MT` 不一致。加开关后 DLL 不依赖任何 CRT 的 DLL。因此三个叠加文件都包含这个开关。 | 不加开关：CRT 依赖与 mesa 不一致。 | 结果见 [testing.md](testing.md) |
| x86 档加 `/safeseh:no`，写在 rusticl 目标里 | x86 的 lld-link 见到 `/dynamicbase` 就默认打开 `/safeseh`，而 rustc 打进 `librusticl.a` 的 raw-dylib 导入成员没有 SEH 记录，链接报 `/safeseh: bcryptprimitives.dll is not compatible with SEH`。这些成员只是导入描述，关掉它不写安全异常处理表，异常仍按 SEH 展开。写在目标里而不是叠加文件里：叠加文件覆盖整项 `c_link_args`，会把 `cross/i686-clangcl.txt` 的四项抄一遍。 | 写进叠加文件的 `c_link_args`：要重复基础文件四项，两处易走岔。关掉 `/dynamicbase`：少了 ASLR，不合规。 | 见 `src/gallium/targets/rusticl/meson.build` 的注释 |
| `add_languages('rust')` 照上游不写 `native:` | 过程宏 `rusticl_proc_macros` 在构建机上编译并由 rustc 加载运行，交叉档要构建机的 Rust。构建机的 rustc 由脚本前插 PATH 的 `%USERPROFILE%\.cargo\bin` 给出，构建机文件不另写。 | 写 `native: false` 只给主机加：arm64 与 x86 档配置报 `No build machine compiler`。在构建机文件写 `rust = 'rustc'`：值与缺省名相同，改机器文件会使全部引用它的构建目录重新配置。 | 见上文构建机的 Rust；mesa 顶层 `meson.build` 的 Rust 一段 |
| 脚本固定设 `PYTHONUTF8=0` | meson 探测 MSVC 目标的 Rust 时运行 `cl.exe /?`，Python 处于 UTF-8 模式时按 UTF-8 严格解码代码页 936 的输出，配置因 `UnicodeDecodeError` 中断。关掉 UTF-8 模式后按替换字符解码，与不设该变量时相同。 | 写 `native: false` 少探测一次：主机侧仍探测、仍中断，且交叉档失去构建机的 Rust。改控制台代码页：改的是调用方终端的状态。 | 见 `mesa/build-opencl.ps1` 第 2 段的注释 |
