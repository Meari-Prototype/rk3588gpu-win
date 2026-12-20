# check-toolchain.ps1：只读核对电脑上编 mesa rusticl（OpenCL，ARM64 与 x86 目标）要用的工具链，逐项打印版本与路径。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  核对 Rust 与 ARM64 目标、bindgen 与 libclang、meson、CMake、Ninja、clang-cl、两份 LLVM 预编译包、
  x64 的 llvm-spirv、ARM64 的 LLVMSPIRVLib 与 SPIRV-Tools 静态库、libclc 的两个 SPIR-V 文件。
  带 -X86 时另核对 32 位构建要用的项：Rust 的 i686 目标、自编的 x86 LLVM 与 clang 静态库、
  x86 的 LLVMSPIRVLib 与 SPIRV-Tools 静态库、x86 的 pkg-config 文件。

.DESCRIPTION
  每项一行：齐全时打印版本与路径；缺失、版本不够或机器类型不对时打印 MISSING 和原因。
  全部齐全时末行是 OPENCL-TOOLCHAIN: OK，退出码 0；否则末行是 OPENCL-TOOLCHAIN: MISSING <n>，退出码 1。
  只读：不改工具链和系统设置。探测 bindgen 实际加载的 libclang 时，在 %TEMP% 下建一个一行的头文件，用完即删。
  各项的来源和重做命令写在 docs/compute/opencl-build/toolchain/reference.md 的"重做步骤"一节。

.PARAMETER Root
  工具链根目录，缺省 <工作区>\tools-dl\opencl-toolchain。
.PARAMETER LlvmVersion
  LLVM 的版本，缺省 20.1.8。x86 的 LLVM 同为这个版本。
.PARAMETER X86
  另核对 32 位构建要用的项。不给时输出与判据与只有 ARM64、x64 时相同。

.EXAMPLE
  pwsh -NoProfile -File tools\opencl\check-toolchain.ps1
.EXAMPLE
  pwsh -NoProfile -File tools\opencl\check-toolchain.ps1 -X86
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Root = (Join-Path $PSScriptRoot '..\..\..\tools-dl\opencl-toolchain'),
  [string]$LlvmVersion = '20.1.8',
  [switch]$X86
)
$ErrorActionPreference = 'Stop'
$Root = [IO.Path]::GetFullPath($Root)
$VsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$LlvmX64 = Join-Path $Root "llvm-$LlvmVersion-x64\clang+llvm-$LlvmVersion-x86_64-pc-windows-msvc"
$LlvmArm64 = Join-Path $Root "llvm-$LlvmVersion-arm64\clang+llvm-$LlvmVersion-aarch64-pc-windows-msvc"
$InstX64 = Join-Path $Root 'install\x64'
$InstArm64 = Join-Path $Root 'install\arm64'
$InstX86 = Join-Path $Root 'install\x86'
$InstClc = Join-Path $Root 'install\libclc'
# rustup 缺省装在用户目录；rustup-init 带 --no-modify-path 或 PATH 被别的安装覆盖时，PATH 里没有它
$CargoBin = if ($env:CARGO_HOME) { Join-Path $env:CARGO_HOME 'bin' } else { Join-Path $env:USERPROFILE '.cargo\bin' }
$Missing = [Collections.Generic.List[string]]::new()

function Write-Item([string]$Name, [string]$Text) { Write-Host ('{0,-20} {1}' -f $Name, $Text) }
function Write-Missing([string]$Name, [string]$Why) {
  Write-Host ('{0,-20} MISSING ({1})' -f $Name, $Why)
  $Missing.Add($Name.Trim())
}

# 取字符串里第一个 x.y[.z[.w]]；取不到返回 $null，由调用方按缺失处理
function Get-Ver([string]$s) {
  if ($s -match '(\d+\.\d+(?:\.\d+){0,2})') { return [version]$Matches[1] }
  return $null
}

# 先找 PATH，再找给定目录；都没有返回 $null
function Find-Exe([string]$Name, [string[]]$Dirs) {
  $c = Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($c) { return $c.Source }
  foreach ($d in $Dirs) {
    $p = Join-Path $d "$Name.exe"
    if (Test-Path -LiteralPath $p) { return $p }
  }
  return $null
}

