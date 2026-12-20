# run-mesa-tests.ps1：板上（ARM64 Windows，pwsh 7）逐个跑 Mesa 26.0.8 的 ARM64 单元测试 exe，记录退出码与耗时，汇总 passed/failed。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST-MESA
<#
.SYNOPSIS
  按 mesa-unit-tests.json（由 mesa\tests\tools\gen-unit-tests.py 从 meson 的 intro-tests.json 导出）逐个运行单元测试。

.DESCRIPTION
  测试包（mesa\out\<时间>-tests\，板上约定 C:\rock5t\gpu\pkg\tests\<时间>\）里：
    unit\               26 个 ARM64 测试 exe，保持 meson 构建目录里的相对路径（src\util\util_tests.exe 等）
    mesa-unit-tests.json  清单：name、suite、exe（相对 -Dir）、args、env（"@EXE@" = 该 exe 的绝对路径）、timeout（秒）、protocol
    run-mesa-tests.ps1  本脚本
  用法（不需要管理员，不碰 GPU）：
    pwsh -NoProfile -File <包>\run-mesa-tests.ps1                          # -Dir 缺省 <包>\unit，清单缺省 <包>\mesa-unit-tests.json
    pwsh -NoProfile -File <包>\run-mesa-tests.ps1 -Filter 'panfrost*'      # 只跑名字匹配的（-like 通配）
  每个测试：
    * 工作目录 = -Dir（与 meson 在构建目录根跑相同）；环境 = 当前环境 + 清单里的 env（@EXE@ 换成实际启动的 exe 绝对路径，
      process_test 拿它与 GetModuleFileName 比）；
    * stdout/stderr 经管道收（不重定向到文件：板上安全软件对逐次写文件很慢），结束后一次写进
      <Log>\<序号>-<名字>.log；
    * 超时 = timeout × -TimeoutScale 秒，超时就连同子进程一起杀掉，记 TIMEOUT；
    * 判定：退出码 0 = PASS；非 0 = FAIL（gtest 用例有失败时也返回非 0）；退出码 ≥ 0xC0000000 记 CRASH（NTSTATUS，
      例如 0xC0000005 访问违例、0xC000001D 非法指令）；exe 不在 = MISSING；PE 架构与本机不符 = WRONGARCH（不运行）。
      gtest 输出里的 "[  PASSED  ] n tests" / "[  FAILED  ] n tests" 记进汇总。
  汇总：控制台逐行打印；<Log>\summary.txt（人读）、<Log>\summary.json（机读）。退出码：0 = 全部 PASS；1 = 有失败；2 = 用法/清单错误。

.PARAMETER Dir
  测试 exe 的根目录（清单里 exe 的相对路径从这里拼）。缺省 = 本脚本所在目录下的 unit\。
.PARAMETER List
  清单 json。缺省依次找：本脚本目录\mesa-unit-tests.json、<Dir>\..\mesa-unit-tests.json、<Dir>\mesa-unit-tests.json。
.PARAMETER Log
  输出目录。缺省 C:\rock5t\gpu\logs\mesa-tests-<时间>（C:\rock5t 不在时用 <Dir>\..\logs\mesa-tests-<时间>）。
.PARAMETER Filter
  只跑 name 匹配这个 -like 模式的测试。
.PARAMETER TimeoutScale
  超时倍数（缺省 1；清单里的超时是 meson 的值：多数 30 s，nir_tests 60 s，util_tests 180 s）。
.PARAMETER NoVerify
  不核对本脚本目录里的 SHA256SUMS（缺省：有就核对其中列出的全部文件，有缺失/不符退出码 2，不跑测试）。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Dir = (Join-Path $PSScriptRoot 'unit'),
  [string]$List = '',
  [string]$Log = '',
  [string]$Filter = '*',
  [double]$TimeoutScale = 1.0,
  [switch]$NoVerify
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'

function Say([string]$s = '') { [Console]::Out.WriteLine($s); [Console]::Out.Flush(); if ($script:SummaryPath) { [IO.File]::AppendAllText($script:SummaryPath, $s + "`n", $Utf8) } }
function Fail-Usage([string]$msg) { [Console]::Error.WriteLine("run-mesa-tests: $msg"); exit 2 }

# PE 头里的 machine（0x8664 x64、0xAA64 ARM64）；读不出返回 -1
function Get-PeMachine([string]$path) {
  try {
    $fs = [IO.File]::OpenRead($path)
    try {
      $b = [byte[]]::new(4096); $n = $fs.Read($b, 0, $b.Length)
      $pe = [BitConverter]::ToInt32($b, 0x3C)
      if ($pe -lt 0 -or $pe + 6 -gt $n -or $b[$pe] -ne 0x50 -or $b[$pe + 1] -ne 0x45) { return -1 }
      return [int][BitConverter]::ToUInt16($b, $pe + 4)
    } finally { $fs.Dispose() }
  } catch { return -1 }
}

