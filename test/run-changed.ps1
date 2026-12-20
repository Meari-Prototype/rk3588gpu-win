# run-changed.ps1：按改动的文件选出要跑的主机自测与工具自测，依次运行，末尾汇总；全部通过退出码 0。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST-KMD
#
# 用法（pwsh 7，电脑上，不碰板子）：
#   pwsh -NoProfile -File test\run-changed.ps1                 相对 main 的改动（含未提交与未跟踪的文件）
#   pwsh -NoProfile -File test\run-changed.ps1 -Base <提交>     相对另一个起点
#   pwsh -NoProfile -File test\run-changed.ps1 -Paths driver\vamap.c,docs\kmd\README.md
#   pwsh -NoProfile -File test\run-changed.ps1 -PathsFile <清单文件>   每行一个文件，语义同 -Paths；与 -Paths 同时给出时取并集
#   加 -List 只列出选中的项与原因，不运行。
#   加 -Skip <类>[,<类>…] 不运行这几类：类名同 tools\ci\host-ci.py 的 --skip（本脚本里有 build、host、tool 与 check，check 即文档检查），
#   原样转给 host-ci.py --legacy --skip，写错类名时由它报错；首行写出跳过的类。生成驱动包时 tools\build.ps1 给 -Skip tool,check。
#
# 怎样选：选测映射只有一份，在 tools/ci/host-ci.py 的开头。本脚本以
#   python -I tools/ci/host-ci.py --legacy 取其中三类与一份文件清单，规则见该文件开头的说明：
#   1. 主机自测 test\run*.ps1（host）：脚本正文里的源文件与逐层包含的头文件、辅助脚本、脚本自身与 test\<名>\ 目录；
#      tools\env-dedup.ps1 与选测本身改动时全部运行；test\run.ps1 按组拆为 fw、uapi。
#   2. 工具自测（tool）：按路径前缀或文件名对照 host-ci.py 的 TOOL_TESTS 表。编译检查（build，如 kmtprobe 的 x64
#      构建）按 BUILD_CHECKS 表，排在主机自测与工具自测之前。
#   3. 文档检查（只在有 tools\doc-lint.py 的开发仓库里；公开仓库不带它，这一项跳过并写一行说明）：改动的文件里 doc-lint 会查的（.md 与代码目录下的文件）合成一次
#      python -I tools\doc-lint.py --format legacy --paths-file（旧格式逐行输出，末行"doc-lint: <N> error(s), <M> warning(s)"）。
#      要查的文件写进清单文件 test\out\run-changed\doc-lint-paths.txt，不拼进命令行：相对 main 改了数千个文件时，
#      拼成的命令行超过 Windows 的上限（32767 个字符），子进程无法启动。
#   完整主机测试（tools\ci\host-ci.py）另外运行的几类（内核源文件编译、tools\test 的 Python 单测、mesa 的 meson 套件与多架构编译、文件头与判据检查）本脚本不运行，
#   也不写 test-report.json。其余文件不选任何测试。选不出任何项时写 nothing to run，退出码 0。
# 本脚本只选测试，不改变各测试本身：选中的项与单独运行时的命令、输出、判据相同。
# 每项启动前估算子进程的命令行长度，超过 32000 个字符时不启动、记该项失败，并写出项名、长度与上限。
# 找不到 python 或选择出错（例如 -Base 不是提交）时写一行原因，退出码 1。
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Base = 'main',
  [string[]]$Paths,
  [string]$PathsFile,
  [string[]]$Skip,
  [switch]$List
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))

# ---- 子进程的命令行 ----
# CreateProcess 的命令行上限是 32767 个字符（含结尾的空字符）。启动前按此估算，留出余量取 32000。
$cmdLineLimit = 32000

# 估算启动一项时的命令行长度：pwsh 的完整路径、-NoProfile -File 与该项的参数，以空格相隔。
# 按 Windows 的引号规则估上限：每个参数都算一对引号，每个 " 与 \ 都算再加一个转义符。只会偏大，不会偏小。
# doc-lint 一项由 python 运行：同样按 pwsh 的路径加 -NoProfile -File 估算，比实际的 python 命令行只多不少。
function Get-CommandLineLength([string]$Exe, [string[]]$Argv) {
  $n = 0
  foreach ($a in @($Exe, '-NoProfile', '-File') + @($Argv)) {
    $n += "$a".Length + 2 + ([regex]::Matches("$a", '["\\]')).Count + 1
  }
  $n
}