# 运行程序，返回全部输出行；程序缺失或退出码非 0 时返回 $null
function Invoke-Tool([string]$Exe, [string[]]$ArgList) {
  if (-not $Exe -or -not (Test-Path -LiteralPath $Exe)) { return $null }
  $out = & $Exe @ArgList 2>&1 | ForEach-Object { "$_" }
  if ($LASTEXITCODE -ne 0) { return $null }
  # 逗号保住数组：只有一行输出时 PowerShell 会把单元素数组展开成字符串，$out[0] 就成了首字符
  return , @($out)
}

# 读 --version 第一行并与下限比较；合格时返回版本，否则记缺失并返回 $null
function Test-MinVersion([string]$Name, [string]$Exe, [string]$Min, [string]$Where) {
  if (-not $Exe) { Write-Missing $Name "not found in $Where"; return $null }
  $out = Invoke-Tool $Exe @('--version')
  $v = if ($out) { Get-Ver $out[0] }
  if (-not $v) { Write-Missing $Name "cannot read version: $Exe"; return $null }
  if ($v -lt [version]$Min) { Write-Missing $Name "$($out[0]) < ${Min}: $Exe"; return $null }
  Write-Item $Name "$($out[0]) $Exe"
  return $v
}

$Dumpbin = Get-ChildItem "$VsRoot\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" -ErrorAction SilentlyContinue |
  Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName

# dumpbin /headers 的第一行 "AA64 machine (ARM64)" 给出静态库里目标文件的机器类型
function Get-Machine([string]$Path) {
  if (-not $Dumpbin) { return 'no-dumpbin' }
  $m = & $Dumpbin /headers $Path | Select-String -Pattern '^\s*([0-9A-F]{3,4}) machine \(' | Select-Object -First 1
  if ($m) { return $m.Matches[0].Groups[1].Value }
  return 'unknown'
}

# 核对一个静态库存在且机器类型符合
function Test-Lib([string]$Name, [string]$Path, [string]$Machine) {
  if (-not (Test-Path -LiteralPath $Path)) { Write-Missing $Name "not found: $Path"; return }
  $mt = Get-Machine $Path
  if ($mt -ne $Machine) { Write-Missing $Name "machine $mt, expected ${Machine}: $Path"; return }
  Write-Item $Name ('{0} {1:N0} bytes {2}' -f $mt, (Get-Item -LiteralPath $Path).Length, $Path)
}

