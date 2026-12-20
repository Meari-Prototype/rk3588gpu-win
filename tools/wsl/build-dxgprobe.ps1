# build-dxgprobe.ps1：在电脑的 WSL 里编 WSL 探针 tools\wsl\dxgprobe.c 的两档产物。
# 为什么在 WSL 里编：探针要 dlopen /usr/lib/wsl/lib/libdxcore.so，还用到 4 字节
# wchar_t 的结构布局，只能在 Linux 侧编。
# 两档：x86_64 用 gcc（电脑的 WSL 直接跑），aarch64 用 aarch64-linux-gnu-gcc（上板用）。
# 不装包、不下载、不碰开发板。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\wsl\build-dxgprobe.ps1 -OutDir <目录>

.DESCRIPTION
  1. 把 -OutDir 与源码路径经 wslpath 换成 WSL 路径，调 tools\wsl\build-dxgprobe.sh。
  2. 每档参数：-std=gnu11 -O2 -Wall -Wextra -Werror，链接 -ldl。
  3. 产物：<OutDir>\x86_64\dxgprobe、<OutDir>\aarch64\dxgprobe。
  成功末行 DXGPROBE-BUILD: OK <OutDir>，退出码 0。
  失败时打印那一档、编译器原文与退出码，末行 DXGPROBE-BUILD: FAIL ...，退出码 1。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory = $true)][string]$OutDir,
  [string]$Distro = 'Ubuntu-24.04'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$out = [IO.Path]::GetFullPath($OutDir)
$src = Join-Path $PSScriptRoot 'dxgprobe.c'
$script = Join-Path $PSScriptRoot 'build-dxgprobe.sh'

if (-not (Test-Path -LiteralPath $src)) { throw "source not found: $src" }
if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
  Write-Output 'DXGPROBE-BUILD: FAIL stage=none reason=wsl.exe-not-found'
  exit 1
}
New-Item -ItemType Directory -Force -Path $out | Out-Null

# Windows 路径 → WSL 路径。用 --exec 直传参数：经默认 shell 时反斜杠会被吃掉。
function ConvertTo-WslPath([string]$WindowsPath) {
  $converted = & wsl.exe -d $Distro --exec wslpath -a -u $WindowsPath 2>&1
  if ($LASTEXITCODE -ne 0) {
    throw "wslpath failed for '$WindowsPath': $converted"
  }
  return ($converted | Out-String).Trim()
}

$wslOut = ConvertTo-WslPath $out
$wslSrc = ConvertTo-WslPath $src
$wslScript = ConvertTo-WslPath $script

$lines = @(& wsl.exe -d $Distro --exec bash $wslScript $wslSrc $wslOut 2>&1)
$exit = $LASTEXITCODE
foreach ($line in $lines) { Write-Output ([string]$line) }

if ($exit -eq 0) {
  Write-Output "DXGPROBE-BUILD: OK $out"
  exit 0
}

# 失败档：最后一条带 exit 且非 0 的 stage 行；没有时按用法/环境错报。
$stage = 'unknown'
foreach ($line in $lines) {
  if (([string]$line) -match '^DXGPROBE-BUILD: stage=(\S+) exit=(\d+)$' -and $Matches[2] -ne '0') {
    $stage = $Matches[1]
  }
}
Write-Output "DXGPROBE-BUILD: FAIL stage=$stage exit=$exit"
exit 1
