# pack-web-cts.ps1：把 WebGL 与 WebGPU 两套一致性测试、运行器、两个驱动页、两张组表与两版清单收进一个套件目录，
# 整个目录拷到开发板即可运行（不连开发板、不联网）。
# 套件根同时是本地服务根，两个套件的页面都按相对路径从根取：
#   sdk/tests/…        WebGL 的测试页与它的 js、resources、closure-library、deqp 数据
#   conformance-suites/  官方发行的旧版套件，只被 webgl-conformance-tests.html 的链接指向
#   out/…              WebGPU 的测试页、common 框架与 resources（驱动页 import './out/common/…'）
#   __list-<版本>.json  两版 WebGL 的页面清单，驱动页从根取
#   运行器与驱动页、组表、lib/test-select.ps1 放在根上，运行器缺省按自身所在目录当套件根
# 本脚本运行时不要求运行器与组表已经存在，缺一个写一行 skip: 并继续。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\webcts\pack-web-cts.ps1 -WebGL <WEBGL> -WebGPU <WEBGPU> -Out <WEBKIT>

.DESCRIPTION
  1. 拷 <WEBGL>\sdk\ 与 <WEBGL>\conformance-suites\、<WEBGPU>\out\ 到套件根。
  2. 拷运行器与两个驱动页、两张组表、tools\lib\test-select.ps1（缺的记 skip:）。
  3. 用 gen-webgl-list.ps1 生成 __list-1.0.4.json 与 __list-2.0.1.json。
  4. 写 KIT.txt：两套测试的来源提交、文件数、字节数与本仓库的 HEAD。
  退出码 0 = 成功；1 = 输入有错。
#>
# 文档：TST-CONF-WEB
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # WebGL 一致性测试的源码根（含 sdk 与 conformance-suites）
  [Parameter(Mandatory)][string]$WebGL,
  # WebGPU 一致性测试的产物根（含 out；gh-pages 分支已编好的那一份）
  [Parameter(Mandatory)][string]$WebGPU,
  # 套件目录；不存在时创建，已存在时覆盖同名文件
  [Parameter(Mandatory)][string]$Out,
  # 套件里放的 WebGL 版本，两版的清单都生成
  [string[]]$Versions = @('1.0.4', '2.0.1'),
  # 运行器与组表的源目录，缺省本脚本所在目录
  [string]$RunnerDir
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
# 拷测试树与运行器时，Copy-Item 的进度条会刷满日志
$ProgressPreference = 'SilentlyContinue'
$utf8 = [Text.UTF8Encoding]::new($false)

function Write-Step([string]$Msg) { [Console]::WriteLine($Msg) }
function Stop-Pack([string]$Msg) { [Console]::WriteLine("PACK-WEB-CTS: FAIL ($Msg)"); exit 1 }

if (-not $RunnerDir) { $RunnerDir = $PSScriptRoot }
$WebGL = [IO.Path]::GetFullPath($WebGL)
$WebGPU = [IO.Path]::GetFullPath($WebGPU)
$kit = [IO.Path]::GetFullPath($Out)
foreach ($p in @((Join-Path $WebGL 'sdk\tests\00_test_list.txt'), (Join-Path $WebGPU 'out\webgpu\listing.js'))) {
  if (-not (Test-Path -LiteralPath $p)) { Stop-Pack "source incomplete: $p missing" }
}
# 套件不许写进源码树：两套源码都是只读的下载解压结果
foreach ($src in @($WebGL, $WebGPU)) {
  if ($kit -eq $src -or $kit.StartsWith($src + [IO.Path]::DirectorySeparatorChar)) { Stop-Pack "kit dir must be outside the source tree: $kit" }
}

# 提交号取自解压目录名末尾的 40 位十六进制（codeload 的压缩包按提交命名），不用联网问仓库
function Get-SourceCommit([string]$Path) {
  $m = [regex]::Match((Split-Path -Leaf $Path), '([0-9a-f]{40})')
  if ($m.Success) { return $m.Groups[1].Value }
  return 'unknown'
}

