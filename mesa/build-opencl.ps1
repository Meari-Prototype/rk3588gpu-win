# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  gpu-win OpenCL 档（mesa 的 rusticl 前端）构建：vcvarsall → meson setup →（可选）meson compile → 拷产物。

.DESCRIPTION
  -Arch arm64 ：ARM64 交叉档，给开发板用。cross\aarch64-clangcl.txt + cross\build-x64-clangcl.txt +
                叠加 cross\opencl-rust-arm64.txt。gallium 驱动 panfrost（WDDM kmod 后端），Vulkan 档
                panfrost（panthor-win 要靠它，见 mesa\build.ps1 注释），开 rusticl 与 CLC。
  -Arch x64   ：x64 原生档，只在电脑上自测（llvmpipe 软件驱动）。cross\win-x64-clangcl.ini +
                叠加 cross\opencl-rust-x64.ini。不开 Vulkan，不开 panthor-win。
  -Arch x64 -Gallium panfrost：x64 的板用档，参数与 arm64 档同一组（Vulkan panfrost、panthor-win、
                pan-precomp-dir、panthor-win-shim-dir、rusticl 的驱动名单含 panfrost），机器文件仍是 x64
                原生那两个。产物是驱动包里的 x64 实体：不带 llvmpipe，导出才与 ARM64 实体相同；带 llvmpipe
                的档多两个 LLVM JIT 导出（__jit_debug_descriptor、__jit_debug_register_code），垫片核对不过。
  -Arch x86   ：x86 交叉档（vcvarsall x64_x86），给 32 位进程用，是驱动包里的 x86 实体。cross\i686-clangcl.txt
                + 叠加 cross\opencl-rust-x86.txt + 构建机的 cross\build-x64-clangcl.txt。参数与两个板用档同一组
                （panfrost）。32 位 Windows 上 OpenCL 的入口是 __stdcall，rusticl 的入口按 extern "system" 写。

  四档都开 rusticl 与 CLC，所以都要 LLVM：-Dllvm=enabled -Dshared-llvm=disabled -Dspirv-tools=enabled
  -Dstatic-libclc=all。理由：开 rusticl 时 with_clc 恒为真（meson.build 的 with_clc 判定段），CLC 要
  LLVM（meson.build 中以 with_clc 启用 with_llvm 的一段）、LLVMSPIRVLib 与 SPIRV-Tools（meson.build 中 with_clc
  下的两个依赖）；libclc 的 .spv 编进 DLL 后运行时不找 .spv 文件（meson.options 的 static-libclc 选项）。

  环境准备照 mesa\build.ps1：tools\env-dedup.ps1 的 Merge-DuplicateEnvironment、vcvarsall、
  Python 用户 Scripts 前插 PATH。另外四样只在 OpenCL 档需要：
    * %USERPROFILE%\.cargo\bin 前插 PATH（rustc、bindgen 在那里，不在用户 PATH）。主机侧的 rustc 由叠加机器文件
      按名字写出；交叉档（arm64、x86）构建机侧的 rustc 由 meson 按缺省名 rustc 在 PATH 里找，rusticl 的过程宏
      rusticl_proc_macros 在构建机上编、由 rustc 加载运行，要用它；
    * PYTHONUTF8=0：meson 探测 MSVC 目标的 Rust 时运行 cl.exe，Python 处于 UTF-8 模式时按 UTF-8 严格解码
      cl.exe 按控制台代码页（中文系统 936）写出的输出，配置因 UnicodeDecodeError 中断（cl.exe 按控制台代码页写出的输出按 UTF-8 解码会失败）；
    * LIBCLANG_PATH 指向 x64 LLVM 包的 bin（不设时 bindgen 会载入 VS 自带的 libclang 19）；
    * CMAKE_PREFIX_PATH 指向本架构的 LLVM cmake 包（Windows 上 mesa 用 cmake 方式找 LLVM，
      ARM64 包的 llvm-config.exe 在 x64 主机上跑不了）。
  本机没有 pkg-config 可执行文件时，脚本在构建目录里生成一个最小替身并前插 PATH（见
  docs/compute/opencl-build/profile/README.md 的"pkg-config"一节）。

  工具链根目录（LLVM、libclc 与 SPIR-V 库）取环境变量 RK3588GPU_TOOLS_DL 下的 opencl-toolchain，不设时取
  <仓库根>\..\tools-dl\opencl-toolchain。叠加机器文件 cross\opencl-rust-* 不能读环境变量，脚本把这个位置写进
  <BuildDir>\meson-private\opencl-toolchain.ini（只有 [constants] 的 toolchain 一项），叠加在 opencl-rust-* 之后。
  meson 只在第一次配置时登记机器文件，已配置的目录换工具链位置要加 -Clean。

  -ConfigureOnly：只做 meson setup，不编译、不拷产物。
  缺省增量构建：构建目录已配置时 meson setup 只把本次的 -D 选项交给 meson configure，不清空目录，
  meson compile 只重编改过的源文件。-Clean 先删掉整个构建目录（目录里须有 meson-private\，即确是 meson
  构建目录），再重新配置并全量编译；不用 meson setup --wipe，因为它连同第 3 步放进构建目录的 pkg-config
  替身一起删掉，配置时就找不到 pkg-config。
  构建名额：meson setup 之前取全机构建名额（tools\lib\build-queue.ps1），meson compile 结束后释放。
  不带 -ConfigureOnly 时：meson compile 的输出同时写进 <BuildDir>\opencl-build.log（UTF-8 无 BOM），
  退出码取 ninja 的；编过之后把 RusticlOpenCL*.dll 拷到 mesa\out\<yyyyMMdd-HHmmss>-opencl\<架构>\，
  并写 source.txt（源码目录、HEAD、未提交改动数、架构、构建目录）。编译失败不拷产物。

  环境变量 RK_SCCACHE：值为 sccache.exe 的完整路径，设了就用它经 sccache 编译 C/C++。不设且 GPUWIN_SCCACHE 不为 0
  时（已配置且没用 sccache 的目录除外，GPUWIN_SCCACHE=1 时也找），先找工作区（本仓库的上两级目录）的
  tools-ext\sccache\0.20.1\，再按 PATH 找 sccache；都找不到时不经 sccache，构建照常。缓存目录与
  mesa\build.ps1 相同：优先读环境变量 SCCACHE_DIR，不设时用 %LOCALAPPDATA%\rk3588gpu\sccache（用工作区自带的
  tools-ext\sccache 且工作区有 cache\sccache 时沿用工作区目录），上限 50 GB。接入方式与限制同 mesa\build.ps1 的 RK_SCCACHE 一段：
  机器文件复制到构建目录的 meson-private\sccache-<原名>.ini，c、cpp 两项的命令最前插入 sccache.exe 的完整路径；
  已配置的目录在开与不开之间切换要加 -Clean。rustc 不经 sccache：meson 直接调用 rustc，RUSTC_WRAPPER 只由
  cargo 读取；meson 的 rust 一项写 'sccache' 时也只把它去掉、不接入（mesonbuild\compilers\detect.py 的
  detect_rust_compiler 丢弃 _get_compilers 返回的编译器缓存）。

  四档的现状写在 docs/compute/opencl-build/profile/README.md。x64 档要的 x64 版 SPIRV-Tools 静态库原先
  工具链里没有，配置会停在 `Dependency "SPIRV-Tools" not found`；补装命令见那份文档的
  "x64 版 SPIRV-Tools 的补装"一节，装好之后四档的 setup 都通过。

