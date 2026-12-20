# host.ps1：不需要开发板的检查的统一入口。把静态检查（L0）、主机构建类检查（L1）、主机自测与工具自测（L2）依次运行，
# 每项输出一行结果，末行汇总。各项的命令、输出与判据同单独运行时相同，本脚本只负责选项、计时与汇总。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST
#
# 用法（pwsh 7，电脑上，不连开发板）：
#   pwsh -NoProfile -File tools\ci\host.ps1                      三层全部运行
#   pwsh -NoProfile -File tools\ci\host.ps1 -Layers L0           只运行一层或几层（逗号分隔）
#   pwsh -NoProfile -File tools\ci\host.ps1 -Only run-core,doc-lint-changed   只运行这几项
#   pwsh -NoProfile -File tools\ci\host.ps1 -Base <提交>          L2 改为只运行相对该提交的改动选中的自测（test\run-changed.ps1）
#   pwsh -NoProfile -File tools\ci\host.ps1 -List                只列出各项、所需条件与是否具备，不运行
#   加 -NoSkip 时，因缺少条件而跳过的项按失败计（托管环境用它防止整层被静默跳过）。
#
# 各项：
#   L0  doc-lint-changed   python -I tools\doc-lint.py --paths-file：只查相对 -Base（缺省 main）改动的文档与代码注释
#       doc-lint-all       python -I tools\doc-lint.py --all 整仓扫描。仅供参考，不计入结果
#       fmtcheck           tools\fmtcheck.py：driver\*.c 的日志格式串与实参个数
#       inf-ascii          现行的 INF 与 .rc 文件只含 ASCII 字符。仅供参考，不计入结果
#       board-checks       tools\ci\board-run.ps1 -List：每份开发板判据文件都能读入
#   L1  check-abi          tools\check-abi.ps1
#       kernel-compile     test\compile-kernel-one.ps1 driver\*.c：ARM64 内核态编译，只编译不链接
#       kmt-tools          tools\build-kmtprobe.ps1 与 tools\build-kmtsmoke.ps1 的 x64 目标。L2 的 test-tools 运行这两个
#                          程序；out\ 下留着旧产物时 test-tools 会按旧程序的行为判失败，所以在它之前重编
#   L2  run-fw、run-uapi   test\run.ps1 -Only fw、-Only uapi
#       run-<名>           test\run-<名>.ps1，按文件名自动列入
#       test-<名>          tools\test\test-<名>.ps1，按文件名自动列入
#       run-changed        给了 -Base 时代替上面三类：test\run-changed.ps1 -Base <提交>
#   “仅供参考”的两项在整仓还有存量问题，输出 INFO 行并写出读数；存量清零后改为计入结果。
#
# 所需条件（缺少时该项 SKIP，原文写明缺什么）：
#   msvc        能找到 vcvars64.bat（tools\env-dedup.ps1 的 Find-VcVars64）
#   python      PATH 上有 python
#   wdk-nuget   仓库上一级目录有 if_re\packages\Microsoft.Windows.WDK.ARM64.*（WDK 的 NuGet 包）
#   ref-uapi    有 test\compat\panthor_drm.h（Mesa 26.0.8 原样副本，随仓库提交）
#
# 输出行（英文）：
#   <PASS|FAIL|SKIP|INVALID|INFO> <层>.<名>: <该项的末行或原因> (<秒> s)
#   CI-HOST: <PASS|FAIL> (pass=N fail=N skip=N invalid=N, <秒> s)
#   INVALID：该项的脚本不存在，或没有产生任何输出就以非 0 退出。
# 每项的完整输出写到 -LogDir（缺省 tmp\ci-host\）下的 <名>.log；失败时另把末 15 行写到屏幕。
# 退出码：0 没有 FAIL 与 INVALID（加 -NoSkip 时也没有 SKIP）；1 其余情况。
[CmdletBinding(PositionalBinding = $false)]
param(
  [string[]]$Layers = @('L0', 'L1', 'L2'),
  [string[]]$Only,
  [string]$Base = '',
  [switch]$List,
  [switch]$NoSkip,
  [string]$LogDir = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (-not $LogDir) { $LogDir = Join-Path $root 'tmp\ci-host' }
. (Join-Path $root 'tools\env-dedup.ps1')
function Split-List([string[]]$Items) { @($Items | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ }) }
$Layers = @(Split-List $Layers)
$onlySet = @(Split-List $Only)
$lintBase = if ($Base) { $Base } else { 'main' }

