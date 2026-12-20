# build-vkd3d-tests.ps1：在电脑上编出 vkd3d-proton 的 D3D12 测试程序 d3d12.exe（x64 或 ARM64），
# 整理成可以整个拷上开发板的产物目录。
# 只编测试程序，不编 vkd3d-proton 自己的 D3D12 翻译层：测试程序在 Windows 上经 LoadLibraryA
# 装载系统的 d3d12.dll，同目录里若有一份 d3d12.dll 会按 DLL 搜索次序顶替系统运行时，测的就不是本驱动。
# 源文件只读（-Src 是源码副本）；目标文件、生成的头、产物都在 -BuildDir 与 -PkgDir 下。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\vkd3d\build-vkd3d-tests.ps1 -Arch x64

.DESCRIPTION
  1. 导入 VS 2022 BuildTools 的 vcvarsall（x64 档 x64，ARM64 档 x64_arm64，即 x64 主机交叉编 ARM64）。
  2. widl 把 include\meson.build 的 vkd3d_idl 表里每份 IDL 生成头到 <BuildDir>\include\；
     并按 vkd3d_build.h.in、vkd3d_version.h.in 生成两个版本头，@VCS_TAG@ 填 COMMIT.txt 的前 8 位。
     -Widl 是 widl 的调用方式，缺省经 WSL 调用；首词是 wsl 时把 Windows 路径换成 /mnt/<盘符小写>/。
     调用前先跑一次 widl -V，命令不存在或跑不起来时立即按失败行退出。
  3. 用 VS 自带 clang-cl 逐个编译 tests\meson.build 的 d3d12_test_src、d3d12_test_utils.c 与
     libs\vkd3d-common 的源码（表从 meson.build 读，不另抄一份），目标文件写进构建目录。
     编译参数照 mesa\tests\build-tests.ps1（/MT 与 /NODEFAULTLIB:libucrt.lib ucrt.lib 的"混合 CRT"、
     只依赖系统 DLL）。第三方源码不加 /WX，警告只进日志。
     ARM64 档另生成一份补头并用 /FI 带上：clang 19 没有声明 winnt.h 在 ARM64 上引用的有序
     Interlocked 内建函数与 __rdtsc（详见脚本里的注释）。Vulkan 头取源码副本的 khronos\Vulkan-Headers，
     未取出时取电脑上最新一版 Vulkan SDK 的头。
  4. 逐个编译之后生成一份转发源（把测试程序直接调用的四个 d3d12.dll 入口改为运行时装载后转发），
     再 lld-link 链接 d3d12.exe，核对 PE 机器类型（x64 0x8664、ARM64 0xAA64）与导入表：
     只能是系统 DLL；出现 d3d12.dll 是错误。
  5. x64 档在电脑上运行 d3d12.exe --list-tests 取全部用例名（它只打印名字，不建设备），按定义所在的
     源文件分组；名字以 _dxbc 或 _dxil 结尾而找不到定义的，去掉后缀再找。仍找不到时构建失败并列出名字。
     ARM64 档不能运行，用例清单与分组表从邻居目录 pkg-x64 拷（先编 x64）。
  6. 产物目录：d3d12.exe、COPYING、SOURCE.txt、vkd3d-tests.txt、vkd3d-groups.csv。
  末行 BUILD-VKD3D-TESTS: OK arch=<arch> tests=<n> groups=<n> pkg=<目录>；失败时末行
  BUILD-VKD3D-TESTS: FAIL <哪一步> <原因>，退出码 1。

.EXAMPLE
  pwsh -NoProfile -File tools\vkd3d\build-vkd3d-tests.ps1 -Arch x64 -BuildDir ..\tools-dl\vkd3d-proton\build-x64 -PkgDir ..\tools-dl\vkd3d-proton\pkg-x64
#>
# 文档：D12-TEST-SUITE
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # vkd3d-proton 源码副本的根（含 meson.build），只读。缺省 <tools-dl>\vkd3d-proton\src
  [string]$Src,
  [ValidateSet('arm64', 'x64')] [string]$Arch = 'arm64',
  # 构建目录。缺省 <tools-dl>\vkd3d-proton\build-<arch>
  [string]$BuildDir,
  # 产物目录。缺省 <tools-dl>\vkd3d-proton\pkg-<arch>
  [string]$PkgDir,
  # widl 的调用方式；不是经 wsl 调用时按 Windows 路径传参
  [string]$Widl = 'wsl -d Ubuntu-24.04 -- x86_64-w64-mingw32-widl',
  # 先删掉构建目录，从头生成头文件并全量重编
  [switch]$Clean
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)

