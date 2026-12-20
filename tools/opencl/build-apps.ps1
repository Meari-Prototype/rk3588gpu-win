# build-apps.ps1：用 MSVC 编 clinfo、clpeak、CLBlast 三个实际程序（arm64 与 x64），链加载器的导入库。
#   只编与跑得通有关的部分：CLBlast 不编测试（要参考 BLAS，本项目没有），不编样例
#   （它的 SAMPLES 会从网上取 opencl.hpp，本项目不下载）。不改下载的源码，不碰开发板。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  编 clinfo、clpeak、CLBlast 的产物，放到 <产物目录>（缺省 tools-dl\opencl-apps\pkg-<arch>\），
  旁边写 build-info.txt。

.DESCRIPTION
  为什么自己编：板上要跑的是 ARM64 与 x64 两个架构，官方不给这份二进制；三个程序都要链一份
  OpenCL 导入库才能链接，用 C2 编出的加载器那份，运行时靠板上 System32 的 OpenCL.dll。
  为什么不下载：三个源码包已由维护者批准并下好，解在 tools-dl\opencl-apps\ 下。
  为什么 CLBlast 只编库与一个客户端：它的测试要与 BLAS 库比对，本项目没有；正确性由 CTS 与
  clinterop 判，客户端只用来看性能。
  步骤：
    1. 找源码、头文件与 C2 的加载器产物；缺哪个就停，并写出期望的路径。
    2. 把两个 Khronos 源码包的头文件拼到一个 include 根：clpeak 的 <CL/opencl.hpp> 与被它包含的
       <CL/cl.h> 要在同一个根下，CMake 的 FindOpenCL 只接受一个目录。
    3. 每个架构各导入一次 vcvarsall；clinfo 直接用 cl 编，clpeak 与 CLBlast 用 CMake + Ninja 配置后编。
    4. 核产物：机器类型、导入的 DLL 只有系统 DLL 与 OpenCL.dll、CLBlast 的客户端还能导入 clblast.dll。
    5. 拷进产物目录，写 build-info.txt（三个程序的标签、编译器版本、加载器来源）。
  产物：<产物目录>\ 下的 clinfo.exe、clpeak.exe、clblast.dll、clblast_client_xgemm.exe、build-info.txt。
  末行 OPENCL-APPS: OK <产物目录>，退出码 0；任一步失败时末行 OPENCL-APPS: FAIL (<原因>)，退出码 1。

.PARAMETER App
  要编哪个程序：clinfo、clpeak、clblast 或 all（缺省）。产物目录里已有的其它程序不动、不删。

.PARAMETER Arch
  目标架构，缺省 arm64。arm64 拷到开发板上跑，x64 在电脑上跑。

.PARAMETER AppsDir
  三个源码包所在的目录，缺省 <工作区>\tools-dl\opencl-apps。下面按 <名>\src\<名>-<标签>\ 找源码。

.PARAMETER ClHeaders
  Khronos 的 C 头文件目录（其下有 cl.h），缺省取 <工作区>\tools-dl\opencl-icd-loader\src\OpenCL-Headers-* 最新的一份。

.PARAMETER LoaderDir
  C2 的加载器产物目录（其下有 <arch>\OpenCL.lib）。缺省在 <工作区>\gpu-win*\out\opencl-loader\*\<arch>\ 里
  取最新的一份，并打印用了哪个。

.PARAMETER PkgRoot
  产物目录的上级，缺省 <AppsDir>\pkg-<arch>。产物直接写在这个目录里，不进版本管理。

.PARAMETER BuildRoot
  构建目录的上级，缺省 <AppsDir>\build-<arch>。

.PARAMETER Jobs
  并行编译作业数。0 = 逻辑核数的一半。

.PARAMETER Clean
  先删掉构建目录，从头配置和编译。

.EXAMPLE
  pwsh -NoProfile -File tools\opencl\build-apps.ps1 -App all -Arch arm64
.EXAMPLE
  pwsh -NoProfile -File tools\opencl\build-apps.ps1 -App clpeak -Arch x64 -Clean
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [ValidateSet('clinfo', 'clpeak', 'clblast', 'all')][string]$App = 'all',
  [ValidateSet('arm64', 'x64')][string]$Arch = 'arm64',
  [string]$AppsDir = '',
  [string]$ClHeaders = '',
  [string]$LoaderDir = '',
  [string]$PkgRoot = '',
  [string]$BuildRoot = '',
  [int]$Jobs = 0,
  [switch]$Clean
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
$ascii = [Text.Encoding]::ASCII

