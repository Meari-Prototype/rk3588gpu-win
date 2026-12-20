# pack-perf-kit.ps1：把四个基准程序、vkperf、板上运行器、组表、选组库与内核日志判法库打成一个"基准套件"目录，附 KIT.txt。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 套件与驱动包分开：套件在前后两个驱动包之间保持不变，读数才可比。套件整个拷到开发板
# C:\rock5t\tests\perf\kit-<套件版本>\，运行器在套件目录里运行。
#
# 用法（在电脑上）：
#   pwsh -NoProfile -File tools\perf\pack-perf-kit.ps1 -Out <套件目录>
#   pwsh -NoProfile -File tools\perf\pack-perf-kit.ps1 -Out <套件目录> -Tests <arm64 产物目录>
#
# 输入（只读，不编译）：
#   <Tests>\d3d11bench.exe、d3d12bench.exe、vkbench.exe、glbench.exe、vkperf.exe，缺省 <仓库>\mesa\tests\out\arm64；
#   <仓库>\tools\board\perf-bench.ps1、perf-bench-groups.psd1；
#   <仓库>\tools\lib\test-select.ps1（拷成 <套件>\lib\test-select.ps1，运行器从那里找）；
#   <仓库>\tools\lib\kernel-faults.ps1（拷成 <套件>\lib\kernel-faults.ps1，运行器用它判内核日志的页错误与超时恢复）；
#   <仓库>\mesa\tests\gfxbench\bench_common.h（只读其中的 BENCH_VERSION，不另存一份）。
#
# 产物：9 个文件加 KIT.txt。KIT.txt 写 BENCH_VERSION、套件版本（日期-短提交）、git rev-parse HEAD 全文，
# 以及每个文件的 "<sha256>  <文件名>"。末行 PACK-PERF-KIT: OK files=<n> kit=<目录>。
#
# 拒绝覆盖：输出目录已存在时，只有为空或其中有 KIT.txt 才继续；否则写出目录、前几个条目与原因，退出码 1。
# 机器类型：每个 exe 的 PE 机器类型必须是 0xAA64；不符时写出文件名与实际值，退出码 1。
# 退出码：0 = 打包完成；1 = 输入有错、机器类型不符或拒绝覆盖（原因写出对象与取值）。
#
# 约束：程序输出为英文，经 ssh 与日志传回不乱码；本脚本不编译，也不改产物目录以外的文件。
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 套件目录；已存在时必须为空或其中有 KIT.txt
  [Parameter(Mandatory)][string]$Out,
  # 测试程序的产物目录（缺省 <仓库>\mesa\tests\out\arm64）
  [string]$Tests = '',
  # 仓库根（缺省本脚本上两级目录）
  [string]$Root = '',
  # bench_common.h 的路径（缺省 <仓库>\mesa\tests\gfxbench\bench_common.h）
  [string]$BenchCommon = ''
)

# ---------------------------------------------------------------------------------------------
# 纯函数（单测 tools/test/test-perf-bench.ps1 用 AST 取出核对）
# ---------------------------------------------------------------------------------------------

# 读 PE 文件的机器类型：DOS 头的 0x3C 处是 e_lfanew，其后是 "PE\0\0" 与 2 字节的 Machine。
# 不是 PE 文件或头部越界时抛出异常，异常消息写出路径与取到的值。
function Get-PeMachine([string]$Path) {
  $fs = [IO.File]::OpenRead($Path)
  try {
    if ($fs.Length -lt 64) { throw "file is smaller than a DOS header: $Path ($($fs.Length) B)" }
    $br = [IO.BinaryReader]::new($fs)
    $fs.Position = 0x3c
    $lfanew = $br.ReadInt32()
    if ($lfanew -lt 64 -or $lfanew + 6 -gt $fs.Length) { throw "e_lfanew is outside the file: $Path (0x$($lfanew.ToString('x')))" }
    $fs.Position = $lfanew
    $sig = $br.ReadBytes(4)
    if ($sig.Length -ne 4 -or $sig[0] -ne 0x50 -or $sig[1] -ne 0x45 -or $sig[2] -ne 0 -or $sig[3] -ne 0) {
      throw "no 'PE\0\0' signature at 0x$($lfanew.ToString('x')): $Path"
    }
    return [int]$br.ReadUInt16()
  } finally {
    $fs.Dispose()
  }
}

# ---------------------------------------------------------------------------------------------
# 打包
# ---------------------------------------------------------------------------------------------
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)

# 一行输出（英文）；打包失败时末行写 FAIL（原因），退出码 1。
function Write-Pack([string]$Text = '') {
  [Console]::Out.WriteLine($Text)
}
function Stop-Pack([string]$Message) {
  [Console]::Out.WriteLine("PACK-PERF-KIT: FAIL ($Message)")
  exit 1
}

if (-not $Root) { $Root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent }
if (-not $Tests) { $Tests = Join-Path $Root 'mesa\tests\out\arm64' }
if (-not $BenchCommon) { $BenchCommon = Join-Path $Root 'mesa\tests\gfxbench\bench_common.h' }

# 输入清单：程序来自产物目录，脚本与表来自仓库；To 是套件里的相对路径。
$programs = @('d3d11bench.exe', 'd3d12bench.exe', 'vkbench.exe', 'glbench.exe', 'vkperf.exe')
$items = @()
foreach ($p in $programs) { $items += @{ From = (Join-Path $Tests $p); To = $p; Kind = 'program' } }
$items += @{ From = (Join-Path $Root 'tools\board\perf-bench.ps1'); To = 'perf-bench.ps1'; Kind = 'script' }
$items += @{ From = (Join-Path $Root 'tools\board\perf-bench-groups.psd1'); To = 'perf-bench-groups.psd1'; Kind = 'script' }
$items += @{ From = (Join-Path $Root 'tools\lib\test-select.ps1'); To = 'lib\test-select.ps1'; Kind = 'script' }
$items += @{ From = (Join-Path $Root 'tools\lib\kernel-faults.ps1'); To = 'lib\kernel-faults.ps1'; Kind = 'script' }