# 长度超过上限时返回拒绝启动的原因行，否则返回 $null。
function Get-LaunchRefusal([string]$Name, [int]$Length, [int]$Limit) {
  if ($Length -le $Limit) { return $null }
  "run-changed: $Name not started: command line length $Length exceeds the limit $Limit"
}

# doc-lint 一项的参数（交给 python）：要查的文件逐行写进清单文件（UTF-8 无 BOM，/ 分隔），参数只带清单文件的路径。
# 清单文件所在的目录不存在时创建。
function Get-DocLintArgv([string[]]$Files, [string]$ListFile) {
  New-Item -ItemType Directory -Force (Split-Path $ListFile -Parent) | Out-Null
  [IO.File]::WriteAllLines($ListFile, [string[]]@($Files | ForEach-Object { $_.Replace('\', '/') }), [Text.UTF8Encoding]::new($false))
  @('-I', 'tools/doc-lint.py', '--format', 'legacy', '--paths-file', $ListFile)
}

# JSON 数组转成 PowerShell 数组；缺这一项或为 null 时是空数组。只有一个元素时函数的输出会展开成单个值，
# 调用处再用 @() 包一层。
function ConvertTo-List($Value) { @($Value | Where-Object { $null -ne $_ }) }

# ---- 选择：取自 tools/ci/host-ci.py --legacy ----
# 输出一行 JSON：changed（改动的文件）、items（name、argv、why，按首次选中的次序）、lint_files（交给 doc-lint 的文件）；
# 出错时只有 error 一项。
function Get-Selection {
  $python = Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
  if (-not $python) { [Console]::WriteLine('run-changed: python not found on PATH; the selection comes from tools/ci/host-ci.py'); exit 1 }
  $argv = @('-I', '-X', 'utf8', (Join-Path $root 'tools\ci\host-ci.py'), '--legacy', '--root', $root)
  if ($Paths) { $argv += @('--paths') + @($Paths | Where-Object { $_ }) }
  if ($PathsFile) {
    # 清单文件每行一个路径，不按逗号拆；空行与首尾空白忽略。读不出时在这里写原因，不交给 host-ci.py。
    $listFull = [IO.Path]::GetFullPath($PathsFile, (Get-Location).ProviderPath)
    try { $null = [IO.File]::ReadAllLines($listFull, [Text.UTF8Encoding]::new($false)) }
    catch { [Console]::WriteLine("run-changed: cannot read paths file '$listFull': $($_.Exception.Message)"); exit 1 }
    $argv += @('--paths-file', $listFull)
  }
  if (-not $Paths -and -not $PathsFile) { $argv += @('--base', $Base) }
  # 类的过滤只在 host-ci.py 一处：本脚本只转参数。-Skip a,b 经 pwsh -File 传入时是一个字符串，在命令里写时是两个，都接成一个值。
  if ($skipText) { $argv += @('--skip', $skipText) }
  # host-ci.py 以 UTF-8 输出（-X utf8）；管道读入时按控制台编码解码，先换成 UTF-8，结束后恢复。
  $saved = [Console]::OutputEncoding
  try {
    [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
    $lines = @(& $python.Source @argv 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
  } finally {
    [Console]::OutputEncoding = $saved
  }
  $sel = $null
  try { $sel = ($lines | Where-Object { $_.Trim() } | Select-Object -Last 1) | ConvertFrom-Json } catch { $sel = $null }
  if ($code -ne 0 -or $null -eq $sel -or $sel.PSObject.Properties['error']) {
    $why = if ($null -ne $sel -and $sel.PSObject.Properties['error']) { $sel.error } else { (@($lines) | Select-Object -Last 3) -join ' | ' }
    [Console]::WriteLine("run-changed: test selection by tools/ci/host-ci.py failed (exit $code): $why")
    exit 1
  }
  $sel
}

$skipText = (@($Skip | Where-Object { $_ }) -join ',')
$sel = Get-Selection
$changed = @(ConvertTo-List $sel.changed)
$plan = [ordered]@{}      # 名称 -> @{ Argv; Why; Python }：Python 为真的项以 python 运行，其余以 pwsh -NoProfile -File 运行
function Add-Plan([string]$Name, [string[]]$Argv, [string[]]$Why, [switch]$Python) {
  if (-not $plan.Contains($Name)) { $plan[$Name] = [pscustomobject]@{ Argv = $Argv; Why = [Collections.Generic.List[string]]::new(); Python = [bool]$Python } }
  foreach ($w in $Why) { if ($plan[$Name].Why.Count -lt 3) { $plan[$Name].Why.Add($w) } }
}
foreach ($it in @(ConvertTo-List $sel.items)) { Add-Plan $it.name ([string[]]@(ConvertTo-List $it.argv)) ([string[]]@(ConvertTo-List $it.why)) }
$lintFiles = [string[]]@(ConvertTo-List $sel.lint_files)
if ($lintFiles.Count -and -not (Test-Path -LiteralPath (Join-Path $root 'tools\doc-lint.py'))) {
  # tools\doc-lint.py 只在开发仓库里有，公开仓库不带：不在时不排文档检查，写一行说明，其余各项照常运行。
  [Console]::WriteLine("run-changed: doc-lint skipped: tools/doc-lint.py not found ($($lintFiles.Count) file(s) not checked)")
} elseif ($lintFiles.Count) {
  # -List 不运行，也不写清单文件：tools\test\test-run-changed.ps1 由本脚本运行，它以 -List 调用本脚本，
  # 写文件会改掉外层这一次随后要交给 doc-lint 的清单。
  $docLintList = Join-Path $root 'test\out\run-changed\doc-lint-paths.txt'
  $argv = if ($List) { @('-I', 'tools/doc-lint.py', '--format', 'legacy', '--paths-file', $docLintList) } else { Get-DocLintArgv $lintFiles $docLintList }
  Add-Plan 'doc-lint' $argv "$($lintFiles.Count) file(s)" -Python
}

[Console]::WriteLine("run-changed: $($changed.Count) changed file(s)$(if (-not $Paths -and -not $PathsFile) { " (base $Base, with uncommitted and untracked files)" })$(if ($skipText) { "; skip $skipText" })")
if (-not $plan.Count) { [Console]::WriteLine('run-changed: nothing to run'); exit 0 }
foreach ($k in $plan.Keys) { [Console]::WriteLine("  $k  <- $($plan[$k].Why -join ', ')") }
if ($List) { exit 0 }

# ---- 运行 ----
# 各项在仓库根下运行，输出原样转出；末尾每项一行：名称、退出码、末行、耗时。
$results = [Collections.Generic.List[string]]::new()
$bad = 0
$pwshExe = (Get-Command pwsh -CommandType Application | Select-Object -First 1).Source
# 慢测名单（tools/test/slow-tests.txt）里的脚本见到它就放行整份运行：本脚本按改动选中的项整份运行是有意的
$env:GPUWIN_SLOW_TEST_OK = '1'
Push-Location $root
try {
  foreach ($k in $plan.Keys) {
    [Console]::WriteLine('')
    [Console]::WriteLine("=== $k")
    $refusal = Get-LaunchRefusal $k (Get-CommandLineLength $pwshExe $plan[$k].Argv) $cmdLineLimit
    if ($refusal) {
      [Console]::WriteLine($refusal)
      $bad++
      $results.Add("${k}: not started (command line too long)")
      continue
    }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $last = ''
    if ($plan[$k].Python) {
      # doc-lint.py 按 UTF-8 输出；管道读入时按控制台编码解码，先换成 UTF-8，结束后恢复。
      $saved = [Console]::OutputEncoding
      try {
        [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
        & python @($plan[$k].Argv) 2>&1 | ForEach-Object { $s = "$_"; [Console]::WriteLine($s); if ($s.Trim()) { $last = $s } }
        $code = $LASTEXITCODE
      } finally {
        [Console]::OutputEncoding = $saved
      }
    } else {
      & $pwshExe -NoProfile -File @($plan[$k].Argv) 2>&1 | ForEach-Object { $s = "$_"; [Console]::WriteLine($s); if ($s.Trim()) { $last = $s } }
      $code = $LASTEXITCODE
    }
    if ($code -ne 0) { $bad++ }
    $results.Add(('{0}: exit {1}, {2:N0} s, last line: {3}' -f $k, $code, $sw.Elapsed.TotalSeconds, $last))
  }
} finally {
  Pop-Location
}
[Console]::WriteLine('')
$results | ForEach-Object { [Console]::WriteLine("run-changed: $_") }
if ($bad) { [Console]::WriteLine("RUN-CHANGED: FAIL ($bad of $($plan.Count))"); exit 1 }
[Console]::WriteLine("RUN-CHANGED: PASS ($($plan.Count) item(s))")
exit 0