.PARAMETER Arch
  arm64、x64 或 x86，缺省 arm64。
.PARAMETER Gallium
  x64 档的 gallium 驱动：llvmpipe（缺省，电脑上自测用）或 panfrost（板用档）。只对 x64 有效；
  arm64 与 x86 两个档只有 panfrost 一种。
.PARAMETER Src
  源码目录，缺省 src\mesa-26.0.8（与 mesa\build.ps1 的缺省相同）。相对路径按当前目录解析。
.PARAMETER BuildDir
  构建目录，缺省 build\s14cl-<架构>。相对路径按当前目录解析。
.PARAMETER Jobs
  并行编译数，传给 meson compile -j；缺省 0 表示由 meson 按逻辑核数决定。
.PARAMETER ConfigureOnly
  只做 meson setup。
.PARAMETER Clean
  删掉构建目录后重新配置、全量编译。
.PARAMETER NoTests
  生成驱动包的构建用：-Dbuild-tests=false，不编上游与本项目的 mesa 单测程序（nir_tests 等），省掉它们的编译时间；
  驱动产物不变。不给时与之前相同（-Dbuild-tests=true）。已配置的构建目录里存的值与本次不同时，先运行一次
  meson configure 只改这一项，不要求 -Clean。
.PARAMETER Release
  出包档的用户态驱动（正式驱动包里的 OpenCL 件）：meson 改用 --buildtype=release 与 -Db_ndebug=true，编译时
  定义 NDEBUG。NDEBUG 同时关掉 assert 与 NIR 每个 pass 之后的校验（mesa 的 nir.h 把 nir_validate_shader 等编成
  空函数）。开发档（不给本开关）仍用 --buildtype=debugoptimized：断言与逐 pass 校验都开着，便于定位。已配置的
  构建目录里存的 buildtype/b_ndebug 与本次不同时，先运行一次 meson configure 只改这两项（不必 -Clean）。
.PARAMETER DriverDir
  共享契约头（rk3588gpu_wddm.h、rk3588gpu_uapi.h）所在的 driver\ 目录，传给 mesa 的 -Drk3588gpu-driver-dir，
  用于按另一棵工作树的内核头编译。不给时不传，构建目录沿用已存的值。构建目录早于这个选项（没存过）或存的值
  不同时，先运行一次 meson configure 设这一项：meson setup 的增量配置按目录里存的选项表核 -D，不认没存过的
  选项；meson configure 先重读 meson.options。
.PARAMETER PregenDir
  预编译内核目录（pan-precomp-dir），只对 panfrost 档有效。不给时取本脚本所在 mesa 目录下的 pregen\（与
  mesa\build.ps1 相同：pregen 由 mesa 源码里的 libpan 内核生成，与本仓库这条分支配对的 mesa 分支一致）；要用
  另一棵工作树重出的那一份时用它指定。

.EXAMPLE
  pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch arm64 -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\s14cl-arm64
  pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\s14cl-x64 -ConfigureOnly
  pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64 -Gallium panfrost -BuildDir mesa\build\s14cl-x64pan
  pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x86 -BuildDir mesa\build\s14cl-x86
#>
# 文档：CMP-BLD-PROF
param(
  [ValidateSet('arm64', 'x64', 'x86')] [string] $Arch = 'arm64',
  [ValidateSet('llvmpipe', 'panfrost')] [string] $Gallium = 'llvmpipe',
  [string] $Src = '',
  [string] $BuildDir = '',
  [ValidateRange(0, 256)] [int] $Jobs = 0,
  [switch] $ConfigureOnly,
  [switch] $Clean,
  [switch] $NoTests,
  # 出包档：release + b_ndebug=true（关断言与 NIR 逐 pass 校验）；缺省关，开发档保持 debugoptimized。
  [switch] $Release,
  [string] $DriverDir = '',
  [string] $PregenDir = ''
)

$ErrorActionPreference = 'Stop'
$MesaRoot = $PSScriptRoot
# 相对路径按当前目录解析；.NET 的基目录重载也能正确处理 Windows 绝对路径。
$Src      = if ($Src -ne '') { [System.IO.Path]::GetFullPath($Src, (Get-Location).Path) } else { Join-Path $MesaRoot 'src\mesa-26.0.8' }
$BuildDir = if ($BuildDir -ne '') { [System.IO.Path]::GetFullPath($BuildDir, (Get-Location).Path) } else { Join-Path $MesaRoot "build\s14cl-$Arch" }
# winshim 在 gpu-win 仓库的 mesa 目录里，不在 mesa 源码树里。源码树放在 <mesa>\src\<名字> 时
# 取源码树往上两级的 mesa 目录：脚本可能在主仓库的工作树里跑，而 -Src 指向主仓库的 mesa\src\某树
# （工作树里没有 mesa\src\）。取错档时 rusticl 的 bindgen 包装文件编不过：它按构建目录到源码树的
# 相对路径 #include 头文件（形如 ../../src/<名字>/src/gallium/frontends/rusticl/…），只有 winshim\include
# 与源码树同属一个 mesa 目录时这个路径才解得开（winshim\include\..\.. 就是那个 mesa 目录）。
$MesaTree  = $MesaRoot
$SrcParent = Split-Path $Src -Parent
$SrcTree   = Split-Path $SrcParent -Parent
if (((Split-Path $SrcParent -Leaf) -eq 'src') -and
    (Test-Path (Join-Path $SrcTree 'winshim\include')) -and (Test-Path (Join-Path $SrcTree 'pregen'))) {
  $MesaTree = $SrcTree
}
# pregen 没有这条 include 路径的约束，缺省取本脚本所在 mesa 目录的那一份：它与本仓库这条分支配对的 mesa 分支
# 一起更新。取源码树往上两级的那一份时，在槽位工作树里构建会取得主仓库工作区的 pregen，它可能早于槽位的
# mesa 分支，编 PanVK 时报 panlib_* 结构体不完整。
$Pregen     = if ($PregenDir -ne '') { [System.IO.Path]::GetFullPath($PregenDir, (Get-Location).Path) } else { Join-Path $MesaRoot 'pregen' }
$WinshimDir = Join-Path $MesaTree 'winshim'
$VsRoot     = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars     = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
# 工具链根目录：版本与位置见 docs/compute/opencl-build/toolchain/README.md 的"构建环境"一节。下载的工具链根
# 优先读环境变量 RK3588GPU_TOOLS_DL；不设时取仓库相邻目录 ..\tools-dl（写法同 mesa\build.ps1 的 RK3588GPU_NUGET_ROOT）。
$ToolsDl = if ($env:RK3588GPU_TOOLS_DL) { [System.IO.Path]::GetFullPath($env:RK3588GPU_TOOLS_DL) } else { Join-Path (Split-Path (Split-Path $MesaRoot -Parent) -Parent) 'tools-dl' }
$ToolchainRoot = Join-Path $ToolsDl 'opencl-toolchain'
$LlvmVersion   = '20.1.8'
$LlvmX64   = Join-Path $ToolchainRoot "llvm-$LlvmVersion-x64\clang+llvm-$LlvmVersion-x86_64-pc-windows-msvc"
$LlvmArm64 = Join-Path $ToolchainRoot "llvm-$LlvmVersion-arm64\clang+llvm-$LlvmVersion-aarch64-pc-windows-msvc"
# x86 目标没有 LLVM 官方包，LLVM 与 clang 是自编的静态库，装在工具链目录的 install\x86（见
# docs/compute/opencl-build/toolchain/reference.md 的"工具与版本"一表）。它按 cmake 的安装布局放，
# LLVM 的 cmake 包在 install\x86\lib\cmake\llvm，不在 clang+llvm-* 那种发布包里。
$LlvmX86   = Join-Path $ToolchainRoot 'install\x86'