$missing = @($items | Where-Object { -not (Test-Path -LiteralPath $_['From'] -PathType Leaf) } | ForEach-Object { $_['From'] })
if ($missing.Count -gt 0) {
  Stop-Pack ("missing input file(s): " + ($missing -join '; ') + "; use -Tests to give the arm64 output directory")
}
if (-not (Test-Path -LiteralPath $BenchCommon -PathType Leaf)) { Stop-Pack "bench_common.h not found: $BenchCommon" }

# 读 BENCH_VERSION：只读 bench_common.h，不另存一份，改版本时两边不会走样。
$benchText = [IO.File]::ReadAllText($BenchCommon)
$m = [regex]::Match($benchText, '(?m)^\s*#define\s+BENCH_VERSION\s+"([^"]+)"')
if (-not $m.Success) { Stop-Pack "no '#define BENCH_VERSION `"<version>`"' line in $BenchCommon" }
$benchVersion = $m.Groups[1].Value

# 机器类型：四个基准程序与 vkperf 都是 ARM64，其他的机器类型装到开发板上跑不了。
foreach ($it in $items) {
  if ($it['Kind'] -ne 'program') { continue }
  try {
    $machine = Get-PeMachine $it['From']
  } catch {
    Stop-Pack "cannot read the PE header of $($it['From']): $($_.Exception.Message)"
  }
  if ($machine -ne 0xAA64) {
    Stop-Pack ("PE machine of {0} is 0x{1:X4}, want 0xAA64 (ARM64): {2}" -f $it['To'], $machine, $it['From'])
  }
}

# 输出目录：存在时只有为空或其中有 KIT.txt 才覆盖，避免把别的目录（例如上一次手放的产物）冲掉。
if (Test-Path -LiteralPath $Out) {
  if (-not (Test-Path -LiteralPath $Out -PathType Container)) { Stop-Pack "output path exists and is not a directory: $Out" }
  $entries = @(Get-ChildItem -LiteralPath $Out -Force)
  if ($entries.Count -gt 0 -and -not (Test-Path -LiteralPath (Join-Path $Out 'KIT.txt') -PathType Leaf)) {
    $seen = @($entries | Select-Object -First 5 | ForEach-Object { $_.Name })
    $more = $(if ($entries.Count -gt 5) { "; and $($entries.Count - 5) more" } else { '' })
    Stop-Pack ("output directory is not empty and has no KIT.txt, refusing to overwrite: $Out; contains: " +
      ($seen -join ', ') + $more)
  }
}

try {
  New-Item -ItemType Directory -Force -Path $Out | Out-Null
  New-Item -ItemType Directory -Force -Path (Join-Path $Out 'lib') | Out-Null
  foreach ($it in $items) {
    Copy-Item -LiteralPath $it['From'] -Destination (Join-Path $Out $it['To']) -Force
  }
} catch {
  Stop-Pack "cannot copy into $($Out): $($_.Exception.Message)"
}

# 套件版本取日期与提交的短号：同一提交重打包得到同一个版本，套件目录与记录能对上。
try {
  $head = (& git -C $Root rev-parse HEAD 2>&1 | Out-String).Trim()
  if ($LASTEXITCODE -ne 0) { Stop-Pack "git -C $Root rev-parse HEAD -> exit $LASTEXITCODE`: $head" }
  $short = (& git -C $Root rev-parse --short HEAD 2>&1 | Out-String).Trim()
  if ($LASTEXITCODE -ne 0) { Stop-Pack "git -C $Root rev-parse --short HEAD -> exit $LASTEXITCODE`: $short" }
} catch {
  Stop-Pack "cannot read the git commit of $($Root): $($_.Exception.Message)"
}
if ($head -notmatch '^[0-9a-f]{40}$') { Stop-Pack "git -C $Root rev-parse HEAD returned '$head', want 40 hex digits" }
$kitVersion = (Get-Date -Format 'yyyyMMdd') + '-' + $short

# KIT.txt：套件版本、BENCH_VERSION、HEAD 全文与每个文件的 SHA-256。行以 "<sha256>  <文件名>" 写出，
# 文件名用 / 分隔，前后两包按名字比对。
$kitLines = [Collections.Generic.List[string]]::new()
$kitLines.Add('KIT.txt: graphics performance bench kit (four bench programs, vkperf, the board runner, the group table and the select library).')
$kitLines.Add('BENCH_VERSION ' + $benchVersion)
$kitLines.Add('KIT_VERSION ' + $kitVersion)
$kitLines.Add('GIT_HEAD ' + $head)
foreach ($it in $items) {
  $rel = ([string]$it['To']).Replace('\', '/')
  $sha = (Get-FileHash -LiteralPath (Join-Path $Out $it['To']) -Algorithm SHA256).Hash.ToLowerInvariant()
  $kitLines.Add($sha + '  ' + $rel)
}
$kitPath = Join-Path $Out 'KIT.txt'
[IO.File]::WriteAllText($kitPath, (($kitLines -join "`n") + "`n"), $utf8)

Write-Pack "  kit: $Out"
Write-Pack "  version: $kitVersion (BENCH_VERSION $benchVersion, HEAD $head)"
foreach ($it in $items) { Write-Pack ("  {0}" -f (([string]$it['To']).Replace('\', '/'))) }
Write-Pack ("PACK-PERF-KIT: OK files={0} kit={1}" -f ($items.Count + 1), $Out)
exit 0