$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$workspace = Split-Path $repo -Parent
if (-not $AppsDir) { $AppsDir = Join-Path $workspace 'tools-dl\opencl-apps' }
if (-not $PkgRoot) { $PkgRoot = Join-Path $AppsDir "pkg-$Arch" }
if (-not $BuildRoot) { $BuildRoot = Join-Path $AppsDir "build-$Arch" }
$AppsDir = [IO.Path]::GetFullPath($AppsDir)
$PkgRoot = [IO.Path]::GetFullPath($PkgRoot)
$BuildRoot = [IO.Path]::GetFullPath($BuildRoot)
$PkgDir = $PkgRoot
$LogFile = Join-Path $BuildRoot 'build-apps.txt'

$console = [Collections.Generic.List[string]]::new()
function Say([string]$s) { $console.Add($s); [Console]::WriteLine($s) }
function Save-Log {
  New-Item -ItemType Directory -Force $BuildRoot | Out-Null
  [IO.File]::WriteAllLines($LogFile, [string[]]$console, $utf8)
}
function Fail([string]$s) { Say "OPENCL-APPS: FAIL ($s)"; Save-Log; exit 1 }
function Info([string]$s) { Say "  INFO $s" }
function Warn([string]$s) { Say "  WARN $s" }

# 跑一条命令，输出逐行打印并存进日志；返回 [退出码, 输出行]
function Invoke-Logged([string]$Exe, [string[]]$ExeArgs) {
  $out = @(& $Exe @ExeArgs 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  foreach ($l in $out) { if ("$l".Trim()) { Say "  $l" } }
  return [pscustomobject]@{ ExitCode = $code; Lines = $out }
}

# 缺省按名字取最新的一份源码树；探针文件用来说明"这一份是不是要找的那个"
function Find-SourceDir([string]$Pattern, [string]$Probe) {
  $found = @(Get-ChildItem -Path $Pattern -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName $Probe) } | Sort-Object Name -Descending)
  if ($found.Count -eq 0) { return $null }
  return $found[0].FullName
}

# 读 PE 头的机器类型：arm64 是 0xAA64，x64 是 0x8664
function Get-PeMachine([string]$Path) {
  $bytes = [IO.File]::ReadAllBytes($Path)
  if ($bytes.Length -lt 0x40) { return -1 }
  $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
  if ($peOff + 6 -gt $bytes.Length) { return -1 }
  if ([BitConverter]::ToUInt32($bytes, $peOff) -ne 0x00004550) { return -1 }
  return [BitConverter]::ToUInt16($bytes, $peOff + 4)
}

# 导入库是归档文件，不是 PE 映像，读不了 PE 头；用 dumpbin /headers 看第一个目标文件的机器类型
function Get-LibMachine([string]$Path) {
  $o = @(& $Dumpbin /nologo /headers $Path 2>&1 | ForEach-Object { "$_" })
  $m = @($o | Where-Object { $_ -match '^\s*([0-9A-Fa-f]{3,4}) machine \(' } | Select-Object -First 1)
  if ($m.Count -eq 0) { return -1 }
  if ($m[0] -match '^\s*([0-9A-Fa-f]{3,4}) machine \(') { return [Convert]::ToInt32($Matches[1], 16) }
  return -1
}

# ---- 0. 工具链 ---------------------------------------------------------------------------------------------------------
# 本机子进程里有多份大小写不同的 Path，vcvars 只改其中一份；先合并，否则 cl.exe 会丢。
. (Join-Path $PSScriptRoot '..\env-dedup.ps1')
Merge-DuplicateEnvironment
$env:VSLANG = '1033'
$VsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$VcVars = Join-Path $VsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
$CmakeExt = Join-Path $VsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake'
foreach ($t in $VcVars, (Join-Path $CmakeExt 'CMake\bin\cmake.exe'), (Join-Path $CmakeExt 'Ninja\ninja.exe')) {
  if (-not (Test-Path -LiteralPath $t)) { Fail "tool not found: $t" }
}
$Dumpbin = Get-ChildItem "$VsRoot\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" -ErrorAction SilentlyContinue |
  Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