function Write-Step([string]$Msg) { [Console]::WriteLine($Msg) }
function Stop-Build([string]$Step, [string]$Msg) { [Console]::WriteLine("BUILD-VKD3D-TESTS: FAIL $Step $Msg"); exit 1 }

# ---- 0. 路径与参数 ----------------------------------------------------------------------------------------------------------
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
# <tools-dl> 是维护者本机放下载的工具与源码的目录，不随仓库发布：取环境变量 RK3588GPU_TOOLS_DL，
# 没设时是仓库旁边的 tools-dl（<仓库根>\..\tools-dl）。
$toolsDl = if ($env:RK3588GPU_TOOLS_DL) { $env:RK3588GPU_TOOLS_DL } else { Join-Path (Split-Path $repo -Parent) 'tools-dl' }
$dlRoot = Join-Path $toolsDl 'vkd3d-proton'
if (-not $Src) { $Src = Join-Path $dlRoot 'src' }
if (-not $BuildDir) { $BuildDir = Join-Path $dlRoot "build-$Arch" }
if (-not $PkgDir) { $PkgDir = Join-Path $dlRoot "pkg-$Arch" }
$Src = [IO.Path]::GetFullPath($Src)
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$PkgDir = [IO.Path]::GetFullPath($PkgDir)

foreach ($f in @('meson.build', 'tests\meson.build', 'tests\d3d12_tests.h', 'include\meson.build',
                 'libs\vkd3d-common\meson.build', 'vkd3d_build.h.in', 'vkd3d_version.h.in', 'COPYING')) {
  if (-not (Test-Path -LiteralPath (Join-Path $Src $f))) { Stop-Build 'src' "source incomplete: $(Join-Path $Src $f) missing" }
}
foreach ($d in @($BuildDir, $PkgDir)) {
  if ($d -like "$Src*") { Stop-Build 'paths' "build and package dirs must be outside the source tree: $d" }
}
if ($Clean -and (Test-Path -LiteralPath $BuildDir)) { Remove-Item -LiteralPath $BuildDir -Recurse -Force }
$IncDir = Join-Path $BuildDir 'include'
$ObjDir = Join-Path $BuildDir 'obj'
New-Item -ItemType Directory -Force $IncDir, $ObjDir | Out-Null

# meson 的表是唯一的源文件清单：按 "名字 = [ ... ]" 取出其中的字符串项，不在本脚本里另抄一份。
function Get-MesonList([string]$File, [string]$Variable) {
  $text = Get-Content -LiteralPath $File -Raw
  $m = [regex]::Match($text, "(?s)\b$([regex]::Escape($Variable))\s*=\s*\[(.*?)\]")
  if (-not $m.Success) { Stop-Build 'src' "$Variable not found in $File" }
  return @([regex]::Matches($m.Groups[1].Value, "'([^']+)'") | ForEach-Object { $_.Groups[1].Value })
}

$idlNames = Get-MesonList (Join-Path $Src 'include\meson.build') 'vkd3d_idl'
$testSrcNames = Get-MesonList (Join-Path $Src 'tests\meson.build') 'd3d12_test_src'
$commonSrcNames = Get-MesonList (Join-Path $Src 'libs\vkd3d-common\meson.build') 'vkd3d_common_src'
$testSrcNames += 'd3d12_test_utils.c'

$machine = if ($Arch -eq 'arm64') { 'ARM64' } else { 'X64' }
$machineId = if ($Arch -eq 'arm64') { 0xAA64 } else { 0x8664 }
$targetTriple = if ($Arch -eq 'arm64') { 'aarch64-pc-windows-msvc' } else { 'x86_64-pc-windows-msvc' }
$vcvarsArg = if ($Arch -eq 'arm64') { 'x64_arm64' } else { 'x64' }