function Fail([string] $Msg) {
  Write-Host "build-opencl.ps1: $Msg" -ForegroundColor Red
  exit 1
}

# ---- 0. gallium 驱动与产物目录名 ------------------------------------------------------------------------------------
# arm64 与 x86 两个档只有 panfrost 一种：板上的设备由 pipe-loader 的 WDDM 后端报成 panfrost，换 llvmpipe
# 就没有设备。显式传别的值时直接报错，不静默改为 panfrost（调用方单测的是哪个驱动要看得出来）。
if ($Arch -eq 'arm64' -or $Arch -eq 'x86') {
  if ($PSBoundParameters.ContainsKey('Gallium') -and $Gallium -ne 'panfrost') {
    Fail "-Arch $Arch has only the panfrost profile (got -Gallium $Gallium)"
  }
  $Gallium = 'panfrost'
}
# x64 的两档产物分目录放，同名 DLL 不互相覆盖。$Profile 只用于产物目录与 source.txt。
$Profile = if ($Arch -ne 'x64') { $Arch } elseif ($Gallium -eq 'panfrost') { 'x64-panfrost' } else { 'x64' }

# ---- 1. 架构相关的档位：交叉/原生、叠加的机器文件、LLVM 包 ---------------------------------------------------------
# 叠加文件只放 rusticl 才需要的项（rust、bindgen、pkg-config、.pc 搜索目录），编译器与 CRT 仍由现有交叉文件决定。
# 叠加文件之后再叠 $ToolchainIni（2b2 段生成，只写工具链根目录），与叠加文件同属一侧（交叉档用 --cross-file，
# x64 原生档用 --native-file）。
$ToolchainIni = Join-Path $BuildDir 'meson-private\opencl-toolchain.ini'
switch ($Arch) {
  'arm64' {
    $VcVarsArg = 'x64_arm64'
    $Overlay   = Join-Path $MesaRoot 'cross\opencl-rust-arm64.txt'
    $MachineArgs = @(
      '--cross-file', (Join-Path $MesaRoot 'cross\aarch64-clangcl.txt'),
      '--cross-file', $Overlay,
      '--cross-file', $ToolchainIni,
      '--native-file', (Join-Path $MesaRoot 'cross\build-x64-clangcl.txt')
    )
    $LlvmPkg = $LlvmArm64
  }
  'x64' {
    $VcVarsArg = 'x64'
    $Overlay   = Join-Path $MesaRoot 'cross\opencl-rust-x64.ini'
    $MachineArgs = @(
      '--native-file', (Join-Path $MesaRoot 'cross\win-x64-clangcl.ini'),
      '--native-file', $Overlay,
      '--native-file', $ToolchainIni
    )
    $LlvmPkg = $LlvmX64
  }
  'x86' {
    # 目标机 x86、构建机 x64：与 arm64 档一样叠一个构建机的 native file（vcvarsall x64_x86 环境里 PATH 上的
    # 编译器是 Hostx64\x86 的交叉编译器，build 机探测要另外给 x64 的那份）。
    $VcVarsArg = 'x64_x86'
    $Overlay   = Join-Path $MesaRoot 'cross\opencl-rust-x86.txt'
    $MachineArgs = @(
      '--cross-file', (Join-Path $MesaRoot 'cross\i686-clangcl.txt'),
      '--cross-file', $Overlay,
      '--cross-file', $ToolchainIni,
      '--native-file', (Join-Path $MesaRoot 'cross\build-x64-clangcl.txt')
    )
    $LlvmPkg = $LlvmX86
  }
}
foreach ($f in @($Overlay, $VcVars)) { if (-not (Test-Path $f)) { Fail "Missing build configuration: $f" } }
if (-not (Test-Path (Join-Path $Src 'meson.build'))) { Fail "Source tree not found: $Src" }
# git worktree 不带未跟踪的子项目检出，nodownload 也不会去拉，缺了这一项 mesa 的 configure 会失败。
if (-not (Test-Path (Join-Path $Src 'subprojects\DirectX-Headers-1.0'))) {
  Fail "Missing $Src\subprojects\DirectX-Headers-1.0 (copy it from mesa\src\mesa-26.0.8\subprojects)"
}