if (-not $Dumpbin) { Fail "dumpbin.exe not found under $VsRoot\VC\Tools\MSVC" }

# 每次运行只导入一次 vcvarsall：一个进程只编一个架构，PATH 不会一层层堆；换架构用新的进程再运行一次脚本。
$archTarget = if ($Arch -eq 'arm64') { 'x64_arm64' } else { 'x64' }
$peWant = if ($Arch -eq 'arm64') { 0xAA64 } else { 0x8664 }
$peWantName = if ($Arch -eq 'arm64') { 'ARM64' } else { 'x64' }
$envLines = & cmd.exe /d /c "`"$VcVars`" $archTarget >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Fail "vcvarsall $archTarget failed" }
foreach ($line in $envLines) {
  if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
}
# CMake 与 Ninja 由 VS 的"CMake 工具"组件提供，不在 PATH；组件装了才会被 vcvars 加进去
foreach ($d in @((Join-Path $CmakeExt 'CMake\bin'), (Join-Path $CmakeExt 'Ninja'))) {
  if (($env:PATH -notlike "*$d*")) { $env:PATH = "$d;$env:PATH" }
}
$ClExe = (Get-Command cl.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
$CMake = (Get-Command cmake.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
$Ninja = (Get-Command ninja.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
foreach ($pair in @(@('cl.exe', $ClExe), @('cmake.exe', $CMake), @('ninja.exe', $Ninja))) {
  if (-not $pair[1]) { Fail "$($pair[0]) not on PATH after vcvarsall $archTarget" }
}

Say "OpenCL apps: $App -> $Arch (PE $peWantName), vcvarsall $archTarget"
Say "  cl      $ClExe"
Say "  cmake   $CMake"
Say "  ninja   $Ninja"

$jobs = if ($Jobs -gt 0) { $Jobs } else { [Math]::Max(1, [Environment]::ProcessorCount / 2) }

# 三个程序的源码都是 UTF-8 无 BOM，注释里有 `…`、破折号这类字符。MSVC 按本机代码页（936）解析时，
# 这几个 UTF-8 字节会连同换行一起被吃掉，下一行的声明就丢了（clpeak 报 C2065，指向一个明明在的成员）。
# 用 cl 的 CL 环境变量给每个编译单元加 /utf-8：不改 CMAKE_CXX_FLAGS，CMake 给 MSVC 的缺省项
# （/EHsc 等）照旧；写进 CMAKE_CXX_FLAGS 会把它们一起顶掉，编出来的程序没有异常展开语义（C4530）。
$env:CL = '/utf-8'

# ---- 1. 源码、头文件与加载器 -------------------------------------------------------------------------------------------
$src = [ordered]@{
  clinfo = Find-SourceDir (Join-Path $AppsDir 'clinfo\src\clinfo-*') 'src\clinfo.c'
  clpeak = Find-SourceDir (Join-Path $AppsDir 'clpeak\src\clpeak-*') 'CMakeLists.txt'
  clblast = Find-SourceDir (Join-Path $AppsDir 'CLBlast\src\CLBlast-*') 'CMakeLists.txt'
  clhpp  = Find-SourceDir (Join-Path $AppsDir 'OpenCL-CLHPP\src\OpenCL-CLHPP-*') 'include\CL\opencl.hpp'
}
# 标签写进 build-info.txt：目录名是 <名>-<标签>，标签去掉开头的 v（与下载时的写法一致）
function Get-AppTag([string]$Dir) {
  if (-not $Dir) { return 'unknown' }
  $name = Split-Path $Dir -Leaf
  if ($name -match '-v?(\d.+)$') { return $Matches[1] }
  return $name
}

if (-not $ClHeaders) {
  $hit = @(Get-ChildItem -Path (Join-Path $workspace 'tools-dl\opencl-icd-loader\src\OpenCL-Headers-*') -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'CL\cl.h') } | Sort-Object Name -Descending)
  if ($hit.Count -gt 0) { $ClHeaders = Join-Path $hit[0].FullName 'CL' }
}
if (-not $ClHeaders -or -not (Test-Path -LiteralPath (Join-Path $ClHeaders 'cl.h'))) {
  Fail "OpenCL C headers not found (give -ClHeaders <dir with cl.h>); expected $workspace\tools-dl\opencl-icd-loader\src\OpenCL-Headers-*"
}
$ClHeaders = [IO.Path]::GetFullPath($ClHeaders)

# 加载器产物：C2 的输出目录在别的构建工作树里，路径带时间戳，所以按 <arch>\OpenCL.lib 找最新的一份。
if (-not $LoaderDir) {
  $hit = @(Get-ChildItem -Path (Join-Path $workspace 'gpu-win*\out\opencl-loader\*') -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName "$Arch\OpenCL.lib") } |
    Sort-Object LastWriteTime -Descending)
  if ($hit.Count -gt 0) { $LoaderDir = $hit[0].FullName }
}
if (-not $LoaderDir) { Fail "no OpenCL loader output for $Arch (give -LoaderDir <dir with $Arch\OpenCL.lib>)" }
$LoaderDir = [IO.Path]::GetFullPath($LoaderDir)
$OpenClLib = Join-Path $LoaderDir "$Arch\OpenCL.lib"
if (-not (Test-Path -LiteralPath $OpenClLib)) { Fail "OpenCL import library not found: $OpenClLib" }
$LoaderLibMachine = Get-LibMachine $OpenClLib
if ($LoaderLibMachine -ne $peWant) {
  Fail ('OpenCL.lib is not {0}: 0x{1:X4}, want 0x{2:X4}, {3}' -f $peWantName, $LoaderLibMachine, $peWant, $OpenClLib)
}

Say "  apps    $AppsDir"
Say "  loader  $OpenClLib"
Say "  headers $ClHeaders"
foreach ($k in 'clinfo', 'clpeak', 'clblast', 'clhpp') {
  if ($k -ne 'clhpp' -and $src[$k]) { Say ("  {0,-7} {1} (tag {2})" -f $k, $src[$k], (Get-AppTag $src[$k])) }
}
# 要编的程序缺源码就停；clinfo 只要 clpeak 时不必有 clinfo 的源码
foreach ($k in @('clinfo', 'clpeak', 'clblast')) {
  if (($App -eq 'all' -or $App -eq $k) -and -not $src[$k]) {
    Fail "$k source not found under $AppsDir\$k\src (expected $k-<tag> unpacked there)"
  }
}
if (($App -eq 'all' -or $App -eq 'clpeak') -and -not $src['clhpp']) {
  Fail "OpenCL-CLHPP source not found under $AppsDir\OpenCL-CLHPP\src (clpeak includes <CL/opencl.hpp>)"
}

if ($Clean) {
  foreach ($d in @($BuildRoot)) { if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force } }
}
New-Item -ItemType Directory -Force $BuildRoot | Out-Null
New-Item -ItemType Directory -Force $PkgDir | Out-Null

# ---- 2. 拼 include 根 --------------------------------------------------------------------------------------------------
# 两个源码包各给一半：C 头来自 OpenCL-Headers，opencl.hpp 来自 OpenCL-CLHPP。
# clpeak 的 <CL/opencl.hpp> 与被它包含的 <CL/cl.h> 必须在同一个 include 根下：CMake 的 FindOpenCL
# 只接受一个目录，两个根分别给会有一个头找不到。
$ClInclude = Join-Path $BuildRoot 'cl-include'
New-Item -ItemType Directory -Force (Join-Path $ClInclude 'CL') | Out-Null
Copy-Item -Path (Join-Path $ClHeaders '*') -Destination (Join-Path $ClInclude 'CL') -Force
if ($src['clhpp']) {
  Copy-Item -Path (Join-Path $src['clhpp'] 'include\CL\*.hpp') -Destination (Join-Path $ClInclude 'CL') -Force
}
Say "  include $ClInclude (CL headers + CLHPP headers)"
$clVer = 'unknown'
# cl 不带参数时打印版本行，本机是中文界面的那一行；取其中第一个 x.y.z 作版本号
foreach ($l in @(& $ClExe 2>&1 | ForEach-Object { "$_" })) {
  if ("$l" -match '(\d+\.\d+\.\d+)') { $clVer = "MSVC $($Matches[1])"; break }
}
$cmakeVer = (@(& $CMake --version | ForEach-Object { "$_".Trim() } | Where-Object { $_ -match '^cmake version' }) + @('unknown'))[0]
$ninjaVer = ((@(& $Ninja --version 2>&1 | ForEach-Object { "$_".Trim() }) + @('unknown'))[0])
$built = [ordered]@{}   # 程序名 -> 产物文件名列表
$warnCount = @{}

# ---- 3. clinfo ---------------------------------------------------------------------------------------------------------
if ($App -eq 'all' -or $App -eq 'clinfo') {
  $dir = Join-Path $BuildRoot 'clinfo'
  New-Item -ItemType Directory -Force $dir | Out-Null
  # 上游只有 nmake 用的 Makefile.win：一个 C 文件，直接给 cl。CL_TARGET_OPENCL_VERSION 由 src\ext.h 定成 220。
  $body = @('@echo off', 'set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"',
    "call `"$VcVars`" $archTarget >nul || exit /b 1",
    "cd /d `"$dir`" || exit /b 1",
    "cl /nologo /utf-8 /O2 /MT /D_CRT_SECURE_NO_WARNINGS /I `"$ClInclude`" `"$($src['clinfo'])\src\clinfo.c`" /Fe:clinfo.exe /link /nologo `"$OpenClLib`" || exit /b 1",
    'del /q *.obj 2>nul')
  $bat = Join-Path $BuildRoot 'build-clinfo.cmd'
  [IO.File]::WriteAllLines($bat, [string[]]$body, $ascii)
  Say "=== clinfo: cl $($src['clinfo'])\src\clinfo.c"
  $r = Invoke-Logged 'cmd.exe' @('/d', '/c', "`"$bat`"")
  if ($r.ExitCode -ne 0) { Fail "clinfo build failed (exit $($r.ExitCode), cmd $bat)" }
  $warnCount['clinfo'] = @($r.Lines | Where-Object { $_ -match '\bwarning [A-Z]+\d+' }).Count
  $built['clinfo'] = @('clinfo.exe')
}