# ---- 1. 工具链环境 ----------------------------------------------------------------------------------------------------------
. (Join-Path $PSScriptRoot '..\env-dedup.ps1')
Merge-DuplicateEnvironment
$env:VSLANG = '1033'
$vsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path -LiteralPath $vcvars)) { Stop-Build 'toolchain' "vcvarsall.bat not found: $vcvars" }
$envLines = & cmd.exe /d /c "`"$vcvars`" $vcvarsArg >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { Stop-Build 'toolchain' "vcvarsall $vcvarsArg failed" }
foreach ($line in $envLines) {
  if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
}
$clangCl = Join-Path $vsRoot 'VC\Tools\Llvm\x64\bin\clang-cl.exe'
$lldLink = Join-Path $vsRoot 'VC\Tools\Llvm\x64\bin\lld-link.exe'
foreach ($t in @($clangCl, $lldLink)) {
  if (-not (Test-Path -LiteralPath $t)) { Stop-Build 'toolchain' "$t not found" }
}
$dumpbin = (Get-Command dumpbin.exe -ErrorAction SilentlyContinue).Source
if (-not $dumpbin) { Stop-Build 'toolchain' "dumpbin.exe not found after vcvarsall $vcvarsArg" }

# Vulkan 头：vkd3d_win32.h 无条件包含 <vulkan/vulkan.h>，而源码副本的 khronos\Vulkan-Headers 是
# 没有取出的子模块。先认源码副本里的（取出来时用它），没有时用电脑上 Vulkan SDK 的头（只读，只作 -I）。
$sdkIncludes = @(Get-ChildItem 'C:\VulkanSDK' -Directory -ErrorAction SilentlyContinue |
  Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName 'Include' })
$vkInc = ''
foreach ($d in @((Join-Path $Src 'khronos\Vulkan-Headers\include')) + $sdkIncludes) {
  if (Test-Path -LiteralPath (Join-Path $d 'vulkan\vulkan.h')) { $vkInc = $d; break }
}
if (-not $vkInc) { Stop-Build 'toolchain' 'vulkan/vulkan.h not found (khronos\Vulkan-Headers submodule and Vulkan SDK both missing)' }
Write-Step "vulkan headers: $vkInc"

# ---- 2. widl：IDL 头与两个版本头 -------------------------------------------------------------------------------------------
$widlCmd = @($Widl -split '\s+')
$widlExe = $widlCmd[0]
$widlPre = @($widlCmd | Select-Object -Skip 1)
$useWsl = $widlExe -match '(?i)^wsl(\.exe)?$'
function ConvertTo-ToolPath([string]$Path) {
  # 经 WSL 调 widl 时路径要写成 /mnt/<盘符小写>/...
  if (-not $useWsl) { return $Path }
  $full = [IO.Path]::GetFullPath($Path)
  if ($full -notmatch '^([A-Za-z]):\\(.*)$') { Stop-Build 'widl' "cannot convert path for WSL: $Path" }
  return "/mnt/$($Matches[1].ToLowerInvariant())/$($Matches[2] -replace '\\', '/')"
}
function Join-ToolPath([string]$Base, [string]$Leaf) {
  # WSL 下的路径分隔符是 /，反斜杠在 Linux 里是文件名的普通字符，不能用 Join-Path
  if ($useWsl) { return "$Base/$Leaf" }
  return (Join-Path $Base $Leaf)
}
$srcToolPath = ConvertTo-ToolPath $Src
$srcIncToolPath = Join-ToolPath $srcToolPath 'include'
# 先探测一次 widl 能否启动。命令不存在时 PowerShell 抛出 CommandNotFoundException，末行就不是失败行，
# 调用者看不出是哪一步失败；WSL 里的命令不存在时退出码为 127，同样在这里拦下。
try {
  $widlProbe = & $widlExe @widlPre -V 2>&1
} catch {
  # 异常消息随系统语言变化，中文经 ssh 传回会成为乱码，这里只写英文原因
  Stop-Build 'widl' "$Widl does not run: $widlExe not found or cannot start ($($_.Exception.GetType().Name))"
}
if ($LASTEXITCODE -ne 0) {
  $probeText = @($widlProbe | ForEach-Object { "$_".Trim() } | Where-Object { $_ }) -join ' '
  Stop-Build 'widl' "$Widl does not run: widl -V exited $LASTEXITCODE$($probeText ? ": $probeText" : '')"
}
foreach ($idl in $idlNames) {
  $out = Join-Path $IncDir ($idl -replace '\.idl$', '.h')
  & $widlExe @widlPre -h -o (ConvertTo-ToolPath $out) -I $srcIncToolPath (Join-ToolPath $srcIncToolPath $idl)
  if ($LASTEXITCODE -ne 0) { Stop-Build 'widl' "$idl failed (exit $LASTEXITCODE)" }
}
Write-Step "widl: $(@($idlNames).Count) header(s) in $IncDir"

$commitFile = Join-Path $Src 'COMMIT.txt'
$tag = if (Test-Path -LiteralPath $commitFile) { (Get-Content -LiteralPath $commitFile -Raw).Trim() } else { '' }
if ($tag -notmatch '^[0-9a-fA-F]{8,}$') { Stop-Build 'version' "COMMIT.txt must hold a commit hash, got '$tag'" }
$tag = $tag.Substring(0, 8)
foreach ($h in @(@{ In = 'vkd3d_build.h.in'; Out = 'vkd3d_build.h' }, @{ In = 'vkd3d_version.h.in'; Out = 'vkd3d_version.h' })) {
  $text = (Get-Content -LiteralPath (Join-Path $Src $h.In) -Raw) -replace '@VCS_TAG@', $tag
  [IO.File]::WriteAllText((Join-Path $IncDir $h.Out), $text, $utf8)
}

# ---- 3. 编译 ---------------------------------------------------------------------------------------------------------------
# 与 vkd3d-proton 的 meson 工程参数一致：_WIN32_WINNT、PACKAGE_VERSION、关闭 trace（Release 构建的缺省）；
# 警告抑制照 vkd3d-proton 根 meson.build 的写法，用 /wdNNNN 与 -Wno-*，clang-cl 都认。
$projectVersion = [string]([regex]::Match((Get-Content -LiteralPath (Join-Path $Src 'meson.build') -Raw),
    "version\s*:\s*'([^']+)'").Groups[1].Value)
if (-not $projectVersion) { Stop-Build 'src' 'project version not found in meson.build' }
$commonFlags = @("--target=$targetTriple", '/nologo', '/c', '/W4', '/O2', '/Zi', '/MT', '/utf-8',
  '-D_CRT_SECURE_NO_WARNINGS', '-D_WIN32_WINNT=0x600', '-D_GNU_SOURCE', ('-DPACKAGE_VERSION="' + $projectVersion + '"'),
  '-DVKD3D_NO_TRACE_MESSAGES',
  '-Wno-unused-parameter', '-Wno-missing-field-initializers',
  '/wd4244', '/wd4101', '/wd4267', '/wd4996', '/wd4334', '/wd4146', '/wd4305',
  '/I', $IncDir, '/I', (Join-Path $Src 'include\private'), '/I', (Join-Path $Src 'include'),
  '/I', (Join-Path $Src 'tests'), '/I', $vkInc)
foreach ($d in @((Join-Path $Src 'khronos\SPIRV-Headers\include'))) {
  if (Test-Path -LiteralPath $d) { $commonFlags += @('/I', $d) }
}

# ARM64 的补头：Windows SDK 的 winnt.h 在 ARM64 上把 InterlockedXxxNoFence/Acquire/Release 映射到
# _InterlockedXxx_nf/_acq/_rel，MSVC 的 intrin.h 声明了这一组；clang 19 的 intrin.h 没有（也没有 __rdtsc），
# 而 vkd3d_atomic.h 在 _MSC_VER 下按 MSVC 的名字展开，源码因此无法编译。这里只补声明：这些名字在 clang 里
# 是内建函数，声明之后调用会生成对应的原子指令。__rdtsc 用 clang 的读周期计数器。
# 补头不能包含 windows.h：vkd3d_windows.h 只在 windows.h 尚未包含时定义 __C89_NAMELESS，先生成会缺这个宏。
if ($Arch -eq 'arm64') {
  $intrHeader = Join-Path $BuildDir 'arm64-intrinsics.h'
  $intrText = @'
/* 生成的补头：补上 clang 19 没有声明的 ARM64 有序 Interlocked 内建函数与 __rdtsc。 */
#ifndef VKD3D_ARM64_INTRINSICS_H
#define VKD3D_ARM64_INTRINSICS_H

#include <intrin.h>

#define VKD3D_DECL_BIN32(base) \
    long _Interlocked##base##_nf(long volatile *, long); \
    long _Interlocked##base##_acq(long volatile *, long); \
    long _Interlocked##base##_rel(long volatile *, long);
#define VKD3D_DECL_UN32(base) \
    long _Interlocked##base##_nf(long volatile *); \
    long _Interlocked##base##_acq(long volatile *); \
    long _Interlocked##base##_rel(long volatile *);
#define VKD3D_DECL_BIN64(base) \
    long long _Interlocked##base##64_nf(long long volatile *, long long); \
    long long _Interlocked##base##64_acq(long long volatile *, long long); \
    long long _Interlocked##base##64_rel(long long volatile *, long long);
#define VKD3D_DECL_UN64(base) \
    long long _Interlocked##base##64_nf(long long volatile *); \
    long long _Interlocked##base##64_acq(long long volatile *); \
    long long _Interlocked##base##64_rel(long long volatile *);

VKD3D_DECL_BIN32(Exchange)
VKD3D_DECL_BIN32(ExchangeAdd)
VKD3D_DECL_BIN32(Add)
VKD3D_DECL_BIN32(And)
VKD3D_DECL_BIN32(Or)
VKD3D_DECL_BIN32(Xor)
VKD3D_DECL_UN32(Increment)
VKD3D_DECL_UN32(Decrement)
VKD3D_DECL_BIN64(Exchange)
VKD3D_DECL_BIN64(ExchangeAdd)
VKD3D_DECL_BIN64(Add)
VKD3D_DECL_BIN64(And)
VKD3D_DECL_BIN64(Or)
VKD3D_DECL_BIN64(Xor)
VKD3D_DECL_UN64(Increment)
VKD3D_DECL_UN64(Decrement)

long _InterlockedCompareExchange_nf(long volatile *, long, long);
long _InterlockedCompareExchange_acq(long volatile *, long, long);
long _InterlockedCompareExchange_rel(long volatile *, long, long);
long long _InterlockedCompareExchange64_nf(long long volatile *, long long, long long);
long long _InterlockedCompareExchange64_acq(long long volatile *, long long, long long);
long long _InterlockedCompareExchange64_rel(long long volatile *, long long, long long);

static __inline unsigned long long __rdtsc(void)
{
    return __builtin_readcyclecounter();
}

#endif
'@
  [IO.File]::WriteAllText($intrHeader, $intrText, $utf8)
  $commonFlags += @('/FI', $intrHeader)
}

$objects = [System.Collections.Generic.List[string]]::new()
function Compile-One([string]$Prefix, [string]$Source) {
  $obj = Join-Path $ObjDir ("{0}-{1}.obj" -f $Prefix, [IO.Path]::GetFileNameWithoutExtension($Source))
  Write-Step "compile: $Source"
  & $clangCl @commonFlags "/Fo$obj" $Source
  if ($LASTEXITCODE -ne 0) { Stop-Build 'compile' "$Source failed (exit $LASTEXITCODE)" }
  $objects.Add($obj)
}
foreach ($s in $testSrcNames) { Compile-One 'tests' (Join-Path $Src "tests\$s") }
foreach ($s in $commonSrcNames) { Compile-One 'common' (Join-Path $Src "libs\vkd3d-common\$s") }

# 上游在 Windows 上以 d3d12.lib 链接测试程序直接调用的四个 d3d12.dll 入口（tests\meson.build 的 lib_d3d12）。
# 本项目的产物要求导入表里不出现 d3d12.dll，因此在构建目录生成一份转发源：运行时装载系统的 d3d12.dll
# 再转发，与测试程序对其它入口（d3d12_crosstest.h 的 get_d3d12_pfn）的做法相同。源码副本不改。
$shimPath = Join-Path $BuildDir 'd3d12_forwarders.c'
$shimText = @'
/* 生成的转发源：把测试程序直接调用的 d3d12.dll 入口改为运行时装载后转发，使导入表里没有 d3d12.dll。 */
#include <windows.h>
#include <d3d12.h>

static void *d3d12_entry(const char *name)
{
    static HMODULE module;
    if (!module)
        module = LoadLibraryA("d3d12.dll");
    return module ? (void *)GetProcAddress(module, name) : NULL;
}

STDAPI D3D12CreateDevice(IUnknown *adapter, D3D_FEATURE_LEVEL level, REFIID iid, void **device)
{
    HRESULT (WINAPI *fn)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **) = d3d12_entry("D3D12CreateDevice");
    return fn ? fn(adapter, level, iid, device) : E_FAIL;
}

STDAPI D3D12SerializeRootSignature(const D3D12_ROOT_SIGNATURE_DESC *desc, D3D_ROOT_SIGNATURE_VERSION version,
        ID3DBlob **blob, ID3DBlob **error_blob)
{
    HRESULT (WINAPI *fn)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **) =
            d3d12_entry("D3D12SerializeRootSignature");
    return fn ? fn(desc, version, blob, error_blob) : E_FAIL;
}

STDAPI D3D12CreateRootSignatureDeserializer(LPCVOID data, SIZE_T data_size, REFIID iid, void **deserializer)
{
    HRESULT (WINAPI *fn)(LPCVOID, SIZE_T, REFIID, void **) = d3d12_entry("D3D12CreateRootSignatureDeserializer");
    return fn ? fn(data, data_size, iid, deserializer) : E_FAIL;
}

STDAPI D3D12SerializeVersionedRootSignature(const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *desc,
        ID3DBlob **blob, ID3DBlob **error_blob)
{
    HRESULT (WINAPI *fn)(const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *, ID3DBlob **, ID3DBlob **) =
            d3d12_entry("D3D12SerializeVersionedRootSignature");
    return fn ? fn(desc, blob, error_blob) : E_FAIL;
}
'@
[IO.File]::WriteAllText($shimPath, $shimText, $utf8)
Compile-One 'shim' $shimPath

# ---- 4. 链接与核对 ---------------------------------------------------------------------------------------------------------
# 导入库：dxgi（CreateDXGIFactory1）、version 与 pathcch（vkd3d-common 的 platform.c）。
# 不链 d3d12.lib：测试程序经 LoadLibraryA 取 d3d12.dll 的入口，导入表里出现 d3d12.dll 会顶替系统运行时。
$exe = Join-Path $BuildDir 'd3d12.exe'
$linkFlags = @('/nologo', '/DEBUG', '/SUBSYSTEM:CONSOLE', '/ENTRY:mainCRTStartup', "/MACHINE:$machine", '/OPT:REF', '/OPT:NOICF',
  '/NODEFAULTLIB:libucrt.lib', 'ucrt.lib', 'kernel32.lib', 'user32.lib', 'dxgi.lib', 'version.lib', 'pathcch.lib')
& $lldLink @linkFlags "/OUT:$exe" "/PDB:$(Join-Path $BuildDir 'd3d12.pdb')" @objects
if ($LASTEXITCODE -ne 0) { Stop-Build 'link' "lld-link failed (exit $LASTEXITCODE)" }

$bytes = [IO.File]::ReadAllBytes($exe)
$peOff = [BitConverter]::ToInt32($bytes, 0x3C)
if ([BitConverter]::ToUInt32($bytes, $peOff) -ne 0x00004550) { Stop-Build 'pe' "$exe is not a PE image" }
$peMachine = [BitConverter]::ToUInt16($bytes, $peOff + 4)
if ($peMachine -ne $machineId) { Stop-Build 'pe' ('machine 0x{0:X4}, want 0x{1:X4} ({2})' -f $peMachine, $machineId, $machine) }

$depsOut = & $dumpbin /nologo /dependents $exe 2>&1
if ($LASTEXITCODE -ne 0) { Stop-Build 'imports' 'dumpbin /dependents failed' }
$deps = @($depsOut | ForEach-Object { "$_".Trim() } | Where-Object { $_ -match '(?i)\.dll$' } | Sort-Object -Unique)
$allowed = @(
  'kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'shell32.dll', 'shlwapi.dll', 'comctl32.dll',
  'comdlg32.dll', 'ole32.dll', 'oleaut32.dll', 'ws2_32.dll', 'setupapi.dll', 'version.dll', 'winmm.dll',
  'bcrypt.dll', 'crypt32.dll', 'rpcrt4.dll', 'secur32.dll', 'dwmapi.dll', 'powrprof.dll', 'dxgi.dll',
  'dbghelp.dll', 'pathcch.dll'
)
$bad = @($deps | Where-Object {
    $n = $_.ToLowerInvariant()
    ($allowed -notcontains $n) -and ($n -notmatch '^(api-ms-win-|ext-ms-)')
  })
if (@($deps | Where-Object { $_.ToLowerInvariant() -match '^(d3d12|d3d12core)\.dll$' }).Count -gt 0) {
  Stop-Build 'imports' ("the test program must load the system d3d12 at runtime, but imports: " + ($deps -join ', '))
}
if ($bad.Count -gt 0) { Stop-Build 'imports' ("unexpected imports: " + ($bad -join ', ')) }
Write-Step ('pe: {0} (0x{1:X4}), {2} bytes; imports: {3}' -f $machine, $peMachine, $bytes.Length, ($deps -join ', '))

# ---- 5. 用例清单与分组 -----------------------------------------------------------------------------------------------------
# 用例名按定义所在的源文件分组。组名是文件名去掉 d3d12_ 与 .c；d3d12.c 只有 main 与 decl_test 展开的原型，
# 不参与分组。名字以 _dxbc 或 _dxil 结尾而找不到定义的，去掉后缀再找；仍找不到的，按名字出现在哪个源文件里
# 认组。一个文件都认不出、或出现在多个文件里时记进 Missing，由调用者报错，不静默归进"杂项"。
function Get-VkdTestGroups {
  param([string]$TestsDir, [string[]]$TestSources, [string[]]$Names)
  $map = @{}
  foreach ($name in $TestSources) {
    if ($name -eq 'd3d12.c') { continue }
    $text = Get-Content -LiteralPath (Join-Path $TestsDir $name) -Raw
    $group = ($name -replace '^d3d12_', '') -replace '\.c$', ''
    # 定义写法有 void test_x(void) 与 static void test_x(bool use_dxil) 两种，两种都要认
    foreach ($m in [regex]::Matches($text, '(?m)^[ \t]*(?:static\s+)?void\s+(test_[A-Za-z0-9_]+)\s*\(')) {
      $n = $m.Groups[1].Value
      if (-not $map.ContainsKey($n)) { $map[$n] = @{ Group = $group; File = $name } }
    }
  }
  $rows = [System.Collections.Generic.List[string]]::new()
  $missing = [System.Collections.Generic.List[string]]::new()
  foreach ($n in $Names) {
    $hit = $null
    if ($map.ContainsKey($n)) { $hit = $map[$n] }
    elseif ($n -match '^(.*)_(dxbc|dxil)$' -and $map.ContainsKey($Matches[1])) { $hit = $map[$Matches[1]] }
    if ($hit) { $rows.Add("$n,$($hit.Group),$($hit.File)"); continue }
    $files = @($TestSources | Where-Object { $_ -ne 'd3d12.c' } | Where-Object {
        (Get-Content -LiteralPath (Join-Path $TestsDir $_) -Raw) -match "\b$([regex]::Escape($n))\b" })
    if ($files.Count -eq 1) {
      $rows.Add("$n,$(($files[0] -replace '^d3d12_', '') -replace '\.c$', ''),$($files[0])")
    } else {
      $missing.Add($n)
    }
  }
  return [pscustomobject]@{ Rows = @($rows); Missing = @($missing) }
}

function Get-TestTable([string]$Exe) {
  # --list-tests 每行一个用例名后退出，不建设备
  $out = & $Exe --list-tests 2>&1
  if ($LASTEXITCODE -ne 0) { Stop-Build 'list-tests' "$Exe --list-tests failed (exit $LASTEXITCODE)" }
  return @($out | ForEach-Object { "$_".Trim() } | Where-Object { $_ })
}

$testsFile = Join-Path $BuildDir 'vkd3d-tests.txt'
$groupsFile = Join-Path $BuildDir 'vkd3d-groups.csv'
if ($Arch -eq 'x64') {
  $names = Get-TestTable $exe
  $declared = @([regex]::Matches((Get-Content -LiteralPath (Join-Path $Src 'tests\d3d12_tests.h') -Raw),
      'decl_test\(\s*(test_[A-Za-z0-9_]+)\s*\)') | ForEach-Object { $_.Groups[1].Value })
  if (($names -join ',') -cne ($declared -join ',')) {
    # 两边不一致时写出各边独有的名字（每边最多 5 个），便于直接看出是哪一份清单掉了名字；
    # 名字集合相同而只是次序不同时，写出第一处次序不同的名字。
    $printedOnly = @($names | Where-Object { $declared -cnotcontains $_ } | Select-Object -First 5)
    $declaredOnly = @($declared | Where-Object { $names -cnotcontains $_ } | Select-Object -First 5)
    if ($printedOnly.Count -gt 0 -or $declaredOnly.Count -gt 0) {
      $detail = 'printed only: ' + ($(if ($printedOnly.Count -gt 0) { $printedOnly -join ' ' } else { '(none)' })) +
                '; declared only: ' + ($(if ($declaredOnly.Count -gt 0) { $declaredOnly -join ' ' } else { '(none)' }))
    } else {
      $i = 0
      while ($names[$i] -ceq $declared[$i]) { $i++ }
      $detail = "same names in a different order, first difference at #$($i + 1): printed $($names[$i]), declared $($declared[$i])"
    }
    Stop-Build 'list-tests' ("printed names differ from tests\d3d12_tests.h: printed $(@($names).Count), declared $(@($declared).Count); $detail")
  }

  $grouped = Get-VkdTestGroups -TestsDir (Join-Path $Src 'tests') -TestSources $testSrcNames -Names $names
  if (@($grouped.Missing).Count -gt 0) {
    Stop-Build 'groups' ("no source definition for: " + (@($grouped.Missing) -join ' '))
  }

  [IO.File]::WriteAllText($testsFile, (($names -join "`n") + "`n"), $utf8)
  [IO.File]::WriteAllText($groupsFile, ("name,group,file`n" + (@($grouped.Rows) -join "`n") + "`n"), $utf8)
} else {
  # ARM64 档在电脑上跑不了，清单与分组表取 x64 那次构建的产物（同一份源码、同一份 d3d12_tests.h）
  $x64Dir = Join-Path (Split-Path $PkgDir -Parent) 'pkg-x64'
  foreach ($f in @('vkd3d-tests.txt', 'vkd3d-groups.csv')) {
    $from = Join-Path $x64Dir $f
    if (-not (Test-Path -LiteralPath $from)) { Stop-Build 'tables' "$from missing (build -Arch x64 first)" }
    Copy-Item -LiteralPath $from -Destination (Join-Path $BuildDir $f) -Force
  }
}
$names = @(Get-Content -LiteralPath $testsFile | Where-Object { $_ })
$rows = @(Get-Content -LiteralPath $groupsFile | Select-Object -Skip 1 | Where-Object { $_ })
$groupCount = @($rows | ForEach-Object { ($_ -split ',')[1] } | Sort-Object -Unique).Count
if ($rows.Count -ne $names.Count) { Stop-Build 'groups' "group rows $($rows.Count), tests $($names.Count)" }

