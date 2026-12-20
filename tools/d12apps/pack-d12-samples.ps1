# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari

<#
.SYNOPSIS
  把 build-d12-samples.ps1 的 arm64 产物里随驱动包上板的样例拷进驱动包的 d12-samples\，并打印各 exe 的 SHA256。

.DESCRIPTION
  开发板上的切片从驱动包取这些样例（d12-apps.ps1 prepare <名字> -PkgDir <包根>\d12-samples），板上运行的
  因此就是出包那一刻电脑上的构建。开发板上另放的产物目录（C:\rock5t\apps\d3d12\pkg-arm64）由人手拷上去，
  出包、同步与上板计划都不碰它，电脑上换了构建之后板上仍是旧版本。

  随包的是两个光追样例：切片 D12-TEST-APPS:dxr 运行它们，而且只有它们在构建副本里补过源码
  （构造函数补 m_descriptorsAllocated(0)，见 build-d12-samples.ps1 的文件头），旧构建在建第一个视图时
  访问违例。其余 14 个样例与 Godot 运行时仍按 docs/d3d12/testing/apps/README.md 的"板上运行"放在开发板上。

  做的事：
    1. 核对 <From> 下有 SOURCE.txt 与 LICENSE，SOURCE.txt 的 arch 一行是 arm64；每项的 <From>\<名字>\
       在，里面恰好一个 .exe，并有 d3dcompiler_47.dll。
    2. 建 <Out>，把每项的目录、SOURCE.txt 与 LICENSE 拷进去。<Out> 已存在且不空时停下，不覆盖。
    3. 每项一行 "PACK <名字> ok <exe 名> sha256 <小写哈希>"；SOURCE.txt 的 built 与 local changes 两行原样
       打一行 "PACK SOURCE.txt built <时间>; local changes <原文>"。补没补初始化由板上的 prepare 按
       local changes 一行核对（d12-apps.ps1 的 Get-D3d12SampleSourceProblem），本脚本不另判一份。
  末行 "PACK-D12-SAMPLES: OK samples=<n> out=<Out>"，退出码 0；缺件时末行 "PACK-D12-SAMPLES: FAIL <原因>"，
  退出码 1，此时 <Out> 不建。程序输出用英文：经 ssh 传回的中文会成为乱码。

.EXAMPLE
  pwsh -NoProfile -File tools\d12apps\pack-d12-samples.ps1 -Out out\20261205-134108\d12-samples
  （-From 缺省是工作区的 tools-dl\d3d12-samples\pkg-arm64，即 build-d12-samples.ps1 -Arch arm64 的缺省产物目录）
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # build-d12-samples.ps1 -Arch arm64 的产物目录；不给时取工作区（仓库上一级）的 tools-dl\d3d12-samples\pkg-arm64
  [string]$From = '',
  # 驱动包里放样例的目录，例如 <包根>\d12-samples；必须不存在或为空
  [Parameter(Mandatory)][string]$Out
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 随包的样例：名字是产物目录名，也是 tools\board\d12-apps.ps1 清单里的名字。
$Names = @('dxr-hello-world', 'dxr-simple-lighting')

function Stop-Pack([string]$Why) {
  "PACK-D12-SAMPLES: FAIL $Why"
  exit 1
}

if (-not $From) {
  $workspace = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
  $From = Join-Path $workspace 'tools-dl\d3d12-samples\pkg-arm64'
}
if (-not (Test-Path -LiteralPath $From -PathType Container)) {
  Stop-Pack "$From not found (build it with tools\d12apps\build-d12-samples.ps1 -Arch arm64)"
}
$sourceTxt = Join-Path $From 'SOURCE.txt'
$license = Join-Path $From 'LICENSE'
foreach ($f in @($sourceTxt, $license)) {
  if (-not (Test-Path -LiteralPath $f -PathType Leaf)) { Stop-Pack "$f not found (build-d12-samples.ps1 writes it next to the samples)" }
}
$sourceLines = @([IO.File]::ReadAllLines($sourceTxt))
$arch = @($sourceLines | Where-Object { $_ -match '^arch\s+(\S+)' } | ForEach-Object { $Matches[1] })
if ($arch -notcontains 'arm64') {
  Stop-Pack "$sourceTxt says arch '$($arch -join ',')', want arm64 (the board is ARM64)"
}

# 先把每项核对完再动 <Out>：缺一件时不留下半个目录。
$picked = [Collections.Generic.List[object]]::new()
foreach ($n in $Names) {
  $dir = Join-Path $From $n
  if (-not (Test-Path -LiteralPath $dir -PathType Container)) { Stop-Pack "$dir not found (the build skipped $n or ran without it)" }
  $exes = @(Get-ChildItem -LiteralPath $dir -File -Filter '*.exe')
  if ($exes.Count -ne 1) { Stop-Pack "$dir has $($exes.Count) .exe file(s), want exactly one" }
  if (-not (Test-Path -LiteralPath (Join-Path $dir 'd3dcompiler_47.dll') -PathType Leaf)) {
    Stop-Pack "$dir has no d3dcompiler_47.dll (the sample links d3dcompiler.lib)"
  }
  $picked.Add([pscustomobject]@{ Name = $n; Dir = $dir; Exe = $exes[0] })
}
if ((Test-Path -LiteralPath $Out) -and @(Get-ChildItem -LiteralPath $Out -Force).Count) {
  Stop-Pack "$Out already exists and is not empty (the samples go into a new directory)"
}

New-Item -ItemType Directory -Force $Out | Out-Null
foreach ($p in $picked) {
  Copy-Item -LiteralPath $p.Dir -Destination (Join-Path $Out $p.Name) -Recurse
  $hash = (Get-FileHash -LiteralPath $p.Exe.FullName -Algorithm SHA256).Hash.ToLower()
  "PACK $($p.Name) ok $($p.Exe.Name) sha256 $hash"
}
Copy-Item -LiteralPath $sourceTxt, $license -Destination $Out
$built = @($sourceLines | Where-Object { $_ -match '^built\s+(.+)$' } | ForEach-Object { $Matches[1].Trim() } | Select-Object -First 1)
$changes = @($sourceLines | Where-Object { $_ -match '^local changes\s+(.+)$' } | ForEach-Object { $Matches[1].Trim() } | Select-Object -First 1)
"PACK SOURCE.txt built $(if ($built.Count) { $built[0] } else { 'unknown' }); local changes $(if ($changes.Count) { $changes[0] } else { 'unknown' })"
"PACK-D12-SAMPLES: OK samples=$($picked.Count) out=$Out"
exit 0
