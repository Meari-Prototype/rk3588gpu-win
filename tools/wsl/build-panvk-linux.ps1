# build-panvk-linux.ps1：在电脑的 WSL 里交叉编 aarch64 版 PanVK（libvulkan_panfrost.so
# 与 panfrost_icd.aarch64.json）与 zink 的 GL 库（out\linux-aarch64\gl\ 下的 libEGL.so.1、
# libGLESv2.so.2、libgallium-<mesa 版本>.so），并把来宾里的计算程序 vkcompute-linux 与
# GL 探针 glprobe-linux 编到 out\linux-aarch64\tests\。
# 为什么在 WSL 里编：要用 aarch64-linux-gnu-* 交叉工具链与 meson，产物是 ELF 文件，
# Windows 侧没有这套工具。本脚本只定位工作树、调 wsl.exe、转述输出；meson、ninja 与
# gcc 的调用在 build-panvk-linux.sh 里。
# 不装包、不下载、不碰开发板。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\wsl\build-panvk-linux.ps1 [-MesaSrc <源码树>] [-DriverDir <目录>] [-BuildDir <WSL 目录>] [-OutDir <目录>] [-Distro <名>]

.DESCRIPTION
  1. 由脚本位置定位主仓库工作树（tools\wsl 的上两级），交叉文件与预生成产物目录在它的 mesa\ 下。
  2. -MesaSrc 缺省取主仓库 mesa\src 下与当前分支同名的 mesa 工作树（mesa-<分支>），
     没有时用 mesa-26.0.8；-DriverDir 缺省 <工作树>\driver（共享契约头 rk3588gpu_wddm.h、
     rk3588gpu_uapi.h 所在处）；-BuildDir 缺省 /root/vrt-lnx-aarch64，放在 Linux 文件系统上；
     -OutDir 缺省 <工作树>\out\linux-aarch64，供打包脚本读取。
  3. 把路径与同目录的 vkcompute-linux.c、glprobe-linux.c 经 wslpath 换成 WSL 路径，调
     build-panvk-linux.sh（meson setup、ninja、收集产物与 GL 库、编计算程序与 GL 探针）。
     契约头目录以 -Drk3588gpu-driver-dir 传给 meson setup：不传时 mesa 取源码树上三级的
     driver\，mesa 工作树都在主仓库 mesa\src\ 下，取到的是主仓库当前分支的契约头，与本工作树的不一定相同。
  4. 转述脚本输出，核对 .so 的 Machine、清单的 library_path、GL 三件与两个测试程序已产出。
  成功末行 PANVK-LINUX-BUILD: OK <OutDir>，退出码 0；失败末行 PANVK-LINUX-BUILD: FAIL ...，退出码 1。
  失败行写 stage（步骤）、reason（原因类别）与 path（这一步处理的对象）；wsl.exe 的错误文本
  附在 detail= 之后，按 UTF-8 读取。
  从 Git Bash 调用时，参数里的 Linux 路径要加 MSYS_NO_PATHCONV=1，PowerShell 里不需要。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # mesa 源码树；不写时按主仓库与当前分支推出来
  [string]$MesaSrc = '',
  # 共享契约头所在的 driver\ 目录；不写时取本工作树的 driver\
  [string]$DriverDir = '',
  # 构建目录，放在 WSL 的 Linux 文件系统上；以 / 开头时按 Linux 路径原样用
  [string]$BuildDir = '/root/vrt-lnx-aarch64',
  # 产物目录；缺省 <工作树>\out\linux-aarch64
  [string]$OutDir = '',
  [string]$Distro = 'Ubuntu-24.04'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# wsl.exe 的部分错误文本按 UTF-16 输出，经管道读进来会成乱码；WSL_UTF8 让它按 UTF-8 输出。
# 本脚本自己的输出也统一为 UTF-8，失败原因才能直接读。
$env:WSL_UTF8 = '1'
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
$OutputEncoding = [Console]::OutputEncoding

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$script = Join-Path $PSScriptRoot 'build-panvk-linux.sh'
$cross = Join-Path $repoRoot 'mesa\cross\linux-aarch64-gnu.txt'
$pregen = Join-Path $repoRoot 'mesa\pregen'