# ---- 4. clpeak ---------------------------------------------------------------------------------------------------------
if ($App -eq 'all' -or $App -eq 'clpeak') {
  $dir = Join-Path $BuildRoot 'clpeak'
  # 只开 OpenCL 后端：Vulkan、CUDA、ROCm、Metal、oneAPI、CPU、ONNX、CoreML、LiteRT 与 GUI 都不编，
  # 本项目判的是 OpenCL 实现。GUI 关掉后 src\ffi 自己 return，不需要 Flutter。
  # 编译器钉成 cl：clpeak 缺省会挑 VS 里的 clang-cl（理由是 CPU 后端的 dtype 覆盖），那个后端这里关掉了，
  # 三个程序用同一套编译器，警告的来源才一致。
  # OpenCL 的头与本库直接给 FindOpenCL：它只接受一个 include 目录，拼好的那一份里有 cl.h 与 opencl.hpp。
  $cfgArgs = @('-S', $src['clpeak'], '-B', $dir, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
    '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded', '-DCMAKE_C_COMPILER=cl', '-DCMAKE_CXX_COMPILER=cl',
    '-DCLPEAK_ENABLE_OPENCL=ON', '-DCLPEAK_ENABLE_VULKAN=OFF', '-DCLPEAK_ENABLE_CUDA=OFF',
    '-DCLPEAK_ENABLE_ROCM=OFF', '-DCLPEAK_ENABLE_METAL=OFF', '-DCLPEAK_ENABLE_ONEAPI=OFF',
    '-DCLPEAK_ENABLE_CPU=OFF', '-DCLPEAK_ENABLE_ONNX=OFF', '-DCLPEAK_ENABLE_COREML=OFF',
    '-DCLPEAK_ENABLE_LITERT=OFF', '-DCLPEAK_ENABLE_GUI=OFF',
    "-DOpenCL_INCLUDE_DIR=$ClInclude", "-DOpenCL_LIBRARY=$OpenClLib",
    "-DCLPEAK_VERSION_OVERRIDE=$(Get-AppTag $src['clpeak'])")
  Say "=== clpeak: cmake configure $dir"
  $r = Invoke-Logged $CMake $cfgArgs
  if ($r.ExitCode -ne 0) { Fail "clpeak configure failed (exit $($r.ExitCode), log $LogFile)" }
  Say "=== clpeak: cmake --build (target clpeak, $jobs jobs)"
  $r = Invoke-Logged $CMake @('--build', $dir, '--target', 'clpeak', '--parallel', "$jobs")
  if ($r.ExitCode -ne 0) { Fail "clpeak build failed (exit $($r.ExitCode), log $LogFile)" }
  $warnCount['clpeak'] = @($r.Lines | Where-Object { $_ -match '\bwarning [A-Z]+\d+' }).Count
  $built['clpeak'] = @('clpeak.exe')
}