# 读 pkg-config 文件的 Version 字段
function Get-PcVersion([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { return $null }
  $l = Select-String -LiteralPath $Path -Pattern '^Version:\s*(\S+)' | Select-Object -First 1
  if ($l) { return $l.Matches[0].Groups[1].Value }
  return $null
}

# 发布包的 LLVMExports.cmake 写死了发布方构建机上 diaguids.lib 的路径，要改指本机 DIA SDK 才能链 LLVMDebugInfoPDB
function Test-DiaPath([string]$Name, [string]$Prefix) {
  $f = Join-Path $Prefix 'lib\cmake\llvm\LLVMExports.cmake'
  if (-not (Test-Path -LiteralPath $f)) { Write-Missing $Name "not found: $f"; return }
  $m = Select-String -LiteralPath $f -Pattern '"([^";]*diaguids\.lib)' | Select-Object -First 1
  if (-not $m) { Write-Item $Name 'no diaguids.lib reference'; return }
  $p = $m.Matches[0].Groups[1].Value
  if (Test-Path -LiteralPath $p) { Write-Item $Name $p } else { Write-Missing $Name "diaguids.lib path in LLVMExports.cmake does not exist: $p" }
}

Write-Host "OpenCL toolchain root: $Root"

# ---- Rust ----------------------------------------------------------------------------------------
$rustc = Find-Exe 'rustc' @($CargoBin)
$v = Test-MinVersion 'rustc' $rustc '1.91' "PATH or $CargoBin"

# 目标没装时 rustc 仍会算出目录，所以要看目录里有没有 libstd
$out = if ($v) { Invoke-Tool $rustc @('--print', 'target-libdir', '--target', 'aarch64-pc-windows-msvc') }
$tdir = if ($out) { $out[0].Trim() }
if ($tdir -and (Get-ChildItem -LiteralPath $tdir -Filter 'libstd-*.rlib' -ErrorAction SilentlyContinue)) {
  Write-Item 'rust-target' "aarch64-pc-windows-msvc $tdir"
} else {
  Write-Missing 'rust-target' 'aarch64-pc-windows-msvc std not installed'
}

# ---- bindgen 与 libclang -------------------------------------------------------------------------
$bindgen = Find-Exe 'bindgen' @($CargoBin)
$v = Test-MinVersion 'bindgen' $bindgen '0.71.1' "PATH or $CargoBin"

# 不设 LIBCLANG_PATH 时 bindgen 会自己找到 VS 自带的旧 libclang，所以按构建时的设法探测实际加载的版本
$libclangDir = Join-Path $LlvmX64 'bin'
if (-not (Test-Path -LiteralPath (Join-Path $libclangDir 'libclang.dll'))) {
  Write-Missing 'libclang' "not found: $libclangDir\libclang.dll"
} elseif ($v) {
  $tmp = Join-Path ([IO.Path]::GetTempPath()) ('opencl-check-' + [guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory $tmp | Out-Null
  $saved = $env:LIBCLANG_PATH
  try {
    $h = Join-Path $tmp 'probe.h'
    [IO.File]::WriteAllText($h, "enum probe { probe_major = __clang_major__, probe_minor = __clang_minor__, probe_patch = __clang_patchlevel__ };`n")
    $env:LIBCLANG_PATH = $libclangDir
    $gen = (Invoke-Tool $bindgen @($h)) -join "`n"
    $parts = foreach ($k in 'major', 'minor', 'patch') { if ($gen -match "probe_${k}: probe = (\d+)") { $Matches[1] } }
    $got = $parts -join '.'
    if ($got -eq $LlvmVersion) { Write-Item 'libclang' "$got LIBCLANG_PATH=$libclangDir" }
    else { Write-Missing 'libclang' "bindgen loaded libclang '$got', expected $LlvmVersion from $libclangDir" }
  } finally {
    $env:LIBCLANG_PATH = $saved
    Remove-Item -LiteralPath $tmp -Recurse -Force
  }
}

# ---- meson、CMake、Ninja、clang-cl ---------------------------------------------------------------
# mesa\build.ps1 用 Python 用户 Scripts 目录里的 meson
$pyScripts = $null
$py = Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($py) { $pyScripts = (& $py.Source -c "import sysconfig; print(sysconfig.get_path('scripts', 'nt_user'))" 2>$null) }
$meson = if ($pyScripts -and (Test-Path -LiteralPath (Join-Path $pyScripts 'meson.exe'))) { Join-Path $pyScripts 'meson.exe' } else { Find-Exe 'meson' @() }
$null = Test-MinVersion 'meson' $meson '1.7' 'Python user Scripts or PATH'

$cmakeDir = Join-Path $VsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake'
foreach ($t in @(
    @('cmake', (Join-Path $cmakeDir 'CMake\bin\cmake.exe')),
    @('ninja', (Join-Path $cmakeDir 'Ninja\ninja.exe')),
    @('clang-cl (VS)', (Join-Path $VsRoot 'VC\Tools\Llvm\x64\bin\clang-cl.exe')))) {
  $out = Invoke-Tool $t[1] @('--version')
  if ($out) { Write-Item $t[0] "$($out[0]) $($t[1])" } else { Write-Missing $t[0] "not found: $($t[1])" }
}

# ---- LLVM x64 ------------------------------------------------------------------------------------
$out = Invoke-Tool (Join-Path $LlvmX64 'bin\llvm-config.exe') @('--version', '--libdir')
if ($out -and $out[0] -eq $LlvmVersion) { Write-Item 'llvm-x64' "$($out[0]) libdir $($out[1])" }
else { Write-Missing 'llvm-x64' "llvm-config $LlvmVersion not found: $LlvmX64" }
Test-DiaPath 'llvm-x64 dia' $LlvmX64

# ---- LLVM ARM64 ----------------------------------------------------------------------------------
# ARM64 的 llvm-config.exe 在 x64 主机上运行不了，改读 cmake 包；meson 交叉构建时也走 cmake 包
$cfg = Join-Path $LlvmArm64 'lib\cmake\llvm\LLVMConfig.cmake'
if (-not (Test-Path -LiteralPath $cfg)) {
  Write-Missing 'llvm-arm64' "not found: $cfg"
} else {
  $txt = [IO.File]::ReadAllText($cfg)
  $ver = if ($txt -match '(?m)^set\(LLVM_PACKAGE_VERSION ([^)]+)\)') { $Matches[1] }
  $libs = if ($txt -match '(?m)^set\(LLVM_AVAILABLE_LIBS ([^)]+)\)') { @($Matches[1].Split(';')) } else { @() }
  $tgts = if ($txt -match '(?m)^set\(LLVM_TARGETS_TO_BUILD ([^)]+)\)') { $Matches[1] }
  $libdir = Join-Path $LlvmArm64 'lib'
  $core = Join-Path $libdir 'LLVMCore.lib'
  $mt = if (Test-Path -LiteralPath $core) { Get-Machine $core } else { 'none' }
  $clang = Test-Path -LiteralPath (Join-Path $libdir 'clangBasic.lib')
  if ($ver -ne $LlvmVersion) { Write-Missing 'llvm-arm64' "LLVM_PACKAGE_VERSION '$ver', expected $LlvmVersion" }
  elseif ($mt -ne 'AA64') { Write-Missing 'llvm-arm64' "LLVMCore.lib machine $mt, expected AA64" }
  elseif (-not $clang) { Write-Missing 'llvm-arm64' "clangBasic.lib not found in $libdir" }
  else {
    $n = (Get-ChildItem -LiteralPath $libdir -Filter '*.lib').Count
    Write-Item 'llvm-arm64' "$ver (cmake package) $cfg"
    Write-Item '  libdir' "$libdir ($n .lib, LLVMCore.lib AA64)"
    Write-Item '  components' "$($libs.Count) in LLVM_AVAILABLE_LIBS; targets $tgts"
  }
}
Test-DiaPath 'llvm-arm64 dia' $LlvmArm64

# ---- SPIRV-LLVM-Translator -----------------------------------------------------------------------
$spv = Join-Path $InstX64 'bin\llvm-spirv.exe'
$out = Invoke-Tool $spv @('--version')
$lv = if ($out) { $out | Where-Object { $_ -match 'LLVM version' } | Select-Object -First 1 }
if ($lv -and (Get-Machine $spv) -eq '8664') { Write-Item 'llvm-spirv x64' "$($lv.Trim()) $spv" }
else { Write-Missing 'llvm-spirv x64' "not found or not x64: $spv" }

Test-Lib 'LLVMSPIRVLib arm64' (Join-Path $InstArm64 'lib\LLVMSPIRVLib.lib') 'AA64'
$pv = Get-PcVersion (Join-Path $InstArm64 'lib\pkgconfig\LLVMSPIRVLib.pc')
$want = (Get-Ver $LlvmVersion)
if ($pv -and (Get-Ver $pv).Major -eq $want.Major -and (Get-Ver $pv).Minor -eq $want.Minor) { Write-Item '  LLVMSPIRVLib.pc' $pv }
else { Write-Missing '  LLVMSPIRVLib.pc' "version '$pv' does not match LLVM $($want.Major).$($want.Minor)" }

# ---- SPIRV-Tools ---------------------------------------------------------------------------------
foreach ($l in 'SPIRV-Tools', 'SPIRV-Tools-opt', 'SPIRV-Tools-link') {
  Test-Lib "$l arm64" (Join-Path $InstArm64 "lib\$l.lib") 'AA64'
}
$pv = Get-PcVersion (Join-Path $InstArm64 'lib\pkgconfig\SPIRV-Tools.pc')
if ($pv -and (Get-Ver $pv) -ge [version]'2024.1') { Write-Item '  SPIRV-Tools.pc' $pv }
else { Write-Missing '  SPIRV-Tools.pc' "version '$pv' < 2024.1 or missing" }

# ---- libclc --------------------------------------------------------------------------------------
foreach ($n in 'spirv-mesa3d-.spv', 'spirv64-mesa3d-.spv') {
  $p = Join-Path $InstClc "share\clc\$n"
  if (-not (Test-Path -LiteralPath $p)) { Write-Missing "libclc $n" "not found: $p"; continue }
  # SPIR-V 文件以小端魔数 0x07230203 开头
  $fs = [IO.File]::OpenRead($p)
  try { $buf = [byte[]]::new(4); [void]$fs.Read($buf, 0, 4) } finally { $fs.Dispose() }
  if ([BitConverter]::ToUInt32($buf, 0) -ne 0x07230203) { Write-Missing "libclc $n" "bad SPIR-V magic: $p"; continue }
  Write-Item "libclc $n" ('{0:N0} bytes {1}' -f (Get-Item -LiteralPath $p).Length, $p)
}
$pc = Join-Path $InstClc 'share\pkgconfig\libclc.pc'
if (Test-Path -LiteralPath $pc) { Write-Item '  libclc.pc' "$(Get-PcVersion $pc) $pc" } else { Write-Missing '  libclc.pc' "not found: $pc" }

# ---- x86：只在 -X86 时核对 -------------------------------------------------------------------------
# LLVM 发布页没有 x86 的开发包，这些库由 tools\opencl\build-toolchain-x86.ps1 从源码编出。
if ($X86) {
  # 目标没装时 rustc 仍会算出目录，所以与 ARM64 一样看目录里有没有 libstd
  $out = if ($rustc) { Invoke-Tool $rustc @('--print', 'target-libdir', '--target', 'i686-pc-windows-msvc') }
  $tdir86 = if ($out) { $out[0].Trim() }
  if ($tdir86 -and (Get-ChildItem -LiteralPath $tdir86 -Filter 'libstd-*.rlib' -ErrorAction SilentlyContinue)) {
    Write-Item 'rust-target x86' "i686-pc-windows-msvc $tdir86"
  } else {
    Write-Missing 'rust-target x86' 'i686-pc-windows-msvc std not installed'
  }

  # mesa 在 Windows 上按 cmake 包找 LLVM，所以核 cmake 包的版本与 LLVMCore.lib 的机器类型，不看 llvm-config.exe
  $cfg = Join-Path $InstX86 'lib\cmake\llvm\LLVMConfig.cmake'
  if (-not (Test-Path -LiteralPath $cfg)) {
    Write-Missing 'llvm-x86' "not found: $cfg"
  } else {
    $txt = [IO.File]::ReadAllText($cfg)
    $ver = if ($txt -match '(?m)^set\(LLVM_PACKAGE_VERSION ([^)]+)\)') { $Matches[1] }
    $tgts = if ($txt -match '(?m)^set\(LLVM_TARGETS_TO_BUILD ([^)]+)\)') { $Matches[1] }
    $core = Join-Path $InstX86 'lib\LLVMCore.lib'
    $mt = if (Test-Path -LiteralPath $core) { Get-Machine $core } else { 'none' }
    if ($ver -ne $LlvmVersion) { Write-Missing 'llvm-x86' "LLVM_PACKAGE_VERSION '$ver', expected $LlvmVersion" }
    elseif ($mt -ne '14C') { Write-Missing 'llvm-x86' "LLVMCore.lib machine $mt, expected 14C" }
    else {
      Write-Item 'llvm-x86' "$ver (cmake package) $cfg"
      Write-Item '  targets' "$tgts"
    }
  }

  # 32 位 COFF 目标文件的机器类型是 14C；mesa 的 CLC 要 LLVM、clang 与翻译器、SPIRV-Tools 的静态库。
  # 名字最长的 LLVMExecutionEngine 有 23 个字符，这一行会比别的行宽，为了库名与文件名一致不做缩写。
  foreach ($l in 'LLVMCore', 'LLVMExecutionEngine', 'LLVMMCJIT', 'clangBasic', 'clangFrontend', 'LLVMSPIRVLib', 'SPIRV-Tools', 'SPIRV-Tools-opt') {
    Test-Lib "x86 $l" (Join-Path $InstX86 "lib\$l.lib") '14C'
  }
  $spv86 = Join-Path $InstX86 'bin\llvm-spirv.exe'
  $out = Invoke-Tool $spv86 @('--version')
  $lv = if ($out) { $out | Where-Object { $_ -match 'LLVM version' } | Select-Object -First 1 }
  if ($lv -and (Get-Machine $spv86) -eq '14C') { Write-Item 'llvm-spirv x86' "$($lv.Trim()) $spv86" }
  else { Write-Missing 'llvm-spirv x86' "not found or not x86: $spv86" }

  $want = (Get-Ver $LlvmVersion)
  $pv = Get-PcVersion (Join-Path $InstX86 'lib\pkgconfig\LLVMSPIRVLib.pc')
  if ($pv -and (Get-Ver $pv).Major -eq $want.Major -and (Get-Ver $pv).Minor -eq $want.Minor) { Write-Item 'LLVMSPIRVLib.pc x86' $pv }
  else { Write-Missing 'LLVMSPIRVLib.pc x86' "version '$pv' does not match LLVM $($want.Major).$($want.Minor)" }
  $pv = Get-PcVersion (Join-Path $InstX86 'lib\pkgconfig\SPIRV-Tools.pc')
  if ($pv -and (Get-Ver $pv) -ge [version]'2024.1') { Write-Item 'SPIRV-Tools.pc x86' $pv }
  else { Write-Missing 'SPIRV-Tools.pc x86' "version '$pv' < 2024.1 or missing" }
}

if ($Missing.Count -eq 0) {
  Write-Host 'OPENCL-TOOLCHAIN: OK'
  exit 0
}
Write-Host "OPENCL-TOOLCHAIN: MISSING $($Missing.Count) ($($Missing -join ', '))"
exit 1
