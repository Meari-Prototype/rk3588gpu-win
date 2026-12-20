# run-tests.ps1：tools\cts\ 下三个脚本的自测入口。
# 喂真实输入：qpa 样例按 CTS 的 qpTestLog 格式写；抽样用 30 条假清单核对，并对真实的 vk-default 统计总数；
# 比对直接读 mesa 源码树的 4 个清单，配几条假结果核对三类输出。
# 零结果批次、停止行、续跑编号、Update-Job 的两条超时分支与中文错误文本用假进程核对。
# 崩溃后重排按板上原样回放：冒烟一轮用板上的 qpa、stdout 与批次清单；1/3 整轮用板上的 stdout，
# 批次清单从真实 vk-default 按同样的抽样与切批还原。整条流程另用 fake-deqp.ps1 冒充 deqp-vk.exe 跑一遍。
# 崩在第一批的批次与真正零结果的批次用板上 94-vk-stop-batches 的 .out 分出；results.csv 被别的进程
# 以只读共享占住时用后台作业占住几秒、放开后核对重试写入；进度日志核对其内容与续跑时的追加。
# OpenCL 的运行脚本由 test-opencl.ps1 核对：结果解析用电脑上跑 x64 CTS 的原始输出，
# 五种结果用 fake-opencl-test.ps1 冒充测试程序，平台选择用 fake-clprobe.ps1 冒充 clprobe。
# GL 部分：组与模块的纯函数按 AST 取；计划表的每一行用 tools-dl\vk-gl-cts\src 里的真实清单与组表算；
# -Include 与 -ExtraArgs 用 fake-deqp.ps1 冒充 glcts 核对；比对五段与退出码走 compare-baseline.ps1 的真实入口。
# 用法：pwsh -NoProfile -File tools\cts\test\run-tests.ps1 [-Keep]
# 末行打印 ALL PASSED；有失败时退出码 1。
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-CONF-CTS、TST-CONF-GLCTS、CMP-CTS
[CmdletBinding(PositionalBinding = $false)]
param(
  # 保留临时目录，便于查看生成的清单与结果
  [switch]$Keep
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
$here = $PSScriptRoot
$cts = Split-Path -Path $here -Parent
$repo = [IO.Path]::GetFullPath((Join-Path $cts '..\..'))
$runScript = Join-Path $cts 'run-deqp-vk.ps1'
$compareScript = Join-Path $cts 'compare-baseline.ps1'
$pwsh = Join-Path $PSHOME 'pwsh.exe'
$mesaCiDir = Join-Path $repo 'mesa\src\mesa-26.0.8\src\panfrost\ci'
# 2026-10-26 开发板第一次整轮跑的证据：冒烟一轮（含 qpa）与 -Fraction 3 一轮（stdout 与 results.csv）。
# 放在入库的 test\data\board\ 下（logs\ 不入库），新检出的工作树里也有。只留自测读的文件：
# 冒烟一轮的批次清单、qpa、stdout 与 results.csv；1/3 一轮的 results.csv 与出过崩溃的 6 批 stdout。
$boardDir = Join-Path $repo 'test\data\board\20261026-cts'
$fakeDeqp = Join-Path $here 'fake-deqp.ps1'
$vkDefault = Join-Path ([IO.Path]::GetFullPath((Split-Path -Path $repo -Parent))) `
  'tools-dl\vk-gl-cts\src\external\vulkancts\mustpass\main\vk-default.txt'

. $runScript
. $compareScript

$script:pass = 0
$script:fail = 0
$script:failures = [Collections.Generic.List[string]]::new()
function Check([string]$Name, [bool]$Ok, [string]$Detail = '') {
  if ($Ok) {
    $script:pass++
    [Console]::WriteLine(("PASS {0} {1}" -f $script:pass, $Name))
  } else {
    $script:fail++
    $msg = if ($Detail) { "$Name ($Detail)" } else { $Name }
    $script:failures.Add($msg)
    [Console]::WriteLine(("FAIL {0} {1}" -f $script:fail, $msg))
  }
}

$tmp = Join-Path ([IO.Path]::GetTempPath()) ('s13-45-test-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
# 上一轮被中途打断时会留下同名目录，results.csv 里有旧结果，续跑逻辑会把它当成已完成。
if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
New-Item -ItemType Directory -Force $tmp | Out-Null
$empty = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)

# ---- 0. 错误文本：非 ASCII 换成 '?'，ASCII 正文留着 ----
# 中文系统镜像上加载器报错、路径里有中文都会命中这里；整条替换会把文件路径丢掉。
function New-TestError([string]$Message) {
  return [Management.Automation.ErrorRecord]::new([Exception]::new($Message), 'test', 'NotSpecified', $null)
}
$e = Get-RunErrorText (New-TestError '源码目录 C:\cts\x.txt 打不开')
Check 'error text: keeps ascii path' ($e -match [regex]::Escape('C:\cts\x.txt')) "got '$e'"
Check 'error text: non-ascii to ?' (-not ($e -match '[^\x20-\x7E]') -and $e -match '\?\?') "got '$e'"
Check 'error text: not suppressed' (-not ($e -match 'suppressed')) "got '$e'"
$e = Get-CompareErrorText (New-TestError '清单目录 C:\cts\ci 不存在')
Check 'compare error text: keeps ascii path' ($e -match [regex]::Escape('C:\cts\ci')) "got '$e'"
Check 'compare error text: non-ascii to ?' (-not ($e -match '[^\x20-\x7E]') -and $e -match '\?\?') "got '$e'"

# ---- 1. qpa 解析：六种情形 ----
$rows = Read-QpaResults (Join-Path $here 'batch-six.qpa')
Check 'qpa: six cases' ($rows.Count -eq 6) "got $($rows.Count)"
$wantStatus = @('Pass', 'Fail', 'NotSupported', 'QualityWarning', 'CompatibilityWarning', 'Crash')
for ($i = 0; $i -lt 6; $i++) {
  $case = 'dEQP-VK.fake.case{0:D2}' -f $i
  Check "qpa: case$i name" ($rows[$i].Case -ceq $case) "got $($rows[$i].Case)"
  Check "qpa: case$i status $($wantStatus[$i])" ($rows[$i].Status -ceq $wantStatus[$i]) "got $($rows[$i].Status)"
}
Check 'qpa: duration 123456us -> 0.123' ($rows[0].Seconds -ceq '0.123') "got '$($rows[0].Seconds)'"
Check 'qpa: duration 2000000us -> 2.000' ($rows[1].Seconds -ceq '2.000') "got '$($rows[1].Seconds)'"
Check 'qpa: duration 1000000us -> 1.000' ($rows[2].Seconds -ceq '1.000') "got '$($rows[2].Seconds)'"
Check 'qpa: duration 500000us -> 0.500' ($rows[3].Seconds -ceq '0.500') "got '$($rows[3].Seconds)'"
Check 'qpa: duration 600000us -> 0.600' ($rows[4].Seconds -ceq '0.600') "got '$($rows[4].Seconds)'"
Check 'qpa: no result -> Crash' ($rows[5].Status -ceq 'Crash' -and $rows[5].Seconds -eq '')
Check 'qpa: complete flag' ($rows[0].Complete -and -not $rows[5].Complete)

$terminated = Read-QpaResults (Join-Path $here 'terminate.qpa')
Check 'qpa: terminate Crash' ($terminated.Count -eq 2 -and $terminated[0].Status -ceq 'Crash')
Check 'qpa: terminate Timeout' ($terminated.Count -eq 2 -and $terminated[1].Status -ceq 'Timeout')

# ---- 2. 批次收尾：进程崩溃后重排队，超时改写为 Timeout ----
# 用一个已经退出的 pwsh 进程冒充 deqp-vk.exe，只测收尾逻辑；qpa 用上面两份样例。
function New-DoneProcess {
  $psi = [Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = $pwsh
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  [void]$psi.ArgumentList.Add('-NoProfile')
  [void]$psi.ArgumentList.Add('-Command')
  [void]$psi.ArgumentList.Add('exit 0')
  $p = [Diagnostics.Process]::new()
  $p.StartInfo = $psi
  [void]$p.Start()
  $ot = $p.StandardOutput.ReadToEndAsync()
  $et = $p.StandardError.ReadToEndAsync()
  $p.WaitForExit()
  return [pscustomobject]@{ Proc = $p; OutTask = $ot; ErrTask = $et }
}
# -Qpa 拷一份现成的 qpa，-QpaText 直接写内容，两者都不给就没有 qpa（进程没写上）。
# -OutText 是 deqp 的 stdout；不给时是空的。
function New-FakeJob {
  param([string]$Id, [string[]]$Names, [string]$Qpa = '', [string]$Work, [string]$Killed = '', [string]$TimeoutCase = '',
    [string]$QpaText = '', [string]$OutText = '')
  $logs = Join-Path $Work 'logs'
  New-Item -ItemType Directory -Force $logs | Out-Null
  $target = Join-Path $logs ($Id + '.qpa')
  if ($Qpa) { Copy-Item -LiteralPath $Qpa -Destination $target -Force }
  elseif ($QpaText) { [IO.File]::WriteAllText($target, $QpaText, $utf8) }
  $dp = New-DoneProcess
  $outTask = if ($OutText) { [Threading.Tasks.Task]::FromResult([string]$OutText) } else { $dp.OutTask }
  return [pscustomobject]@{
    Batch = [pscustomobject]@{ Id = $Id; Path = ''; Count = $Names.Count }
    Names = $Names; Proc = $dp.Proc; OutTask = $outTask; ErrTask = $dp.ErrTask
    QpaPath = $target; OutPath = (Join-Path $logs ($Id + '.out')); ErrPath = (Join-Path $logs ($Id + '.err'))
    QpaPos = [long]0; LineBuf = ''; CurrentCase = $null; CaseStart = $null
    LastWriteAt = Get-Date; LastWriteUtc = [DateTime]::MinValue
    StartAt = Get-Date; SawCase = $false
    Killed = $Killed; TimeoutCase = $TimeoutCase
  }
}

# 真在跑的假进程，用来核对 Update-Job 的两条超时分支：一直不写 qpa，与写了开头一条用例后不再写入。
function New-LiveJob([string]$Id, [string]$Work, [string]$QpaText = '') {
  $psi = [Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = $pwsh
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  foreach ($a in @('-NoProfile', '-Command', 'Start-Sleep -Seconds 60')) { [void]$psi.ArgumentList.Add($a) }
  $p = [Diagnostics.Process]::new()
  $p.StartInfo = $psi
  [void]$p.Start()
  $ot = $p.StandardOutput.ReadToEndAsync()
  $et = $p.StandardError.ReadToEndAsync()
  $logs = Join-Path $Work 'logs'
  New-Item -ItemType Directory -Force $logs | Out-Null
  $target = Join-Path $logs ($Id + '.qpa')
  if ($QpaText) { [IO.File]::WriteAllText($target, $QpaText, $utf8) }
  return [pscustomobject]@{
    Batch = [pscustomobject]@{ Id = $Id; Path = ''; Count = 1 }
    Names = @(); Proc = $p; OutTask = $ot; ErrTask = $et
    QpaPath = $target; OutPath = (Join-Path $logs ($Id + '.out')); ErrPath = (Join-Path $logs ($Id + '.err'))
    QpaPos = [long]0; LineBuf = ''; CurrentCase = $null; CaseStart = $null
    LastWriteAt = Get-Date; LastWriteUtc = [DateTime]::MinValue
    StartAt = Get-Date; SawCase = $false
    Killed = ''; TimeoutCase = $null
  }
}

# 按 CTS 格式拼 qpa 与 stdout：-Pass 的用例跑完，-Open 只开了头（进程死在里面），-Complete 表示整份清单走完。
function New-QpaText([string[]]$Pass = @(), [string]$Open = '', [switch]$Complete) {
  $sb = [Text.StringBuilder]::new()
  [void]$sb.Append("#sessionInfo releaseName test`n`n#beginSession`n")
  foreach ($n in $Pass) {
    [void]$sb.Append("`n#beginTestCaseResult $n`n<TestCaseResult CasePath=`"$n`">`n <Result StatusCode=`"Pass`">Pass</Result>`n</TestCaseResult>`n`n#endTestCaseResult`n")
  }
  if ($Open) { [void]$sb.Append("`n#beginTestCaseResult $Open`n<TestCaseResult CasePath=`"$Open`">`n") }
  if ($Complete) { [void]$sb.Append("`n#endSession`n") }
  return $sb.ToString()
}
function New-OutText([string[]]$Pass = @(), [string]$Open = '', [switch]$Complete) {
  $sb = [Text.StringBuilder]::new()
  [void]$sb.Append("Writing test log into C:\cts\x.qpa`r`n")
  foreach ($n in $Pass) { [void]$sb.Append("`r`nTest case '$n'..`r`n  Pass (Pass)`r`n") }
  if ($Open) { [void]$sb.Append("`r`nTest case '$Open'..`r`n") }
  if ($Complete) { [void]$sb.Append("`r`nDONE!`r`n`r`nTest run totals:`r`n  Passed:        $($Pass.Count)/$($Pass.Count) (100.0%)`r`n") }
  return $sb.ToString()
}

# 板上 1/3 一轮没有取回 qpa，只有 stdout。按 stdout 还原 qpa：有结果行的写完整一条，最后没有结果行的只写开头，
# 与进程死在那条里时 deqp 留下的 qpa 一样。
function ConvertTo-QpaFromOut([string]$OutText) {
  $sb = [Text.StringBuilder]::new()
  [void]$sb.Append("#sessionInfo releaseName board-replay`n`n#beginSession`n")
  $case = $null
  foreach ($raw in ($OutText -split "`r?`n")) {
    if ($raw -match "^Test case '(.+)'\.\.$") {
      if ($case) { throw "two case lines in a row: $case" }
      $case = $Matches[1]
      [void]$sb.Append("`n#beginTestCaseResult $case`n<TestCaseResult CasePath=`"$case`">`n")
    } elseif ($case -and $raw -match '^  ([A-Za-z]+) \(') {
      [void]$sb.Append(" <Result StatusCode=`"$($Matches[1])`">x</Result>`n</TestCaseResult>`n`n#endTestCaseResult`n")
      $case = $null
    }
  }
  return $sb.ToString()
}

# 假 deqp 的 .cmd 外壳。run-deqp-vk.ps1 只能启动 exe 或 cmd；命令行经环境变量转给 fake-deqp.ps1，
# 被冒充的程序名也经环境变量给过去（glcts 的数据目录与 deqp-vk 不同）。
$fakePkg = Join-Path $tmp 'fake-pkg'
New-Item -ItemType Directory -Force (Join-Path $fakePkg 'vulkan') | Out-Null
$fakeExe = Join-Path $fakePkg 'deqp-vk.cmd'
[IO.File]::WriteAllText($fakeExe, ("@set `"FAKE_DEQP_EXE=deqp-vk.exe`"`r`n@set `"FAKE_DEQP_ARGS=%*`"`r`n@`"{0}`" -NoProfile -File `"{1}`"`r`n@exit /b %ERRORLEVEL%`r`n" -f $pwsh, $fakeDeqp), $utf8)

$liveWork = Join-Path $tmp 'update-job'
New-Item -ItemType Directory -Force $liveWork | Out-Null

# 启动后一直没写 qpa：把最后写入时间往前拨 5 s（等真实 300 s 没有意义），超时记 Startup。
$live1 = New-LiveJob -Id 'u0001' -Work $liveWork
$live1.LastWriteAt = (Get-Date).AddSeconds(-5)
Update-Job $live1 1
Check 'update-job: startup timeout kills' ($live1.Killed -ceq 'Startup' -and $live1.Proc.HasExited) "killed='$($live1.Killed)'"

# 开始了一条用例，之后不再写入：超时记 Timeout，用例名从日志里取。
$live2 = New-LiveJob -Id 'u0002' -Work $liveWork -QpaText ("#beginTestCaseResult dEQP-VK.fake.case00`n")
Update-Job $live2 1
Check 'update-job: sees running case' ($live2.CurrentCase -ceq 'dEQP-VK.fake.case00' -and -not $live2.Killed) "got '$($live2.CurrentCase)'"
$live2.CaseStart = (Get-Date).AddSeconds(-5)
Update-Job $live2 1
Check 'update-job: case timeout kills' ($live2.Killed -ceq 'Timeout' -and $live2.TimeoutCase -ceq 'dEQP-VK.fake.case00' -and $live2.Proc.HasExited) "killed='$($live2.Killed)' case='$($live2.TimeoutCase)'"

# ---- 2c. 零结果批次：程序立即退出、不写 qpa。旧版在这里抛错，整轮停在第一批 ----
# 用 pwsh 冒充 deqp-vk.exe：它不认 --deqp-* 参数，立刻带中文 stderr 退出，正好走这条分支。
$zeroPkg = Join-Path $tmp 'zero-pkg'
New-Item -ItemType Directory -Force (Join-Path $zeroPkg 'vulkan') | Out-Null
$zeroWork = Join-Path $tmp 'zero-work'
$o = & $pwsh -NoProfile -File $runScript -PkgDir $zeroPkg -Exe $pwsh `
  -Caselist (Join-Path $here 'caselist-30.txt') -BatchSize 5 -Jobs 1 -TestTimeoutSec 0 -WorkDir $zeroWork 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'zero result: exit 1' ($code -eq 1) "got $code"
$zeroRows = @([IO.File]::ReadAllLines((Join-Path $zeroWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })
# 一条都没开始的用例不写 results.csv：旧版每个零结果批次替第一条记 Crash，续跑就再也不跑它。
Check 'zero result: no rows written' ($zeroRows.Count -eq 0) "rows=$($zeroRows.Count)"
Check 'zero result: no case claimed as Crash' (-not ($text -match 'recorded as Crash')) "got '$text'"
Check 'zero result: requeued batch ran' (Test-Path -LiteralPath (Join-Path $zeroWork 'logs\b0007.err'))
Check 'zero result: nothing started after stop' (-not (Test-Path -LiteralPath (Join-Path $zeroWork 'logs\b0009.qpa')))
Check 'zero result: line has batch, exit, stderr' ($text -match 'empty b0001: exit \d+, no case results, 5 queued again, streak 1/3; stderr: ') "got '$text'"
Check 'zero result: stops with FAIL line' ($text -match 'RUN-DEQP-VK: FAIL \(no case results from 3 batches')
Check 'zero result: output is ascii' (-not ($text -match '[^\x00-\x7E]'))
# 停下那一批不排队：这一行不能再说 queued again，剩余条数留到续跑。
Check 'zero result: stop line says left for next run' `
  ($text -match 'empty b0008: exit \d+, no case results, 5 left for next run \(stopping\), streak 3/3') `
  "got '$text'"

# ---- 2d. 空批次的 stderr 带中文：把工作目录放在中文名下，换成 '?' 才算验到 ----
# 假进程（pwsh）的报错里带 caselist 路径，路径含中文，所以不依赖系统语言也是中文。
$zhWork = Join-Path $tmp '零结果工作'
$o = & $pwsh -NoProfile -File $runScript -PkgDir $zeroPkg -Exe $pwsh `
  -Caselist (Join-Path $here 'caselist-30.txt') -BatchSize 5 -Jobs 1 -TestTimeoutSec 0 -WorkDir $zhWork 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'zero result: stderr chinese becomes ?' ($code -eq 1 -and $text -match 'empty b0001: .*stderr: .*\?') "exit=$code"
$zhErr = [IO.File]::ReadAllText((Join-Path $zhWork 'logs\b0001.err'), $utf8)
Check 'zero result: .err keeps chinese' ($zhErr -match '零结果工作') "got '$zhErr'"

# ---- 2e. 续跑：批次号接着 logs\ 下最大的 qpa/out/err 编，不覆盖上一次的 .err ----
$o = & $pwsh -NoProfile -File $runScript -PkgDir $zeroPkg -Exe $pwsh `
  -Caselist (Join-Path $here 'caselist-30.txt') -BatchSize 5 -Jobs 1 -TestTimeoutSec 0 -WorkDir $zeroWork 2>&1
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'resume: batch numbers continue from logs' `
  ($text -match 'start b0009: ' -and -not ($text -match 'start b000[1-8]: ')) "got '$text'"
Check 'resume: earlier logs kept' `
  ((Test-Path -LiteralPath (Join-Path $zeroWork 'logs\b0001.err')) -and (Test-Path -LiteralPath (Join-Path $zeroWork 'logs\b0007.err')) -and (Test-Path -LiteralPath (Join-Path $zeroWork 'logs\b0008.err')))

# 停下那一刻还有批次在跑：先收尾落盘，不被 finally 杀掉。两个作业同时起来才走得到这条。
$drainWork = Join-Path $tmp 'zero-drain'
$o = & $pwsh -NoProfile -File $runScript -PkgDir $zeroPkg -Exe $pwsh `
  -Caselist (Join-Path $here 'caselist-30.txt') -BatchSize 5 -Jobs 2 -TestTimeoutSec 0 -WorkDir $drainWork 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
$drainRows = @([IO.File]::ReadAllLines((Join-Path $drainWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })
Check 'zero result: drains running batch before stop' `
  ($code -eq 1 -and $drainRows.Count -eq 0 -and $text -match 'drained b\d{4}: 0 results, 5 left for next run, exit') "exit=$code rows=$($drainRows.Count) text='$text'"

$crashWork = Join-Path $tmp 'batch-crash'
New-Item -ItemType Directory -Force $crashWork | Out-Null
$crashNames = @(0..7 | ForEach-Object { 'dEQP-VK.fake.case{0:D2}' -f $_ })
$crashJob = New-FakeJob -Id 'b9001' -Names $crashNames -Qpa (Join-Path $here 'batch-six.qpa') -Work $crashWork
$completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$attempts = @{}
$res = Complete-Batch -Job $crashJob -WorkDir $crashWork -Completed $completed -Attempts $attempts
Check 'batch crash: 6 results' ($res.Rows.Count -eq 6) "got $($res.Rows.Count)"
Check 'batch crash: last case Crash' (@($res.Rows | Where-Object { $_.Case -ceq 'dEQP-VK.fake.case05' -and $_.Status -ceq 'Crash' }).Count -eq 1)
Check 'batch crash: 2 cases queued again' ($res.Requeue.Count -eq 2) "requeue=$($res.Requeue.Count)"
Check 'batch crash: results.csv has 6 rows' ((@([IO.File]::ReadAllLines((Join-Path $crashWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })).Count -eq 6)
Check 'batch crash: unrun cases not completed' (-not $completed.Contains('dEQP-VK.fake.case06') -and -not $completed.Contains('dEQP-VK.fake.case07'))

# 同一批再收两次：已完成的 6 条不重复写。没开始的两条每次都只是排在崩溃那条后面，第三次也照样重排，不记 Crash。
# 旧版在这里给它们累计尝试，第三次整批记 Crash，板上 b0097 的 9992 条就是这样来的。
$crashJob2 = New-FakeJob -Id 'b9001b' -Names $crashNames -Qpa (Join-Path $here 'batch-six.qpa') -Work $crashWork
$res = Complete-Batch -Job $crashJob2 -WorkDir $crashWork -Completed $completed -Attempts $attempts
Check 'batch crash: rerun writes no duplicate rows' ($res.Rows.Count -eq 0 -and $res.Requeue.Count -eq 2) "rows=$($res.Rows.Count) requeue=$($res.Requeue.Count)"
Check 'batch crash: results.csv still 6 rows' ((@([IO.File]::ReadAllLines((Join-Path $crashWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })).Count -eq 6)
$crashJob3 = New-FakeJob -Id 'b9001c' -Names $crashNames -Qpa (Join-Path $here 'batch-six.qpa') -Work $crashWork
$res = Complete-Batch -Job $crashJob3 -WorkDir $crashWork -Completed $completed -Attempts $attempts
Check 'batch crash: 3rd crash still requeues' ($res.Rows.Count -eq 0 -and $res.Requeue.Count -eq 2 -and -not $completed.Contains('dEQP-VK.fake.case06') -and -not $completed.Contains('dEQP-VK.fake.case07')) "rows=$($res.Rows.Count) requeue=$($res.Requeue.Count)"
Check 'batch crash: results.csv still 6 rows after 3rd' ((@([IO.File]::ReadAllLines((Join-Path $crashWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })).Count -eq 6)

# qpa 一条结果都没写上、stdout 显示开了头：这一批只有这条用例的开始，分不清是它自己崩的、
# 还是整批被前一批留下的设备丢失带下去，第一次只算它的一次尝试，其余重排；同一条 3 次都这样才记 Crash。
$outOnlyWork = Join-Path $tmp 'batch-out-only'
$outOnlyNames = @(0..3 | ForEach-Object { 'dEQP-VK.fake.case{0:D2}' -f $_ })
$completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$attempts = @{}
$outOnlyRes = @()
foreach ($k in 1..3) {
  $j = New-FakeJob -Id ('b900{0}' -f (3 + $k)) -Names $outOnlyNames -Work $outOnlyWork -OutText (New-OutText -Open 'dEQP-VK.fake.case02')
  $outOnlyRes += Complete-Batch -Job $j -WorkDir $outOnlyWork -Completed $completed -Attempts $attempts
}
Check 'out only: 1st time is one attempt, no row' `
  ($outOnlyRes[0].Rows.Count -eq 0 -and $outOnlyRes[0].AttemptCase -ceq 'dEQP-VK.fake.case02' -and $outOnlyRes[0].AttemptNo -eq 1 -and $outOnlyRes[0].Requeue.Count -eq 4) `
  "rows=$($outOnlyRes[0].Rows.Count) attempt=$($outOnlyRes[0].AttemptCase)/$($outOnlyRes[0].AttemptNo) requeue=$($outOnlyRes[0].Requeue.Count)"
Check 'out only: not a zero-result batch' (-not $outOnlyRes[0].Empty)
Check 'out only: 2nd time still requeues' ($outOnlyRes[1].Rows.Count -eq 0 -and $outOnlyRes[1].AttemptNo -eq 2 -and $outOnlyRes[1].Requeue.Count -eq 4) `
  "rows=$($outOnlyRes[1].Rows.Count) attempt=$($outOnlyRes[1].AttemptNo)"
Check 'out only: 3rd time records only it as Crash' `
  ($outOnlyRes[2].Rows.Count -eq 1 -and $outOnlyRes[2].Rows[0].Case -ceq 'dEQP-VK.fake.case02' -and $outOnlyRes[2].Rows[0].Status -ceq 'Crash' -and $outOnlyRes[2].Requeue.Count -eq 3) `
  "rows=$(@($outOnlyRes[2].Rows | ForEach-Object { $_.Case + ':' + $_.Status }) -join ',') requeue=$($outOnlyRes[2].Requeue.Count)"
# qpa 里已经有别的结果时，stdout 最后开头的那一条就是死在里面的那条，直接记 Crash。
$outMidWork = Join-Path $tmp 'batch-out-mid'
$completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$attempts = @{}
$outMidJob = New-FakeJob -Id 'b9007' -Names $outOnlyNames -Work $outMidWork -QpaText (New-QpaText -Pass @('dEQP-VK.fake.case00')) `
  -OutText (New-OutText -Pass @('dEQP-VK.fake.case00') -Open 'dEQP-VK.fake.case02')
$res = Complete-Batch -Job $outMidJob -WorkDir $outMidWork -Completed $completed -Attempts $attempts
Check 'out mid: started case Crash at once' `
  ($res.Rows.Count -eq 2 -and @($res.Rows | Where-Object { $_.Case -ceq 'dEQP-VK.fake.case02' -and $_.Status -ceq 'Crash' }).Count -eq 1 -and -not $res.AttemptCase) `
  "rows=$(@($res.Rows | ForEach-Object { $_.Case + ':' + $_.Status }) -join ',')"
# 最后一条已经打了结果行，就不是死在它里面。
Check 'out only: finished last case not taken' ((Get-OutOpenCase (New-OutText -Pass @('dEQP-VK.fake.case00'))) -eq '')

# ---- 2g-2. 开发板停下前那几批的 stdout 原样回放 ----
# 1/3 一轮停下前的 b0419、b0421、b0423、b0426 的原文放在本目录 board-b0419.out 等。
# 前三批的 .out 只有一行用例开头（assert 在着色器编译期），qpa 一条结果都没写上；b0426 的 .out 是空文件，
# 进程连用例开头都没打。前者算这条用例的一次尝试、不算零结果；后者才算零结果。
$boardCases = @{
  b0419 = 'dEQP-VK.spirv_assembly.instruction.graphics.16bit_storage.input_output_int_16_to_16.scalar_sint9_vert'
  b0421 = 'dEQP-VK.spirv_assembly.instruction.graphics.16bit_storage.input_output_int_16_to_16.scalar_sint9_geom'
  b0423 = 'dEQP-VK.spirv_assembly.instruction.graphics.16bit_storage.input_output_int_16_to_16.scalar_sint10_tessc'
}
foreach ($id in 'b0419', 'b0421', 'b0423') {
  $outText = [IO.File]::ReadAllText((Join-Path $here "board-$id.out"), $utf8)
  $opened = Get-OutOpenCase $outText
  Check "board ${id}: stdout opens one case" ($opened -ceq $boardCases[$id]) "got '$opened'"
  $bNames = @($opened) + @(1..2 | ForEach-Object { "dEQP-VK.fake.$id.fill" + $_ })
  $bWork = Join-Path $tmp "board-$id"
  $completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  $attempts = @{}
  $j = New-FakeJob -Id $id -Names $bNames -Work $bWork -OutText $outText
  $r = Complete-Batch -Job $j -WorkDir $bWork -Completed $completed -Attempts $attempts
  Check "board ${id}: one attempt, no row" ($r.Rows.Count -eq 0 -and $r.AttemptCase -ceq $opened -and $r.AttemptNo -eq 1 -and $r.Requeue.Count -eq 3) `
    "rows=$($r.Rows.Count) attempt=$($r.AttemptCase)/$($r.AttemptNo) requeue=$($r.Requeue.Count)"
  Check "board ${id}: not a zero-result batch" (-not $r.Empty)
}
# b0426 的 .out 是 0 字节：这样的批次仍按连续零结果计，3 批就停。
$emptyOut = [IO.File]::ReadAllText((Join-Path $here 'board-b0426.out'), $utf8)
Check 'board b0426: stdout is empty' ($emptyOut -eq '')
$emptyWork = Join-Path $tmp 'board-b0426'
$completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$attempts = @{}
$j = New-FakeJob -Id 'b0426' -Names @('dEQP-VK.fake.b0426.fill1', 'dEQP-VK.fake.b0426.fill2', 'dEQP-VK.fake.b0426.fill3') -Work $emptyWork -OutText $emptyOut
$r = Complete-Batch -Job $j -WorkDir $emptyWork -Completed $completed -Attempts $attempts
Check 'board b0426: zero-result batch' ($r.Empty -and $r.Rows.Count -eq 0 -and $r.Requeue.Count -eq 3 -and -not $r.AttemptCase) `
  "empty=$($r.Empty) rows=$($r.Rows.Count) requeue=$($r.Requeue.Count)"

# deqp 跑了同批别的用例、报整份清单走完，唯独没有 case09：只这一条记尝试，第 3 次只把它自己记 Crash。
$skipWork = Join-Path $tmp 'batch-skip'
$completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$attempts = @{}
$script:NoStartFirst = ''
$skipRuns = @(
  @{ Id = 'b9011'; Names = @('dEQP-VK.fake.case00', 'dEQP-VK.fake.case09'); Ran = 'dEQP-VK.fake.case00' },
  @{ Id = 'b9012'; Names = @('dEQP-VK.fake.case01', 'dEQP-VK.fake.case09'); Ran = 'dEQP-VK.fake.case01' },
  @{ Id = 'b9013'; Names = @('dEQP-VK.fake.case02', 'dEQP-VK.fake.case09'); Ran = 'dEQP-VK.fake.case02' }
)
$skipRes = @()
foreach ($sr in $skipRuns) {
  $j = New-FakeJob -Id $sr.Id -Names $sr.Names -Work $skipWork -QpaText (New-QpaText -Pass @($sr.Ran) -Complete) -OutText (New-OutText -Pass @($sr.Ran) -Complete)
  $skipRes += Complete-Batch -Job $j -WorkDir $skipWork -Completed $completed -Attempts $attempts
}
Check 'skip: 1st and 2nd complete runs requeue it' ($skipRes[0].Requeue.Count -eq 1 -and $skipRes[1].Requeue.Count -eq 1 -and $skipRes[0].RunComplete) "r0=$($skipRes[0].Requeue.Count) r1=$($skipRes[1].Requeue.Count)"
Check 'skip: 3rd complete run records only it' ($skipRes[2].Requeue.Count -eq 0 -and @($skipRes[2].Rows | Where-Object { $_.Status -ceq 'Crash' }).Count -eq 1 -and $completed.Contains('dEQP-VK.fake.case09')) "rows=$(@($skipRes[2].Rows | ForEach-Object { $_.Case + ':' + $_.Status }) -join ',')"
Check 'skip: warn names the case' ($script:NoStartFirst -ceq 'dEQP-VK.fake.case09') "got '$($script:NoStartFirst)'"
# 整批一条都没跑的走完不算尝试：交给主循环的连续零结果判断，免得 3 轮后整批记 Crash。
$attempts = @{}
$completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
foreach ($k in 1..3) {
  $j = New-FakeJob -Id ('b902{0}' -f $k) -Names @('dEQP-VK.fake.case10', 'dEQP-VK.fake.case11') -Work $skipWork -QpaText (New-QpaText -Complete) -OutText (New-OutText -Complete)
  $res = Complete-Batch -Job $j -WorkDir $skipWork -Completed $completed -Attempts $attempts
}
Check 'skip: nothing ran -> empty, no attempts' ($res.Empty -and $res.Requeue.Count -eq 2 -and $res.Rows.Count -eq 0 -and $attempts.Count -eq 0) "empty=$($res.Empty) rows=$($res.Rows.Count) attempts=$($attempts.Count)"
# 被杀或中止的批次没有 "Test run totals:"，或带 "Test run was ABORTED!"，都不算走完。
Check 'run complete: totals line' (Test-RunComplete (New-OutText -Complete))
Check 'run complete: aborted is not' (-not (Test-RunComplete ((New-OutText -Complete) + "Test run was ABORTED!`r`n")))
Check 'run complete: crash is not' (-not (Test-RunComplete (New-OutText -Open 'dEQP-VK.fake.case00')))

# ---- 2f. 开发板冒烟一轮原样回放：qpa、stdout、批次清单都取自开发板 ----
# 输入取自 test/data/board/20261026-cts/run-smoke/；期望值取自板上控制台的 done 行，写在各条检查前面。
# 没开始的未运行用例不记 Crash。
$smokeDir = Join-Path $boardDir 'run-smoke'
if (Test-Path -LiteralPath (Join-Path $smokeDir 'logs\b0003.qpa')) {
  $smokeWork = Join-Path $tmp 'replay-smoke'
  $completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  $attempts = @{}
  $names = [IO.File]::ReadAllLines((Join-Path $smokeDir 'caselists\b0001.txt'), $utf8)
  $smokeRes = @()
  foreach ($id in 'b0001', 'b0002', 'b0003') {
    $j = New-FakeJob -Id $id -Names $names -Work $smokeWork -Qpa (Join-Path $smokeDir "logs\$id.qpa") `
      -OutText ([IO.File]::ReadAllText((Join-Path $smokeDir "logs\$id.out"), $utf8))
    $r = Complete-Batch -Job $j -WorkDir $smokeWork -Completed $completed -Attempts $attempts
    $smokeRes += $r
    $names = @($r.Requeue)
  }
  $count = { param($r) '{0}/{1}/{2}' -f $r.Rows.Count, @($r.Rows | Where-Object { $script:HardFailure -contains $_.Status }).Count, $r.Requeue.Count }
  # 前两批与板上 "done" 行一致：3 results, 1 failed, 3 not run；1 results, 1 failed, 2 not run。
  Check 'smoke replay: b0001 3/1/3' ((& $count $smokeRes[0]) -ceq '3/1/3') "got $(& $count $smokeRes[0])"
  Check 'smoke replay: b0001 requeue = board b0002 list' ((@($smokeRes[0].Requeue) -join ',') -ceq ([IO.File]::ReadAllLines((Join-Path $smokeDir 'caselists\b0002.txt'), $utf8) -join ','))
  Check 'smoke replay: b0002 1/1/2' ((& $count $smokeRes[1]) -ceq '1/1/2') "got $(& $count $smokeRes[1])"
  # 板上旧版：2 results, 2 failed, 1 not run。
  Check 'smoke replay: b0003 1/1/1' ((& $count $smokeRes[2]) -ceq '1/1/1') "got $(& $count $smokeRes[2])"
  Check 'smoke replay: unused_resolve_attachment requeued' ((@($smokeRes[2].Requeue) -join ',') -ceq 'dEQP-VK.api.smoke.unused_resolve_attachment')
  $smokeCsv = @([IO.File]::ReadAllLines((Join-Path $smokeWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })
  Check 'smoke replay: results.csv 5 rows, 3 Crash' ($smokeCsv.Count -eq 5 -and @($smokeCsv | Where-Object { $_ -match ',Crash,' }).Count -eq 3) "rows=$($smokeCsv.Count)"
} else {
  Check 'smoke replay: board evidence exists' $false $smokeDir
}

# ---- 2g. 整条流程：假 deqp 按板上 1/3 一轮的样子崩溃 ----
# 第 6 条崩溃后重排、重排批第 1 条又崩、第三次仍是第 1 条崩（其余仍没开始）、再一批中途崩溃，最后一批跑完。
# 核对 done 行三个数自洽，results.csv 只多出真正开始过的用例。
$env:FAKE_DEQP_CRASH = 'dEQP-VK.fake.case05,dEQP-VK.fake.case06,dEQP-VK.fake.case07,dEQP-VK.fake.case12'
$env:FAKE_DEQP_SKIP = ''
$flowWork = Join-Path $tmp 'flow-crash'
$o = & $pwsh -NoProfile -File $runScript -PkgDir $fakePkg -Exe $fakeExe `
  -Caselist (Join-Path $here 'caselist-30.txt') -BatchSize 30 -Jobs 1 -TestTimeoutSec 0 -WorkDir $flowWork 2>&1
$code = $LASTEXITCODE
$env:FAKE_DEQP_CRASH = ''
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'flow: exit 0' ($code -eq 0) "got $code text='$text'"
$flowWant = @(
  'done b0001: 6 results, 1 failed, 24 not run, ',
  'requeue b0002: 24 cases',
  'done b0002: 1 results, 1 failed, 23 not run, ',
  'requeue b0003: 23 cases',
  'done b0003: 1 results, 1 failed, 22 not run, ',
  'requeue b0004: 22 cases',
  'done b0004: 5 results, 1 failed, 17 not run, ',
  'requeue b0005: 17 cases',
  'done b0005: 17 results, 0 failed, 0 not run, '
)
foreach ($w in $flowWant) { Check "flow: '$($w.TrimEnd(', '))'" ($text.Contains($w)) "text='$text'" }
Check 'flow: no case recorded without starting' (-not ($text -match 'did not start')) "text='$text'"
$flowCsv = @([IO.File]::ReadAllLines((Join-Path $flowWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })
$flowCrash = @($flowCsv | Where-Object { $_ -match ',Crash,' } | ForEach-Object { $_.Split(',')[0] })
Check 'flow: 30 rows, Crash only the 4 that started' ($flowCsv.Count -eq 30 -and ($flowCrash -join ',') -ceq 'dEQP-VK.fake.case05,dEQP-VK.fake.case06,dEQP-VK.fake.case07,dEQP-VK.fake.case12') "rows=$($flowCsv.Count) crash=$($flowCrash -join ',')"
# 每批写进 results.csv 的行都在这一批的 stdout 里开过头。
$flowStarted = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
foreach ($f in Get-ChildItem -LiteralPath (Join-Path $flowWork 'logs') -Filter 'b*.out') {
  foreach ($l in [IO.File]::ReadLines($f.FullName, $utf8)) { if ($l -match "^Test case '(.+)'\.\.$") { [void]$flowStarted.Add($Matches[1]) } }
}
Check 'flow: every row was started' (@($flowCsv | Where-Object { -not $flowStarted.Contains($_.Split(',')[0]) }).Count -eq 0)

# ---- 2h. 崩溃用例分别排在各批第一条：整轮走完，这几条各记一次 Crash ----
# FAKE_DEQP_CRASH_NOLOG 照板上 b0419 的样子：只打 stdout 的开头行，qpa 一条结果都没有。
# 每条崩 3 次才记 Crash，其间整批重排、不计零结果，其余用例仍然运行。
$env:FAKE_DEQP_CRASH = ''
$env:FAKE_DEQP_SKIP = ''
$env:FAKE_DEQP_CRASH_NOLOG = 'dEQP-VK.fake.case00,dEQP-VK.fake.case05,dEQP-VK.fake.case10,dEQP-VK.fake.case15,dEQP-VK.fake.case20,dEQP-VK.fake.case25'
$headWork = Join-Path $tmp 'flow-crash-head'
$o = & $pwsh -NoProfile -File $runScript -PkgDir $fakePkg -Exe $fakeExe `
  -Caselist (Join-Path $here 'caselist-30.txt') -BatchSize 5 -Jobs 1 -TestTimeoutSec 0 -WorkDir $headWork 2>&1
$code = $LASTEXITCODE
$env:FAKE_DEQP_CRASH_NOLOG = ''
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'crash head: exit 0' ($code -eq 0) "got $code text='$text'"
Check 'crash head: attempt lines count 1st and 2nd' `
  ($text -match 'attempt b\d{4}: exit 3, 0 results, case without result 1/3: dEQP-VK\.fake\.case00, ' -and `
    $text -match 'attempt b\d{4}: exit 3, 0 results, case without result 2/3: dEQP-VK\.fake\.case00, ') "text='$text'"
# 这样的批次不算零结果，整轮不该因为零结果停下。
Check 'crash head: no zero-result stop' (-not ($text -match 'empty b\d{4}:') -and -not ($text -match 'no case results from')) "text='$text'"
# 第 3 次只记这一条 Crash，其余 4 条仍然运行。
Check 'crash head: 3rd attempt writes one Crash' ($text -match 'done b\d{4}: 1 results, 1 failed, 4 not run, ') "text='$text'"
Check 'crash head: warn totals 6' ($text -match 'warn: cases crashed without result in 3 batches: 6 total \(first: dEQP-VK\.fake\.case00\)') "text='$text'"
$headCsv = @([IO.File]::ReadAllLines((Join-Path $headWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })
$headCrash = @($headCsv | Where-Object { $_ -match ',Crash,' } | ForEach-Object { $_.Split(',')[0] })
Check 'crash head: 30 rows' ($headCsv.Count -eq 30) "rows=$($headCsv.Count)"
Check 'crash head: 6 Crash, one each' `
  (($headCrash -join ',') -ceq 'dEQP-VK.fake.case00,dEQP-VK.fake.case05,dEQP-VK.fake.case10,dEQP-VK.fake.case15,dEQP-VK.fake.case20,dEQP-VK.fake.case25') `
  "crash=$($headCrash -join ',')"
Check 'crash head: other 24 Pass' (@($headCsv | Where-Object { $_ -match ',Pass,' }).Count -eq 24) "pass=$(@($headCsv | Where-Object { $_ -match ',Pass,' }).Count)"
# 进度日志：开头一行分隔写时刻与参数，之后是运行器自己写的每一行；续跑接着写在同一个文件后面。
$headLog = Join-Path $headWork 'run-deqp-vk.log'
Check 'crash head: progress log exists' (Test-Path -LiteralPath $headLog)
$logText = [IO.File]::ReadAllText($headLog, $utf8)
Check 'crash head: log starts with separator' `
  ($logText -match "^==== \d{4}-\d\d-\d\d \d\d:\d\d:\d\d run-deqp-vk: -PkgDir .* -Fraction 1 -FractionStart 1 -Jobs 1 -BatchSize 5 -TestTimeoutSec 0 -WorkDir ") `
  "got '$($logText.Split("`n")[0])'"
$logLines = @($logText -split "`r?`n" | Where-Object { $_ })
$consoleLines = @($text -split "`r?`n" | Where-Object { $_ })
Check 'crash head: log holds every line the script wrote' (($logLines -join "`n") -ceq ($consoleLines -join "`n")) `
  "log=$($logLines.Count) console=$($consoleLines.Count)"
$o = & $pwsh -NoProfile -File $runScript -PkgDir $fakePkg -Exe $fakeExe `
  -Caselist (Join-Path $here 'caselist-30.txt') -BatchSize 5 -Jobs 1 -TestTimeoutSec 0 -WorkDir $headWork 2>&1
$code = $LASTEXITCODE
$text2 = @($o | ForEach-Object { "$_" }) -join "`n"
$logText2 = [IO.File]::ReadAllText($headLog, $utf8)
Check 'crash head: resume appends to the same log' `
  ($code -eq 0 -and @($logText2 -split "`r?`n" | Where-Object { $_ -match '^==== ' }).Count -eq 2 -and $text2 -match 'RUN-DEQP-VK: DONE \(nothing to run\)') `
  "exit=$code text='$text2'"

# ---- 2i. 追加 results.csv 时文件被别的进程以只读共享方式占着 ----
# 板上续跑时另一个进程在读 results.csv 统计行数，旧版这时整轮退出，退出码 1。
# 这里占住 8 秒再放开：运行器应当按间隔重试，放开后写进去，不停下。
$shareWork = Join-Path $tmp 'append-share'
New-Item -ItemType Directory -Force $shareWork | Out-Null
$shareCsv = Join-Path $shareWork 'results.csv'
[IO.File]::WriteAllText($shareCsv, "case,result,seconds`r`n", $utf8)
$hold = Start-Job -ScriptBlock {
  param([string]$Path, [int]$Seconds)
  $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
  try { Start-Sleep -Seconds $Seconds } finally { $fs.Dispose() }
} -ArgumentList $shareCsv, 8
# 等后台作业真的把文件打开再启动运行器，否则测不到共享冲突。
$deadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $deadline) {
  $probe = $null
  try {
    $probe = [IO.File]::Open($shareCsv, [IO.FileMode]::Open, [IO.FileAccess]::Write, [IO.FileShare]::Read)
  } catch {
    break
  } finally {
    if ($probe) { $probe.Dispose() }
  }
  Start-Sleep -Milliseconds 200
}
$o = & $pwsh -NoProfile -File $runScript -PkgDir $fakePkg -Exe $fakeExe `
  -Caselist (Join-Path $here 'caselist-30.txt') -BatchSize 5 -Jobs 1 -TestTimeoutSec 0 -WorkDir $shareWork 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Wait-Job $hold -Timeout 120 | Out-Null
Remove-Job $hold -Force
Check 'append share: exit 0' ($code -eq 0) "got $code text='$text'"
Check 'append share: retried until released' ($text -match 'results\.csv: append retried \d+ times in \d+\.\ds, another process had it open: ') "text='$text'"
Check 'append share: run did not stop' (-not ($text -match 'RUN-DEQP-VK: FAIL')) "text='$text'"
$shareRows = @([IO.File]::ReadAllLines($shareCsv, $utf8) | Where-Object { $_ -notmatch '^case,' })
Check 'append share: 30 rows written' ($shareRows.Count -eq 30) "rows=$($shareRows.Count)"
Check 'append share: no half line' (@($shareRows | Where-Object { $_ -notmatch '^dEQP-VK\.fake\.case\d\d,(Pass|Fail|Crash|Timeout|NotSupported|DeviceLost),\d*\.?\d*$' }).Count -eq 0) `
  "bad=$(@($shareRows | Where-Object { $_ -notmatch '^dEQP-VK\.fake\.case\d\d,(Pass|Fail|Crash|Timeout|NotSupported|DeviceLost),\d*\.?\d*$' }) -join ';')"

$timeoutWork = Join-Path $tmp 'batch-timeout'
New-Item -ItemType Directory -Force $timeoutWork | Out-Null
$timeoutNames = @(0..5 | ForEach-Object { 'dEQP-VK.fake.case{0:D2}' -f $_ })
$timeoutJob = New-FakeJob -Id 'b9002' -Names $timeoutNames -Qpa (Join-Path $here 'batch-six.qpa') -Work $timeoutWork -Killed 'Timeout' -TimeoutCase 'dEQP-VK.fake.case05'
$completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$attempts = @{}
$res = Complete-Batch -Job $timeoutJob -WorkDir $timeoutWork -Completed $completed -Attempts $attempts
Check 'batch timeout: 6 results' ($res.Rows.Count -eq 6) "got $($res.Rows.Count)"
Check 'batch timeout: case05 Timeout' (@($res.Rows | Where-Object { $_.Case -ceq 'dEQP-VK.fake.case05' -and $_.Status -ceq 'Timeout' }).Count -eq 1)
Check 'batch timeout: nothing queued' ($res.Requeue.Count -eq 0) "got $($res.Requeue.Count)"

# 超时那一刻读不到日志时没有用例名；收尾时从没有结束标记的那条补上。
$timeout2Work = Join-Path $tmp 'batch-timeout2'
New-Item -ItemType Directory -Force $timeout2Work | Out-Null
$timeout2Job = New-FakeJob -Id 'b9003' -Names $timeoutNames -Qpa (Join-Path $here 'batch-six.qpa') -Work $timeout2Work -Killed 'Timeout' -TimeoutCase ''
$completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$attempts = @{}
$res = Complete-Batch -Job $timeout2Job -WorkDir $timeout2Work -Completed $completed -Attempts $attempts
Check 'batch timeout: unnamed case inferred' (@($res.Rows | Where-Object { $_.Case -ceq 'dEQP-VK.fake.case05' -and $_.Status -ceq 'Timeout' }).Count -eq 1)

# ---- 3. 抽样、切批、续跑：30 条假清单 ----
$list30 = Join-Path $here 'caselist-30-index.txt'
$all30 = Join-Path $tmp 'all30.txt'
$s = Write-SelectedCases -ListPath $list30 -Fraction 3 -Start 1 -Completed $empty -OutFile $all30
Check 'sample: index file expands to 30' ($s.GroupMode -and $s.Files -eq 1 -and $s.Total -eq 30) "group=$($s.GroupMode) files=$($s.Files) total=$($s.Total)"
Check 'sample: fraction 3 start 1 -> 10' ($s.Sampled -eq 10 -and $s.Written -eq 10) "sampled=$($s.Sampled) written=$($s.Written)"
$names = [IO.File]::ReadAllLines($all30, $utf8)
$want0 = @(0, 3, 6, 9, 12, 15, 18, 21, 24, 27 | ForEach-Object { 'dEQP-VK.fake.case{0:D2}' -f $_ })
Check 'sample: names 1st of each three' (($names -join ',') -ceq ($want0 -join ',')) "got $($names -join ',')"

$all31 = Join-Path $tmp 'all31.txt'
$s = Write-SelectedCases -ListPath $list30 -Fraction 3 -Start 2 -Completed $empty -OutFile $all31
$names = [IO.File]::ReadAllLines($all31, $utf8)
$want1 = @(1, 4, 7, 10, 13, 16, 19, 22, 25, 28 | ForEach-Object { 'dEQP-VK.fake.case{0:D2}' -f $_ })
Check 'sample: fraction 3 start 2 -> 10' ($s.Sampled -eq 10) "got $($s.Sampled)"
Check 'sample: names 2nd of each three' (($names -join ',') -ceq ($want1 -join ',')) "got $($names -join ',')"

$all33 = Join-Path $tmp 'all33.txt'
$s = Write-SelectedCases -ListPath $list30 -Fraction 3 -Start 3 -Completed $empty -OutFile $all33
$names = [IO.File]::ReadAllLines($all33, $utf8)
$want3 = @(2, 5, 8, 11, 14, 17, 20, 23, 26, 29 | ForEach-Object { 'dEQP-VK.fake.case{0:D2}' -f $_ })
Check 'sample: fraction 3 start 3 -> 10' ($s.Sampled -eq 10) "got $($s.Sampled)"
Check 'sample: names 3rd of each three' (($names -join ',') -ceq ($want3 -join ',')) "got $($names -join ',')"

$all40 = Join-Path $tmp 'all40.txt'
$s = Write-SelectedCases -ListPath $list30 -Fraction 4 -Start 1 -Completed $empty -OutFile $all40
$names = [IO.File]::ReadAllLines($all40, $utf8)
$want4 = @(0, 4, 8, 12, 16, 20, 24, 28 | ForEach-Object { 'dEQP-VK.fake.case{0:D2}' -f $_ })
Check 'sample: fraction 4 -> 8' ($s.Sampled -eq 8) "got $($s.Sampled)"
Check 'sample: names every fourth' (($names -join ',') -ceq ($want4 -join ',')) "got $($names -join ',')"

$batchDir = Join-Path $tmp 'batches'
New-Item -ItemType Directory -Force $batchDir | Out-Null
$batches = New-BatchFiles -ListFile $all30 -BatchSize 4 -Dir $batchDir -StartSeq 1
Check 'batch: 10 cases / 4 -> 3 batches' ($batches.Count -eq 3) "got $($batches.Count)"
Check 'batch: sizes 4,4,2' ((@($batches | ForEach-Object { $_.Count }) -join ',') -ceq '4,4,2') "got $(@($batches | ForEach-Object { $_.Count }) -join ',')"
$batchNames = @()
foreach ($b in $batches) { $batchNames += [IO.File]::ReadAllLines($b.Path, $utf8) }
Check 'batch: all selected cases appear once' (($batchNames -join ',') -ceq ($want0 -join ',')) "got $($batchNames -join ',')"

$resumeDir = Join-Path $tmp 'resume'
New-Item -ItemType Directory -Force $resumeDir | Out-Null
$resumeCsv = Join-Path $resumeDir 'results.csv'
[IO.File]::WriteAllText($resumeCsv, "case,result,seconds`r`ndEQP-VK.fake.case00,Pass,0.100`r`ndEQP-VK.fake.case03,Pass,0.100`r`ndEQP-VK.fake.case06,Fail,0.100`r`n", $utf8)
$done = Read-CompletedCases $resumeCsv
Check 'resume: csv has 3 cases' ($done.Count -eq 3) "got $($done.Count)"
$allResume = Join-Path $tmp 'all-resume.txt'
$s = Write-SelectedCases -ListPath $list30 -Fraction 3 -Start 1 -Completed $done -OutFile $allResume
Check 'resume: 10 sampled, 3 skipped, 7 selected' ($s.Sampled -eq 10 -and $s.Skipped -eq 3 -and $s.Written -eq 7) "sampled=$($s.Sampled) skipped=$($s.Skipped) written=$($s.Written)"
$names = [IO.File]::ReadAllLines($allResume, $utf8)
Check 'resume: completed cases absent' (-not ($names -contains 'dEQP-VK.fake.case00') -and -not ($names -contains 'dEQP-VK.fake.case03') -and -not ($names -contains 'dEQP-VK.fake.case06'))

# ---- 4. 命令行 -WhatIf：走真实入口，核对退出码与关键输出 ----
$o = & $pwsh -NoProfile -File $runScript -Caselist $list30 -Fraction 3 -WorkDir $resumeDir -WhatIf 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'whatif: exit 0' ($code -eq 0) "got $code"
Check 'whatif: cases 30' ($text -match 'cases: 30')
Check 'whatif: sampled 10' ($text -match 'sampled: 10')
Check 'whatif: resume 3 / selected 7' ($text -match 'resume: 3' -and $text -match 'selected: 7')
Check 'whatif: prints DRY-RUN' ($text -match 'DRY-RUN: nothing executed')

# ---- 5. 真实 vk-default 的抽样数 ----
$sampledF3 = Join-Path $tmp 'vk-default-f3.txt'
if (Test-Path -LiteralPath $vkDefault) {
  $s = Write-SelectedCases -ListPath $vkDefault -Fraction 3 -Start 1 -Completed $null -OutFile $sampledF3
  Check 'real: vk-default has 94 files' ($s.GroupMode -and $s.Files -eq 94) "group=$($s.GroupMode) files=$($s.Files)"
  Check 'real: 2839222 cases' ($s.Total -eq 2839222) "got $($s.Total)"
  Check 'real: fraction 3 -> 946408' ($s.Sampled -eq 946408) "got $($s.Sampled)"
} else {
  Check 'real: vk-default exists' $false $vkDefault
}

# ---- 5b. 开发板 1/3 一轮原样回放 ----
# 输入取自 test/data/board/20261026-cts/run-fraction3/logs 下的 b0009、b0010、b0096～b0099.out；
# 批次顺序与板上警告点名的用例取自那一轮的控制台输出。
# 批次清单：开头 95 批按抽样顺序每 10000 条一批，b0009 是第 80001～90000 条，b0010 是第 90001～100000 条；
# 之后的批次是重排。qpa 没取回，按 stdout 还原；b0097 故意不给 qpa：它只开了一条用例的头、一条结果都没有，
# 按现在的规则只算那条的一次尝试，不写结果行。
# 各批的期望 results/failed/not run 见下面的 $f3Steps 表。
$f3Logs = Join-Path $boardDir 'run-fraction3\logs'
if ((Test-Path -LiteralPath $sampledF3) -and (Test-Path -LiteralPath (Join-Path $f3Logs 'b0099.out'))) {
  $b9 = [Collections.Generic.List[string]]::new()
  $b10 = [Collections.Generic.List[string]]::new()
  $i = 0
  foreach ($l in [IO.File]::ReadLines($sampledF3, $utf8)) {
    if ($i -ge 100000) { break }
    if ($i -ge 80000 -and $i -lt 90000) { $b9.Add($l) } elseif ($i -ge 90000) { $b10.Add($l) }
    $i++
  }
  # 板上警告点名的第一条"没开始"用例，正是还原出的 b0009 清单第一条：说明还原的清单与板上一致。
  Check 'f3 replay: b0009 list head = board warn case' `
    ($b9[0] -ceq 'dEQP-VK.api.copy_and_blit.dedicated_allocation.image_to_image.dimensions.src4x4096_dst4x4096.r16g16b16a16_unorm.r16g16b16a16_unorm.general_general') "got $($b9[0])"
  $f3Work = Join-Path $tmp 'replay-fraction3'
  $completed = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  $attempts = @{}
  $f3Started = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  # 每一步：批次号、上一步重排的清单（或还原的原始清单）、期望的 results/failed/not run
  $f3Steps = @(
    @{ Id = 'b0009'; Start = $b9; Want = '6/1/9994' },
    @{ Id = 'b0096'; Start = $null; Want = '1/1/9993' },
    @{ Id = 'b0097'; Start = $null; Want = '0/0/9993'; NoQpa = $true },
    @{ Id = 'b0010'; Start = $b10; Want = '1/1/9999' },
    @{ Id = 'b0098'; Start = $null; Want = '1268/1/8731' },
    @{ Id = 'b0099'; Start = $null; Want = '1456/1/7275' }
  )
  $names = $null
  $f3Rows = 0
  foreach ($st in $f3Steps) {
    if ($st.Start) { $names = [string[]]$st.Start }
    $outText = [IO.File]::ReadAllText((Join-Path $f3Logs ($st.Id + '.out')), $utf8)
    foreach ($l in ($outText -split "`r?`n")) { if ($l -match "^Test case '(.+)'\.\.$") { [void]$f3Started.Add($Matches[1]) } }
    $qpaText = if ($st.ContainsKey('NoQpa')) { '' } else { ConvertTo-QpaFromOut $outText }
    $j = New-FakeJob -Id $st.Id -Names $names -Work $f3Work -QpaText $qpaText -OutText $outText
    $r = Complete-Batch -Job $j -WorkDir $f3Work -Completed $completed -Attempts $attempts
    $got = '{0}/{1}/{2}' -f $r.Rows.Count, @($r.Rows | Where-Object { $script:HardFailure -contains $_.Status }).Count, $r.Requeue.Count
    Check "f3 replay: $($st.Id) results/failed/not run $($st.Want)" ($got -ceq $st.Want) "got $got"
    Check "f3 replay: $($st.Id) results + not run = batch" (($r.Rows.Count + $r.Requeue.Count) -eq $names.Count) "batch=$($names.Count)"
    $f3Rows += $r.Rows.Count
    $names = [string[]]@($r.Requeue)
  }
  $f3Csv = @([IO.File]::ReadAllLines((Join-Path $f3Work 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })
  $notStarted = @($f3Csv | Where-Object { -not $f3Started.Contains($_.Split(',')[0]) })
  Check 'f3 replay: results.csv only cases that started' ($notStarted.Count -eq 0) "rows=$($f3Csv.Count) started=$($f3Started.Count) notStarted=$($notStarted.Count)"
  # b0097 没有 qpa，它那条只算一次尝试：结果行比 stdout 里开过头的用例少一条。
  Check 'f3 replay: b0097 attempt writes no row' ($f3Csv.Count -eq $f3Started.Count - 1) "rows=$($f3Csv.Count) started=$($f3Started.Count)"
  Check 'f3 replay: 5 Crash (one per crashed batch with qpa)' (@($f3Csv | Where-Object { $_ -match ',Crash,' }).Count -eq 5)
  Check 'f3 replay: warn case left for requeue' (-not $completed.Contains($b9[0]))
} else {
  Check 'f3 replay: board evidence and sampled list exist' $false $f3Logs
}

# ---- 5c. 清理旧版误记的 Crash：-DropUnstartedCrash ----
# 板上 results.csv 原样：90000 行，Crash 17273 条，其中 17267 条的用例在哪一批的 stdout 里都没开过头。
# b0001～b0008 八批各 10000 条都跑完，用例全有 Pass 或 NotSupported 行，开过头的用例里没有 Crash 行，
# 不影响删哪几行；它们的 stdout（每份约 2 MB）不入库，logs 下只留出过崩溃的 6 批。
$f3Csv0 = Join-Path $boardDir 'run-fraction3\results.csv'
if ((Test-Path -LiteralPath $f3Csv0) -and (Test-Path -LiteralPath $f3Logs)) {
  $pruneWork = Join-Path $tmp 'prune-real'
  New-Item -ItemType Directory -Force $pruneWork | Out-Null
  $pruneCsv = Join-Path $pruneWork 'results.csv'
  Copy-Item -LiteralPath $f3Csv0 -Destination $pruneCsv
  $before = (Get-Item -LiteralPath $pruneCsv).Length
  $p = Remove-UnstartedCrashRows -ResultsPath $pruneCsv -LogDir $f3Logs -DryRun $true
  Check 'drop real: dry run counts 17267' ($p.DroppedRows -eq 17267 -and $p.Kept -eq 72733 -and -not $p.Backup) "dropped=$($p.DroppedRows) kept=$($p.Kept)"
  Check 'drop real: dry run leaves file' ((Get-Item -LiteralPath $pruneCsv).Length -eq $before)
  $p = Remove-UnstartedCrashRows -ResultsPath $pruneCsv -LogDir $f3Logs -DryRun $false
  $left = @([IO.File]::ReadAllLines($pruneCsv, $utf8))
  Check 'drop real: 72733 rows left, 6 Crash' (($left.Count - 1) -eq 72733 -and $left[0] -ceq 'case,result,seconds' -and @($left | Where-Object { $_ -match ',Crash,' }).Count -eq 6) "rows=$($left.Count - 1)"
  Check 'drop real: backup is the original' ($p.Backup -and (Get-Item -LiteralPath $p.Backup).Length -eq $before)
  Check 'drop real: board warn case dropped' ($p.Dropped.Contains('dEQP-VK.api.copy_and_blit.dedicated_allocation.image_to_image.dimensions.src4x4096_dst4x4096.r16g16b16a16_unorm.r16g16b16a16_unorm.general_general'))
  # 真崩溃的 6 条留着：它们在 stdout 里开过头。
  Check 'drop real: real crash kept' (@($left | Where-Object { $_ -ceq 'dEQP-VK.api.device_init.create_multiple_devices.basic,Crash,' }).Count -eq 1)
} else {
  Check 'drop real: board results.csv exists' $false $f3Csv0
}

# 走真实入口：板上冒烟一轮的 results.csv 与 stdout。-WhatIf 只报要删几行；不带 -WhatIf 删掉后续跑那一条。
if (Test-Path -LiteralPath (Join-Path $smokeDir 'results.csv')) {
  $dropWork = Join-Path $tmp 'prune-smoke'
  New-Item -ItemType Directory -Force (Join-Path $dropWork 'logs') | Out-Null
  Copy-Item -LiteralPath (Join-Path $smokeDir 'results.csv') -Destination $dropWork
  Copy-Item -Path (Join-Path $smokeDir 'logs\b*.out') -Destination (Join-Path $dropWork 'logs')
  $smokeList = Join-Path $smokeDir 'caselists\all.txt'
  $o = & $pwsh -NoProfile -File $runScript -PkgDir $fakePkg -Exe $fakeExe -Caselist $smokeList -WorkDir $dropWork -DropUnstartedCrash -WhatIf 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'drop whatif: exit 0, would drop 1' ($code -eq 0 -and $text -match 'would drop 1 Crash rows, keep 5 rows') "exit=$code text='$text'"
  Check 'drop whatif: 1 case selected' ($text -match 'resume: 5' -and $text -match 'selected: 1') "text='$text'"
  Check 'drop whatif: results.csv unchanged' (@([IO.File]::ReadAllLines((Join-Path $dropWork 'results.csv'), $utf8)).Count -eq 7)
  $o = & $pwsh -NoProfile -File $runScript -PkgDir $fakePkg -Exe $fakeExe -Caselist $smokeList -WorkDir $dropWork -DropUnstartedCrash -Jobs 1 -TestTimeoutSec 0 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'drop run: dropped 1 with backup' ($code -eq 0 -and $text -match 'dropped 1 Crash rows, kept 5 rows .* backup ') "exit=$code text='$text'"
  Check 'drop run: reruns it in b0004' ($text -match 'start b0004: 1 cases' -and $text -match 'done b0004: 1 results, 0 failed, 0 not run') "text='$text'"
  $dropCsv = @([IO.File]::ReadAllLines((Join-Path $dropWork 'results.csv'), $utf8))
  Check 'drop run: unused_resolve_attachment now Pass' (($dropCsv.Count - 1) -eq 6 -and @($dropCsv | Where-Object { $_ -match '^dEQP-VK\.api\.smoke\.unused_resolve_attachment,Pass,' }).Count -eq 1) "rows=$($dropCsv.Count - 1)"
  # 没有 .out 时分不清谁开始过，拒绝删。
  $noOutWork = Join-Path $tmp 'prune-no-out'
  New-Item -ItemType Directory -Force $noOutWork | Out-Null
  Copy-Item -LiteralPath (Join-Path $smokeDir 'results.csv') -Destination $noOutWork
  $o = & $pwsh -NoProfile -File $runScript -Caselist $smokeList -WorkDir $noOutWork -DropUnstartedCrash -WhatIf 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'drop: refuses without .out' ($code -eq 1 -and $text -match 'no b\*\.out under') "exit=$code text='$text'"
} else {
  Check 'drop smoke: board results.csv exists' $false $smokeDir
}

# ---- 6. 正则分支：Mesa 的 dEQP-VK 条目里没有正则写法，这里用带 [ 与 + 的模式核对命中与不命中 ----
Check 'regex: char class matches' (Test-NamePattern 'dEQP-VK\.fake\.case0[0-3]' 'dEQP-VK.fake.case02')
Check 'regex: char class rejects' (-not (Test-NamePattern 'dEQP-VK\.fake\.case0[0-3]' 'dEQP-VK.fake.case05'))
Check 'regex: plus quantifier matches' (Test-NamePattern 'dEQP-VK\.fake\.case[0-9]+\.fmt' 'dEQP-VK.fake.case12.fmt')
Check 'regex: plus quantifier rejects' (-not (Test-NamePattern 'dEQP-VK\.fake\.case[0-9]+\.fmt' 'dEQP-VK.fake.case.fmt'))
# 同时带 * 与正则元字符的按正则，否则 * 会被当成通配符。
Check 'regex: star with metachar' (Test-NamePattern 'dEQP-VK\.fake\.case.*[0-9]' 'dEQP-VK.fake.case7')

# ---- 7. 比对：读 Mesa 清单原文 ----
$failsPath = Join-Path $mesaCiDir 'panfrost-g610-fails.txt'
$flakesPath = Join-Path $mesaCiDir 'panfrost-g610-flakes.txt'
$skipsPath = Join-Path $mesaCiDir 'panfrost-g610-skips.txt'
$panvkPath = Join-Path $mesaCiDir 'panvk-skips.txt'
foreach ($p in @($failsPath, $flakesPath, $skipsPath, $panvkPath)) {
  Check "baseline: file $([IO.Path]::GetFileName($p))" (Test-Path -LiteralPath $p) $p
}
if (Test-Path -LiteralPath $failsPath) {
  $fails = Read-Baseline $failsPath 'fails'
  $flakes = Read-Baseline $flakesPath 'flakes'
  $skips = Read-Baseline $skipsPath 'skips'
  $panvk = Read-Baseline $panvkPath 'panvk'
  Check 'baseline: 3 dEQP-VK fails' ($fails.Count -eq 3 -and @($fails | Where-Object { $_.Expected -ceq 'Crash' }).Count -eq 3) "got $($fails.Count)"
  Check 'baseline: 179 dEQP-VK flakes' ($flakes.Count -eq 179) "got $($flakes.Count)"
  Check 'baseline: 3 dEQP-VK skips' ($skips.Count -eq 3) "got $($skips.Count)"
  Check 'baseline: 504 dEQP-VK panvk skips' ($panvk.Count -eq 504) "got $($panvk.Count)"

  # Mesa 清单里唯一带 * 的 dEQP-VK 条目：flakes 的 dEQP-VK.wsi.*.swapchain.simulate_oom.*，按通配符走。
  $glob = @($flakes | Where-Object { $_.Pattern -ceq 'dEQP-VK.wsi.*.swapchain.simulate_oom.*' })
  Check 'glob: flake pattern present' ($glob.Count -eq 1)
  Check 'glob: flake pattern matches wayland case' (Test-NamePattern 'dEQP-VK.wsi.*.swapchain.simulate_oom.*' 'dEQP-VK.wsi.wayland.swapchain.simulate_oom.image_extent')
  Check 'glob: flake pattern rejects other case' (-not (Test-NamePattern 'dEQP-VK.wsi.*.swapchain.simulate_oom.*' 'dEQP-VK.wsi.wayland.swapchain.basic'))

  # Mesa 清单里的通配符条目：piglit 的 "... *gradarb 1d"
  $globLines = @([IO.File]::ReadLines($failsPath, $utf8) | Where-Object { $_ -match '\*' -and $_ -match ',Fail$' })
  Check 'glob: real piglit line present' ($globLines.Count -gt 0) "got $($globLines.Count)"
  if ($globLines.Count -gt 0) {
    $globLine = $globLines[0]
    $globPattern = $globLine.Substring(0, $globLine.LastIndexOf(','))
    $globName = $globPattern.Replace('*', '2d ')
    Check 'glob: real piglit pattern matches' (Test-NamePattern $globPattern $globName) "pattern='$globPattern' name='$globName'"
    Check 'glob: real piglit pattern rejects other case' (-not (Test-NamePattern $globPattern 'zzz-not-a-test'))
  }
}

$sample = Join-Path $here 'results-sample.csv'
$o = & $pwsh -NoProfile -File $compareScript -Results $sample -MesaCi $mesaCiDir 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'compare: sample exit 2' ($code -eq 2) "got $code"
Check 'compare: 2 unique failures' ($text -match 'unique failures: 2')
Check 'compare: 1 baseline failure passed' ($text -match 'baseline failures that pass here: 1')
Check 'compare: total=10 pass=2 hard=6' ($text -match 'total=10' -and $text -match 'pass=2' -and $text -match 'hard_failures=6')
Check 'compare: known fail/flake/skip' ($text -match 'known_baseline_failure=1' -and $text -match 'known_flake=1' -and $text -match 'skipped_by_mesa=2')
Check 'compare: not supported / warnings' ($text -match 'not_supported=1' -and $text -match 'warnings=1')

$clean = Join-Path $tmp 'results-clean.csv'
$cleanLines = @([IO.File]::ReadAllLines($sample, $utf8) | Where-Object { $_ -notmatch 'unique' })
[IO.File]::WriteAllLines($clean, $cleanLines, $utf8)
$o = & $pwsh -NoProfile -File $compareScript -Results $clean -MesaCi $mesaCiDir 2>&1
Check 'compare clean: exit 0' ($LASTEXITCODE -eq 0) "got $LASTEXITCODE"
Check 'compare clean: 0 unique' ((@($o | ForEach-Object { "$_" }) -join "`n") -match 'unique failures: 0')

$o = & $pwsh -NoProfile -File $compareScript -Results (Join-Path $tmp 'missing.csv') -MesaCi $mesaCiDir 2>&1
Check 'compare missing: exit 1' ($LASTEXITCODE -eq 1) "got $LASTEXITCODE"
Check 'compare missing: names the path' ((@($o | ForEach-Object { "$_" }) -join "`n") -match 'results file not found')

# ---- 8. OpenCL CTS 运行脚本的用例在 test-opencl.ps1 里，共用本文件的 Check 与临时目录 ----
. (Join-Path $here 'test-opencl.ps1')

# ---- 9. GL（KHR-GL）：组与模块、计划表、-Include 与 -ExtraArgs、glcts 的数据目录、比对五段 ----
# 9a. 纯函数从 AST 取：点源整个脚本会把两个脚本的参数块混进本文件的作用域。run-glcts.ps1 的四个函数
#     与 compare-baseline.ps1 的 Find-GlExpectEntry 都不读脚本级参数，可以这样取；Invoke-CompareGl 读
#     脚本级的 -Results、-Previous 等参数与 $script:KnownStatus，只能走真实入口。
$glScript = Join-Path $cts 'run-glcts.ps1'
$tokens = $null
$errors = $null
$glAst = [Management.Automation.Language.Parser]::ParseFile($glScript, [ref]$tokens, [ref]$errors)
Check 'gl ast: no parse errors in run-glcts.ps1' ($errors.Count -eq 0) "got $($errors.Count)"
$script:glFnNames = @('Get-GlGroups', 'Get-GlGroupModules', 'Get-MustpassArgs', 'Test-GlRenderer')
$glFns = @($glAst.FindAll({ param($nd)
      $nd -is [Management.Automation.Language.FunctionDefinitionAst] -and ($script:glFnNames -ccontains $nd.Name)
    }, $false))
Check 'gl ast: four pure functions in run-glcts.ps1' ($glFns.Count -eq $script:glFnNames.Count) "got $($glFns.Count)"
$cmpAst = [Management.Automation.Language.Parser]::ParseFile($compareScript, [ref]$tokens, [ref]$errors)
Check 'gl ast: no parse errors in compare-baseline.ps1' ($errors.Count -eq 0) "got $($errors.Count)"
$script:cmpFnNames = @('Find-GlExpectEntry')
$cmpFns = @($cmpAst.FindAll({ param($nd)
      $nd -is [Management.Automation.Language.FunctionDefinitionAst] -and ($script:cmpFnNames -ccontains $nd.Name)
    }, $false))
Check 'gl ast: Find-GlExpectEntry found' ($cmpFns.Count -eq 1) "got $($cmpFns.Count)"
$fnFile = Join-Path $tmp 'gl-functions.ps1'
[IO.File]::WriteAllText($fnFile,
  ((@($glFns | ForEach-Object { $_.Extent.Text }) + @($cmpFns | ForEach-Object { $_.Extent.Text })) -join "`n"), $utf8)
. $fnFile

# 组到模块：规则表第一条命中定模块，每组另加 GL-ZINK；一条都不命中时报错，不静默当成缺省模块。
$glRules = Import-PowerShellDataFile -LiteralPath (Join-Path $cts 'glcts-groups.psd1')
Check 'gl modules: transform_feedback2 is VK-GTS' ((Get-GlGroupModules -Group 'transform_feedback2' -Rules $glRules.GroupRules) -join ',' -ceq 'GL-ZINK,VK-GTS')
Check 'gl modules: clip_control is VK-RAST' ((Get-GlGroupModules -Group 'clip_control' -Rules $glRules.GroupRules) -join ',' -ceq 'GL-ZINK,VK-RAST')
Check 'gl modules: sparse_buffer_tests is VK-DEV' ((Get-GlGroupModules -Group 'sparse_buffer_tests' -Rules $glRules.GroupRules) -join ',' -ceq 'GL-ZINK,VK-DEV')
Check 'gl modules: other groups fall back to VK-CMD' ((Get-GlGroupModules -Group 'texture_swizzle' -Rules $glRules.GroupRules) -join ',' -ceq 'GL-ZINK,VK-CMD')
Check 'gl modules: gl_spirv has GL-ZINK only' ((Get-GlGroupModules -Group 'gl_spirv' -Rules $glRules.GroupRules) -join ',' -ceq 'GL-ZINK')
# 真实的规则表最后一条是 * 兜底，因此拿一份只有一条规则的规则表核对"一条都不命中时报错"。
$threw = $false
try { [void](Get-GlGroupModules -Group 'no_such_group' -Rules @(@{ Match = @('shaders'); Modules = @('VK-CMD') })) } catch { $threw = $true }
Check 'gl modules: no rule match throws' $threw

# 渲染器：开发板实测的串要认，GDI Generic 不符且停止行写出读到的串。
$boardRenderer = 'zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))'
$v = Test-GlRenderer -Text ("#sessionInfo releaseName glcts`n#sessionInfo renderer `"$boardRenderer`"`n") -Pattern 'zink.*Mali-G610'
Check 'renderer: board string matches' ($v.Ok -and $v.Renderer -ceq $boardRenderer) "got '$($v.Renderer)'"
$v = Test-GlRenderer -Text ("#beginTestCaseResult KHR-GL33.info.renderer`n<TestCaseResult CasePath=`"KHR-GL33.info.renderer`">`n <Text>$boardRenderer</Text>`n</TestCaseResult>`n") -Pattern 'zink.*Mali-G610'
Check 'renderer: info.renderer Text taken' ($v.Ok -and $v.Renderer -ceq $boardRenderer) "got '$($v.Renderer)'"
$v = Test-GlRenderer -Text ("#sessionInfo renderer `"GDI Generic`"`n") -Pattern 'zink.*Mali-G610'
Check 'renderer: GDI Generic stops with the string' ((-not $v.Ok) -and $v.Reason -ceq "renderer 'GDI Generic' does not match 'zink.*Mali-G610'") "got '$($v.Reason)'"
$v = Test-GlRenderer -Text '#sessionInfo releaseName glcts' -Pattern 'zink.*Mali-G610'
Check 'renderer: not found says where it looked' ((-not $v.Ok) -and $v.Reason -match 'renderer not found: no #sessionInfo renderer line') "got '$($v.Reason)'"

# 取 mustpass.xml 的配置：真实的文件里 gl33-main.txt 有 6 种，第 1 种是 WGL 上可用的 64×64、种子 1。
$mustpassXmlSample = [IO.File]::ReadAllText((Join-Path $here 'mustpass-sample.xml'), $utf8)
$mp = Get-MustpassArgs -Xml $mustpassXmlSample -ListName 'gl99-sample.txt' -Config 1
Check 'mustpass: no commandLine reported' ((-not $mp.Args) -and $mp.Reason -ceq 'configuration 1 for gl99-sample.txt has no commandLine attribute') "got '$($mp.Reason)'"
$mp = Get-MustpassArgs -Xml $mustpassXmlSample -ListName 'gl99-sample.txt' -Config 2
Check 'mustpass: sample config 2 args' ($mp.Args -ceq '--deqp-surface-width=64 --deqp-watchdog=disable --deqp-visibility=hidden') "got '$($mp.Args)'"
$mp = Get-MustpassArgs -Xml $mustpassXmlSample -ListName 'gl99-sample.txt' -Config 3
Check 'mustpass: out of range names the count' ((-not $mp.Args) -and $mp.Reason -match 'configuration 3 out of range for gl99-sample.txt \(mustpass.xml has 2\)') "got '$($mp.Reason)'"
$mp = Get-MustpassArgs -Xml '' -ListName 'gl99-sample.txt' -Config 1
Check 'mustpass: empty xml reported' ((-not $mp.Args) -and $mp.Reason -ceq 'mustpass.xml is empty') "got '$($mp.Reason)'"

# Find-GlExpectEntry：精确名先查，再按清单次序试通配条目；# 之后是注释，不参与匹配。
$expectProbe = Join-Path $tmp 'gl-expect-probe.txt'
[IO.File]::WriteAllText($expectProbe,
  "# 单测用：一条通配、一条精确`nKHR-GL33.packed_pixels.*,Fail`nKHR-GL33.transform_feedback.limits_test,Crash  # VK-GTS：注释不参与匹配`n", $utf8)
$expectSet = Read-GlExpect $expectProbe
Check 'gl expect: two entries' ($expectSet.Count -eq 2) "got $($expectSet.Count)"
Check 'gl expect: wildcard hits the group' ((Find-GlExpectEntry 'KHR-GL33.packed_pixels.rectangle.initial_values' $expectSet) -ceq 'Fail')
Check 'gl expect: wildcard rejects other group' ((Find-GlExpectEntry 'KHR-GL33.packed_depth_stencil.initial_values' $expectSet) -ceq '')
Check 'gl expect: exact entry and trailing comment' ((Find-GlExpectEntry 'KHR-GL33.transform_feedback.limits_test' $expectSet) -ceq 'Crash')
Check 'gl expect: unknown case empty' ((Find-GlExpectEntry 'KHR-GL33.api.unmapped' $expectSet) -eq '')

# 9b. 真实的清单：组与条数从清单算，选组库按组表的模块判；清单取自 tools-dl\vk-gl-cts\src，
#     安装包由它们打包，因此这里核对的就是板上实际跑的那两份清单。
$ctsMustpass = Join-Path ([IO.Path]::GetFullPath((Split-Path -Path $repo -Parent))) `
  'tools-dl\vk-gl-cts\src\external\openglcts\data\gl_cts\data\mustpass\gl\khronos_mustpass\main'
$gl33 = Join-Path $ctsMustpass 'gl33-main.txt'
$gl46 = Join-Path $ctsMustpass 'gl46-main.txt'
$mustpassXml = Join-Path $ctsMustpass 'mustpass.xml'
if ((Test-Path -LiteralPath $gl33) -and (Test-Path -LiteralPath $gl46) -and (Test-Path -LiteralPath $mustpassXml)) {
  . (Join-Path $cts '..\lib\test-select.ps1')
  $glNames33 = @(foreach ($raw in [IO.File]::ReadLines($gl33, $utf8)) {
      $n = $raw.Trim()
      if ($n -and -not $n.StartsWith('#')) { $n }
    })
  $glNames46 = @(foreach ($raw in [IO.File]::ReadLines($gl46, $utf8)) {
      $n = $raw.Trim()
      if ($n -and -not $n.StartsWith('#')) { $n }
    })
  $glGroups33 = @(Get-GlGroups $glNames33)
  $glGroups46 = @(Get-GlGroups $glNames46)
  Check 'gl33: 31 groups, 9881 cases' ($glGroups33.Count -eq 31 -and $glNames33.Count -eq 9881) "groups=$($glGroups33.Count) cases=$($glNames33.Count)"
  Check 'gl46: 112 groups, 18647 cases' ($glGroups46.Count -eq 112 -and $glNames46.Count -eq 18647) "groups=$($glGroups46.Count) cases=$($glNames46.Count)"
  # 组名按序数排：大写在前（CommonBugs 在 api 之前），不受区域设置影响。
  Check 'gl groups: ordinal order' ($glGroups33[0].Name -ceq 'CommonBugs' -and $glGroups33[1].Name -ceq 'api') "got '$($glGroups33[0].Name)','$($glGroups33[1].Name)'"

  # 组表按 run-glcts.ps1 的做法组出来：每个组另加 GL-ZINK，条数不动。
  function New-GlTestTable($Groups) {
    return @{
      Groups      = @(foreach ($g in $Groups) {
          @{ Name = $g.Name; Modules = @(Get-GlGroupModules -Group $g.Name -Rules $glRules.GroupRules); Needs = '' }
        })
      ModulesAll  = @($glRules.ModulesAll)
      PathRules   = @($glRules.PathRules)
      PathDefault = $glRules.PathDefault
    }
  }
  # 一行计划：选上的组名、这些组的用例数、Format-SelectPlan 的输出行。
  function Get-GlPlanRow($Table, $Groups, [string[]]$Modules, [string[]]$Changed) {
    $plan = Get-SelectPlan $Table -Modules $Modules -Changed $Changed
    $countOf = @{}
    foreach ($g in $Groups) { $countOf[$g.Name] = $g.Count }
    $sel = @($plan.Items | Where-Object { $_['Selected'] })
    $cases = 0
    foreach ($it in $sel) { $cases += $countOf[$it['Name']] }
    return [pscustomobject]@{
      Groups = @($sel | ForEach-Object { $_['Name'] }); Cases = $cases
      Lines = @(Format-SelectPlan $plan)
    }
  }
  $t33 = New-GlTestTable $glGroups33
  $t46 = New-GlTestTable $glGroups46
  $r = Get-GlPlanRow $t33 $glGroups33 -Modules @('VK-GTS-XFB')
  Check 'plan: gl33 VK-GTS-XFB 5 groups 48 cases' `
    ((($r.Groups -join ',') -ceq 'pipeline_statistics_query_tests_ARB,transform_feedback,transform_feedback2,transform_feedback3,transform_feedback_overflow_query_ARB') -and $r.Cases -eq 48) `
    "groups=$($r.Groups -join ',') cases=$($r.Cases)"
  $r = Get-GlPlanRow $t33 $glGroups33 -Modules @('VK-RAST')
  Check 'plan: gl33 VK-RAST 5 groups 225 cases' `
    ((($r.Groups -join ',') -ceq 'clip_distance,cull_distance,frag_coord_conventions,nearest_edge,primitive_restart') -and $r.Cases -eq 225) `
    "groups=$($r.Groups -join ',') cases=$($r.Cases)"
  $r = Get-GlPlanRow $t33 $glGroups33 -Modules @('VK-DEV')
  Check 'plan: gl33 VK-DEV selects nothing' `
    ($r.Groups.Count -eq 0 -and $r.Cases -eq 0 -and $r.Lines[$r.Lines.Count - 1] -ceq 'RESULT: PASS (nothing selected)') `
    "lines=$($r.Lines -join ' | ')"
  $r = Get-GlPlanRow $t46 $glGroups46 -Modules @('VK-DEV')
  Check 'plan: gl46 VK-DEV 4 sparse groups 2950 cases' `
    ((($r.Groups -join ',') -ceq 'sparse_buffer_tests,sparse_texture2_tests,sparse_texture_clamp_tests,sparse_texture_tests') -and $r.Cases -eq 2950) `
    "groups=$($r.Groups -join ',') cases=$($r.Cases)"
  $r = Get-GlPlanRow $t46 $glGroups46 -Modules @('VK-GTS-XFB')
  Check 'plan: gl46 VK-GTS-XFB 8 groups 326 cases' ($r.Groups.Count -eq 8 -and $r.Cases -eq 326) "groups=$($r.Groups.Count) cases=$($r.Cases)"
  $r = Get-GlPlanRow $t33 $glGroups33 -Modules @('KMD-SCH')
  Check 'plan: KMD-SCH selects all of gl33' ($r.Groups.Count -eq 31 -and $r.Cases -eq 9881) "groups=$($r.Groups.Count) cases=$($r.Cases)"
  $r = Get-GlPlanRow $t33 $glGroups33 -Modules @('GL-ZINK')
  Check 'plan: GL-ZINK selects all of gl33' ($r.Groups.Count -eq 31 -and $r.Cases -eq 9881) "groups=$($r.Groups.Count) cases=$($r.Cases)"
  $r = Get-GlPlanRow $t33 $glGroups33 -Modules @() -Changed @('src/gallium/drivers/zink/zink_draw.cpp')
  Check 'plan: zink change selects all' `
    ($r.Groups.Count -eq 31 -and $r.Cases -eq 9881 -and $r.Lines[0] -ceq 'PATH src/gallium/drivers/zink/zink_draw.cpp -> ALL (OpenGL driver)') `
    "lines=$($r.Lines[0])"
  $r = Get-GlPlanRow $t33 $glGroups33 -Modules @() -Changed @('tools/cts/run-glcts.ps1')
  Check 'plan: runner change selects info only' `
    ((($r.Groups -join ',') -ceq 'info') -and $r.Lines[0] -ceq 'PATH tools/cts/run-glcts.ps1 -> info (runner change)') `
    "groups=$($r.Groups -join ',') line=$($r.Lines[0])"

  # mustpass.xml 用原文件：gl33-main.txt 有 6 种配置，第 1 种是 WGL 上可用的 64×64、种子 1。
  $mustpassXmlText = [IO.File]::ReadAllText($mustpassXml, $utf8)
  $mp = Get-MustpassArgs -Xml $mustpassXmlText -ListName 'gl33-main.txt' -Config 1
  Check 'mustpass: real gl33 config 1 args' `
    ($mp.Args -ceq '--deqp-screen-rotation=unspecified --deqp-surface-width=64 --deqp-surface-height=64 --deqp-base-seed=1 --deqp-watchdog=disable --deqp-visibility=hidden') `
    "got '$($mp.Args)'"
  $mp = Get-MustpassArgs -Xml $mustpassXmlText -ListName 'gl33-main.txt' -Config 7
  Check 'mustpass: real gl33 has 6 configs' `
    ((-not $mp.Args) -and $mp.Reason -ceq 'configuration 7 out of range for gl33-main.txt (mustpass.xml has 6)') "got '$($mp.Reason)'"

  # 真实入口 -Plan：退出码 0，计划行与上面一致。
  $glPkg = Join-Path $tmp 'fake-glpkg'
  New-Item -ItemType Directory -Force (Join-Path $glPkg 'mustpass') | Out-Null
  Copy-Item -LiteralPath $gl33, $gl46, $mustpassXml -Destination (Join-Path $glPkg 'mustpass')
  $o = & $pwsh -NoProfile -File $glScript -PkgDir $glPkg -GlVersion 33 -Plan -Modules VK-GTS-XFB 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'gl plan: exit 0, 5 groups 48 cases' `
    ($code -eq 0 -and $text -match 'GLCTS: selected groups=5 cases=48' -and $text -match '(?m)^PLAN transform_feedback \(module VK-GTS\)$') `
    "exit=$code text='$text'"
  # 不给 -GlVersion 时用 46：同一个包按 gl46 的清单选组。
  $o = & $pwsh -NoProfile -File $glScript -PkgDir $glPkg -Modules VK-GTS-XFB -WhatIf -WorkDir (Join-Path $tmp 'gl46-dry') 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'gl whatif: default version 46, 8 prefixes' `
    ($code -eq 0 -and $text -match 'version=46' -and $text -match 'GLCTS: selected groups=8 cases=326' -and $text -match 'GLCTS: include 8 prefixes') `
    "exit=$code text='$text'"
  Check 'gl whatif: args carry the 64x64 seed 1 config' `
    ($text -match 'GLCTS: args .*--deqp-surface-width=64 --deqp-surface-height=64 --deqp-base-seed=1 --deqp-watchdog=disable --deqp-visibility=hidden')
  Check 'gl whatif: runner got the 326 prefixed cases' ($text -match 'cases: 326' -and $text -match 'selected: 326') "text='$text'"
} else {
  Check 'gl: real mustpass inputs exist' $false $ctsMustpass
}

# 9c. -Include 只留前缀命中的用例，-ExtraArgs 原样到达程序：清单 4 条，前缀带结尾的点时
#     transform_feedback2 的那条不进批次。两个参数由 run-glcts.ps1 成对传，见 Invoke-DeqpRunner。
$incList = Join-Path $here 'glcts-include.txt'
$glExtra = '--deqp-screen-rotation=unspecified --deqp-surface-width=64 --deqp-surface-height=64 --deqp-base-seed=1 --deqp-watchdog=disable --deqp-visibility=hidden'
$incWork = Join-Path $tmp 'gl-include'
$o = & $pwsh -NoProfile -File $runScript -PkgDir $fakePkg -Exe $fakeExe -Caselist $incList `
  -Include 'KHR-GL33.transform_feedback.' -ExtraArgs $glExtra -Jobs 1 -BatchSize 10 -TestTimeoutSec 0 -WorkDir $incWork 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'include: exit 0' ($code -eq 0) "got $code text='$text'"
Check 'include: 2 of 4 cases sampled' ($text -match 'cases: 2, fraction 1/1' -and $text -match 'selected 2') "text='$text'"
$incRows = @([IO.File]::ReadAllLines((Join-Path $incWork 'results.csv'), $utf8) | Where-Object { $_ -notmatch '^case,' })
Check 'include: prefix with dot keeps only its group' `
  ((@($incRows | ForEach-Object { $_.Split(',')[0] }) -join ',') -ceq 'KHR-GL33.transform_feedback.api_errors_test,KHR-GL33.transform_feedback.linking_errors_test') `
  "rows=$($incRows -join ';')"
$incOut = [IO.File]::ReadAllText((Join-Path $incWork 'logs\b0001.out'), $utf8)
Check 'extra args: appended verbatim, last on the line' `
  ($incOut -match ('(?m)^fake-deqp: exe=deqp-vk\.exe args=.*' + [regex]::Escape($glExtra) + '\r?$')) "got '$incOut'"

# 9d. 程序名决定运行时数据目录：glcts.exe 要 gl_cts\，deqp-vk 要 vulkan\。
$glcPkg = Join-Path $tmp 'pkg-glcts-name'
New-Item -ItemType Directory -Force (Join-Path $glcPkg 'vulkan') | Out-Null
[IO.File]::WriteAllText((Join-Path $glcPkg 'glcts.exe'), '', $utf8)
$o = & $pwsh -NoProfile -File $runScript -PkgDir $glcPkg -Exe 'glcts.exe' -Caselist $incList `
  -Jobs 1 -TestTimeoutSec 0 -WorkDir (Join-Path $tmp 'glcts-name') 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'glcts exe: asks for gl_cts, not vulkan' ($code -eq 1 -and $text -match 'runtime data dir not found: .*gl_cts \(package incomplete\)') "exit=$code text='$text'"

# 假程序冒充 glcts.exe：先核对 <archive>\gl_cts，再把参数原样打一行。
$glFakePkg = Join-Path $tmp 'fake-glcmd'
New-Item -ItemType Directory -Force (Join-Path $glFakePkg 'gl_cts') | Out-Null
$glFakeCmd = Join-Path $glFakePkg 'glcts.cmd'
[IO.File]::WriteAllText($glFakeCmd, ("@set `"FAKE_DEQP_EXE=glcts.exe`"`r`n@set `"FAKE_DEQP_ARGS=%*`"`r`n@`"{0}`" -NoProfile -File `"{1}`"`r`n@exit /b %ERRORLEVEL%`r`n" -f $pwsh, $fakeDeqp), $utf8)
$glFakeList = Join-Path $glFakePkg 'list.txt'
[IO.File]::WriteAllText($glFakeList, "KHR-GL33.info.vendor`n", $utf8)
$glFakeQpa = Join-Path $glFakePkg 'b0001.qpa'
$o = & $glFakeCmd "--deqp-caselist-file=$glFakeList" "--deqp-log-filename=$glFakeQpa" `
  "--deqp-archive-dir=$glFakePkg" '--deqp-visibility=hidden'
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'gl fake: glcts mode checks gl_cts and echoes args' `
  ($code -eq 0 -and $text -match '(?m)^fake-deqp: exe=glcts\.exe args=.*--deqp-visibility=hidden$') "exit=$code text='$text'"
$o = & $glFakeCmd "--deqp-caselist-file=$glFakeList" "--deqp-log-filename=$glFakeQpa" "--deqp-archive-dir=$tmp" 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'gl fake: missing gl_cts exits 2' ($code -eq 2 -and $text -match 'glcts data dir not found') "exit=$code text='$text'"

# 9e. 两个新参数都不给时：同一份假输入、同一份清单跑两次，结果表逐行相同。
#     假程序把每条用例的 TestDuration 固定写成 1000us，行内容只由清单与结果决定，
#     因此逐行相同也就是与改前（全清单、一条批次、Pass）相同。
$plain1 = Join-Path $tmp 'vk-plain-1'
$plain2 = Join-Path $tmp 'vk-plain-2'
foreach ($w in @($plain1, $plain2)) {
  $o = & $pwsh -NoProfile -File $runScript -PkgDir $fakePkg -Exe $fakeExe -Caselist (Join-Path $here 'caselist-30.txt') `
    -BatchSize 30 -Jobs 1 -TestTimeoutSec 0 -WorkDir $w 2>&1
  Check "plain: exit 0 ($([IO.Path]::GetFileName($w)))" ($LASTEXITCODE -eq 0) "got $LASTEXITCODE"
}
$plainCsv1 = [IO.File]::ReadAllLines((Join-Path $plain1 'results.csv'), $utf8)
$plainCsv2 = [IO.File]::ReadAllLines((Join-Path $plain2 'results.csv'), $utf8)
Check 'plain: results.csv identical across two runs' (($plainCsv1 -join "`n") -ceq ($plainCsv2 -join "`n")) `
  "rows1=$($plainCsv1.Count) rows2=$($plainCsv2.Count)"
Check 'plain: 30 rows, all Pass, 0.001 s' `
  ($plainCsv1.Count -eq 31 -and $plainCsv1[0] -ceq 'case,result,seconds' -and $plainCsv1[1] -ceq 'dEQP-VK.fake.case00,Pass,0.001' -and `
    @($plainCsv1 | Where-Object { $_ -match ',Pass,0\.001$' }).Count -eq 30) `
  "rows=$($plainCsv1.Count)"

# 9f. 六条：五段分类、归类次序与退出码，走真实入口。
#     板上没有 GL 的结果：上一轮把 glcts 当成 Vulkan 的目录结构检查而退出
#     （run-gl33-run-deqp-vk.log 的停止行 runtime data dir not found ... vulkan），没有 results.csv 可作输入；
#     下面的输入用仓库里的 gl-results-zink.csv、gl-results-known.csv 与 gl-results-previous.csv。
$zinkCi = Join-Path $repo 'mesa\src\mesa-26.0.8\src\gallium\drivers\zink\ci'
if (Test-Path -LiteralPath $zinkCi) {
  $expectCli = Join-Path $tmp 'gl-expect-cli.txt'
  [IO.File]::WriteAllText($expectCli, "# 单测用：一条通配条目，命中 packed_pixels 组`nKHR-GL33.packed_pixels.*,Fail`n", $utf8)
  $resZink = Join-Path $here 'gl-results-zink.csv'
  $resKnown = Join-Path $here 'gl-results-known.csv'
  $resPrev = Join-Path $here 'gl-results-previous.csv'
  $o = & $pwsh -NoProfile -File $compareScript -Results $resZink -Suite gl -ExpectFile $expectCli 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'gl compare: exit 2 with one unique' ($code -eq 2) "got $code text='$text'"
  Check 'gl compare: unique lists the crash' ($text -match '(?m)^  KHR-GL33\.transform_feedback\.limits_test,Crash$') "text='$text'"
  Check 'gl compare: zink-known looks up the GL46 name' `
    ($text -match '(?m)^  KHR-GL33\.shaders\.loops\.do_while_constant_iterations\.nested_fragment,Fail,zink-amdpro-fails\.txt$') "text='$text'"
  Check 'gl compare: wildcard entry is known' ($text -match '(?m)^  KHR-GL33\.packed_pixels\.rectangle\.initial_values,Fail$' -and $text -match '(?m)^known: 1$') "text='$text'"
  Check 'gl compare: pass with a failing entry is stale' `
    ($text -match '(?m)^  KHR-GL33\.packed_pixels\.rectangle\.depth_component_format_rgba,Pass,expected=Fail$' -and $text -match '(?m)^stale: 1$') "text='$text'"
  Check 'gl compare: summary line' ($text -match 'COMPARE-BASELINE: gl unique=1 regress=0 zink_known=1 known=1 stale=1 pass=1 not_supported=0') "text='$text'"
  $o = & $pwsh -NoProfile -File $compareScript -Results $resZink -Suite gl -ExpectFile $expectCli -Previous $resPrev 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'gl compare: previous pass makes it a regression' `
    ($code -eq 2 -and $text -match '(?m)^regress: 1$' -and $text -match '(?m)^zink-known: 0$' -and `
      $text -match '(?m)^  KHR-GL33\.shaders\.loops\.do_while_constant_iterations\.nested_fragment,Fail$') "exit=$code text='$text'"
  $o = & $pwsh -NoProfile -File $compareScript -Results $resKnown -Suite gl -ExpectFile $expectCli 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'gl compare: exit 0 when nothing is unique' `
    ($code -eq 0 -and $text -match 'COMPARE-BASELINE: gl unique=0 regress=0' -and $text -match 'COMPARE-BASELINE: OK \(no unique failures\)') `
    "exit=$code text='$text'"
  $o = & $pwsh -NoProfile -File $compareScript -Results $resKnown -Previous $resPrev 2>&1
  $code = $LASTEXITCODE
  $text = @($o | ForEach-Object { "$_" }) -join "`n"
  Check 'gl compare: -Previous refused for -Suite vk' `
    ($code -eq 1 -and $text -match 'COMPARE-BASELINE: FAIL \(-Previous is only valid for -Suite gl\)') "exit=$code text='$text'"
} else {
  Check 'gl compare: zink ci inputs exist' $false $zinkCi
}

if (-not $Keep) { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue }
[Console]::WriteLine('')
if ($script:fail -gt 0) {
  [Console]::WriteLine(("FAILED {0} of {1}:" -f $script:fail, ($script:pass + $script:fail)))
  foreach ($f in $script:failures) { [Console]::WriteLine("  $f") }
  exit 1
}
[Console]::WriteLine(("checks: {0}" -f $script:pass))
[Console]::WriteLine('ALL PASSED')
exit 0