# ---- 2. 环境：VS 开发者环境 + Python 用户 Scripts + cargo bin（照 mesa\build.ps1 的搭法） -------------------------
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
Merge-DuplicateEnvironment
$envLines = & cmd.exe /d /c "`"$VcVars`" $VcVarsArg >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Fail "vcvarsall $VcVarsArg failed" }
foreach ($line in $envLines) {
  if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
}
$PyScripts = (& python -c "import sysconfig; print(sysconfig.get_path('scripts', 'nt_user'))").Trim()
if (-not (Test-Path (Join-Path $PyScripts 'meson.exe'))) { Fail "meson.exe not found in $PyScripts (pip install --user meson)" }
$env:PATH = "$PyScripts;$env:PATH"
# rustc 与 bindgen 在 %USERPROFILE%\.cargo\bin，用户 PATH 里没有；与上面前插 Python Scripts 的做法相同。
# 主机与构建机两侧的 rustc 都靠这一项找到：主机侧是叠加机器文件 rust 一项写的名字；交叉档的构建机文件
# cross\build-x64-clangcl.txt 不写 rust，meson 按缺省名 rustc 在 PATH 里找，编 rusticl 的过程宏。
$CargoBin = if ($env:CARGO_HOME) { Join-Path $env:CARGO_HOME 'bin' } else { Join-Path $env:USERPROFILE '.cargo\bin' }
foreach ($e in @('rustc.exe', 'bindgen.exe')) { if (-not (Test-Path (Join-Path $CargoBin $e))) { Fail "$e not found in $CargoBin" } }
$env:PATH = "$CargoBin;$env:PATH"
# bindgen 靠 LIBCLANG_PATH 找 libclang：不设时它载入 VS 自带的 libclang 19，与 LLVM 20.1.8 的头不匹配。
$env:LIBCLANG_PATH = Join-Path $LlvmX64 'bin'
if (-not (Test-Path (Join-Path $env:LIBCLANG_PATH 'libclang.dll'))) { Fail "libclang.dll not found in $env:LIBCLANG_PATH" }
# CMake 与 Ninja 用 VS BuildTools 自带的那份，不在 PATH（meson 找 LLVM 要走 cmake，编译要用 ninja）。
$CMakeDir = Join-Path $VsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake'
foreach ($e in @((Join-Path $CMakeDir 'CMake\bin\cmake.exe'), (Join-Path $CMakeDir 'Ninja\ninja.exe'))) {
  if (-not (Test-Path $e)) { Fail "Missing $e" }
}
$env:PATH = "$CMakeDir\CMake\bin;$CMakeDir\Ninja;$env:PATH"
# meson 在 Windows 上用 cmake 方式找 LLVM（meson.build）。ARM64 包的 llvm-config.exe 是 ARM64 程序，
# x64 主机上不能运行，交叉档只能走 cmake 包 lib\cmake\llvm；CMAKE_PREFIX_PATH 指到本架构的包。
if (-not (Test-Path (Join-Path $LlvmPkg 'lib\cmake\llvm\LLVMConfig.cmake'))) { Fail "LLVM cmake package not found: $LlvmPkg" }
$env:CMAKE_PREFIX_PATH = $LlvmPkg
# with_gallium（panfrost / llvmpipe）触发 needs_flex_bison（meson.build），与 GL、d3d10umd 档一样补 PATH。
if (-not (Test-Path 'C:\winflexbison\win_flex.exe')) { Fail 'win_flex / win_bison required (C:\winflexbison)' }
$env:PATH = "$env:PATH;C:\winflexbison"
# meson 探测 MSVC 目标（*-pc-windows-msvc）的 Rust 时，为取链接器先运行 PATH 上的 cl.exe /?（meson 的
# compilers\detect.py 中 detect_rust_compiler），cl.exe 按控制台代码页写输出，中文系统是 936（GBK）。
# Python 处于 UTF-8 模式时 meson 的 Popen_safe 按 UTF-8 严格解码，遇到 GBK 字节抛 UnicodeDecodeError，
# 配置中途退出；不处于 UTF-8 模式时它按替换字符解码，版本号与 "Microsoft" 字样都是 ASCII，探测照常。
# 调用方（例如设了 PYTHONUTF8=1 的终端或代理）可能打开 UTF-8 模式，这里固定关掉，与不设该变量时相同；
# ninja 按改动重新运行 meson 时继承本进程的环境，同样不受影响。
$env:PYTHONUTF8 = '0'

# ---- 2b. -Clean：删掉整个构建目录 ------------------------------------------------------------------------------------
# 只删确是 meson 构建目录的（有 meson-private\），-BuildDir 指错时不误删别的目录。
if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
  if (-not (Test-Path -LiteralPath (Join-Path $BuildDir 'meson-private'))) {
    Fail "-Clean: $BuildDir has no meson-private\ (not a meson build directory); not deleting it"
  }
  Write-Host "== clean: removing $BuildDir"
  Remove-Item -LiteralPath $BuildDir -Recurse -Force
}

# ---- 2b2. 工具链根目录写进叠加的机器文件 ---------------------------------------------------------------------------
# meson 的机器文件不读环境变量。cross\opencl-rust-* 的 [constants] toolchain 缺省按该文件的位置取仓库相邻的
# tools-dl\opencl-toolchain；这里把 $ToolchainRoot 写进 $ToolchainIni，第 1 段把它叠加在 opencl-rust-* 之后。
# meson 先合并全部机器文件的 [constants] 再逐项求值（mesonbuild\machinefile.py 的 MachineFileParser），同名项取
# 后面文件的值，opencl-rust-* 里由 toolchain 算出的 rustlld、pkg_config_libdir 等随之换成这里的位置。
# 放在 2b 段之后（-Clean 先删构建目录）、2c 段之前（2c 段逐个读机器文件）。内容不变时不重写：机器文件是
# build.ninja 的重新生成依赖，改写时间会使 ninja 重新运行 meson。meson 只在第一次配置时登记机器文件：
# 早于本段配置的目录没有登记它，用 opencl-rust-* 里的缺省位置；已配置的目录换工具链位置要加 -Clean。
if ($ToolchainRoot.Contains("'")) { Fail "toolchain root must not contain a single quote: $ToolchainRoot" }
$ToolchainIniText = "# Generated by mesa\build-opencl.ps1 from RK3588GPU_TOOLS_DL on every run (written only when the value changes); do not edit.`n" +
  "[constants]`ntoolchain = '$($ToolchainRoot.Replace('\', '/'))'`n"
New-Item -ItemType Directory -Force (Split-Path $ToolchainIni -Parent) | Out-Null
if (-not (Test-Path -LiteralPath $ToolchainIni) -or [System.IO.File]::ReadAllText($ToolchainIni) -cne $ToolchainIniText) {
  [System.IO.File]::WriteAllText($ToolchainIni, $ToolchainIniText, (New-Object System.Text.UTF8Encoding($false)))
}