# ---- 6. 产物目录 -----------------------------------------------------------------------------------------------------------
New-Item -ItemType Directory -Force $PkgDir | Out-Null
foreach ($f in @('d3d12.exe', 'COPYING', 'SOURCE.txt', 'vkd3d-tests.txt', 'vkd3d-groups.csv')) {
  $p = Join-Path $PkgDir $f
  if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force }
}
Copy-Item -LiteralPath $exe -Destination $PkgDir
Copy-Item -LiteralPath (Join-Path $Src 'COPYING') -Destination $PkgDir
Copy-Item -LiteralPath $testsFile -Destination $PkgDir
Copy-Item -LiteralPath $groupsFile -Destination $PkgDir

$scriptCommit = 'unknown'
$git = Get-Command git.exe -ErrorAction SilentlyContinue
if ($git) { $scriptCommit = (& $git -C $repo rev-parse HEAD 2>$null | Select-Object -First 1) }
$source = @(
  "上游：https://github.com/HansKristian-Work/vkd3d-proton",
  "提交：$((Get-Content -LiteralPath $commitFile -Raw).Trim())",
  "架构：$Arch",
  "构建脚本：$(Join-Path $repo 'tools\vkd3d\build-vkd3d-tests.ps1')",
  "脚本提交：$scriptCommit",
  "",
  "本目录只有测试程序 d3d12.exe 与它的用例清单、分组表，没有 vkd3d-proton 的 D3D12 翻译层。",
  "测试程序在运行时装载系统的 d3d12.dll。"
)
[IO.File]::WriteAllText((Join-Path $PkgDir 'SOURCE.txt'), (($source -join "`r`n") + "`r`n"), $utf8)

# 同目录里有这三份 DLL 会按 DLL 搜索次序顶替系统运行时，测的就不是本驱动
$forbidden = @(Get-ChildItem -LiteralPath $PkgDir -File | Where-Object { $_.Name -match '(?i)^(d3d12|d3d12core|dxgi)\.dll$' })
if ($forbidden.Count -gt 0) {
  Stop-Build 'package' ("package must not contain " + (($forbidden | ForEach-Object { $_.Name }) -join ', '))
}

Write-Step ('BUILD-VKD3D-TESTS: OK arch={0} tests={1} groups={2} pkg={3}' -f $Arch, $names.Count, $groupCount, $PkgDir)
exit 0