# ---- 所需条件 ----
$have = @{
  msvc        = { [bool](Find-VcVars64) }
  python      = { [bool](Get-Command python -CommandType Application -ErrorAction SilentlyContinue) }
  'wdk-nuget' = { [bool](Get-ChildItem -Path (Join-Path $root '..\if_re\packages') -Directory -Filter 'Microsoft.Windows.WDK.ARM64.*' -ErrorAction SilentlyContinue) }
  'ref-uapi'  = { Test-Path -LiteralPath (Join-Path $root 'test\compat\panthor_drm.h') }
}
$haveCache = @{}
function Test-Have([string]$Name) {
  if (-not $haveCache.ContainsKey($Name)) { $haveCache[$Name] = [bool](& $have[$Name]) }
  $haveCache[$Name]
}

# ---- 内置项 ----
# 检查器 tools\doc-lint.py，按旧格式（--format legacy）逐行输出，末行"doc-lint: <N> error(s), <M> warning(s)"。
# doc-lint.py 按 UTF-8 输出；管道读入时按控制台编码解码，先换成 UTF-8，结束后恢复。
function Invoke-DocLint([string[]]$LintArgs) {
  $saved = [Console]::OutputEncoding
  try {
    [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
    & python -I (Join-Path $root 'tools\doc-lint.py') --format legacy --root $root @LintArgs 2>&1
  } finally {
    [Console]::OutputEncoding = $saved
  }
}

# 相对 $lintBase 改动的文件里 doc-lint 会查的那些，写成清单交给 doc-lint --paths-file。范围同 test\run-changed.ps1。
function Invoke-DocLintChanged {
  $set = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
  foreach ($c in @(@('diff', '--name-only', "$lintBase...HEAD"), @('diff', '--name-only', 'HEAD'), @('ls-files', '--others', '--exclude-standard'))) {
    $o = @(& git -C $root -c core.quotepath=false @c 2>&1)
    if ($LASTEXITCODE -ne 0) { "git $($c -join ' ') failed: $($o -join ' ')"; $global:LASTEXITCODE = 1; return }
    foreach ($f in $o) { if ("$f") { $null = $set.Add("$f".Replace('\', '/')) } }
  }
  $files = @($set | Where-Object {
      $f = $_
      $lint = $false
      if ($f -match '^(tasks/(README|board|process)\.md)$') { $lint = $true }
      elseif ($f -match '^(design|tasks|archive|logs)/') { $lint = $false }
      elseif ($f -match '\.md$' -or $f -match '^(driver|test|tools|idd|umdfwd|mesa/tests)/') { $lint = $true }
      $lint -and (Test-Path -LiteralPath (Join-Path $root $f) -PathType Leaf)
    })
  if (-not $files.Count) { "doc-lint: no changed file to check (base $lintBase)"; $global:LASTEXITCODE = 0; return }
  $listFile = Join-Path $LogDir 'doc-lint-changed.list'
  [IO.File]::WriteAllLines($listFile, [string[]]$files)
  Invoke-DocLint @('--paths-file', $listFile)
}

# INF 与 .rc 文件保持 ASCII：安装程序与资源编译器按系统代码页读这些文件，非 ASCII 字符在别的区域设置下会变。
function Invoke-InfAscii {
  $files = @(& git -C $root ls-files -- '*.inf' '*.rc' | Where-Object { $_ -and $_ -notmatch '^archive/' })
  $bad = 0
  foreach ($f in $files) {
    $bytes = [IO.File]::ReadAllBytes((Join-Path $root $f))
    for ($i = 0; $i -lt $bytes.Length; $i++) {
      if ($bytes[$i] -gt 0x7E -or ($bytes[$i] -lt 0x20 -and $bytes[$i] -notin 9, 10, 13)) {
        $line = 1 + @($bytes[0..$i] | Where-Object { $_ -eq 10 }).Count
        "inf-ascii: ${f}:${line}: byte 0x$($bytes[$i].ToString('X2')) is not printable ASCII"
        $bad++; break
      }
    }
  }
  "inf-ascii: $($files.Count) file(s) checked, $bad with non-ASCII bytes"
  $global:LASTEXITCODE = [int]($bad -ne 0)
}

# ---- 各项的表 ----
$checks = [Collections.Generic.List[object]]::new()
function Add-Check([string]$Layer, [string]$Name, [string[]]$Needs, $Run, [switch]$Advisory) {
  $checks.Add([pscustomobject]@{ Layer = $Layer; Name = $Name; Needs = @($Needs | Where-Object { $_ }); Run = $Run; Advisory = [bool]$Advisory })
}
Add-Check L0 'doc-lint-changed' @('python') { Invoke-DocLintChanged }
Add-Check L0 'doc-lint-all' @('python') { Invoke-DocLint @('--all') } -Advisory
Add-Check L0 'fmtcheck' @('python') {
  & python -I (Join-Path $root 'tools\fmtcheck.py') @(Get-ChildItem -LiteralPath (Join-Path $root 'driver') -Filter '*.c' | ForEach-Object FullName) 2>&1
}
Add-Check L0 'inf-ascii' @() { Invoke-InfAscii } -Advisory
Add-Check L0 'board-checks' @() @('tools/ci/board-run.ps1', '-List')
Add-Check L1 'check-abi' @('msvc') @('tools/check-abi.ps1')
Add-Check L1 'kernel-compile' @('msvc', 'wdk-nuget') {
  $srcs = @(Get-ChildItem -LiteralPath (Join-Path $root 'driver') -Filter '*.c' | Sort-Object Name | ForEach-Object { "driver\$($_.Name)" })
  & pwsh -NoProfile -File (Join-Path $root 'test\compile-kernel-one.ps1') @srcs -OutDir (Join-Path $LogDir 'kernel-compile') 2>&1
}
Add-Check L1 'kmt-tools' @('msvc') {
  foreach ($s in 'build-kmtprobe.ps1', 'build-kmtsmoke.ps1') {
    & pwsh -NoProfile -File (Join-Path $root "tools\$s") -Arch x64 2>&1
    if ($LASTEXITCODE -ne 0) { return }
  }
}
if ($Base) {
  Add-Check L2 'run-changed' @('msvc', 'python') @('test/run-changed.ps1', '-Base', $Base)
} else {
  Add-Check L2 'run-fw' @('msvc', 'python') @('test/run.ps1', '-Only', 'fw')
  Add-Check L2 'run-uapi' @('msvc', 'ref-uapi') @('test/run.ps1', '-Only', 'uapi')
  foreach ($s in Get-ChildItem -LiteralPath (Join-Path $root 'test') -File -Filter 'run-*.ps1' | Sort-Object Name) {
    if ($s.Name -eq 'run-changed.ps1') { continue }
    Add-Check L2 $s.BaseName @('msvc') @("test/$($s.Name)")
  }
  foreach ($s in Get-ChildItem -LiteralPath (Join-Path $root 'tools\test') -File -Filter 'test-*.ps1' | Sort-Object Name) {
    Add-Check L2 $s.BaseName @() @("tools/test/$($s.Name)")
  }
}

$selected = @($checks | Where-Object { $Layers -contains $_.Layer -and (-not $onlySet.Count -or $onlySet -contains $_.Name) })
$unknown = @($onlySet | Where-Object { $n = $_; -not ($checks | Where-Object { $_.Name -eq $n }) })
if ($unknown.Count) { [Console]::WriteLine("CI-HOST: FAIL (unknown check: $($unknown -join ', '))"); exit 1 }

if ($List) {
  foreach ($c in $selected) {
    $miss = @($c.Needs | Where-Object { -not (Test-Have $_) })
    $state = if ($miss.Count) { "missing: $($miss -join ', ')" } else { 'ready' }
    $adv = if ($c.Advisory) { ', advisory' } else { '' }
    [Console]::WriteLine("PLAN $($c.Layer).$($c.Name) (needs: $(if ($c.Needs.Count) { $c.Needs -join ', ' } else { '-' })$adv) $state")
  }
  [Console]::WriteLine("CI-HOST: PLAN ($($selected.Count) check(s))")
  exit 0
}

# ---- 运行 ----
New-Item -ItemType Directory -Force $LogDir | Out-Null
$count = @{ PASS = 0; FAIL = 0; SKIP = 0; INVALID = 0 }
$total = [Diagnostics.Stopwatch]::StartNew()
Push-Location $root
try {
  foreach ($c in $selected) {
    $id = "$($c.Layer).$($c.Name)"
    $miss = @($c.Needs | Where-Object { -not (Test-Have $_) })
    if ($miss.Count) {
      $count.SKIP++
      [Console]::WriteLine("SKIP ${id}: needs $($miss -join ', ') (0 s)")
      continue
    }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $global:LASTEXITCODE = 0
    $lines = @()
    $verdict = ''
    if ($c.Run -is [scriptblock]) {
      $lines = @(& $c.Run | ForEach-Object { "$_" })
    } elseif (-not (Test-Path -LiteralPath (Join-Path $root $c.Run[0]))) {
      $verdict = 'INVALID'; $lines = @("script not found: $($c.Run[0])")
    } else {
      $lines = @(& pwsh -NoProfile -File @($c.Run) 2>&1 | ForEach-Object { "$_" })
    }
    $code = $LASTEXITCODE
    [IO.File]::WriteAllLines((Join-Path $LogDir "$($c.Name).log"), [string[]]$lines)
    $last = @($lines | Where-Object { $_.Trim() }) | Select-Object -Last 1
    if (-not $verdict) {
      if ($code -eq 0) { $verdict = 'PASS' }
      elseif (-not $last) { $verdict = 'INVALID'; $last = "exit $code without any output" }
      else { $verdict = 'FAIL' }
    }
    if ($c.Advisory -and $verdict -ne 'PASS') { $verdict = 'INFO'; $last = "advisory, not counted: $last" }
    if ($count.ContainsKey($verdict)) { $count[$verdict]++ }
    [Console]::WriteLine(('{0} {1}: {2} ({3:N0} s)' -f $verdict, $id, "$last".Trim(), $sw.Elapsed.TotalSeconds))
    if ($verdict -in 'FAIL', 'INVALID') {
      $lines | Select-Object -Last 15 | ForEach-Object { [Console]::WriteLine("    $_") }
      [Console]::WriteLine("    full log: $(Join-Path $LogDir "$($c.Name).log")")
    }
  }
} finally {
  Pop-Location
}
$bad = $count.FAIL + $count.INVALID + $(if ($NoSkip) { $count.SKIP } else { 0 })
$v = if ($bad) { 'FAIL' } else { 'PASS' }
[Console]::WriteLine(('CI-HOST: {0} (pass={1} fail={2} skip={3} invalid={4}, {5:N0} s)' -f $v, $count.PASS, $count.FAIL, $count.SKIP, $count.INVALID, $total.Elapsed.TotalSeconds))
exit [int]($bad -ne 0)
