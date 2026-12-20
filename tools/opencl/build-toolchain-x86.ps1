# build-toolchain-x86.ps1：从 LLVM 源码包编出 x86 的 LLVM、clang 与 SPIR-V 库，装进工具链根目录的 install\x86。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  编 x86（32 位）版 OpenCL 工具链：解 LLVM 源码包、编 LLVM 与 clang 静态库、编 SPIRV-LLVM-Translator 与
  SPIRV-Tools 静态库，全部装进 <根目录>\install\x86，并生成 pkg-config 文件。

.DESCRIPTION
  LLVM 发布页没有 x86 的开发包，32 位 rusticl 要的 LLVM 与 clang 静态库只能从源码编。
  每一步可以用 -Step 单独重跑；日志写在 <根目录>\logs\x86-*.log。

  产物：
    install\x86\lib\cmake\llvm       LLVM 的 cmake 包（mesa 在 Windows 上按 cmake 包找 LLVM）
    install\x86\lib\*.lib            LLVM 与 clang 的静态库，目标文件机器类型 14C
    install\x86\bin\llvm-config.exe  32 位程序，在 x64 主机上经 WoW64 运行
    install\x86\lib\LLVMSPIRVLib.lib 与 install\x86\bin\llvm-spirv.exe
    install\x86\lib\SPIRV-Tools*.lib
    install\x86\lib\pkgconfig\LLVMSPIRVLib.pc、SPIRV-Tools.pc
  libclc 与架构无关，沿用 install\libclc 里已有的两个 .spv，本脚本不动它。

  编译设置：vcvarsall x64_x86，Ninja，Release，静态库，/MT，关 RTTI，只编 X86 目标，不编测试、示例与基准。
  并行数缺省取逻辑核的一半：全核并行会让 cl.exe 内存不足。LLVM 与 clang 一起编约 1～3 小时。

  与 x64、ARM64 两份预编译包的区别：本脚本编 LLVM 时不链 DIA SDK（-DLLVM_ENABLE_DIA_SDK=OFF），
  因此装的 LLVMExports.cmake 里没有 diaguids.lib 的路径，不用改那行。

.PARAMETER Step
  All（缺省）、Extract、Llvm、Translator、SpirvTools 或 Verify。All 依次做前四步加核对。
.PARAMETER Root
  工具链根目录，缺省 <工作区>\tools-dl\opencl-toolchain。
.PARAMETER LlvmVersion
  LLVM 源码包的版本，缺省 20.1.8。
.PARAMETER Jobs
  并行编译的任务数，缺省逻辑核数的一半。
.PARAMETER ConfigureOnly
  只做 CMake 配置，不编译、不安装。对 Llvm、Translator、SpirvTools 三步有效。