# 主仓库根：工作树里 --git-common-dir 指向主仓库的 .git，主工作树里是 .git。
function Get-MainRepoRoot([string]$Root) {
  $git = Get-Command git -ErrorAction SilentlyContinue
  if (-not $git) { return $Root }
  # 不把原生命令接进 Select-Object：那样 $LASTEXITCODE 不再写回本作用域。
  $common = & git -C $Root rev-parse --git-common-dir 2>$null
  if ($LASTEXITCODE -ne 0 -or -not $common) { return $Root }
  $commonPath = [IO.Path]::GetFullPath([IO.Path]::Combine($Root, (([string](@($common)[0])).Trim())))
  return (Split-Path -Parent $commonPath)
}

# 缺省源码树：主仓库 mesa\src 下的 mesa-<当前分支>，没有时用 mesa-26.0.8。
function Resolve-MesaSrc([string]$Root) {
  $mainRoot = Get-MainRepoRoot $Root
  $git = Get-Command git -ErrorAction SilentlyContinue
  if ($git) {
    $branch = & git -C $Root rev-parse --abbrev-ref HEAD 2>$null
    if ($branch) { $branch = [string](@($branch)[0]) }
    if ($branch -and $branch -ne 'HEAD') {
      $candidate = Join-Path $mainRoot "mesa\src\mesa-$branch"
      if (Test-Path -LiteralPath (Join-Path $candidate 'meson.build') -PathType Leaf) { return $candidate }
    }
  }
  return (Join-Path $mainRoot 'mesa\src\mesa-26.0.8')
}

if (-not $MesaSrc) { $MesaSrc = Resolve-MesaSrc $repoRoot }
$src = [IO.Path]::GetFullPath($MesaSrc)
$drv = if ($DriverDir) { [IO.Path]::GetFullPath($DriverDir, (Get-Location).Path) } else { Join-Path $repoRoot 'driver' }
$out = if ($OutDir) { [IO.Path]::GetFullPath($OutDir) } else { Join-Path $repoRoot 'out\linux-aarch64' }
# 来宾里的最小计算程序，由 .sh 用同一套交叉工具链编到 <OutDir>\tests\vkcompute-linux。
$testProg = Join-Path $PSScriptRoot 'vkcompute-linux.c'
# 来宾里的 GL 探针，编到 <OutDir>\tests\glprobe-linux。
$glProbe = Join-Path $PSScriptRoot 'glprobe-linux.c'

if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
  Write-Output 'PANVK-LINUX-BUILD: FAIL stage=none reason=wsl.exe-not-found'
  exit 1
}
if (-not (Test-Path -LiteralPath (Join-Path $src 'meson.build') -PathType Leaf)) {
  Write-Output "PANVK-LINUX-BUILD: FAIL stage=none reason=mesa-src-not-found path=$src"
  exit 1
}
if (-not (Test-Path -LiteralPath (Join-Path $drv 'rk3588gpu_wddm.h') -PathType Leaf)) {
  Write-Output "PANVK-LINUX-BUILD: FAIL stage=none reason=contract-header-not-found path=$(Join-Path $drv 'rk3588gpu_wddm.h')"
  exit 1
}
if (-not (Test-Path -LiteralPath $cross -PathType Leaf)) {
  Write-Output "PANVK-LINUX-BUILD: FAIL stage=none reason=cross-file-not-found path=$cross"
  exit 1
}
if (-not (Test-Path -LiteralPath $pregen -PathType Container)) {
  Write-Output "PANVK-LINUX-BUILD: FAIL stage=none reason=pregen-not-found path=$pregen"
  exit 1
}
foreach ($p in @($testProg, $glProbe)) {
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) {
    Write-Output "PANVK-LINUX-BUILD: FAIL stage=none reason=test-source-not-found path=$p"
    exit 1
  }
}
# 异常路径也按文档承诺的格式写末行：stage 是正在做的步骤，reason 是原因类别，
# path 是这一步处理的对象，detail 是 wsl.exe 或 PowerShell 给出的原始错误文本。
$stage = 'none'
$failReason = 'exception'
$failPath = $out