# 启动一个程序，管道收 stdout/stderr，超时连子进程一起杀。返回 ExitCode（超时为 $null）、TimedOut、Ms、Out、Err。
function Invoke-Captured([string]$File, [string[]]$Arguments, [hashtable]$Env, [string]$WorkDir, [int]$TimeoutMs) {
  $psi = [Diagnostics.ProcessStartInfo]::new($File)
  foreach ($a in $Arguments) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $Utf8
  $psi.StandardErrorEncoding = $Utf8
  if ($WorkDir) { $psi.WorkingDirectory = $WorkDir }
  foreach ($k in $Env.Keys) {
    if ($null -eq $Env[$k]) { [void]$psi.Environment.Remove($k) } else { $psi.Environment[$k] = [string]$Env[$k] }
  }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $p = [Diagnostics.Process]::Start($psi)
  $to = $p.StandardOutput.ReadToEndAsync()
  $te = $p.StandardError.ReadToEndAsync()
  $timedOut = -not $p.WaitForExit($TimeoutMs)
  if ($timedOut) {
    try { $p.Kill($true) } catch { }
    [void]$p.WaitForExit(10000)
  } else {
    $p.WaitForExit()   # 等异步读完
  }
  $sw.Stop()
  [void][Threading.Tasks.Task]::WaitAll([Threading.Tasks.Task[]]@($to, $te), 10000)
  $code = if ($timedOut) { $null } else { $p.ExitCode }
  $p.Dispose()
  [pscustomobject]@{
    ExitCode = $code; TimedOut = $timedOut; Ms = $sw.Elapsed.TotalMilliseconds
    Out = if ($to.IsCompleted) { $to.Result } else { '' }
    Err = if ($te.IsCompleted) { $te.Result } else { '' }
  }
}

function Format-Exit($code) {
  if ($null -eq $code) { return 'none' }
  if ($code -lt 0 -or $code -gt 0xFFFF) { return ('0x{0:X8}' -f $code) }
  return "$code"
}

# ---- 参数与清单 ----
if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { Fail-Usage "-Dir '$Dir' is not a directory" }
$Dir = (Resolve-Path -LiteralPath $Dir).ProviderPath
if (-not $List) {
  foreach ($c in @((Join-Path $PSScriptRoot 'mesa-unit-tests.json'), (Join-Path (Split-Path $Dir -Parent) 'mesa-unit-tests.json'), (Join-Path $Dir 'mesa-unit-tests.json'))) {
    if (Test-Path -LiteralPath $c) { $List = $c; break }
  }
  if (-not $List) { Fail-Usage 'mesa-unit-tests.json not found (use -List)' }
}
$doc = Get-Content -LiteralPath $List -Raw | ConvertFrom-Json -AsHashtable
if ($doc['format'] -ne 1 -or -not $doc.ContainsKey('tests')) { Fail-Usage "$List is not a format-1 test list" }
$tests = @($doc['tests'] | Where-Object { $_['name'] -like $Filter })
if (-not $tests) { Fail-Usage "no test matches -Filter '$Filter'" }
if (-not $Log) {
  $Log = if (Test-Path -LiteralPath 'C:\rock5t') { "C:\rock5t\gpu\logs\mesa-tests-$ts" } else { Join-Path (Split-Path $Dir -Parent) "logs\mesa-tests-$ts" }
}
New-Item -ItemType Directory -Force $Log | Out-Null
$Log = (Resolve-Path -LiteralPath $Log).ProviderPath
$script:SummaryPath = Join-Path $Log 'summary.txt'

$arch = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
$hostMachine = switch ($arch) { 'ARM64' { 0xAA64 } 'AMD64' { 0x8664 } default { -1 } }
$os = [Environment]::OSVersion.VersionString
$cpu = try { (Get-CimInstance Win32_Processor -ErrorAction Stop | Select-Object -First 1).Name } catch { '?' }
Say "run-mesa-tests.ps1 $ts"
Say "  host $([Environment]::MachineName), $os, $arch, cpu '$cpu'"
Say "  dir  $Dir"
Say "  list $List ($($doc['source']), generated $($doc['generated'])): $($tests.Count) of $(@($doc['tests']).Count) tests selected, filter '$Filter'"
Say "  log  $Log"
Say ''

