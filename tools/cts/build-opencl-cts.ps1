# build-opencl-cts.ps1：在电脑上用 MSVC 交叉编出 ARM64 或 x64 版 OpenCL CTS（一致性测试集），
# 并把可拷到开发板的产物收进一个目录。ARM64 档在电脑上跑不了（架构不同），x64 档在电脑上能跑。
# 不下载、不改下载的 CTS 源码（要改 CTS 就写成 tools\cts\opencl-patches\ 里的补丁）、不碰开发板。
# 构建目录与产物都在 tools-dl\opencl-cts\ 下，不进版本管理。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-CONF-CTS
<#
.SYNOPSIS
  pwsh -NoProfile -File <仓库根>\tools\cts\build-opencl-cts.ps1 -Arch arm64
  pwsh -NoProfile -File <仓库根>\tools\cts\build-opencl-cts.ps1 -Arch x64
  pwsh -NoProfile -File <仓库根>\tools\cts\build-opencl-cts.ps1 -Arch arm64 -D3D
  pwsh -NoProfile -File <仓库根>\tools\cts\build-opencl-cts.ps1 -Arch arm64 -Vulkan

.DESCRIPTION
  1. 主机工具：host-tools\bin 下没有 spirv-as.exe 与 spirv-val.exe 时，用工具链里的 SPIRV-Tools 源码编一份 x64 的。
     原因：CTS 在构建期用 spirv-as 把 .spvasm 汇编成 .spv；工具链只装了 llvm-spirv.exe，没有 spirv-as。
  2. 应用 tools\cts\opencl-patches\*.patch（目录为空时跳过；已应用过的按反向校验跳过）。
     ARM64 档靠其中的补丁改目标架构的推断：不改的话 CTS 给全部目标加 /D__SSE__，编不过 xmmintrin.h。
  3. 导入 vcvarsall（ARM64 用 x64_arm64，x64 用 x64），编 Khronos 的 ICD 加载器，得到 OpenCL.dll 与 OpenCL.lib。
     加载器只给 CTS 链接与运行用，不进驱动包。
  4. CMake + Ninja 配置 CTS（不开 GL、GLES 的互操作组；D3D 的互操作组只在给 -D3D 时开，Vulkan 的只在给 -Vulkan 时开）
     并编译全部测试程序。
  5. 核对每个测试程序的 PE 机器类型，核对它们导入的 DLL 只有系统 DLL 与 OpenCL.dll。
  6. 收产物到 pkg-<arch>\<时间>\：各模块目录下的测试程序与运行时要读的数据目录、OpenCL.dll、
     VC 运行库、快速清单的一份拷贝、build-info.txt、SHA256SUMS。
  退出码 0 = 成功。倒数第二行是 pkg: <产物目录>，末行是 BUILD-OPENCL-CTS: OK。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 目标架构：arm64（拷到开发板跑）或 x64（在电脑上跑）
  [ValidateSet('arm64', 'x64')][string]$Arch = 'arm64',
  # CTS 源码根（含 CMakeLists.txt）。缺省 tools-dl\opencl-cts\src\OpenCL-CTS-<本脚本钉住的提交>
  [string]$CtsRoot,
  # CTS 构建目录。缺省 tools-dl\opencl-cts\build-<arch>
  [string]$BuildDir,
  # 产物根目录，下面按时间建子目录。缺省 tools-dl\opencl-cts\pkg-<arch>
  [string]$PkgRoot,
  # 产物子目录名。缺省当前时间 yyyyMMdd-HHmmss
  [string]$PkgName,
  # 并行编译作业数。0 = 逻辑核数的一半
  [int]$Jobs = 0,
  # OpenCL 头文件目录，其下有 CL\cl.h。缺省先取仓库基础 mesa 源码的 include\，没有再取 Khronos 的 OpenCL-Headers
  [string]$ClHeaders,
  # SPIR-V 头文件根，其下有 include\spirv\unified1\spirv.hpp。缺省取工具链里的 SPIRV-Headers
  [string]$SpirvHeaders,
  # Khronos ICD 加载器源码目录（含 CMakeLists.txt）。缺省取 tools-dl\opencl-icd-loader\src 下最新的一份
  [string]$LoaderSrc,
  # 加载器的构建目录（OpenCL.dll 与 OpenCL.lib 出现在这里）。缺省 tools-dl\opencl-cts\build-loader-<arch>
  [string]$LoaderBuildDir,
  # 主机工具目录，编出的 spirv-as.exe 与 spirv-val.exe 放它的 bin\ 下。缺省 tools-dl\opencl-cts\host-tools
  [string]$HostToolsDir,
  # SPIRV-Tools 源码目录（含 CMakeLists.txt）。缺省取工具链里的 SPIRV-Tools
  [string]$SpirvToolsSrc,
  # 快速清单 CSV，收一份进产物目录。缺省先找仓库的 mesa 源码树，再找 tools-dl 下的 mesa 源码树
  [string]$ProfileCsv,
  # 先删掉构建目录，从头配置和编译
  [switch]$Clean,
  # 强制重新运行 CMake 配置（保留已编的目标文件）
  [switch]$Reconfigure,
  # 只编不打包
  [switch]$NoPackage,
  # 编 D3D 的互操作组：把 D3D11_IS_SUPPORTED 与 D3D12_IS_SUPPORTED 设为 ON，多编出 d3d11 与
  # cl_khr_external_semaphore_dx_fence 两个程序。缺省不编，与不给这个开关时完全相同。
  [switch]$D3D,
  # 编 Vulkan 的互操作组：把 VULKAN_IS_SUPPORTED 设为 ON，多编出 vulkan（test_vulkan）与
  # extensions\cl_khr_external_semaphore 两个程序。缺省不编，与不给这个开关时完全相同。
  [switch]$Vulkan,
  # Vulkan SDK 的根目录，其下有 Include\vulkan\vulkan.h 与 Bin\glslang.exe。只在给 -Vulkan 时用；
  # 缺省先取环境变量 VULKAN_SDK，没有再取 C:\VulkanSDK 下版本号最大的一份
  [string]$VulkanSdk
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$ProgressPreference = 'SilentlyContinue'
$utf8 = [Text.UTF8Encoding]::new($false)