# 目录里的文件数与字节数；用 .NET 枚举，比 Get-ChildItem 快
function Measure-Tree([string]$Path) {
  $files = 0
  $bytes = 0L
  foreach ($f in [IO.Directory]::EnumerateFiles($Path, '*', [IO.SearchOption]::AllDirectories)) {
    $files++
    $bytes += ([IO.FileInfo]::new($f)).Length
  }
  return [pscustomobject]@{ Files = $files; Bytes = $bytes }
}

# 拷整棵目录：Copy-Item 在一万八千个文件的测试树上要十几分钟，改用 robocopy。
# /E 连空目录一起拷，/NFL /NDL 不逐文件打日志，/NJH /NJS 不打头尾摘要，/R:1 /W:1 出错只重试一次；
# robocopy 的退出码 0～7 都表示拷贝完成（8 以上才算失败）。
function Copy-Tree([string]$Src, [string]$DstParent) {
  $dst = Join-Path $DstParent (Split-Path -Leaf $Src)
  $null = & robocopy $Src $dst /E /NFL /NDL /NJH /NJS /NP /R:1 /W:1
  if ($LASTEXITCODE -ge 8) { Stop-Pack ("robocopy failed (exit {0}): {1}" -f $LASTEXITCODE, $Src) }
  return $dst
}

New-Item -ItemType Directory -Force $kit | Out-Null

# ---- 1. 两套测试 ---------------------------------------------------------------------------------------------------------
$copied = [ordered]@{}
foreach ($item in @(
    @{ Name = 'sdk'; Src = (Join-Path $WebGL 'sdk') },
    @{ Name = 'conformance-suites'; Src = (Join-Path $WebGL 'conformance-suites') },
    @{ Name = 'out'; Src = (Join-Path $WebGPU 'out') })) {
  if (-not (Test-Path -LiteralPath $item.Src)) { Stop-Pack "source directory missing: $($item.Src)" }
  $dst = Copy-Tree $item.Src $kit
  $m = Measure-Tree $dst
  $copied[$item.Name] = $m
  Write-Step ("copied: {0} -> {1} (files {2}, bytes {3})" -f $item.Name, $dst, $m.Files, $m.Bytes)
}

# ---- 2. 运行器、驱动页、组表与选组库 -------------------------------------------------------------------------------------
# 运行器与组表由别的小单写，可能还不存在；缺的记一行 skip:，不让打包失败
$runners = @()
$skips = @()
$runnerItems = @(
  @{ Name = 'run-web-cts.ps1'; Src = (Join-Path $RunnerDir 'run-web-cts.ps1'); Dst = $kit },
  @{ Name = 'webgl-runner.html'; Src = (Join-Path $RunnerDir 'webgl-runner.html'); Dst = $kit },
  @{ Name = 'webgpu-runner.html'; Src = (Join-Path $RunnerDir 'webgpu-runner.html'); Dst = $kit },
  @{ Name = 'webgl-groups.psd1'; Src = (Join-Path $RunnerDir 'webgl-groups.psd1'); Dst = $kit },
  @{ Name = 'webgpu-groups.psd1'; Src = (Join-Path $RunnerDir 'webgpu-groups.psd1'); Dst = $kit },
  @{ Name = 'lib\test-select.ps1'; Src = (Join-Path $RunnerDir '..\lib\test-select.ps1'); Dst = (Join-Path $kit 'lib') }
)
foreach ($it in $runnerItems) {
  if (-not (Test-Path -LiteralPath $it.Src -PathType Leaf)) {
    $line = "skip: $($it.Name) not found at $($it.Src); the kit will lack it"
    $skips += $line
    Write-Step $line
    continue
  }
  New-Item -ItemType Directory -Force $it.Dst | Out-Null
  Copy-Item -LiteralPath $it.Src -Destination $it.Dst -Force
  $runners += $it.Name
}