# Windows 路径 → WSL 路径。用 --exec 直传参数：经默认 shell 时反斜杠会被吃掉。
# 失败时把待转换的路径记进 $script:failPath，由下面的 catch 写进 FAIL 行。
function ConvertTo-WslPath([string]$WindowsPath) {
  $script:failPath = $WindowsPath
  $converted = & wsl.exe -d $Distro --exec wslpath -a -u $WindowsPath 2>&1
  if ($LASTEXITCODE -ne 0) {
    $text = (($converted | Out-String).Trim() -replace '\s+', ' ')
    if (-not $text) { $text = "wslpath exit=$LASTEXITCODE" }
    throw $text
  }
  $result = ($converted | Out-String).Trim()
  if (-not $result) { throw 'wslpath produced no output' }
  return $result
}

try {
  $stage = 'mkdir'
  $failReason = 'mkdir-failed'
  $failPath = $out
  New-Item -ItemType Directory -Force -Path $out | Out-Null

  $stage = 'wslpath'
  $failReason = 'wslpath-failed'

  # 构建目录以 / 开头时已是 Linux 路径，不再经 wslpath。
  $wslBuild = if ($BuildDir -and $BuildDir.StartsWith('/')) { $BuildDir } else { ConvertTo-WslPath ([IO.Path]::GetFullPath($BuildDir)) }
  $wslSrc = ConvertTo-WslPath $src
  $wslCross = ConvertTo-WslPath $cross
  $wslPregen = ConvertTo-WslPath $pregen
  $wslOut = ConvertTo-WslPath $out
  $wslScript = ConvertTo-WslPath $script
  $wslTestProg = ConvertTo-WslPath $testProg
  $wslGlProbe = ConvertTo-WslPath $glProbe
  $wslDrv = ConvertTo-WslPath $drv

  $stage = 'wsl'
  $failReason = 'wsl-invoke-failed'
  $failPath = $wslScript
  $lines = @(& wsl.exe -d $Distro --exec bash $wslScript $wslSrc $wslCross $wslPregen $wslBuild $wslOut $wslTestProg $wslGlProbe $wslDrv 2>&1)
  $exit = $LASTEXITCODE
} catch {
  $detail = (([string]$_.Exception.Message) -replace '\s+', ' ').Trim()
  $line = "PANVK-LINUX-BUILD: FAIL stage=$stage reason=$failReason path=$failPath"
  if ($detail) { $line += " detail=$detail" }
  Write-Output $line
  exit 1
}

foreach ($line in $lines) { Write-Output ([string]$line) }

if ($exit -eq 0) {
  # .sh 已编过并检查过产物；这里再按 Windows 侧看一遍，缺件时同样停下。
  $expected = @(
    @{ Stage = 'testprog'; Path = (Join-Path $out 'tests\vkcompute-linux') },
    @{ Stage = 'glprobe'; Path = (Join-Path $out 'tests\glprobe-linux') },
    @{ Stage = 'gl'; Path = (Join-Path $out 'gl\libEGL.so.1') },
    @{ Stage = 'gl'; Path = (Join-Path $out 'gl\libGLESv2.so.2') }
  )
  foreach ($e in $expected) {
    if (-not (Test-Path -LiteralPath $e.Path -PathType Leaf)) {
      Write-Output "PANVK-LINUX-BUILD: FAIL stage=$($e.Stage) reason=artifact-missing path=$($e.Path)"
      exit 1
    }
  }
  # libgallium 的文件名带 mesa 版本，按通配取，须正好一份。
  $glDir = Join-Path $out 'gl'
  $gallium = @(Get-ChildItem -LiteralPath $glDir -Filter 'libgallium-*.so' -File)
  if ($gallium.Count -ne 1) {
    Write-Output "PANVK-LINUX-BUILD: FAIL stage=gl reason=artifact-count path=$glDir\libgallium-*.so count=$($gallium.Count) expected=1"
    exit 1
  }
  Write-Output "PANVK-LINUX-BUILD: OK $out"
  exit 0
}

# 失败阶段：最后一条带 exit 且非 0 的 stage 行；没有时按用法或环境错报。
$stage = 'unknown'
foreach ($line in $lines) {
  if (([string]$line) -match '^PANVK-LINUX-BUILD: stage=(\S+) exit=(\d+)$' -and $Matches[2] -ne '0') {
    $stage = $Matches[1]
  }
}
Write-Output "PANVK-LINUX-BUILD: FAIL stage=$stage exit=$exit"
exit 1