# CTS 提交按 mesa 的 CI 钉住 [参考: mesa 26.3.0-rc2/.gitlab-ci/container/build-opencl-cts.sh:14]。
# 源码包不带 git 历史，所以提交号只在这里记，写进 build-info.txt。
$CtsCommit = '43111c0c7c7ffcdbacc5775a6baff8016bada9e2'

function Write-Step([string]$Msg) { [Console]::WriteLine($Msg) }
function Stop-Build([string]$Msg) { [Console]::WriteLine("BUILD-OPENCL-CTS: FAIL ($Msg)"); exit 1 }

# 传给 CMake 的路径一律用正斜杠：SPIRV-Tools 把 SPIRV-Headers 的路径原样写进生成的 C++ 字符串，
# 反斜杠在 CMake 里是转义符，`\F` 会报 Invalid character escape。
function Convert-CMakePath([string]$Path) { return $Path.Replace('\', '/') }

# 跑一条构建命令，输出写进日志并打到控制台。
# cl 的 /showIncludes 输出本来由 ninja 吃掉；本机没有英文语言包，行首前缀与 CMake 检测值对不上，
# ninja 就把它们当普通输出打出来。CTS 有 599 个目标，这些行能到几十 MB，对判读没有用，跳过。
function Invoke-Build([string]$Exe, [string[]]$BuildArgs, [string]$LogFile) {
  $writer = [IO.StreamWriter]::new($LogFile, $false, $utf8)
  try {
    & $Exe @BuildArgs 2>&1 | ForEach-Object {
      $line = "$_"
      if ($line -match '^(注意: 包含文件|Note: including file):') { return }
      $writer.WriteLine($line)
      [Console]::WriteLine($line)
    }
  } finally { $writer.Dispose() }
}

# ---- 0. 路径 ------------------------------------------------------------------------------------------------------------
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
# tools-dl 是维护者本机放下载的工具与源码的目录，不随仓库发布：取环境变量 RK3588GPU_TOOLS_DL，
# 没设时是仓库旁边的 tools-dl（<仓库根>\..\tools-dl）。
$dlRoot = if ($env:RK3588GPU_TOOLS_DL) { $env:RK3588GPU_TOOLS_DL } else { Join-Path (Split-Path $repo -Parent) 'tools-dl' }
$ctsDl = Join-Path $dlRoot 'opencl-cts'
if (-not $CtsRoot) { $CtsRoot = Join-Path $ctsDl "src\OpenCL-CTS-$CtsCommit" }
if (-not $BuildDir) { $BuildDir = Join-Path $ctsDl "build-$Arch" }
if (-not $PkgRoot) { $PkgRoot = Join-Path $ctsDl "pkg-$Arch" }
if (-not $LoaderBuildDir) { $LoaderBuildDir = Join-Path $ctsDl "build-loader-$Arch" }
if (-not $HostToolsDir) { $HostToolsDir = Join-Path $ctsDl 'host-tools' }
if (-not $PkgName) { $PkgName = Get-Date -Format 'yyyyMMdd-HHmmss' }
$CtsRoot = [IO.Path]::GetFullPath($CtsRoot)
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$LoaderBuildDir = [IO.Path]::GetFullPath($LoaderBuildDir)
$HostToolsDir = [IO.Path]::GetFullPath($HostToolsDir)
$hostBin = Join-Path $HostToolsDir 'bin'
$pkgDir = Join-Path ([IO.Path]::GetFullPath($PkgRoot)) $PkgName
$patchDir = Join-Path $repo 'tools\cts\opencl-patches'

# 缺省按名字取最新的一份源码树；探针文件用来说明"这一份是不是要找的那个"。
function Find-SourceDir([string]$Pattern, [string]$Probe) {
  $found = @(Get-ChildItem -Path $Pattern -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName $Probe) } | Sort-Object Name -Descending)
  if ($found.Count -eq 0) { return $null }
  return $found[0].FullName
}