# ---- 5. CLBlast --------------------------------------------------------------------------------------------------------
if ($App -eq 'all' -or $App -eq 'clblast') {
  $dir = Join-Path $BuildRoot 'clblast'
  # 库与实际程序都编，测试（TESTS，要与参考 BLAS 比对）与样例（SAMPLES，会从网上取 opencl.hpp）不编。
  # 客户端（CLIENTS）只编 xgemm 一个：其余客户端是同一套代码换个例程，判体积与性能用不上。
  # OVERRIDE_MSVC_FLAGS_TO_MT 是 CLBlast 自己的选项，缺省就开，用它把 CRT 编成静态的。
  $cfgArgs = @('-S', $src['clblast'], '-B', $dir, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
    '-DBUILD_SHARED_LIBS=ON', '-DCLIENTS=ON', '-DTESTS=OFF', '-DTUNERS=OFF', '-DSAMPLES=OFF',
    '-DOPENCL=ON', '-DCUDA=OFF', '-DNETLIB=OFF', '-DOVERRIDE_MSVC_FLAGS_TO_MT=ON',
    "-DOPENCL_INCLUDE_DIRS=$ClInclude", "-DOPENCL_LIBRARIES=$OpenClLib")
  Say "=== CLBlast: cmake configure $dir"
  $r = Invoke-Logged $CMake $cfgArgs
  if ($r.ExitCode -ne 0) { Fail "CLBlast configure failed (exit $($r.ExitCode), log $LogFile)" }
  Say "=== CLBlast: cmake --build (targets clblast clblast_client_xgemm, $jobs jobs)"
  $r = Invoke-Logged $CMake @('--build', $dir, '--target', 'clblast', 'clblast_client_xgemm', '--parallel', "$jobs")
  if ($r.ExitCode -ne 0) { Fail "CLBlast build failed (exit $($r.ExitCode), log $LogFile)" }
  $warnCount['clblast'] = @($r.Lines | Where-Object { $_ -match '\bwarning [A-Z]+\d+' }).Count
  $built['clblast'] = @('clblast.dll', 'clblast_client_xgemm.exe')
}