# ---- 2c. 可选的 sccache 编译缓存（环境变量 RK_SCCACHE） ------------------------------------------------------------
# 做法、依据与限制同 mesa\build.ps1 的 2e 段：机器文件复制到构建目录的 meson-private\，[binaries] 的 c、cpp 两项的
# 编译器命令最前插入 sccache.exe 的完整路径（meson 的 'sccache' 名字写法对 clang-cl 不生效，理由见那一段）；
# mesa\cross\ 下共用的机器文件不改。meson 对
# clang-cl 在带调试信息时给 /Z7，sccache 可以缓存，不改调试信息格式。放在 2b 段之后：-Clean 先删构建目录。
# 不设 RK_SCCACHE 且没找到 sccache 时本段只做最后那一项核对，已配置的目录照旧。
$SccacheExe = $env:RK_SCCACHE
$SccacheTag = '\meson-private\sccache-'
$ExistingCmdLine = Join-Path $BuildDir 'meson-private\cmd_line.txt'
$ExistingCmdNorm = if (Test-Path -LiteralPath $ExistingCmdLine) {
  [System.IO.File]::ReadAllText($ExistingCmdLine).Replace('/', '\').Replace('\\', '\')
} else { '' }
$ExistingNoCache = (-not $Clean) -and ($ExistingCmdNorm.Length -gt 0) -and (-not $ExistingCmdNorm.Contains($SccacheTag))
$wsRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (-not $SccacheExe -and $env:GPUWIN_SCCACHE -ne '0' -and ($env:GPUWIN_SCCACHE -eq '1' -or -not $ExistingNoCache)) {
  $SccacheHome = Join-Path $wsRoot 'tools-ext\sccache\0.20.1'
  $foundSc = Get-ChildItem -LiteralPath $SccacheHome -Filter 'sccache.exe' -File -Recurse -Depth 2 -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($foundSc) {
    $SccacheExe = $foundSc.FullName
  } else {
    # 工作区没有自带的那份时按 PATH 找，与 mesa\build.ps1 相同；都没有时不经 sccache。
    $pathSc = Get-Command sccache -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($pathSc) { $SccacheExe = $pathSc.Source }
  }
}
# 缓存目录与 mesa\build.ps1 的 2e 段同一取法：优先读环境变量 SCCACHE_DIR；不设时，用的是工作区自带的
# tools-ext\sccache 且工作区有 cache\sccache 目录时沿用它，否则用 %LOCALAPPDATA%\rk3588gpu\sccache。
$wsCacheDir = Join-Path $wsRoot 'cache\sccache'
$wsSccacheRoot = Join-Path $wsRoot 'tools-ext\sccache'
$SccacheDir = if ($env:SCCACHE_DIR) {
  [System.IO.Path]::GetFullPath($env:SCCACHE_DIR)
} elseif ($SccacheExe -and $SccacheExe.StartsWith($wsSccacheRoot, [System.StringComparison]::OrdinalIgnoreCase) -and (Test-Path -LiteralPath $wsCacheDir -PathType Container)) {
  $wsCacheDir
} elseif ($env:LOCALAPPDATA) {
  Join-Path $env:LOCALAPPDATA 'rk3588gpu\sccache'
} else {
  Join-Path ([System.IO.Path]::GetTempPath()) 'rk3588gpu\sccache'
}
# 把一份机器文件复制到 $Dir，[binaries] 里 c、cpp 两项的命令最前插入 $Exe，返回副本路径；没有这两项的文件（例如
# opencl-rust-*.txt 叠加文件）原样返回。值要求写在一行里，带行尾注释或数组跨行的写法无法可靠改写，遇到时停止。
function Get-SccacheMachineFile([string] $Source, [string] $Dir, [string] $Exe) {
  $exeLit = "'" + $Exe.Replace('\', '/') + "'"
  $lines = [System.IO.File]::ReadAllText($Source) -split "`r?`n"
  $section = ''
  $wrapped = 0
  for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match '^\s*\[([^\]]+)\]\s*$') { $section = $Matches[1].Trim(); continue }
    if ($section -ne 'binaries' -or $lines[$i] -notmatch '^(\s*(?:c|cpp)\s*=\s*)(\S.*?)\s*$') { continue }
    $head = $Matches[1]
    $value = $Matches[2]
    if ($value.Contains('#') -or ($value.StartsWith('[') -and -not $value.EndsWith(']'))) {
      Fail "sccache: cannot rewrite line $($i + 1) of $Source (value must be on one line without a trailing comment): $($lines[$i])"
    }
    $value = if ($value.StartsWith('[')) { "[$exeLit, " + $value.Substring(1) } else { "[$exeLit, $value]" }
    $lines[$i] = $head + $value
    $wrapped++
  }
  if ($wrapped -eq 0) { return $Source }
  $out = Join-Path $Dir ('sccache-' + (Split-Path $Source -Leaf) + '.ini')
  $text = ($lines -join "`n")
  # 内容不变时不重写：机器文件是 build.ninja 的重新生成依赖，改写时间会使 ninja 重新运行 meson。
  if (-not (Test-Path -LiteralPath $out) -or [System.IO.File]::ReadAllText($out) -cne $text) {
    [System.IO.File]::WriteAllText($out, $text, (New-Object System.Text.UTF8Encoding($false)))
  }
  return $out
}
if ($SccacheExe) {
  if (-not (Test-Path -LiteralPath $SccacheExe -PathType Leaf) -or (Split-Path $SccacheExe -Leaf) -ne 'sccache.exe') {
    Fail "RK_SCCACHE must be the full path of an existing sccache.exe (got '$SccacheExe')"
  }
  $SccacheExe = [System.IO.Path]::GetFullPath($SccacheExe)
  # 路径写进机器文件的单引号字符串，含单引号时无法表示。
  if ($SccacheExe.Contains("'")) { Fail "RK_SCCACHE path must not contain a single quote: $SccacheExe" }
  # sccache 服务进程在第一次编译时启动，从启动它的进程继承这两个变量；之后的编译沿用同一服务进程。
  $env:SCCACHE_DIR = $SccacheDir
  $env:SCCACHE_CACHE_SIZE = '50G'
  New-Item -ItemType Directory -Force $SccacheDir | Out-Null
  $DerivedDir = Join-Path $BuildDir 'meson-private'
  New-Item -ItemType Directory -Force $DerivedDir | Out-Null
  for ($i = 1; $i -lt $MachineArgs.Count; $i += 2) { $MachineArgs[$i] = Get-SccacheMachineFile $MachineArgs[$i] $DerivedDir $SccacheExe }
  # 已经运行的服务进程（例如别的构建先启动的）用它自己的缓存目录；不是本目录时停止，免得缓存写到别处。
  $stats = & $SccacheExe --show-stats 2>&1
  if ($LASTEXITCODE -ne 0) { Fail "sccache --show-stats failed: $($stats -join ' ')" }
  $loc = @($stats | Where-Object { "$_" -match '^Cache location' }) | Select-Object -First 1
  if ("$loc".Replace('\\', '\') -notlike "*$SccacheDir*") {
    Fail "sccache server is already running with '$loc', expected $SccacheDir; stop it with '$SccacheExe --stop-server' and rerun"
  }
  Write-Host "sccache: on ($SccacheExe, dir $SccacheDir)"
}
# 已配置的目录上 meson setup 只做增量配置，不换登记的机器文件与编译器命令：登记的机器文件是否为 sccache 副本与
# 本次不一致时，RK_SCCACHE 的设置不会生效，因此停止并写出原因。
$CmdLineFile = Join-Path $BuildDir 'meson-private\cmd_line.txt'
if (Test-Path -LiteralPath $CmdLineFile) {
  $haveSccache = [System.IO.File]::ReadAllText($CmdLineFile).Replace('\\', '\').IndexOf($SccacheTag, [System.StringComparison]::OrdinalIgnoreCase) -ge 0
  if ($haveSccache -ne [bool]$SccacheExe) {
    Fail "build directory was configured with sccache $(if ($haveSccache) { 'on' } else { 'off' }) but RK_SCCACHE is $(if ($SccacheExe) { 'set' } else { 'not set' }) now; meson keeps the compiler command from the first setup, add -Clean to switch"
  }
}

# ---- 3. pkg-config：本机没有时生成最小替身 ---------------------------------------------------------------------------
# mesa 的 CLC 依赖 LLVMSPIRVLib、SPIRV-Tools 与 libclc 只有 .pc 文件，meson 用 pkg-config 查它们
# （meson.build）。本机（含工具链目录）没有 pkg-config 可执行文件，交叉构建时 meson
# 又只在机器文件里写了名字才去 PATH 找（meson 的 programs.py），所以脚本在构建目录里生成一个最小实现并前插 PATH；
# 机器文件写的是名字 pkg-config，装了真 pkg-config 的机器上就用那个。
if (-not (Get-Command 'pkg-config' -CommandType Application -ErrorAction SilentlyContinue)) {
  $ShimDir = Join-Path $BuildDir 'pkgconfig-shim'
  New-Item -ItemType Directory -Force $ShimDir | Out-Null
  $shimPy = @'
# pkg-config 的最小替身，由 mesa\build-opencl.ps1 生成到构建目录，不要手改（下次运行会覆盖）。
# 本机没有 pkg-config 可执行文件，而 mesa 的 CLC 依赖（LLVMSPIRVLib、SPIRV-Tools、libclc）只有 .pc 文件。
# meson 只调下面这几条，本脚本按 pkg-config 的字段规则实现：--version、--help、--modversion、--cflags、
# --libs、--variable、--print-variables、--exists、--define-variable。支持 Key: value 字段、key=value 变量、
# ${var} 与 $(var) 替换、Libs/Libs.private/Cflags、Requires/Requires.private，以及 PKG_CONFIG_LIBDIR、
# PKG_CONFIG_PATH 两个搜索路径环境变量（meson 把机器文件的 pkg_config_libdir 设成前者）。
import os
import re
import sys

VERSION = '1.0-opencl-shim'


def error(msg):
    sys.stderr.write('pkg-config: ' + msg + '\n')
    sys.exit(1)


def split_args(text):
    return [a for a in text.replace('\t', ' ').split(' ') if a]


def pc_dirs():
    dirs = []
    for name in ('PKG_CONFIG_LIBDIR', 'PKG_CONFIG_PATH'):
        value = os.environ.get(name)
        if value:
            dirs += [d for d in value.split(';') if d]
    return dirs


def find_pc(name):
    for d in pc_dirs():
        path = os.path.join(d, name + '.pc')
        if os.path.isfile(path):
            return path
    return None


def parse_pc(path):
    variables = {}
    fields = {}
    current = None
    with open(path, 'r', encoding='utf-8', errors='replace') as f:
        for raw in f:
            line = raw.rstrip('\r\n')
            if not line.strip() or line.lstrip().startswith('#'):
                continue
            if line[0] in ' \t':
                # 续行：接到上一个字段或变量后面
                if current is not None:
                    kind, key = current
                    target = fields if kind == 'field' else variables
                    target[key] = target[key] + ' ' + line.strip()
                continue
            m = re.match(r'^([A-Za-z0-9_.]+)\s*:\s*(.*)$', line)
            if m:
                fields[m.group(1)] = m.group(2)
                current = ('field', m.group(1))
                continue
            m = re.match(r'^([A-Za-z0-9_.]+)\s*=\s*(.*)$', line)
            if m:
                variables[m.group(1)] = m.group(2)
                current = ('variable', m.group(1))
    return variables, fields


def expand(text, variables, defines):
    for _ in range(16):
        new = re.sub(r'\$\{([A-Za-z0-9_.]+)\}|\$\(([A-Za-z0-9_.]+)\)',
                     lambda m: defines.get(m.group(1) or m.group(2),
                                           variables.get(m.group(1) or m.group(2), '')), text)
        if new == text:
            break
        text = new
    return text


def load(name, defines):
    path = find_pc(name)
    if path is None:
        return None
    variables, fields = parse_pc(path)
    for key in list(variables):
        variables[key] = expand(variables[key], variables, defines)
    for key in list(fields):
        fields[key] = expand(fields[key], variables, defines)
    return variables, fields


def flags(name, kind, static, defines, seen=None):
    seen = seen if seen is not None else set()
    if name in seen:
        return []
    seen.add(name)
    loaded = load(name, defines)
    if loaded is None:
        error("package '%s' not found in %s" % (name, ';'.join(pc_dirs())))
    variables, fields = loaded
    out = []
    if kind == 'cflags':
        out += split_args(fields.get('Cflags', ''))
        if static:
            for req in split_args(fields.get('Requires.private', '')):
                out += flags(req.split('=')[0].split('>')[0].split('<')[0].strip(), kind, static, defines, seen)
    else:
        out += split_args(fields.get('Libs', ''))
        if static:
            out += split_args(fields.get('Libs.private', ''))
            for req in split_args(fields.get('Requires.private', '')):
                out += flags(req.split('=')[0].split('>')[0].split('<')[0].strip(), kind, static, defines, seen)
    return out


def main(argv):
    mode = 'exists'
    static = False
    defines = {}
    variable = None
    names = []
    for arg in argv[1:]:
        if arg == '--version':
            mode = 'version'
        elif arg in ('--help', '--usage'):
            mode = 'help'
        elif arg == '--modversion':
            mode = 'modversion'
        elif arg == '--cflags':
            mode = 'cflags'
        elif arg == '--libs' or arg.startswith('--libs-only'):
            mode = 'libs'
        elif arg == '--static':
            static = True
        elif arg.startswith('--variable='):
            mode = 'variable'
            variable = arg.split('=', 1)[1]
        elif arg == '--print-variables':
            mode = 'print-variables'
        elif arg == '--exists':
            mode = 'exists'
        elif arg.startswith('--define-variable='):
            key, _, value = arg.split('=', 1)[1].partition('=')
            defines[key] = value
        elif arg in ('--print-errors', '--short-errors', '--silence-errors',
                     '--keep-system-cflags', '--keep-system-libs', '--errors-to-stdout'):
            pass
        elif arg.startswith('-'):
            pass
        else:
            names.append(arg)
    if mode == 'version':
        print(VERSION)
        return 0
    if mode == 'help':
        print('pkg-config shim generated by mesa/build-opencl.ps1')
        print('usage: pkg-config [--modversion|--cflags|--libs|--variable=NAME] PACKAGE')
        return 0
    if not names:
        error('no package name given')
    for name in names:
        loaded = load(name, defines)
        if loaded is None:
            sys.stderr.write("pkg-config: package '%s' not found\n" % name)
            return 1
        variables, fields = loaded
        if mode == 'modversion':
            print(fields.get('Version', ''))
        elif mode == 'cflags':
            print(' '.join(flags(name, 'cflags', static, defines)))
        elif mode == 'libs':
            print(' '.join(flags(name, 'libs', static, defines)))
        elif mode == 'variable':
            print(variables.get(variable, ''))
        elif mode == 'print-variables':
            for key in variables:
                print(key)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
'@
  $utf8 = New-Object System.Text.UTF8Encoding($false)
  [System.IO.File]::WriteAllText((Join-Path $ShimDir 'pkg-config.py'), $shimPy + "`n", $utf8)
  # meson 按名字在 PATH 里找 pkg-config，找不到真机器上那个时用它；.cmd 里写全 python 路径，不受 PATH 影响。
  $pyExe = (Get-Command 'python' -CommandType Application | Select-Object -First 1).Source
  [System.IO.File]::WriteAllText((Join-Path $ShimDir 'pkg-config.cmd'), "@echo off`r`n`"$pyExe`" `"%~dp0pkg-config.py`" %*`r`n", (New-Object System.Text.UTF8Encoding($false)))
  $env:PATH = "$ShimDir;$env:PATH"
  Write-Host "== pkg-config shim: $ShimDir (no system pkg-config found)"
}

# ---- 4. meson 参数：PanVK / panfrost 主档（mesa\x4-panfrost.ps1 的参数）为底，改 rusticl 与 CLC 相关的项 -----------
# build-tests：缺省 true（电脑上的单测要它）；-NoTests 时 false，4b 段拿同一个值与构建目录里存的值比较。
$TestsWanted = if ($NoTests) { 'false' } else { 'true' }
# 出包档（-Release）：release + b_ndebug=true（NDEBUG 关断言与 NIR 逐 pass 校验）；缺省开发档保持 debugoptimized。
$BuildTypeWanted = if ($Release) { 'release' } else { 'debugoptimized' }
$NdebugWanted    = if ($Release) { 'true' } else { 'if-release' }
$BuildTypeArgs   = @("--buildtype=$BuildTypeWanted")
if ($Release) { $BuildTypeArgs += '-Db_ndebug=true' }
$BuildTypeArgs  += '--wrap-mode=nodownload'
$SetupArgs = @(
  'setup', $BuildDir, $Src
  $MachineArgs
  $BuildTypeArgs
  "-Dcmake_prefix_path=$($LlvmPkg.Replace('\', '/'))"
  '-Dplatforms=windows'
  '-Dopengl=false', '-Dgles1=disabled', '-Dgles2=disabled', '-Degl=disabled', '-Dgbm=disabled', '-Dglx=disabled'
  # LLVM：CLC 要它；Windows 上缺省静态链接，所以 -Dshared-llvm=disabled（meson.build）。
  '-Dllvm=enabled', '-Dshared-llvm=disabled'
  '-Dmesa-clc=system', '-Dprecomp-compiler=system'
  # rusticl 与 CLC：开 rusticl 就必有 with_clc；libclc 的 .spv 编进 DLL，运行时不找外部 .spv 文件。
  '-Dgallium-rusticl=true', '-Dspirv-tools=enabled', '-Dstatic-libclc=all'
  # 磁盘着色器缓存：rusticl 自己的缓存与屏的缓存都要 shader-cache，Windows 上的数据库类型缓存还要一个压缩库，
  # 取法与 mesa\build.ps1 的主档相同（zlib，源码包见第 5 步的核对）。
  '-Dshader-cache=enabled', '-Dzlib=enabled', '-Dzstd=disabled', '-Dexpat=disabled', '-Dxmlconfig=disabled'
  '-Dvalgrind=disabled', '-Dlibunwind=disabled', '-Dperfetto=false', "-Dbuild-tests=$TestsWanted"
  '-Dvulkan-layers=', '-Dtools=', '-Dvideo-codecs=', '-Dgallium-va=disabled'
  '-Dmicrosoft-clc=disabled', '-Dspirv-to-dxil=false'
)
if ($Gallium -eq 'panfrost') {
  # 板用档（arm64 与 x64 板用档共用这一组）：Vulkan 档必须留着 panfrost，with_panthor_win 要求
  # with_panfrost_vk（根 meson.build），空着会丢 winshim include、WDDM kmod 后端与 HAVE_LIBDRM，
  # gallium 侧编不过（mesa\build.ps1 的 -Gl 档注释同一原因）。参数与 mesa\x4-panfrost.ps1 的
  # panfrost 主档相同。
  $SetupArgs += @(
    '-Dvulkan-drivers=panfrost', '-Dgallium-drivers=panfrost'
    '-Dpanthor-win=enabled', "-Dpan-precomp-dir=$Pregen", "-Dpanthor-win-shim-dir=$WinshimDir"
    # 板上的设备由 pipe-loader 的 WDDM 后端报成 panfrost，rusticl 的缺省名单里要有它，
    # 否则 clGetPlatformIDs 一个设备也不返回（除非设 RUSTICL_ENABLE=panfrost）。选项的缺省
    # 取值 ['auto'] 不含 panfrost；panfrost 在 choices 里（meson.options），这里点名启用它。
    '-Dgallium-rusticl-enable-drivers=auto,panfrost'
  )
} else {
  # x64 的 llvmpipe 档不要 Vulkan（llvmpipe 只需要 gallium），panthor-win 关掉，也不给 panfrost 专用的两个目录参数。
  # mesa-clc 用缺省 auto：-Dmesa-clc=system 在没有 pan-precomp-dir 时强求系统的 mesa_clc 与 vtn_bindgen2
  # （meson.build），本机没有这两个程序；auto 下 rusticl 一样把 with_clc 打开（meson.build），
  # mesa\build.ps1 的 GL 档用同一条理由。
  $SetupArgs += @('-Dvulkan-drivers=', '-Dgallium-drivers=llvmpipe', '-Dpanthor-win=disabled')
  $clc = [array]::IndexOf($SetupArgs, '-Dmesa-clc=system')
  if ($clc -lt 0) { Fail 'Internal error: -Dmesa-clc=system missing from the common options' }
  $SetupArgs[$clc] = '-Dmesa-clc=auto'
}

# ---- 4b. 已配置目录里存的选项：rk3588gpu-driver-dir、shader-cache、zlib 与 build-tests --------------------------------
# build-tests 随 -NoTests 在 true 与 false 之间切换，与下面几项同样经 meson configure 改写。
# 已配置的目录上 meson setup 只做增量配置，而增量配置不认识构建目录里没有存过的选项；较早的构建目录还把
# shader-cache 与 zlib 存成 disabled。目录里有 build.ninja（已配置）时逐项读存值：driver-dir 与本次不同、
# shader-cache 或 zlib 不是 enabled 的，在 meson setup 之前合成一次 meson configure 只改这几项（它先重读
# 选项表），其余存的选项不动。intro-buildoptions.json 缺失或读不出时按"没存过"处理，同样改。做法与
# mesa\build.ps1 读已配置目录选项的做法相同。
if ($DriverDir -ne '') {
  $DriverDir = [System.IO.Path]::GetFullPath($DriverDir, (Get-Location).Path)
  if (-not (Test-Path (Join-Path $DriverDir 'rk3588gpu_wddm.h'))) { Fail "-DriverDir $DriverDir has no rk3588gpu_wddm.h" }
  $SetupArgs += "-Drk3588gpu-driver-dir=$DriverDir"
}
$ConfigureArgs = @()
$ConfigureWhy = @()
if (-not $Clean -and (Test-Path (Join-Path $BuildDir 'build.ninja'))) {
  $StoredOptions = $null
  $StoredIntro = Join-Path $BuildDir 'meson-info\intro-buildoptions.json'
  if (Test-Path $StoredIntro) {
    try { $StoredOptions = Get-Content -LiteralPath $StoredIntro -Raw | ConvertFrom-Json } catch { $StoredOptions = $null }
  }
  $Wanted = [ordered]@{ 'shader-cache' = 'enabled'; 'zlib' = 'enabled'; 'build-tests' = $TestsWanted
    'buildtype' = $BuildTypeWanted; 'b_ndebug' = $NdebugWanted }
  if ($DriverDir -ne '') { $Wanted['rk3588gpu-driver-dir'] = $DriverDir }
  foreach ($name in $Wanted.Keys) {
    $stored = $null
    if ($null -ne $StoredOptions) { $stored = ($StoredOptions | Where-Object { $_.name -eq $name }).value }
    # build-tests 在 intro-buildoptions.json 里是 JSON 布尔值，转成小写字符串再与 'true' / 'false' 比较。
    if ($stored -is [bool]) { $stored = $stored.ToString().ToLowerInvariant() }
    if ($stored -ne $Wanted[$name]) {
      $ConfigureArgs += "-D$name=$($Wanted[$name])"
      $ConfigureWhy += ("{0} stored {1}, requested '{2}'" -f $name,
        $(if ($null -eq $stored) { '<not stored>' } else { "'$stored'" }), $Wanted[$name])
    }
  }
}

# ---- 5. 构建名额 + meson setup --------------------------------------------------------------------------------------
# 全机构建名额：setup 与 compile 期间持有，Fail 退出、Ctrl+C 中断时由 finally 释放。
# 构建目录已配置时 meson 不重新配置，只把 -D 选项交给 meson configure（增量）。
$cpuHelper = Join-Path $PSScriptRoot '..\tools\lib\cpu-affinity.ps1'
if (Test-Path -LiteralPath $cpuHelper -PathType Leaf) { . $cpuHelper }
. (Join-Path $PSScriptRoot '..\tools\lib\build-queue.ps1')
$queue = Enter-BuildQueue "mesa\build-opencl.ps1 -Arch $Arch"
try {
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'pcore' }
  # zlib 源码包要在 meson setup 之前放进源码树的 subprojects\packagecache：构建用 --wrap-mode=nodownload，
  # 磁盘缓存的 zlib 依赖由 subprojects\zlib.wrap 与这两个文件解出。与 mesa\build.ps1 共用同一个核对脚本。
  & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'tools\zlib-packagecache.ps1') -Src $Src
  if ($LASTEXITCODE -ne 0) { Fail "zlib source package check failed (see the lines above; directory $Src\subprojects\packagecache)" }
  if ($ConfigureArgs.Count -gt 0) {
    Write-Host ("== meson configure: {0}" -f ($ConfigureWhy -join '; '))
    & meson configure $BuildDir @ConfigureArgs
    if ($LASTEXITCODE -ne 0) { Fail "meson configure failed (see $BuildDir\meson-logs\meson-log.txt)" }
  }
  Write-Host "== meson setup ($Profile)"
  & meson @SetupArgs
  if ($LASTEXITCODE -ne 0) { Fail "meson setup failed (see $BuildDir\meson-logs\meson-log.txt)" }
  if ($ConfigureOnly) {
    Write-Host "== configure only: $BuildDir"
    exit 0
  }

  # ---- 6. meson compile：控制台滚动 + 全量存档（UTF-8 无 BOM） --------------------------------------------------------
  $LogPath = Join-Path $BuildDir 'opencl-build.log'
  Write-Host "== meson compile ($Profile), log: $LogPath"
  # -Jobs 非 0 时把并行数交给 meson（转成 ninja 的 -j）；0 时优先读 GPUWIN_NINJA_JOBS，否则由 meson 按逻辑核数决定。
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'all' }
  $CompileArgs = @('compile', '-C', $BuildDir)
  $effJobs = $Jobs
  if ($effJobs -le 0 -and $env:GPUWIN_NINJA_JOBS -match '^\d+$' -and [int]$env:GPUWIN_NINJA_JOBS -ge 1) {
    $effJobs = [int]$env:GPUWIN_NINJA_JOBS
  }
  if ($effJobs -gt 0) { $CompileArgs += @('-j', "$effJobs") }
  $lines = New-Object System.Collections.Generic.List[string]
  & meson @CompileArgs 2>&1 | ForEach-Object {
    $line = $_.ToString()
    $lines.Add($line)
    Write-Host $line
  }
  $rc = $LASTEXITCODE
  [System.IO.File]::WriteAllLines($LogPath, $lines, (New-Object System.Text.UTF8Encoding($false)))
  Write-Host "== meson compile exit code $rc; $($lines.Count) lines -> $LogPath"
  if ($rc -ne 0) {
    Write-Host '== build failed, no artifact copied (first errors above)' -ForegroundColor Yellow
    exit $rc
  }
} finally {
  Exit-BuildQueue $queue
}