if (-not (Test-Path -LiteralPath (Join-Path $CtsRoot 'CMakeLists.txt'))) {
  Stop-Build "CTS source missing: $CtsRoot\CMakeLists.txt"
}
if (-not $SpirvHeaders) {
  $SpirvHeaders = Find-SourceDir (Join-Path $dlRoot 'opencl-toolchain\spirv-headers\SPIRV-Headers-*') 'include\spirv\unified1\spirv.hpp'
  if (-not $SpirvHeaders) { $SpirvHeaders = Find-SourceDir (Join-Path $dlRoot 'spirv-headers\SPIRV-Headers-*') 'include\spirv\unified1\spirv.hpp' }
  if (-not $SpirvHeaders) { Stop-Build 'SPIR-V headers not found under tools-dl\opencl-toolchain\spirv-headers (pass -SpirvHeaders)' }
}
if (-not $ClHeaders) {
  # 先用仓库里基础 mesa 源码的 include\：与 mesa CI 编 CTS 时给的 CL_INCLUDE_DIR 是同一类东西，
  # 也省得另备一份 OpenCL 头文件 [参考: mesa 26.3.0-rc2/.gitlab-ci/container/build-opencl-cts.sh:37]。
  $mesaInclude = Join-Path $repo 'mesa\src\mesa-26.0.8\include'
  if (Test-Path -LiteralPath (Join-Path $mesaInclude 'CL\cl.h')) {
    $ClHeaders = $mesaInclude
  } else {
    $ClHeaders = Find-SourceDir (Join-Path $dlRoot 'opencl-icd-loader\src\OpenCL-Headers-*') 'CL\cl.h'
    if (-not $ClHeaders) { Stop-Build 'OpenCL headers not found (pass -ClHeaders)' }
  }
}
if (-not $LoaderSrc) {
  $LoaderSrc = Find-SourceDir (Join-Path $dlRoot 'opencl-icd-loader\src\OpenCL-ICD-Loader-*') 'CMakeLists.txt'
  if (-not $LoaderSrc) { Stop-Build 'OpenCL ICD loader source not found under tools-dl\opencl-icd-loader\src (pass -LoaderSrc)' }
}
if (-not $ProfileCsv) {
  # 26.0.8 的 CI 目录里没有 OpenCL CTS 的作业，所以先找仓库的 mesa 源码树，找不到再找 tools-dl 下的。
  $cand = @(Get-ChildItem -Path (Join-Path $repo 'mesa\src\mesa-*\.gitlab-ci\opencl_conformance_tests_mesa.csv') -File -ErrorAction SilentlyContinue)
  if ($cand.Count -eq 0) {
    $cand = @(Get-ChildItem -Path (Join-Path $dlRoot 'mesa-*\src\mesa-*\.gitlab-ci\opencl_conformance_tests_mesa.csv') -File -ErrorAction SilentlyContinue | Sort-Object FullName -Descending)
  }
  if ($cand.Count -gt 0) { $ProfileCsv = $cand[0].FullName }
}
# Vulkan 的互操作组要 Vulkan 的头文件与主机上的 glslang：CTS 在构建期用 glslang 把 vulkan\shaders 下的计算着色器
# 编成 .spv [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/vulkan/shaders/CMakeLists.txt:1-8]。vulkan-1.dll 在运行时按名字装载，
# 构建不链接它 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/vulkan_wrapper/vulkan_wrapper.cpp 的 VulkanInstance 构造函数，LoadLibrary("vulkan-1.dll")]，所以不要导入库。
$vkInclude = ''
$vkGlslang = ''
if ($Vulkan) {
  if (-not $VulkanSdk) { $VulkanSdk = $env:VULKAN_SDK }
  if (-not $VulkanSdk) {
    $sdk = @(Get-ChildItem -LiteralPath 'C:\VulkanSDK' -Directory -ErrorAction SilentlyContinue |
      Where-Object { $_.Name -match '^\d+(\.\d+)+$' } | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1)
    if ($sdk.Count -gt 0) { $VulkanSdk = $sdk[0].FullName }
  }
  if (-not $VulkanSdk) { Stop-Build 'Vulkan SDK not found (VULKAN_SDK is not set and C:\VulkanSDK has no version directory; pass -VulkanSdk)' }
  $VulkanSdk = [IO.Path]::GetFullPath($VulkanSdk)
  $vkInclude = Join-Path $VulkanSdk 'Include'
  if (-not (Test-Path -LiteralPath (Join-Path $vkInclude 'vulkan\vulkan.h'))) { Stop-Build "Vulkan headers missing: $vkInclude\vulkan\vulkan.h" }
  $vkGlslang = Join-Path $VulkanSdk 'Bin\glslang.exe'
  if (-not (Test-Path -LiteralPath $vkGlslang)) { Stop-Build "glslang missing: $vkGlslang" }
}
# 构建目录只能建在源码树旁边，免得把目标文件写进别人的目录
if ($BuildDir -like "$CtsRoot*") { Stop-Build "build dir must be outside the CTS source tree: $BuildDir" }
if ($LoaderBuildDir -like "$LoaderSrc*") { Stop-Build "loader build dir must be outside its source tree: $LoaderBuildDir" }
if ($Clean) {
  foreach ($d in @($BuildDir, $LoaderBuildDir)) { if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force } }
}
New-Item -ItemType Directory -Force $BuildDir | Out-Null
New-Item -ItemType Directory -Force $hostBin | Out-Null

# ---- 1. 工具链环境 -------------------------------------------------------------------------------------------------------
# 本机子进程里有多份大小写不同的 Path，vcvars 只改其中一份；先合并，否则 cl.exe 会丢。
. (Join-Path $PSScriptRoot '..\env-dedup.ps1')
Merge-DuplicateEnvironment
$env:VSLANG = '1033'
$vsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path -LiteralPath $vcvars)) { Stop-Build "vcvarsall.bat not found: $vcvars" }
$cmakeExt = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake'
$basePath = $env:PATH