# ---- 3. 两版清单 ---------------------------------------------------------------------------------------------------------
$gen = Join-Path $RunnerDir 'gen-webgl-list.ps1'
if (-not (Test-Path -LiteralPath $gen -PathType Leaf)) { Stop-Pack "list generator not found: $gen" }
# 用子进程调用：生成脚本自己以 exit 结束，进程内调用会把本脚本一起结束
$pwshExe = (Get-Process -Id $PID).Path
$pageCounts = [ordered]@{}
foreach ($v in $Versions) {
  $listPath = Join-Path $kit "__list-$v.json"
  & $pwshExe -NoProfile -File $gen -Root $WebGL -Version $v -Out $listPath
  if ($LASTEXITCODE -ne 0) { Stop-Pack "list generation failed for version $v (exit $LASTEXITCODE)" }
  $pageCounts[$v] = @([IO.File]::ReadAllText($listPath) | ConvertFrom-Json).Count
  Write-Step ("list: version {0} pages {1}" -f $v, $pageCounts[$v])
}

# ---- 4. KIT.txt ----------------------------------------------------------------------------------------------------------
# WebGPU 的用例文件数取 listing.js 里带 file、不带 readme 的条目，与驱动页的取法相同
$listingText = [IO.File]::ReadAllText((Join-Path $WebGPU 'out\webgpu\listing.js'))
$start = $listingText.IndexOf('[')
$end = $listingText.LastIndexOf(']')
if ($start -lt 0 -or $end -le $start) { Stop-Pack 'listing.js is not an array' }
$entries = $listingText.Substring($start, $end - $start + 1) | ConvertFrom-Json
$webgpuTests = @($entries | Where-Object { -not $_.PSObject.Properties['readme'] -and @($_.file).Count -gt 0 }).Count

$head = 'unknown'
try {
  $repo = [IO.Path]::GetFullPath((Join-Path $RunnerDir '..\..'))
  $headOut = & git -C $repo rev-parse HEAD 2>$null
  if ($LASTEXITCODE -eq 0 -and $headOut) { $head = "$headOut".Trim() }
} catch { $head = 'unknown' }

$lines = [Collections.Generic.List[string]]::new()
$lines.Add('PACK-WEB-CTS kit')
$lines.Add("kit: $kit")
$lines.Add(('created: {0:yyyy-MM-ddTHH:mm:sszzz}' -f (Get-Date)))
$lines.Add('layout: the kit root is the HTTP service root for both suites; webgl pages are sdk/tests/..., webgpu pages are out/webgpu/...')
$lines.Add("webgl: src=$WebGL commit=$(Get-SourceCommit $WebGL)")
$lines.Add(('webgl: sdk files={0} bytes={1}' -f $copied['sdk'].Files, $copied['sdk'].Bytes))
$lines.Add(('webgl: conformance-suites files={0} bytes={1}' -f $copied['conformance-suites'].Files, $copied['conformance-suites'].Bytes))
foreach ($v in $Versions) { $lines.Add("webgl_pages: version=$v pages=$($pageCounts[$v])") }
$lines.Add("webgpu: src=$WebGPU commit=$(Get-SourceCommit $WebGPU)")
$lines.Add(('webgpu: out files={0} bytes={1}' -f $copied['out'].Files, $copied['out'].Bytes))
$lines.Add("webgpu_tests: files=$webgpuTests")
$lines.Add("gpu-win: head=$head")
$lines.Add("runner: " + $(if ($runners.Count) { $runners -join ', ' } else { 'none' }))
foreach ($s in $skips) { $lines.Add($s) }
$lines.Add('board: copy this directory to C:\rock5t\tests\web-cts\<kit name>\')
[IO.File]::WriteAllText((Join-Path $kit 'KIT.txt'), (($lines -join "`n") + "`n"), $utf8)

$pagesText = (($Versions | ForEach-Object { $pageCounts[$_] }) -join ',')
Write-Step ("PACK-WEB-CTS: OK kit={0} webgl_pages={1} webgpu_files={2}" -f $kit, $pagesText, $webgpuTests)
exit 0