# ---- 7. 产物：RusticlOpenCL*.dll 拷到 mesa\out\<时间戳>-opencl\<档>\，并写 source.txt --------------------------------
# DLL 名固定为 RusticlOpenCL（src/gallium/targets/rusticl/meson.build），Windows 上 meson 不加版本后缀，
# 这里仍按通配收，免得将来改名。
$Dlls = @(Get-ChildItem -LiteralPath (Join-Path $BuildDir 'src') -Recurse -File -Filter 'RusticlOpenCL*.dll' -ErrorAction SilentlyContinue)
if ($Dlls.Count -eq 0) { Fail "RusticlOpenCL*.dll not produced under $BuildDir\src" }
$OutDir = Join-Path $MesaRoot ("out\{0}-opencl\{1}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $Profile)
New-Item -ItemType Directory -Force $OutDir | Out-Null
foreach ($d in $Dlls) { Copy-Item -LiteralPath $d.FullName -Destination (Join-Path $OutDir $d.Name) -Force }
# source.txt：源码 HEAD 与未提交改动数，用来核对产物出自哪个提交（照 mesa\x4-panfrost.ps1 的写法）。
$head = (& git -C $Src rev-parse HEAD 2>$null | Select-Object -First 1)
$dirty = @(& git -C $Src status --porcelain --untracked-files=no 2>$null).Count
$srcInfo = @(
  "src      $([IO.Path]::GetFullPath($Src))"
  "head     $(if ($head) { $head.Trim() } else { 'unknown' })"
  "dirty    $dirty tracked file(s) modified"
  "arch     $Arch"
  "gallium  $Gallium"
  "builddir $([IO.Path]::GetFullPath($BuildDir))"
)
[System.IO.File]::WriteAllLines((Join-Path $OutDir 'source.txt'), [string[]]$srcInfo, (New-Object System.Text.UTF8Encoding($false)))
foreach ($d in $Dlls) { Write-Host "== artifact: $(Join-Path $OutDir $d.Name) ($($d.Length) bytes)" }
Write-Host "== source.txt: head $($srcInfo[1]) / $($srcInfo[2])"
exit 0