# 换目标要重新导入 vcvarsall。先把 PATH 还原：vcvars 是往 PATH 前面加目录，重复导入会一层层堆。
function Import-VcEnv([string]$Target) {
  $env:PATH = $basePath
  $envLines = & cmd.exe /d /c "`"$vcvars`" $Target >nul 2>&1 && set"
  if ($LASTEXITCODE -ne 0) { Stop-Build "vcvarsall $Target failed" }
  foreach ($line in $envLines) {
    if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
  }
  # CMake 与 Ninja 由 VS 的"CMake 工具"组件提供，不在 PATH；vcvars 装了该组件时才会自己加进去
  foreach ($d in @((Join-Path $cmakeExt 'CMake\bin'), (Join-Path $cmakeExt 'Ninja'))) {
    if ((Test-Path -LiteralPath $d) -and ($env:PATH -notlike "*$d*")) { $env:PATH = "$d;$env:PATH" }
  }
}

function Get-Tool([string]$Name, [string]$What) {
  $c = Get-Command $Name -ErrorAction SilentlyContinue
  if (-not $c) { Stop-Build "$Name not found after vcvarsall $What" }
  return $c.Source
}

$hostTarget = 'x64'
$archTarget = if ($Arch -eq 'arm64') { 'x64_arm64' } else { 'x64' }
$peWant = if ($Arch -eq 'arm64') { 0xAA64 } else { 0x8664 }
$peWantName = if ($Arch -eq 'arm64') { 'ARM64' } else { 'x64' }
$crtArch = if ($Arch -eq 'arm64') { 'arm64' } else { 'x64' }
# CTS 按 CMAKE_SYSTEM_PROCESSOR 与 CMAKE_VS_PLATFORM_NAME 推断目标架构。Ninja 生成器下这两个变量的值
# 都是宿主架构，ARM64 档会推断成 x86_64，CTS 据此给全部目标加 /D__SSE__，包含 xmmintrin.h 时报 C1189。
# 补丁让命令行取值优先，这里显式给；x64 档的取值与推断结果相同。
$ctsTargetArch = if ($Arch -eq 'arm64') { 'ARM64' } else { 'x86_64' }

# 读 PE 的机器类型。共用给测试程序、加载器与 VC 运行库三处。
function Get-PeMachine([string]$Path) {
  $bytes = [IO.File]::ReadAllBytes($Path)
  if ($bytes.Length -lt 0x40) { return -1 }
  $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
  if ($peOff + 6 -gt $bytes.Length) { return -1 }
  if ([BitConverter]::ToUInt32($bytes, $peOff) -ne 0x00004550) { return -1 }
  return [BitConverter]::ToUInt16($bytes, $peOff + 4)
}

# ---- 2. 主机工具：spirv-as 与 spirv-val -----------------------------------------------------------------------------------
# 工具链的 install\x64\bin 里只有 SPIRV-Tools-shared.dll 与 llvm-spirv.exe，没有 spirv-as；
# 而 CTS 的 spirv_new 与 compiler 两组在构建期要它把 .spvasm 汇编成 .spv。
Import-VcEnv $hostTarget
$hostTools = @{}
foreach ($t in @('spirv-as.exe', 'spirv-val.exe')) {
  $p = Join-Path $hostBin $t
  if (Test-Path -LiteralPath $p) { $hostTools[$t] = $p }
}
if ($hostTools.Count -lt 2) {
  if (-not $SpirvToolsSrc) {
    $SpirvToolsSrc = Find-SourceDir (Join-Path $dlRoot 'opencl-toolchain\spirv-tools\SPIRV-Tools-*') 'CMakeLists.txt'
    if (-not $SpirvToolsSrc) { Stop-Build 'SPIRV-Tools source not found under tools-dl\opencl-toolchain\spirv-tools (pass -SpirvToolsSrc)' }
  }
  $stBuild = Join-Path $HostToolsDir 'build-x64'
  $cmake = Get-Tool 'cmake.exe' $hostTarget
  $ninja = Get-Tool 'ninja.exe' $hostTarget
  # 只编命令行工具：不编测试（要 googletest、effcee、re2 三份外部源码，本项目都没有）。
  # 在源码树外配置，工具链目录里不落任何文件。
  $stJobs = if ($Jobs -gt 0) { $Jobs } else { [Math]::Max(1, [Environment]::ProcessorCount / 2) }
  Write-Step "host tools: build spirv-as and spirv-val from $SpirvToolsSrc"
  $stArgs = @('-S', (Convert-CMakePath $SpirvToolsSrc), '-B', (Convert-CMakePath $stBuild), '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release', '-DSPIRV_SKIP_TESTS=ON',
    "-DSPIRV-Headers_SOURCE_DIR=$(Convert-CMakePath $SpirvHeaders)")
  $stOut = & $cmake @stArgs 2>&1
  if ($LASTEXITCODE -ne 0) {
    $stOut | Select-Object -Last 20 | ForEach-Object { [Console]::WriteLine($_) }
    Stop-Build "SPIRV-Tools configure failed (exit $LASTEXITCODE)"
  }
  $stLog = Join-Path $HostToolsDir '_build-spirv-tools.log'
  Invoke-Build $cmake @('--build', (Convert-CMakePath $stBuild), '--target', 'spirv-as', 'spirv-val', '--parallel', "$stJobs") $stLog
  if ($LASTEXITCODE -ne 0) { Stop-Build "SPIRV-Tools build failed (exit $LASTEXITCODE, log $stLog)" }
  # 汇编与校验两个工具可能按配置进 tools\ 或工具链根，两处都找。
  foreach ($t in @('spirv-as.exe', 'spirv-val.exe')) {
    $hit = @(Get-ChildItem -LiteralPath $stBuild -Recurse -File -Filter $t -ErrorAction SilentlyContinue |
      Where-Object { $_.FullName -notmatch '\\CMakeFiles\\' }) | Select-Object -First 1
    if (-not $hit) { Stop-Build "$t not produced by SPIRV-Tools build under $stBuild" }
    Copy-Item -LiteralPath $hit.FullName -Destination (Join-Path $hostBin $t) -Force
    $hostTools[$t] = Join-Path $hostBin $t
  }
}
$spirvAsVer = (& $hostTools['spirv-as.exe'] --version 2>&1 | Select-Object -First 1)
Write-Step ("host tools: {0} ({1})" -f $hostBin, "$spirvAsVer".Trim())

# ---- 3. 补丁 -------------------------------------------------------------------------------------------------------------
# 下载的 CTS 源码是构建输入，不改它；要改就写成补丁。git apply 在非 git 目录里按普通补丁用。
# 仓库的 core.autocrlf 为 true，补丁检出到工作树时行尾是 CRLF，而 CTS 源码是 LF。git apply 按行比对，
# CRLF 的补丁对不上 LF 的源码，正反两个方向都失败。因此把补丁读出来统一成 LF，写到构建目录下的
# 临时文件再交给 git apply，用完删掉。
function Get-LfPatchFile([string]$PatchPath) {
  $text = [IO.File]::ReadAllText($PatchPath).Replace("`r`n", "`n")
  $tmp = Join-Path $BuildDir ('_patch-' + (Split-Path -Leaf $PatchPath))
  [IO.File]::WriteAllText($tmp, $text, $utf8)
  return $tmp
}

$appliedPatches = [Collections.Generic.List[string]]::new()
if (Test-Path -LiteralPath $patchDir) {
  $patches = @(Get-ChildItem -LiteralPath $patchDir -File -Filter '*.patch' | Sort-Object Name)
  foreach ($p in $patches) {
    $pf = Get-LfPatchFile $p.FullName
    Push-Location $CtsRoot
    try {
      & git.exe apply -p1 --check --reverse $pf 2>$null
      if ($LASTEXITCODE -eq 0) {
        Write-Step ("patch: already applied: {0}" -f $p.Name)
        $appliedPatches.Add($p.Name)
        continue
      }
      & git.exe apply -p1 $pf
      if ($LASTEXITCODE -ne 0) { Stop-Build "patch failed to apply: $($p.Name)" }
      Write-Step ("patch: applied: {0}" -f $p.Name)
      $appliedPatches.Add($p.Name)
    } finally {
      Pop-Location
      Remove-Item -LiteralPath $pf -Force -ErrorAction SilentlyContinue
    }
  }
  if ($patches.Count -eq 0) { Write-Step 'patch: tools\cts\opencl-patches is empty, nothing applied' }
}

# ---- 4. ICD 加载器 --------------------------------------------------------------------------------------------------------
# 被测实现经加载器找到：测试程序导入 OpenCL.dll，加载器按 OCL_ICD_FILENAMES 载入驱动 DLL。
# 用与 CTS 同一个目标架构编，板上不必装别的加载器，也不必注册。
Import-VcEnv $archTarget
foreach ($t in @('cmake.exe', 'ninja.exe', 'cl.exe', 'dumpbin.exe')) { $null = Get-Tool $t $archTarget }
$python = (Get-Command python.exe -ErrorAction SilentlyContinue).Source
if (-not $python) { Stop-Build 'python.exe not found on PATH (needed to assemble SPIR-V files at build time)' }
$pyVer = (& $python -c "import sys; print('%d.%d.%d' % sys.version_info[:3])").Trim()