# ---- 6. 核产物 ---------------------------------------------------------------------------------------------------------
# 导入白名单：系统 DLL、OpenCL.dll（加载器）与 CLBlast 自己的 DLL。出现别的名字说明把编译机上的东西
# 链了进来，拷到板上会起不来。
$allowed = @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'shell32.dll', 'shlwapi.dll',
  'ole32.dll', 'oleaut32.dll', 'uuid.dll', 'setupapi.dll', 'version.dll', 'winmm.dll', 'bcrypt.dll',
  'crypt32.dll', 'rpcrt4.dll', 'powrprof.dll', 'dbghelp.dll', 'cfgmgr32.dll', 'runtimeobject.dll',
  'combase.dll', 'dxgi.dll', 'msvcrt.dll', 'ucrtbase.dll', 'opencl.dll', 'clblast.dll')
Say "=== verify: machine type and imports"
$found = [ordered]@{}   # 产物文件名 -> 完整路径
foreach ($k in $built.Keys) {
  $dir = Join-Path $BuildRoot $k
  foreach ($f in $built[$k]) {
    $p = Join-Path $dir $f
    if (-not (Test-Path -LiteralPath $p)) { Fail "$k produced no ${f} at $p" }
    $m = Get-PeMachine $p
    if ($m -ne $peWant) { Fail ('{0} machine 0x{1:X4}, want 0x{2:X4} ({3}): {4}' -f $f, $m, $peWant, $peWantName, $p) }
    $depOut = @(& $Dumpbin /nologo /dependents $p 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Fail "dumpbin /dependents failed: $p" }
    $deps = @($depOut | ForEach-Object { if ($_.Trim() -match '(?i)^([\w.\-]+\.dll)$') { $Matches[1] } } | Sort-Object -Unique)
    $odd = @($deps | Where-Object { $allowed -notcontains $_.ToLowerInvariant() -and $_ -notmatch '^(?i)(api-ms-win-|ext-ms-)' })
    if ($odd.Count -gt 0) { Fail "$f imports non-system DLL(s): $($odd -join ', '): $p" }
    Say ('  {0,-26} {1} {2,10:N0} bytes  imports {3}' -f $f, $peWantName, (Get-Item -LiteralPath $p).Length, ($deps -join ','))
    $found[$f] = $p
  }
}