.EXAMPLE
  pwsh -NoProfile -File tools\opencl\build-toolchain-x86.ps1
  pwsh -NoProfile -File tools\opencl\build-toolchain-x86.ps1 -Step Llvm
  pwsh -NoProfile -File tools\opencl\build-toolchain-x86.ps1 -Step Verify
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [ValidateSet('All', 'Extract', 'Llvm', 'Translator', 'SpirvTools', 'Verify')] [string] $Step = 'All',
  [string] $Root = (Join-Path $PSScriptRoot '..\..\..\tools-dl\opencl-toolchain'),
  [string] $LlvmVersion = '20.1.8',
  [int] $Jobs = 0,
  [switch] $ConfigureOnly
)
$ErrorActionPreference = 'Stop'
$Root = [IO.Path]::GetFullPath($Root)
$SrcBase   = Join-Path $Root "llvm-project-$LlvmVersion-src"
$Src       = Join-Path $SrcBase "llvm-project-$LlvmVersion.src"
$Tarball   = Join-Path $SrcBase "llvm-project-$LlvmVersion.src.tar.xz"
# 源码包的 sha256 与 docs/compute/opencl-build/toolchain/reference.md 的核对表一致
$TarballSha256 = '6898f963c8e938981e6c4a302e83ec5beb4630147c7311183cf61069af16333d'
$SpvTrans   = Join-Path $Root 'spirv-llvm-translator\SPIRV-LLVM-Translator-20.1.18'
$SpvTools   = Join-Path $Root 'spirv-tools\SPIRV-Tools-2026.4'
$SpvHeaders = Join-Path $Root 'spirv-headers\SPIRV-Headers-496543121ce6419f23d6fa5d7194ba66c36212d2'
$BuildRoot  = Join-Path $Root 'build'
$InstX86    = Join-Path $Root 'install\x86'
$Logs       = Join-Path $Root 'logs'
$VsRoot     = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars     = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
# clang-cl 19 与 lld-link 用 VS BuildTools 自带的那份，两份预编译 LLVM 包里的同名程序是 64 位的
$ClangDir64 = Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin'
# 传给 CMake 的 -D 值里有反斜杠时 CMake 报 `Invalid character escape '\F'`，这里统一换成正斜杠
$ClangDir64Fwd = $ClangDir64.Replace('\', '/')
$ClangCl    = ($ClangDir64Fwd + '/clang-cl.exe')
$Target     = 'i686-pc-windows-msvc'

if ($Jobs -le 0) {
  # 全核并行会让 cl.exe 内存不足（docs/testing/conformance/cts/README.md 的“编译时间”一节）
  $Jobs = [math]::Max(1, [math]::Floor([Environment]::ProcessorCount / 2))
}

function Fail([string] $Msg) {
  Write-Host "build-toolchain-x86.ps1: $Msg" -ForegroundColor Red
  exit 1
}
Write-Host "== toolchain root: $Root"
Write-Host "== step: $Step, jobs: $Jobs, target: $Target"

# 运行外部程序，输出同时写控制台与日志（UTF-8 无 BOM）；返回退出码
function Invoke-Step([string] $LogPath, [string] $Exe, [string[]] $ArgList) {
  New-Item -ItemType Directory -Force $Logs | Out-Null
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add("=== $Exe $($ArgList -join ' ')")
  & $Exe @ArgList 2>&1 | ForEach-Object {
    $line = "$_"
    $lines.Add($line)
    Write-Host $line
  }
  $rc = $LASTEXITCODE
  $lines.Add("=== exit code $rc")
  [System.IO.File]::WriteAllLines($LogPath, $lines, (New-Object System.Text.UTF8Encoding($false)))
  if ($lines.Count -gt 0) { Write-Host "== log: $LogPath ($($lines.Count) lines), exit $rc" }
  return $rc
}

# dumpbin /headers 的第一行给出目标文件的机器类型；i686 的是 14C
$Dumpbin = Get-ChildItem "$VsRoot\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" -ErrorAction SilentlyContinue |
  Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
function Get-Machine([string] $Path) {
  if (-not $Dumpbin) { return 'no-dumpbin' }
  $m = & $Dumpbin /headers $Path | Select-String -Pattern '^\s*([0-9A-F]{3,4}) machine \(' | Select-Object -First 1
  if ($m) { return $m.Matches[0].Groups[1].Value }
  return 'unknown'
}

# 导入 x64 主机、x86 目标的 VS 环境。同一个窗口导入两次时 LIB 会同时含两个架构的库目录，所以先合并重名变量。
function Initialize-VsEnv {
  . (Join-Path $PSScriptRoot '..\env-dedup.ps1')
  Merge-DuplicateEnvironment
  $envLines = & cmd.exe /d /c "`"$VcVars`" x64_x86 >nul 2>&1 && set"
  if ($LASTEXITCODE -ne 0) { Fail "vcvarsall x64_x86 failed: $VcVars" }
  foreach ($line in $envLines) {
    if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
  }
  $CMakeDir = Join-Path $VsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake'
  foreach ($e in @((Join-Path $CMakeDir 'CMake\bin\cmake.exe'), (Join-Path $CMakeDir 'Ninja\ninja.exe'))) {
    if (-not (Test-Path $e)) { Fail "Missing $e" }
  }
  $env:PATH = "$ClangDir64;$CMakeDir\CMake\bin;$CMakeDir\Ninja;$env:PATH"
  $env:NINJA_STATUS = '[%f/%t %o/s] '
}

# CMake 把 -D 之后的路径里的反斜杠当转义符（`Invalid character escape '\F'`），传给 CMake 的路径一律用正斜杠
function ConvertTo-CMakePath([string] $Path) { return $Path.Replace('\', '/') }

# 三个自编目标共用的 CMake 参数：clang-cl 交叉到 i686，/MT，静态库
$CommonArgs = @(
  '-G', 'Ninja'
  '-DCMAKE_BUILD_TYPE=Release'
  "-DCMAKE_C_COMPILER=$ClangCl"
  "-DCMAKE_CXX_COMPILER=$ClangCl"
  # clang-cl 的缺省目标是 x64 主机架构，不给 --target 时编出来的是 8664 目标文件
  "-DCMAKE_C_COMPILER_TARGET=$Target"
  "-DCMAKE_CXX_COMPILER_TARGET=$Target"
  "-DCMAKE_LINKER=$ClangDir64Fwd/lld-link.exe"
  "-DCMAKE_AR=$ClangDir64Fwd/llvm-lib.exe"
  '-DCMAKE_POLICY_DEFAULT_CMP0091=NEW'
  '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded'
  "-DCMAKE_INSTALL_PREFIX=$(ConvertTo-CMakePath $InstX86)"
)

function Invoke-Configure([string] $Name, [string] $SrcDir, [string] $BuildDir, [string[]] $Extra) {
  New-Item -ItemType Directory -Force $BuildDir | Out-Null
  Write-Host "== configure $Name -> $BuildDir"
  $rc = Invoke-Step (Join-Path $Logs "x86-$Name-configure.log") 'cmake' (@('-S', (ConvertTo-CMakePath $SrcDir), '-B', (ConvertTo-CMakePath $BuildDir)) + $CommonArgs + $Extra)
  if ($rc -ne 0) { Fail "cmake configure failed for $Name (see $(Join-Path $Logs "x86-$Name-configure.log"))" }
}
function Invoke-Build([string] $Name, [string] $BuildDir) {
  if ($ConfigureOnly) { Write-Host "== configure only: $BuildDir"; return }
  Write-Host "== build $Name ($Jobs jobs)"
  $rc = Invoke-Step (Join-Path $Logs "x86-$Name-build.log") 'cmake' @('--build', $BuildDir, '--parallel', "$Jobs")
  if ($rc -ne 0) { Fail "build failed for $Name (see $(Join-Path $Logs "x86-$Name-build.log"))" }
  Write-Host "== install $Name -> $InstX86"
  $rc = Invoke-Step (Join-Path $Logs "x86-$Name-install.log") 'cmake' @('--install', $BuildDir)
  if ($rc -ne 0) { Fail "install failed for $Name (see $(Join-Path $Logs "x86-$Name-install.log"))" }
}

# ---- Extract：解 LLVM 源码包的 llvm、clang、third-party ------------------------------------------------
function Step-Extract {
  # 三个目录都在时跳过：解包不删旧文件，重复解只白花时间。单独给 -Step Extract 时照解，
  # 用来修复上次被打断的解包（被打断时最后那个文件可能只写了一半）。
  # third-party 下没有 CMakeLists.txt，按 unittest 目录判断。
  $have = @(
    (Test-Path -LiteralPath (Join-Path $Src 'llvm\CMakeLists.txt')),
    (Test-Path -LiteralPath (Join-Path $Src 'clang\CMakeLists.txt')),
    (Test-Path -LiteralPath (Join-Path $Src 'third-party\unittest'))
  ) | Where-Object { $_ }
  if ($Step -eq 'All' -and $have.Count -eq 3) { Write-Host "== sources already extracted: llvm, clang, third-party ($Src)"; return }
  if (-not (Test-Path -LiteralPath $Tarball)) { Fail "source tarball not found: $Tarball" }
  $hash = (Get-FileHash -LiteralPath $Tarball -Algorithm SHA256).Hash.ToLowerInvariant()
  if ($hash -ne $TarballSha256) { Fail "sha256 of $Tarball is $hash, expected $TarballSha256" }
  Write-Host "== source tarball sha256 ok: $hash"
  Write-Host "== extracting llvm, clang, third-party into $Src"
  # 用 Windows 内置的 tar（bsdtar，支持 xz）；-x 不带 v，日志只留摘要
  $rc = Invoke-Step (Join-Path $Logs 'x86-extract.log') 'C:\Windows\System32\tar.exe' @(
    '-xf', $Tarball, '-C', $SrcBase,
    "llvm-project-$LlvmVersion.src/llvm", "llvm-project-$LlvmVersion.src/clang", "llvm-project-$LlvmVersion.src/third-party")
  if ($rc -ne 0) { Fail "tar failed (see $(Join-Path $Logs 'x86-extract.log'))" }
  foreach ($d in @('llvm\CMakeLists.txt', 'clang\CMakeLists.txt', 'third-party\unittest')) {
    if (-not (Test-Path -LiteralPath (Join-Path $Src $d))) { Fail "extraction incomplete, missing: $d" }
  }
  Write-Host '== extract done'
}

# ---- Llvm：LLVM 与 clang 的 x86 静态库 ------------------------------------------------------------------
function Step-Llvm {
  if (-not (Test-Path -LiteralPath (Join-Path $Src 'llvm\CMakeLists.txt'))) { Fail "LLVM source not extracted, run -Step Extract first: $Src" }
  Initialize-VsEnv
  $Extra = @(
    '-DLLVM_ENABLE_PROJECTS=clang'
    # mesa 只用 X86 后端；只编一个后端省掉大部分编译时间
    '-DLLVM_TARGETS_TO_BUILD=X86'
    '-DLLVM_INCLUDE_TESTS=OFF', '-DLLVM_INCLUDE_EXAMPLES=OFF', '-DLLVM_INCLUDE_BENCHMARKS=OFF', '-DLLVM_INCLUDE_DOCS=OFF'
    '-DCLANG_INCLUDE_TESTS=OFF', '-DCLANG_INCLUDE_DOCS=OFF'
    # 与两份预编译包一致：关 RTTI
    '-DLLVM_ENABLE_RTTI=OFF'
    # 不链 DIA SDK：省掉改 LLVMExports.cmake 里 diaguids.lib 路径这一步
    '-DLLVM_ENABLE_DIA_SDK=OFF'
    # 不建 Python 绑定与插件，两者都要额外的依赖
    '-DLLVM_ENABLE_BINDINGS=OFF', '-DLLVM_ENABLE_PLUGINS=OFF'
    '-DLLVM_ENABLE_LIBXML2=OFF'
  )
  Invoke-Configure 'llvm' (Join-Path $Src 'llvm') (Join-Path $BuildRoot 'llvm-x86') $Extra
  Invoke-Build 'llvm' (Join-Path $BuildRoot 'llvm-x86')
  if ($ConfigureOnly) { return }
  $cfg = Join-Path $InstX86 'lib\cmake\llvm\LLVMConfig.cmake'
  if (-not (Test-Path -LiteralPath $cfg)) { Fail "LLVM cmake package not installed: $cfg" }
  # llvm-config 是 32 位程序，在 x64 主机上经 WoW64 运行，能直接报告版本与三元组
  $lc = Join-Path $InstX86 'bin\llvm-config.exe'
  if (Test-Path -LiteralPath $lc) { Write-Host "== llvm-config: $(& $lc --version) $(& $lc --host-target) $(& $lc --targets-built)" }
}

# ---- Translator：SPIRV-LLVM-Translator 的 x86 静态库 ----------------------------------------------------
function Step-Translator {
  if (-not (Test-Path -LiteralPath (Join-Path $InstX86 'lib\cmake\llvm\LLVMConfig.cmake'))) { Fail 'LLVM x86 not installed, run -Step Llvm first' }
  if (-not (Test-Path -LiteralPath (Join-Path $SpvTrans 'CMakeLists.txt'))) { Fail "translator source not found: $SpvTrans" }
  Initialize-VsEnv
  $Extra = @(
    "-DLLVM_DIR=$(ConvertTo-CMakePath (Join-Path $InstX86 'lib\cmake\llvm'))"
    # 不给这项时翻译器在配置阶段从 GitHub 拉取 SPIRV-Headers
    "-DLLVM_EXTERNAL_SPIRV_HEADERS_SOURCE_DIR=$(ConvertTo-CMakePath $SpvHeaders)"
    '-DLLVM_SPIRV_INCLUDE_TESTS=OFF'
  )
  Invoke-Configure 'translator' $SpvTrans (Join-Path $BuildRoot 'llvm-spirv-x86') $Extra
  Invoke-Build 'translator' (Join-Path $BuildRoot 'llvm-spirv-x86')
}

# ---- SpirvTools：SPIRV-Tools 的 x86 静态库 --------------------------------------------------------------
function Step-SpirvTools {
  if (-not (Test-Path -LiteralPath (Join-Path $SpvTools 'CMakeLists.txt'))) { Fail "SPIRV-Tools source not found: $SpvTools" }
  Initialize-VsEnv
  $Extra = @(
    "-DSPIRV-Headers_SOURCE_DIR=$(ConvertTo-CMakePath $SpvHeaders)"
    # 只编库：SPIRV-Tools 的测试要 abseil、re2、effcee，跳过后不用下载
    '-DSPIRV_SKIP_EXECUTABLES=ON'
    '-DSPIRV_SKIP_TESTS=ON'
    '-DSPIRV_WERROR=OFF'
    '-DSPIRV_TOOLS_BUILD_STATIC=ON'
    '-DBUILD_SHARED_LIBS=OFF'
  )
  Invoke-Configure 'spirv-tools' $SpvTools (Join-Path $BuildRoot 'spirv-tools-x86') $Extra
  Invoke-Build 'spirv-tools' (Join-Path $BuildRoot 'spirv-tools-x86')
}

# ---- Verify：核对装进 install\x86 的产物 ------------------------------------------------------------------
function Step-Verify {
  $missing = [Collections.Generic.List[string]]::new()
  function Check-Lib([string] $Name, [string] $Path) {
    if (-not (Test-Path -LiteralPath $Path)) { Write-Host ('{0,-24} MISSING (not found: {1})' -f $Name, $Path); $missing.Add($Name); return }
    # 32 位 COFF 目标文件的机器类型是 14C
    $mt = Get-Machine $Path
    if ($mt -ne '14C') { Write-Host ('{0,-24} MISSING (machine {1}, expected 14C: {2})' -f $Name, $mt, $Path); $missing.Add($Name); return }
    Write-Host ('{0,-24} {1} {2:N0} bytes {3}' -f $Name, $mt, (Get-Item -LiteralPath $Path).Length, $Path)
  }
  function Check-Pc([string] $Name, [string] $Path) {
    if (-not (Test-Path -LiteralPath $Path)) { Write-Host ('{0,-24} MISSING (not found: {1})' -f $Name, $Path); $missing.Add($Name); return }
    $v = (Select-String -LiteralPath $Path -Pattern '^Version:\s*(\S+)' | Select-Object -First 1)
    Write-Host ('{0,-24} {1} {2}' -f $Name, $(if ($v) { $v.Matches[0].Groups[1].Value } else { 'no Version' }), $Path)
  }
  $cfg = Join-Path $InstX86 'lib\cmake\llvm\LLVMConfig.cmake'
  if (-not (Test-Path -LiteralPath $cfg)) { Write-Host ('{0,-24} MISSING (not found: {1})' -f 'llvm cmake package', $cfg); $missing.Add('llvm cmake package') }
  else {
    $ver = if ([IO.File]::ReadAllText($cfg) -match '(?m)^set\(LLVM_PACKAGE_VERSION ([^)]+)\)') { $Matches[1] } else { 'unknown' }
    if ($ver -ne $LlvmVersion) { Write-Host ('{0,-24} MISSING (version {1}, expected {2})' -f 'llvm cmake package', $ver, $LlvmVersion); $missing.Add('llvm cmake package') }
    else { Write-Host ('{0,-24} {1} {2}' -f 'llvm cmake package', $ver, $cfg) }
  }
  Check-Lib 'LLVMCore.lib' (Join-Path $InstX86 'lib\LLVMCore.lib')
  Check-Lib 'LLVMExecutionEngine.lib' (Join-Path $InstX86 'lib\LLVMExecutionEngine.lib')
  Check-Lib 'clangBasic.lib' (Join-Path $InstX86 'lib\clangBasic.lib')
  Check-Lib 'clangFrontend.lib' (Join-Path $InstX86 'lib\clangFrontend.lib')
  Check-Lib 'LLVMSPIRVLib.lib' (Join-Path $InstX86 'lib\LLVMSPIRVLib.lib')
  Check-Lib 'SPIRV-Tools.lib' (Join-Path $InstX86 'lib\SPIRV-Tools.lib')
  Check-Lib 'SPIRV-Tools-opt.lib' (Join-Path $InstX86 'lib\SPIRV-Tools-opt.lib')
  Check-Lib 'llvm-spirv.exe' (Join-Path $InstX86 'bin\llvm-spirv.exe')
  Check-Lib 'llvm-config.exe' (Join-Path $InstX86 'bin\llvm-config.exe')
  Check-Pc 'LLVMSPIRVLib.pc' (Join-Path $InstX86 'lib\pkgconfig\LLVMSPIRVLib.pc')
  Check-Pc 'SPIRV-Tools.pc' (Join-Path $InstX86 'lib\pkgconfig\SPIRV-Tools.pc')

  if ($missing.Count -gt 0) {
    Write-Host "BUILD-TOOLCHAIN-X86: MISSING $($missing.Count) ($($missing -join ', '))"
    exit 1
  }
  Write-Host 'BUILD-TOOLCHAIN-X86: OK'
  exit 0
}

switch ($Step) {
  'Extract'    { Step-Extract }
  'Llvm'       { Step-Llvm }
  'Translator' { Step-Translator }
  'SpirvTools' { Step-SpirvTools }
  'Verify'     { Step-Verify }
  'All' {
    Step-Extract
    Step-Llvm
    Step-Translator
    Step-SpirvTools
    if (-not $ConfigureOnly) { Step-Verify }
  }
}
Write-Host "== done: $Step"