# ---- 包完整性（本脚本目录里有 SHA256SUMS 时）----
$sumsPath = Join-Path $PSScriptRoot 'SHA256SUMS'
if (-not $NoVerify -and (Test-Path -LiteralPath $sumsPath)) {
  $bad = 0; $n = 0
  foreach ($line in Get-Content -LiteralPath $sumsPath) {
    if (-not $line.Trim()) { continue }
    $h, $rel = $line.Trim() -split '\s+', 2
    $f = Join-Path $PSScriptRoot $rel.TrimStart('*')
    $n++
    if (-not (Test-Path -LiteralPath $f)) { Say "  MISSING  $rel"; $bad++ }
    elseif ((Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash -ne $h) { Say "  MISMATCH $rel"; $bad++ }
  }
  if ($bad) { Say "package check: $bad of $n files missing or corrupt (copy the package again, or -NoVerify)"; Say 'RESULT: FAIL'; exit 2 }
  Say "  package: $n files match SHA256SUMS"
  Say ''
}

# ---- 逐个运行 ----
$results = [System.Collections.Generic.List[object]]::new()
$i = 0
foreach ($t in $tests) {
  $i++
  $name = [string]$t['name']
  $exe = Join-Path $Dir ([string]$t['exe'])
  $exe = [IO.Path]::GetFullPath($exe)
  $timeoutS = [double]$t['timeout'] * $TimeoutScale
  if ($timeoutS -le 0) { $timeoutS = 30 * $TimeoutScale }
  $r = [ordered]@{ index = $i; name = $name; exe = [string]$t['exe']; status = ''; exit = $null; exit_text = ''; seconds = 0.0; gtest = ''; log = '' }
  $logFile = Join-Path $Log ('{0:D2}-{1}.log' -f $i, ($name -replace '[^A-Za-z0-9_.-]', '_'))
  if (-not (Test-Path -LiteralPath $exe)) {
    $r.status = 'MISSING'
  } elseif ($hostMachine -ne -1 -and (Get-PeMachine $exe) -ne $hostMachine) {
    $r.status = 'WRONGARCH'
    $r.exit_text = ('PE machine 0x{0:X4}, host 0x{1:X4}' -f (Get-PeMachine $exe), $hostMachine)
  } else {
    $envMap = @{}
    foreach ($k in $t['env'].Keys) { $envMap[$k] = ([string]$t['env'][$k]).Replace('@EXE@', $exe) }
    $argList = @($t['args'] | ForEach-Object { [string]$_ })
    $res = Invoke-Captured -File $exe -Arguments $argList -Env $envMap -WorkDir $Dir -TimeoutMs ([int]($timeoutS * 1000))
    $r.seconds = [math]::Round($res.Ms / 1000, 3)
    $r.exit = $res.ExitCode
    $r.exit_text = Format-Exit $res.ExitCode
    if ($res.TimedOut) { $r.status = 'TIMEOUT' }
    elseif ($res.ExitCode -eq 0) { $r.status = 'PASS' }
    elseif ($res.ExitCode -lt 0) { $r.status = 'CRASH' }   # NTSTATUS（0xC0000000 起）在 Int32 里是负数
    else { $r.status = 'FAIL' }
    $all = $res.Out + "`n" + $res.Err
    $gp = [regex]::Match($all, '\[  PASSED  \] (\d+) tests?')
    $gf = [regex]::Match($all, '\[  FAILED  \] (\d+) tests?')
    if ($gp.Success -or $gf.Success) { $r.gtest = "passed $(if ($gp.Success) { $gp.Groups[1].Value } else { 0 }), failed $(if ($gf.Success) { $gf.Groups[1].Value } else { 0 })" }
    $hdr = @("# $name", "# exe     $exe", "# args    $($argList -join ' ')", "# env     $(($envMap.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ' ')",
      "# workdir $Dir", "# timeout $timeoutS s", "# result  $($r.status) exit $($r.exit_text) in $($r.seconds) s", '', '## stdout', $res.Out, '', '## stderr', $res.Err)
    [IO.File]::WriteAllText($logFile, ($hdr -join "`n"), $Utf8)
    $r.log = Split-Path $logFile -Leaf
  }
  $results.Add([pscustomobject]$r)
  Say ('{0,-9} {1,2}/{2} {3,-26} exit {4,-10} {5,8:F3} s  {6}' -f $r.status, $i, $tests.Count, $name, $r.exit_text, $r.seconds, $r.gtest)
}

# ---- 汇总 ----
$passed = @($results | Where-Object status -eq 'PASS').Count
$failed = $results.Count - $passed
Say ''
Say "=== summary: passed $passed, failed $failed (of $($results.Count))"
foreach ($r in $results | Where-Object status -ne 'PASS') {
  Say ("  {0,-9} {1} ({2}) exit {3}  log {4}" -f $r.status, $r.name, $r.exe, $r.exit_text, $r.log)
}
$json = [ordered]@{
  script = 'run-mesa-tests.ps1'; time = $ts; host = [Environment]::MachineName; os = $os; arch = $arch; cpu = $cpu
  dir = $Dir; list = $List; filter = $Filter; timeout_scale = $TimeoutScale
  passed = $passed; failed = $failed; total = $results.Count; results = $results
}
[IO.File]::WriteAllText((Join-Path $Log 'summary.json'), ($json | ConvertTo-Json -Depth 5), $Utf8)
Say "  details: $Log (summary.txt, summary.json, NN-<name>.log)"
Say $(if ($failed -eq 0) { 'RESULT: PASS' } else { 'RESULT: FAIL' })
exit $(if ($failed -eq 0) { 0 } else { 1 })