# ---- 7. 打包 -----------------------------------------------------------------------------------------------------------
# 产物直接写进 pkg-<arch>\：板上脚本按这个目录找程序，不带时间戳，重新编就覆盖。
foreach ($f in $found.Keys) { Copy-Item -LiteralPath $found[$f] -Destination (Join-Path $PkgDir $f) -Force }

# build-info.txt 的键与值用英文：这个文件随产物上板，经 ssh 读中文会乱码。
$infoLines = @(
  "package      = $PkgDir",
  "built        = $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')",
  "target       = Windows $peWantName (PE 0x$('{0:X4}' -f $peWant)), Release, vcvarsall $archTarget",
  "host         = x64 build machine -> $Arch",
  "compiler     = $clVer",
  "cmake        = $cmakeVer",
  "ninja        = $ninjaVer",
  "opencl_lib   = $OpenClLib (Khronos ICD loader built by tools\opencl\build-icd-loader.ps1; the board runs System32\OpenCL.dll)",
  "opencl_hdr   = $ClHeaders (Khronos OpenCL-Headers, the same release as the CLHPP headers)",
  "opencl_hpp   = $(if ($src['clhpp']) { "$($src['clhpp'])\include\CL\opencl.hpp" } else { 'not used' })",
  "include_root = $ClInclude",
  "",
  "programs:"
)
# 一件产物一条：库与客户端的作用不同，不能共用一句说明。
$appTags = @(
  @{ App = 'clinfo'; Dir = $src['clinfo']; File = 'clinfo.exe'; What = 'device and platform info' }
  @{ App = 'clpeak'; Dir = $src['clpeak']; File = 'clpeak.exe'; What = 'compute and bandwidth' }
  @{ App = 'clblast'; Dir = $src['clblast']; File = 'clblast.dll'; What = 'CLBlast library (the clients load it)' }
  @{ App = 'clblast'; Dir = $src['clblast']; File = 'clblast_client_xgemm.exe'; What = 'CLBlast xgemm performance client' }
)
foreach ($t in $appTags) {
  if (-not (Test-Path -LiteralPath (Join-Path $PkgDir $t.File))) { continue }
  $w = if ($warnCount.ContainsKey($t.App)) { $warnCount[$t.App] } else { 0 }
  $infoLines += ("  {0,-26} {1}; tag {2}; warnings in this build {3}" -f $t.File, $t.What, (Get-AppTag $t.Dir), $w)
}
$infoLines += @(
  "",
  "not built:",
  "  CLBlast tests (they compare against a reference BLAS; this project has none) and samples (SAMPLES fetches opencl.hpp at configure time; nothing is downloaded here)",
  "  the other CLBlast clients (same code, another routine)",
  "  clpeak backends Vulkan, CUDA, ROCm, Metal, oneAPI, CPU, ONNX, CoreML, LiteRT, and the GUI",
  "",
  "imports      = system DLLs, OpenCL.dll, and CLBlast's own DLL; the CRT is static (/MT), no VC runtime in this folder",
  "loader       = not included: the board uses the system one, the ARM64X one in System32 for native ARM64 and x64 emulated processes and the x86 one in SysWOW64 for 32-bit processes; copy one next to the programs for a run on the PC"
)
[IO.File]::WriteAllText((Join-Path $PkgDir 'build-info.txt'), (($infoLines -join "`r`n") + "`r`n"), $utf8)

Say '=== package'
foreach ($f in @(Get-ChildItem -LiteralPath $PkgDir -File | Sort-Object Name)) {
  Say ('  {0,-26} {1,10:N0} bytes' -f $f.Name, $f.Length)
}
foreach ($k in $warnCount.Keys) { if ($warnCount[$k]) { Warn "$k compiled with $($warnCount[$k]) warning(s), listed above" } }
Say "OPENCL-APPS: OK $PkgDir"
Save-Log
exit 0