$ldExe = Join-Path $LoaderBuildDir 'OpenCL.dll'
$ldLib = Join-Path $LoaderBuildDir 'OpenCL.lib'
if (-not (Test-Path -LiteralPath $ldExe)) {
  Write-Step "loader: configure $LoaderSrc -> $LoaderBuildDir"
  $ldArgs = @('-S', (Convert-CMakePath $LoaderSrc), '-B', (Convert-CMakePath $LoaderBuildDir), '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=OFF',
    "-DOPENCL_ICD_LOADER_HEADERS_DIR=$(Convert-CMakePath $ClHeaders)")
  $ldOut = & cmake.exe @ldArgs 2>&1
  if ($LASTEXITCODE -ne 0) {
    $ldOut | Select-Object -Last 20 | ForEach-Object { [Console]::WriteLine($_) }
    Stop-Build 'loader configure failed'
  }
  $ldJobs = if ($Jobs -gt 0) { $Jobs } else { [Math]::Max(1, [Environment]::ProcessorCount / 2) }
  Invoke-Build 'cmake.exe' @('--build', (Convert-CMakePath $LoaderBuildDir), '--target', 'OpenCL', '--parallel', "$ldJobs") `
    (Join-Path $LoaderBuildDir '_build.log')
  if ($LASTEXITCODE -ne 0) { Stop-Build "loader build failed (log $LoaderBuildDir\_build.log)" }
} else {
  Write-Step "loader: reused $ldExe"
}
if (-not (Test-Path -LiteralPath $ldLib)) { Stop-Build "OpenCL.lib missing next to the loader DLL: $ldLib (CTS links against it)" }
$ldMachine = Get-PeMachine $ldExe
if ($ldMachine -ne $peWant) { Stop-Build ('loader PE machine 0x{0:X4}, want 0x{1:X4} ({2})' -f $ldMachine, $peWant, $peWantName) }
Write-Step ('loader: OpenCL.dll {0} ({1} bytes)' -f $peWantName, (Get-Item -LiteralPath $ldExe).Length)

# ---- 5. 配置 -------------------------------------------------------------------------------------------------------------
$cmakeVer = (& cmake.exe --version | Select-Object -First 1).Trim()
$ninjaVer = (& ninja.exe --version).Trim()
$cacheFile = Join-Path $BuildDir 'CMakeCache.txt'
$needConfigure = $Reconfigure -or -not (Test-Path -LiteralPath $cacheFile)

# 读 CMakeCache.txt 里一项的取值。配置过的构建目录按它判断这次要的取值是不是已经在了。
function Get-CacheValue([string]$File, [string]$Name) {
  $hit = @(Select-String -LiteralPath $File -Pattern ("^{0}:BOOL=(.*)$" -f [regex]::Escape($Name)) -ErrorAction SilentlyContinue)
  if ($hit.Count -eq 0) { return $null }
  return $hit[0].Matches[0].Groups[1].Value.Trim()
}

# D3D 的两个开关按 -D3D 给取值。D3D10 一律 OFF：本项目只用 D3D11 与 D3D12 的共享。
$d3dValue = if ($D3D) { 'ON' } else { 'OFF' }
# 构建目录上一次配置的取值与这次要的不同时重新配置，否则 -D3D 在已有构建目录上不起作用。
# 这一步只看 CMakeCache.txt 在不在，与 -Reconfigure 无关：给了 -Reconfigure 时同样要比取值。
$d3dDiffers = $false
if (Test-Path -LiteralPath $cacheFile) {
  $d3dDiffers = ($d3dValue -ne (Get-CacheValue $cacheFile 'D3D11_IS_SUPPORTED')) -or
    ($d3dValue -ne (Get-CacheValue $cacheFile 'D3D12_IS_SUPPORTED'))
  if ($d3dDiffers) {
    $needConfigure = $true
    Write-Step ("configure: D3D interop switches change to {0}, reconfigure" -f $d3dValue)
  }
}
# 上一次配置编出的 D3D 程序不会随重新配置消失。留着它们会被当成这次的产物收进包（枚举 test_*.exe
# 时算进去），因此删掉它们的构建子目录，由这一次的编译重新生成。不带 -D3D 时这三个目录本来就不该在，
# 上一版用 -D3D 编过就会留下，同样删掉；不存在时是空操作。
if ($d3dDiffers -or -not $D3D) {
  foreach ($d in @('d3d11', 'common\directx_wrapper', 'extensions\cl_khr_external_semaphore_dx_fence')) {
    $p = Join-Path (Join-Path $BuildDir 'test_conformance') $d
    if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force }
  }
}
# Vulkan 的开关按 -Vulkan 给取值，取值变化时重新配置、删旧的构建子目录，理由同上面 D3D 的两段。
$vkValue = if ($Vulkan) { 'ON' } else { 'OFF' }
$vkDiffers = $false
if (Test-Path -LiteralPath $cacheFile) {
  $vkDiffers = ($vkValue -ne (Get-CacheValue $cacheFile 'VULKAN_IS_SUPPORTED'))
  if ($vkDiffers) {
    $needConfigure = $true
    Write-Step ("configure: Vulkan interop switch changes to {0}, reconfigure" -f $vkValue)
  }
}
if ($vkDiffers -or -not $Vulkan) {
  foreach ($d in @('vulkan', 'common\vulkan_wrapper', 'extensions\cl_khr_external_semaphore')) {
    $p = Join-Path (Join-Path $BuildDir 'test_conformance') $d
    if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force }
  }
}

if ($needConfigure) {
  # 不开 GL、GLES：GL 组在 Windows 上要链 freeglut 与 glew32 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/gl/CMakeLists.txt:3-10]，
  # CTS 源码只带 GLEW 的源码、不带 freeglut，本项目的工具链里也没有。
  # D3D 的互操作组只在给 -D3D 时开：打开时多编出 d3d11（D3D11 共享）与
  # cl_khr_external_semaphore_dx_fence（D3D12 栅栏导入导出）两个程序。
  # Vulkan 的互操作组只在给 -Vulkan 时开：打开时多编出 vulkan（test_vulkan）与 cl_khr_external_semaphore 两个程序；
  # glslang 显式给路径，CTS 的 find_program 见到缓存里已有的取值就不再查找。
  # SPIRV_INCLUDE_DIR 的末尾会由 CTS 拼上 include\，所以给它 SPIRV-Headers 的根。
  $cmakeArgs = @(
    '-S', (Convert-CMakePath $CtsRoot), '-B', (Convert-CMakePath $BuildDir), '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release',
    "-DCL_INCLUDE_DIR=$(Convert-CMakePath $ClHeaders)",
    "-DSPIRV_INCLUDE_DIR=$(Convert-CMakePath $SpirvHeaders)",
    "-DCL_LIB_DIR=$(Convert-CMakePath $LoaderBuildDir)",
    '-DOPENCL_LIBRARIES=OpenCL',
    "-DCLConform_TARGET_ARCH=$ctsTargetArch",
    "-DSPIRV_TOOLS_DIR=$(Convert-CMakePath $hostBin)",
    "-DPython3_EXECUTABLE=$(Convert-CMakePath $python)",
    '-DGL_IS_SUPPORTED=OFF', '-DGLES_IS_SUPPORTED=OFF', "-DVULKAN_IS_SUPPORTED=$vkValue",
    '-DD3D10_IS_SUPPORTED=OFF', "-DD3D11_IS_SUPPORTED=$d3dValue", "-DD3D12_IS_SUPPORTED=$d3dValue"
  )
  if ($Vulkan) {
    $cmakeArgs += @("-DVULKAN_INCLUDE_DIR=$(Convert-CMakePath $vkInclude)", "-DVulkan_glslang_binary=$(Convert-CMakePath $vkGlslang)")
  }
  Write-Step ("configure: cmake {0}" -f ($cmakeArgs -join ' '))
  $cfgOut = & cmake.exe @cmakeArgs 2>&1
  $cfgExit = $LASTEXITCODE
  [IO.File]::WriteAllText((Join-Path $BuildDir '_configure.log'), ((@("cmake $($cmakeArgs -join ' ')", "exit $cfgExit") + $cfgOut) -join "`n") + "`n", $utf8)
  if ($cfgExit -ne 0) {
    $cfgOut | Select-Object -Last 20 | ForEach-Object { [Console]::WriteLine($_) }
    Stop-Build "cmake configure failed (exit $cfgExit, log $BuildDir\_configure.log)"
  }
  $cfgOut | Where-Object { $_ -match '^(--|Using spirv-as|Using spirv-val|Using python3|Skipping automatic build)' } |
    Set-Content -LiteralPath (Join-Path $BuildDir '_configure-summary.txt') -Encoding utf8NoBOM
  # spirv-as 找不到时 CTS 不报错，只是不编 SPIR-V 二进制，spirv_new 组跑起来会缺文件。这里挡住。
  if (-not ($cfgOut -match 'Using spirv-as')) {
    Stop-Build "CTS did not find spirv-as in $hostBin (spirv_new would run without its .spv files)"
  }
  Write-Step 'configure: ok'
} else {
  Write-Step 'configure: reused existing CMakeCache.txt (use -Reconfigure to redo)'
}

# ---- 6. 编译 -------------------------------------------------------------------------------------------------------------
# 缺省用一半核数：CTS 的 math_brute_force 等单个翻译单元峰值内存可达数 GB，按核数全开会耗尽内存，
# 编译进程被系统终止且不打印任何诊断，ninja 只报 FAILED。
$jobs = if ($Jobs -gt 0) { $Jobs } else { [Math]::Max(1, [Environment]::ProcessorCount / 2) }
$buildStart = Get-Date
$logFile = Join-Path $BuildDir ("_build-{0}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))
Write-Step ("build: all CTS targets with {0} jobs (log {1})" -f $jobs, $logFile)
Invoke-Build 'cmake.exe' @('--build', (Convert-CMakePath $BuildDir), '--parallel', "$jobs") $logFile
$buildExit = $LASTEXITCODE
if ($buildExit -ne 0) { Stop-Build "cmake --build failed (exit $buildExit, log $logFile)" }
$buildSec = [int]((Get-Date) - $buildStart).TotalSeconds

# ---- 7. 核对产物 ---------------------------------------------------------------------------------------------------------
# CTS 把每个模块编成一个 test_<模块>.exe，放在构建目录里该模块的子目录下；
# 运行时的数据目录（spirv_bin 等）就在 exe 旁边，测试按 exe 所在目录找 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/spirv_new/main.cpp:39]。
$tcRoot = Join-Path $BuildDir 'test_conformance'
if (-not (Test-Path -LiteralPath $tcRoot)) { Stop-Build "test_conformance not built: $tcRoot" }
$exes = @(Get-ChildItem -LiteralPath $tcRoot -Recurse -File -Filter 'test_*.exe' |
  Where-Object { $_.FullName -notmatch '\\CMakeFiles\\' } | Sort-Object FullName)
if ($exes.Count -eq 0) { Stop-Build "no test_*.exe under $tcRoot" }
foreach ($e in $exes) {
  $m = Get-PeMachine $e.FullName
  if ($m -ne $peWant) { Stop-Build ('PE machine 0x{0:X4} of {1}, want 0x{2:X4} ({3})' -f $m, $e.Name, $peWant, $peWantName) }
}
Write-Step ('pe: {0} test programs, {1} ({2})' -f $exes.Count, $peWantName, ('0x{0:X4}' -f $peWant))

# 导入表：出现系统 DLL、OpenCL.dll 与 VC 运行库以外的名字，说明把编译机上的东西链进来了，拷到板上会起不来。
# d3d9.dll 与 dxva2.dll 来自 extensions\cl_khr_dx9_media_sharing 那个程序，它是 Windows 上的 DX9 互操作用例，
# 不在快速清单里；两者都是系统 DLL。
$allowed = @(
  'kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'shell32.dll', 'shlwapi.dll', 'comctl32.dll',
  'comdlg32.dll', 'ole32.dll', 'oleaut32.dll', 'ws2_32.dll', 'setupapi.dll', 'version.dll', 'winmm.dll',
  'bcrypt.dll', 'crypt32.dll', 'rpcrt4.dll', 'secur32.dll', 'dwmapi.dll', 'powrprof.dll', 'dbghelp.dll',
  'opengl32.dll', 'opencl.dll',
  'd3d9.dll', 'd3d10.dll', 'd3d11.dll', 'd3d12.dll', 'dxgi.dll', 'dxva2.dll',
  'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'concrt140.dll'
)
$deps = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
foreach ($e in $exes) {
  $depsOut = & dumpbin.exe /nologo /dependents $e.FullName 2>&1
  if ($LASTEXITCODE -ne 0) { Stop-Build "dumpbin /dependents failed: $($e.Name)" }
  foreach ($line in $depsOut) {
    $s = "$line".Trim()
    if ($s -match '(?i)^([\w.\-]+\.dll)$') { $null = $deps.Add($Matches[1]) }
  }
}
$bad = @($deps | Where-Object { -not ($allowed -contains $_.ToLowerInvariant()) -and ($_ -notmatch '^(?i)(api-ms-win-|ext-ms-)') })
if ($bad.Count -gt 0) { Stop-Build ("unexpected imports: " + ($bad -join ', ')) }
$depList = @($deps | Sort-Object)
Write-Step ("imports: " + ($depList -join ', '))

# ---- 8. 打包 -------------------------------------------------------------------------------------------------------------
$pkgFiles = @()
if (-not $NoPackage) {
  if (Test-Path -LiteralPath $pkgDir) { Stop-Build "package dir already exists: $pkgDir" }
  New-Item -ItemType Directory -Force $pkgDir | Out-Null

  # 测试程序按源码树的模块目录摆放：快速清单的第二列就是 <模块>/<程序>（例如 basic/test_basic），
  # 运行脚本把它拼到产物目录后面就能找到 exe，不必另带一张对照表。
  foreach ($e in $exes) {
    $rel = [IO.Path]::GetRelativePath($tcRoot, $e.DirectoryName)
    $dstDir = if ($rel -eq '.') { $pkgDir } else { Join-Path $pkgDir $rel }
    New-Item -ItemType Directory -Force $dstDir | Out-Null
    Copy-Item -LiteralPath $e.FullName -Destination $dstDir
  }

  # 运行时要读的数据目录：compiler 组要两个 include 目录与 spirv_bin，spirv_new 组要 spirv_bin。
  # 都在构建目录里由 CMake 生成，源码树里没有 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/compiler/CMakeLists.txt:47-59]。
  $dataDirs = @('compiler\includeTestDirectory', 'compiler\secondIncludeTestDirectory',
    'compiler\spirv_bin', 'spirv_new\spirv_bin')
  $dataCount = 0
  foreach ($d in $dataDirs) {
    $src = Join-Path $tcRoot $d
    if (-not (Test-Path -LiteralPath $src)) {
      Write-Step "warn: runtime data dir missing, tests of that group will fail: $d"
      continue
    }
    $dst = Join-Path $pkgDir $d
    New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
    Copy-Item -LiteralPath $src -Destination $dst -Recurse
    $dataCount++
  }
  # test_vulkan 在运行时从 exe 所在目录的 shaders\ 读 .spv [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/vulkan_wrapper/vulkan_utility.cpp 的 findFilePath 与 readFile]；
  # 构建期 glslang 把它们写在构建目录的 vulkan\shaders\，同目录里还有生成的 .comp 与 CMakeFiles，只拷 .spv。
  $vkSpvCount = 0
  if ($Vulkan) {
    $spvSrc = Join-Path $tcRoot 'vulkan\shaders'
    $spv = @(Get-ChildItem -LiteralPath $spvSrc -File -Filter '*.spv' -ErrorAction SilentlyContinue)
    if ($spv.Count -eq 0) { Stop-Build "no .spv under $spvSrc (test_vulkan reads its shaders from there)" }
    $spvDst = Join-Path $pkgDir 'vulkan\shaders'
    New-Item -ItemType Directory -Force $spvDst | Out-Null
    foreach ($f in $spv) { Copy-Item -LiteralPath $f.FullName -Destination $spvDst }
    $vkSpvCount = $spv.Count
  }

  # exe 用动态 CRT（/MD），板上没装 VC 运行库时就起不来。导入表里出现哪几个运行库就拷哪几个，
  # 并按 PE 机器类型核对：源目录里 vcruntime140_1.dll 是 x64 映像，与 ARM64 的 exe 不配。
  $crtNames = @($deps | Where-Object { $_ -match '(?i)^(msvcp140|msvcp140_[0-9]|vcruntime140|vcruntime140_1|concrt140)\.dll$' })
  $redistRoot = Join-Path $vsRoot 'VC\Redist\MSVC'
  $crtDir = @(Get-ChildItem -LiteralPath $redistRoot -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path (Join-Path $_.FullName "$crtArch\Microsoft.VC143.CRT") } |
    Sort-Object Name -Descending | Select-Object -First 1)
  $crtCopied = [Collections.Generic.List[string]]::new()
  if ($crtDir.Count -eq 0) {
    Write-Step "warn: VC runtime for $crtArch not found under VC\Redist\MSVC, package lacks it"
  } else {
    $crtSrc = Join-Path $crtDir[0].FullName "$crtArch\Microsoft.VC143.CRT"
    foreach ($n in $crtNames) {
      $src = Join-Path $crtSrc $n
      if (-not (Test-Path -LiteralPath $src)) { Write-Step "warn: $n imported but not found in $crtSrc"; continue }
      $crtMachine = Get-PeMachine $src
      if ($crtMachine -ne $peWant) { Write-Step ('warn: {0} in {1} is 0x{2:X4}, want {3} (0x{4:X4}), not packaged' -f $n, $crtSrc, $crtMachine, $peWantName, $peWant); continue }
      Copy-Item -LiteralPath $src -Destination $pkgDir
      $crtCopied.Add($n)
    }
  }
  # 加载器与运行库各放一份到包根，另在每个测试程序旁边放一份：
  # 测试程序导入 OpenCL.dll，Windows 只在 exe 所在目录、系统目录、当前目录与 PATH 里找它。
  Copy-Item -LiteralPath $ldExe -Destination $pkgDir
  $exeDirs = @($exes | ForEach-Object { [IO.Path]::GetRelativePath($tcRoot, $_.DirectoryName) } | Sort-Object -Unique)
  foreach ($rel in $exeDirs) {
    $dstDir = if ($rel -eq '.') { $pkgDir } else { Join-Path $pkgDir $rel }
    if ($dstDir -eq $pkgDir) { continue }
    Copy-Item -LiteralPath $ldExe -Destination $dstDir
    foreach ($n in $crtCopied) { Copy-Item -LiteralPath (Join-Path $pkgDir $n) -Destination $dstDir }
  }

  # 快速清单：本项目的产物里带一份，上板只拷一个目录。
  $profileName = 'opencl_conformance_tests_mesa.csv'
  if ($ProfileCsv -and (Test-Path -LiteralPath $ProfileCsv)) {
    Copy-Item -LiteralPath $ProfileCsv -Destination (Join-Path $pkgDir $profileName)
    Write-Step ("profile: {0} -> {1}" -f $ProfileCsv, $profileName)
  } else {
    Write-Step 'warn: mesa quick profile csv not found, package lacks it (pass -ProfileCsv)'
  }

  $clVer = @(& cl.exe 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ -match '\d+\.\d+\.\d+' } | Select-Object -First 1)
  $clVer = if ($clVer.Count -gt 0) { $clVer[0] } else { 'unknown' }
  $spirvHeadersName = Split-Path -Leaf $SpirvHeaders
  $loaderName = Split-Path -Leaf $LoaderSrc
  $info = @(
    "包名      ：$PkgName",
    "构建时间  ：$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')",
    "目标      ：OpenCL CTS，Windows $peWantName（PE 0x$('{0:X4}' -f $peWant)），Release",
    "CTS 源码  ：$CtsRoot",
    "CTS 提交  ：$CtsCommit（按 mesa CI 钉住）",
    "加载器    ：$loaderName -> OpenCL.dll（只给 CTS 用，不进驱动包）",
    "OpenCL 头文件：$ClHeaders",
    "SPIR-V 头文件：$SpirvHeaders",
    "主机工具  ：$hostBin（$spirvAsVer）",
    "编译器    ：$clVer",
    "主机      ：x64 -> $Arch（vcvarsall $archTarget）",
    "CMake     ：$cmakeVer",
    "Ninja     ：$ninjaVer",
    "Python    ：$pyVer（构建期汇编 .spvasm 用）",
    "构建目录  ：$BuildDir",
    "编译用时  ：$buildSec 秒，$jobs 个并行作业",
    "测试程序  ：$($exes.Count) 个",
    "运行时数据目录：$dataCount 个（compiler 的两个 include 目录与 spirv_bin、spirv_new 的 spirv_bin）",
    "",
    "构建选项：",
    "  CMAKE_BUILD_TYPE=Release",
    "  CL_INCLUDE_DIR=$ClHeaders",
    "  SPIRV_INCLUDE_DIR=$SpirvHeaders",
    "  CL_LIB_DIR=$LoaderBuildDir",
    "  OPENCL_LIBRARIES=OpenCL",
    "  CLConform_TARGET_ARCH=$ctsTargetArch",
    "  SPIRV_TOOLS_DIR=$hostBin",
    "",
    "互操作组：",
    "  GL、GLES：不编（-DGL_IS_SUPPORTED=OFF、-DGLES_IS_SUPPORTED=OFF）",
    $(if ($Vulkan) {
        "  Vulkan：编（-DVULKAN_IS_SUPPORTED=ON，VULKAN_INCLUDE_DIR=$vkInclude，glslang $vkGlslang），" +
        "多出 vulkan 与 extensions\cl_khr_external_semaphore 两个程序，vulkan\shaders\ 下 $vkSpvCount 个 .spv"
      } else {
        "  Vulkan：不编（-DVULKAN_IS_SUPPORTED=OFF）"
      }),
    "  D3D10：不编（-DD3D10_IS_SUPPORTED=OFF）",
    $(if ($D3D) {
        "  D3D11、D3D12：编（-DD3D11_IS_SUPPORTED=ON、-DD3D12_IS_SUPPORTED=ON），" +
        "多出 d3d11 与 extensions\cl_khr_external_semaphore_dx_fence 两个程序"
      } else {
        "  D3D11、D3D12：不编（-DD3D11_IS_SUPPORTED=OFF、-DD3D12_IS_SUPPORTED=OFF）"
      }),
    "",
    "CTS 补丁：$(if ($appliedPatches.Count -eq 0) { '无' } else { $appliedPatches -join ', ' })",
    "",
    "导入的 DLL（全部测试程序的合计）：",
    ("  " + ($depList -join ', ')),
    "",
    "拷在包里的运行库：$(if ($crtCopied.Count -eq 0) { '无' } else { $crtCopied -join ', ' })",
    "  包根放一份，每个测试程序所在目录也各放一份，另有 OpenCL.dll 同放，exe 直接跑就能起来。",
    "",
    "快速清单：$(if ($ProfileCsv) { $ProfileCsv } else { '未找到' })"
  )
  [IO.File]::WriteAllText((Join-Path $pkgDir 'build-info.txt'), ($info -join "`r`n") + "`r`n", $utf8)
  $pkgFiles = @(Get-ChildItem -LiteralPath $pkgDir -File | Sort-Object Name)
  $sums = @($pkgFiles | ForEach-Object {
      '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $_.Name
    })
  [IO.File]::WriteAllText((Join-Path $pkgDir 'SHA256SUMS'), ($sums -join "`n") + "`n", $utf8)
}

# ---- 9. 结论 -------------------------------------------------------------------------------------------------------------
Write-Step ("build: ok in {0} s" -f $buildSec)
if (-not $NoPackage) {
  $pkgSize = (Get-ChildItem -LiteralPath $pkgDir -Recurse -File | Measure-Object -Property Length -Sum).Sum
  Write-Step ("pkg: files {0}, {1:N1} MB" -f (Get-ChildItem -LiteralPath $pkgDir -Recurse -File).Count, ($pkgSize / 1MB))
  Write-Step ("pkg: $pkgDir")
}
Write-Step 'BUILD-OPENCL-CTS: OK'
exit 0
