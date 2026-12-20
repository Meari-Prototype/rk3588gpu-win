# test-prmt-preempt-load.ps1：切片 KMD-SCH-PRMT:preempt-load 与 KMD-SCH-PRMT:preempt-mid 的判据的回归自测，
# 电脑上运行，不连开发板，也不执行切片里的步骤脚本（只核对它们能解析）。
# 1. 上一次上板的读数（包 30.26.1215.1515，证据 logs\board\20261215-1522-board-run\KMD-SCH-PRMT\preempt-load\scan.txt）：
#    scan 读到的窗口里一条负载的行都没有（PL-SUSP total=5、PL-PREEMPT requests=0），四条判据与两条新判据都判红。
# 2. 同一批负载按每一步的 klog（spin/ncnn-1..3/llama/cts）数出来的读数：三条判据判绿（挂起异步等待到 1.7 s 升级、
#    900 ms 尺度上 over900 不为 0、让路的资源续期与抢占探测出数、确认落在 2.1～15 ms）；PL-DIAG 那一族（原
#    suspend-inflight）改归 preempt-mid，这一片只记录——那一次一次作业超时杀组都没有（kills=0），把它当这一片的
#    判据只会让这一片永远红。
# 3. 诊断行按驱动原文（driver/submit.c 的格式串，第一处 %llu 没有括号）判：preempt-mid 的 preempt-diag 判绿的那条
#    读数在这里判 INFO（两片 scan 读同一份文本）。两片 scan 里那一条正则本来就与驱动原文对得上（上一轮那一族是 0 是
#    kills=0，不是正则），这里锁住它匹配得到、两个捕获组就是"挂起在途"与"没计入超时"两个毫秒数，免得下一轮有人照着
#    一个不存在的坑去改正则。
# 4. preempt-mid：有抢占请求的读数判绿（requests/ack_preempt、900 ms 升级、到期即杀组的诊断行、工作组跑满），
#    requests=0 的读数判 red。
# 5. 四个步骤脚本（mark、scan ×2、spin）都是合法的 PowerShell。
# 末行：TEST-PRMT-PREEMPT-LOAD: PASS (<n> checks) 或 TEST-PRMT-PREEMPT-LOAD: FAIL (<n> of <m> checks)。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：KMD-SCH-PRMT
param([string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) ('test-prmt-preempt-load-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))))
Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'

$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
. (Join-Path $root 'tools\ci\lib\board-checks.ps1')

$specFile = Join-Path $root 'docs\kmd\scheduling\preemption\board-checks.psd1'
$spec = Import-BoardSpec -Path $specFile
$text = [IO.File]::ReadAllText($specFile)
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$script:n = 0
$script:bad = 0
function Check([bool]$Ok, [string]$What) {
  $script:n++
  if (-not $Ok) { $script:bad++; "FAIL $What" }
}

function Get-Slice([string]$name) {
  $s = @($spec.Slices | Where-Object { $null -ne $_ -and $_.ContainsKey('Slice') -and "$($_['Slice'])" -ceq $name })[0]
  if ($null -eq $s) { throw "board-checks: $specFile has no slice named '$name'" }
  $s
}

# 把一段证据写进临时文件，按这一片的 Extract 与 Checks 判。scan 与 spin 各一份，其余来源读到就停机（不该有别的来源）。
function Invoke-Slice([string]$name, [string[]]$Scan, [string[]]$Spin) {
  $slice = Get-Slice $name
  $scanFile = Join-Path $WorkDir "$name-scan.txt"
  $spinFile = Join-Path $WorkDir "$name-spin.txt"
  [IO.File]::WriteAllLines($scanFile, [string[]]$Scan)
  [IO.File]::WriteAllLines($spinFile, [string[]]$Spin)
  $body = @{
    Module   = "$($spec['Module']):$name"
    Prefix   = "$($spec['Module']):$name"
    Schema   = $spec['Schema']
    Visible  = 'none'
    Switches = $slice['Switches']
    Steps    = $slice['Steps']
    Extract  = $slice['Extract']
    Checks   = $slice['Checks']
  }
  $resolver = {
    param($inst, $kind)
    if ("$inst" -ceq 'scan') { return $scanFile }
    if ("$inst" -ceq 'spin') { return $spinFile }
    return (Join-Path $WorkDir 'absent-evidence.txt')
  }.GetNewClosure()
  $out = @()
  foreach ($r in @(Invoke-BoardChecks -Spec $body -Facts @{} -Resolve $resolver | ForEach-Object { $_ })) {
    $out += "$($r.Verdict) $($r.Id)"
  }
  , $out
}

function Get-Verdict([string[]]$Rows, [string]$Id) {
  $hit = @($Rows | Where-Object { $_ -match ('^(PASS|FAIL|SKIP|INVALID|INFO) \S*\.' + [regex]::Escape($Id) + '$') })
  if (-not $hit.Count) { return 'missing' }
  (@($hit | ForEach-Object { ($_ -split ' ')[0] } | Sort-Object -Unique) -join '+')
}

function Check-Verdict([string[]]$Rows, [string]$Id, [string]$Want, [string]$What) {
  $got = Get-Verdict $Rows $Id
  Check ($got -ceq $Want) "$What (want $Id $Want, got $got; rows: $($Rows -join ' | '))"
}

$spinOk = @(
  'PL-SPIN-BIN C:\rock5t\tmp\board-run\stage\arm64\vkcompute.exe'
  'PL-SPIN-SOLO long=ok wgs=1 wg_ms=744.291 iters=6498912 exit=0'
  'PL-SPIN-RUN 1 TEST long attempt=1 run=1 iters=51991300 wgs=1 wg_ms=6102.884 gpu_ms=6102.884 PASS'
  'PL-SPIN-RUN 1 RESULT pass=3 fail=0 exit=4 device="Mali-G610 MC4"'
  'PL-SPIN-ERR 1 ERROR: vkWaitForFences -> VK_ERROR_DEVICE_LOST (-4)'
  'PL-SPIN-EXIT 1 4'
)
$spinLong = 'PL-SPIN-RUN 2 TEST long attempt=1 run=1 iters=6498912 wgs=1 wg_ms=812.441 gpu_ms=812.441 PASS'

# 1. 上一次上板那一次 scan.txt 的原文：窗口没有负载的行，四条判据与两条新判据都判红。
$scanBoard = @(
  'PL-STAGE ok'
  'PL-SCAN gens=1 mb=43 window=last'
  'PL-SUSP total=5 band=0 min=128 max=417'
  'PL-ESC lines=0 early=0 over900=0 limit900=0'
  'PL-DIAG kills=0 diag=0 inflight=0 notcounted=0'
  'PL-YIELD yield=0 renew=0 renewres=0 probe=0 passed=0'
  'PL-REQ timeouts=0 statusnotacked=0'
  'PL-PREEMPT requests=0 ack_preempt=0 ack_probe=0 ack_room=5 ack_other=0'
  'exit=0'
)
$rows = Invoke-Slice 'preempt-load' $scanBoard $spinOk
foreach ($id in 'scan-window', 'readings-work', 'suspend-async', 'jobtimeout-yield', 'ack-timer') {
  Check-Verdict $rows $id 'FAIL' "the last board reading fails $id"
}
# PL-DIAG 那一族归 preempt-mid（preempt-load 的几次上板都没有作业超时杀组，把它当这一片的判据只会让这一片永远红）：
# 这一片只记录。
Check-Verdict $rows 'suspend-inflight' 'INFO' 'the PL-DIAG line is recorded only in preempt-load'
Check-Verdict $rows 'ack-no-timeout' 'PASS' 'the last board reading has no start, resume or terminate request timeout'
Check-Verdict $rows 'preempt' 'INFO' 'the PL-PREEMPT line is recorded only in this slice'

# 2. 同一批负载按每一步的 klog 数出来的读数（64 条确认 128～6549 µs、10 条落在 2.1～15 ms、1 条 1715640 µs 到 1.7 s
#    上限升级、2 条资源续期、1 次抢占探测）。三条判据绿；诊断那一族仍是 0（那一次没有作业超时杀组）。
$scanLoad = @(
  'PL-STAGE ok'
  'PL-SCAN gens=4 mb=120 window=mark incomplete=0 gen=0'
  'PL-SUSP total=64 band=10 min=128 max=6549'
  'PL-ESC lines=1 early=0 over900=1 limit900=0'
  'PL-DIAG kills=0 diag=0 inflight=0 notcounted=0'
  'PL-YIELD yield=3 renew=0 renewres=2 probe=1 passed=0'
  'PL-REQ timeouts=0 statusnotacked=0'
  'PL-PREEMPT requests=0 ack_preempt=0 ack_probe=0 ack_room=64 ack_other=0'
  'PL-READ escalate [ 7032.845748] E sched: CSG 0 suspend request not acked (group 4140, origin 10, field Ack 20000031 req 20000032, 1715640 us, limit 1700000 us): escalated to terminate this CSG'
  'PL-READ probe [ 7031.130097] I sched: job timeout probe: group 4140 CSG 0 queue 5 no progress for 2003 ms'
  $spinLong
)
$rows = Invoke-Slice 'preempt-load' $scanLoad $spinOk
foreach ($id in 'scan-window', 'readings-work', 'suspend-async', 'jobtimeout-yield', 'ack-timer', 'ack-no-timeout', 'spin-solo') {
  Check-Verdict $rows $id 'PASS' "the load reading passes $id"
}
Check-Verdict $rows 'suspend-inflight' 'INFO' 'the load reading records the diagnostic line, which preempt-mid judges'
Check-Verdict $rows 'readings' 'INFO' 'the raw samples are recorded'

# 3. 诊断行按驱动原文：driver\submit.c 的 `in slot %llu ms = runnable %llu ms + suspend request in flight %llu ms
#    (%llu ms of it not counted against the timeout)`（第一处没有括号）。有这一行时 suspend-inflight 判绿。
$scanDiag = $scanLoad + @(
  'PL-DIAG kills=1 diag=1 inflight=1 notcounted=1'
  'PL-READ diag [ 7100.000000] W sched: job timeout diag #1: group 4210 queue 5 since its last progress: in slot 2004 ms = runnable 1204 ms + suspend request in flight 800 ms (800 ms of it not counted against the timeout), 3 suspends; CS instruction pointer between suspends: moved 1 unchanged 2 (last ffff0000); deadline renewed 0 time(s) while another queue of the group could run, 0 time(s) while another group held the endpoint, preemption probe passed 0 time(s)'
)
$rows = Invoke-Slice 'preempt-load' $scanDiag $spinOk
Check-Verdict $rows 'suspend-inflight' 'INFO' 'the diagnostic line is recorded here and judged by preempt-mid (preempt-diag)'

# 3b. 这一条正则与驱动原文对得上，两个捕获组就是 PL-DIAG 要的 inflight 与 notcounted。
$diagPats = @([regex]::Matches($text, "if \(\`$line -match '(?<p>[^']*job timeout diag[^']*)'\)") | ForEach-Object { $_.Groups['p'].Value })
Check (@($diagPats).Count -eq 2) "both slices carry a pattern for the diagnostic line (got $(@($diagPats).Count) occurrence(s))"
$diagPat = @($diagPats | Sort-Object -Unique)
Check ($diagPat.Count -eq 1) "the two patterns are the same text (got $($diagPat.Count) distinct)"
$p0 = "$($diagPat[0])"
Check ($p0.Contains('in flight (\d+) ms \(')) "the pattern wants the in-flight time without a bracket, as the driver writes it (pattern: $p0)"
$diagText = '[ 7100.000000] W sched: job timeout diag #1: group 4210 queue 5 since its last progress: in slot 2004 ms = runnable 1204 ms + suspend request in flight 800 ms (800 ms of it not counted against the timeout), 3 suspends'
$diagHit = [regex]::Match($diagText, $p0)
Check ($diagHit.Success) "the diagnostic pattern matches the line driver/submit.c writes (pattern: $p0)"
Check ($diagHit.Groups[1].Value -ceq '800' -and $diagHit.Groups[2].Value -ceq '800') "the two capture groups are the in-flight and the not-counted milliseconds (got $($diagHit.Groups[1].Value) and $($diagHit.Groups[2].Value))"

# 4. preempt-mid：有抢占请求时四条判据判绿；requests=0（上一次上板那一次的样子）时主判据判红。
$midOk = @(
  'PL-SCAN gens=2 mb=18 window=mark incomplete=0 gen=0'
  'PL-SUSP total=12 band=4 min=181 max=903112'
  'PL-ESC lines=2 early=0 over900=2 limit900=1'
  'PL-DIAG kills=1 diag=1 inflight=1 notcounted=1'
  'PL-PREEMPT requests=7 ack_preempt=5 ack_probe=0 ack_room=2 ack_other=0'
  'PL-READ preempt [ 8021.000000] I preempt: request 4711: held 0 partial / 1 not started / 0 already done / 0 paging, 0 dropped; 1 group(s) asked to suspend, 0 kept running'
)
$rows = Invoke-Slice 'preempt-mid' $midOk @($spinLong)
foreach ($id in 'scan-window', 'readings-work', 'preempt-requests', 'preempt-esc', 'preempt-diag', 'spin-long') {
  Check-Verdict $rows $id 'PASS' "the preempt-mid reading passes $id"
}
$midNo = @($midOk | ForEach-Object { if ($_ -match '^PL-PREEMPT ') { 'PL-PREEMPT requests=0 ack_preempt=0 ack_probe=0 ack_room=12 ack_other=0' } else { $_ } })
$rows = Invoke-Slice 'preempt-mid' $midNo @($spinLong)
Check-Verdict $rows 'preempt-requests' 'FAIL' 'no preemption request fails preempt-requests'
Check-Verdict $rows 'scan-window' 'PASS' 'the window criterion still passes'
$rows = Invoke-Slice 'preempt-mid' $midOk @('PL-SPIN-RUN 1 TEST long attempt=1 run=1 iters=1030 wgs=1 wg_ms=0.126 gpu_ms=989.670 PASS')
Check-Verdict $rows 'spin-long' 'FAIL' 'a 0.126 ms workgroup fails spin-long'

# 5. 四个步骤脚本（mark 两份、scan 两份、spin 一份）都必须是合法的 PowerShell：这里只解析，不执行。
$scripts = @()
foreach ($slice in @($spec.Slices)) {
  if ($null -eq $slice) { continue }
  $name = "$($slice['Slice'])"
  if (@('preempt-load', 'preempt-mid') -cnotcontains $name) { continue }
  foreach ($st in @($slice['Steps'])) {
    if ($null -eq $st) { continue }
    foreach ($a in @($st['Args'])) {
      if ($null -eq $a -or "$a" -notmatch '\S') { continue }
      $scripts += [pscustomobject]@{ Slice = $name; Step = "$($st['Name'])"; Text = "$a" }
    }
  }
}
Check ($scripts.Count -ge 5) "both slices hand at least five step scripts to PowerShell (got $($scripts.Count))"
foreach ($sc in $scripts) {
  $errs = $null
  $null = [System.Management.Automation.Language.Parser]::ParseInput($sc.Text, [ref]$null, [ref]$errs)
  $first = @($errs) | Select-Object -First 1
  $msg = if ($first) { "line $($first.Extent.StartLineNumber): $($first.Message)" } else { '' }
  Check (@($errs).Count -eq 0) "the $($sc.Step) script of $($sc.Slice) parses ($msg)"
}

# 6. Wait-Calibrated 必须用共享读打开正在被写入的 stdout 文件：持写锁的句柄未关闭时也要立刻命中校准行。
#    反向变异改回 [IO.File]::ReadAllText 时共享冲突被 catch 吞掉，一直等到超时打红。
$spinSc = @($scripts | Where-Object { $_.Slice -ceq 'preempt-mid' -and $_.Step -ceq 'spin' -and $_.Text.Contains('function Wait-Calibrated') } | Select-Object -First 1)
Check (@($spinSc).Count -eq 1) "found the preempt-mid spin step script for the Wait-Calibrated check"
if (@($spinSc).Count -eq 1) {
  $toks = $null
  $perrs = $null
  $ast = [System.Management.Automation.Language.Parser]::ParseInput($spinSc.Text, [ref]$toks, [ref]$perrs)
  $fn = @($ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -ceq 'Wait-Calibrated' }, $true)) | Select-Object -First 1
  Check ($null -ne $fn) "the spin script defines Wait-Calibrated"
  if ($null -ne $fn) {
    Invoke-Expression $fn.Extent.Text
    $live = Join-Path $WorkDir 'wait-calibrated-live.txt'
    $fs = [IO.FileStream]::new($live, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
    try {
      $bytes = [Text.Encoding]::ASCII.GetBytes("calibration attempt 1`n")
      $fs.Write($bytes, 0, $bytes.Length)
      $fs.Flush()
      $sw = [Diagnostics.Stopwatch]::StartNew()
      $hit = Wait-Calibrated $live 1000
      $sw.Stop()
      Check ($hit -and $sw.ElapsedMilliseconds -lt 700) "Wait-Calibrated hits the calibration line while the writer handle is still open (hit $hit, $($sw.ElapsedMilliseconds) ms)"
    } finally {
      $fs.Dispose()
    }
  }
}

# 7. ack-timer 亚节拍口径（1..14999 us）：从 preempt-load 的 mark 脚本里抽出真实的 pl-scan.ps1 的 Add-Lines，
#    喂 12-18 板上真实亚毫秒确认（149 us、1776 us）与边界（0 us、15000 us），确认亚毫秒确认计入 band 而 >= 15 ms / 0 us 不计入；
#    同时核对 preempt-mid 的 scan 使用同一亚节拍口径、spin 阶段 B 用 4096 WG + 单轮轻短提交避免二次抢占撞车。
$markSc = @($scripts | Where-Object { $_.Slice -ceq 'preempt-load' -and $_.Step -ceq 'mark' -and $_.Text.Contains('function Add-Lines') } | Select-Object -First 1)
Check (@($markSc).Count -eq 1) "found the preempt-load mark script carrying pl-scan.ps1"
if (@($markSc).Count -eq 1) {
  $mToks = $null
  $mErrs = $null
  $mAst = [System.Management.Automation.Language.Parser]::ParseInput($markSc.Text, [ref]$mToks, [ref]$mErrs)
  $assignS = @($mAst.FindAll({
      param($n)
      $n -is [System.Management.Automation.Language.AssignmentStatementAst] -and
      $n.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
      $n.Left.VariablePath.UserPath -ceq 's'
    }, $true)) | Select-Object -First 1
  Check ($null -ne $assignS) "the mark script defines `$s for pl-scan.ps1"
  if ($null -ne $assignS) {
    $scanLines = Invoke-Expression $assignS.Right.Extent.Text
    $plScanText = ($scanLines -join "`n")
    $pToks = $null
    $pErrs = $null
    $pAst = [System.Management.Automation.Language.Parser]::ParseInput($plScanText, [ref]$pToks, [ref]$pErrs)
    Check (@($pErrs).Count -eq 0) "extracted pl-scan.ps1 parses cleanly"
    $addFn = @($pAst.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -ceq 'Add-Lines' }, $true)) | Select-Object -First 1
    Check ($null -ne $addFn) "pl-scan.ps1 defines Add-Lines"
    if ($null -ne $addFn) {
      Invoke-Expression $addFn.Extent.Text
      $acc = @{
        counts  = @{ total = 0L; band = 0L; min = [long]::MaxValue; max = 0L; esc = 0L; early = 0L; over900 = 0L; limit900 = 0L; kills = 0L; diag = 0L; inflight = 0L; notcounted = 0L; renew = 0L; renewres = 0L; probe = 0L; passed = 0L; reqto = 0L; statna = 0L; preq = 0L; apre = 0L; aprobe = 0L; aroom = 0L; aoth = 0L }
        samples = @()
      }
      $sampleLines = @(
        '[  100.000001] I sched: group 4001 suspended: CSG 0 AS 1, origin 01, ack 149 us'
        '[  100.000002] I sched: group 4002 suspended: CSG 0 AS 1, origin 01, ack 1776 us'
        '[  100.000003] I sched: group 4003 suspended: CSG 0 AS 1, origin 01, ack 14999 us'
        '[  100.000004] I sched: group 4004 suspended: CSG 0 AS 1, origin 01, ack 15000 us'
        '[  100.000005] I sched: group 4005 suspended: CSG 0 AS 1, origin 01, ack 0 us'
      ) -join "`n"
      Add-Lines $acc $sampleLines
      Check ([long]$acc['counts']['total'] -eq 5L) "Add-Lines counts all 5 suspend ack lines (got $($acc['counts']['total']))"
      Check ([long]$acc['counts']['band'] -eq 3L) "Add-Lines counts sub-tick acks 149/1776/14999 us in band and excludes 0/15000 us (got $($acc['counts']['band']))"
    }
  }
}
$midScanSc = @($scripts | Where-Object { $_.Slice -ceq 'preempt-mid' -and $_.Step -ceq 'scan' -and $_.Text.Contains('PL-SUSP') } | Select-Object -First 1)
Check (@($midScanSc).Count -eq 1) "found the preempt-mid scan step script"
if (@($midScanSc).Count -eq 1) {
  Check ($midScanSc.Text.Contains('$a -ge 1 -and $a -le 14999')) "preempt-mid scan uses the same 1..14999 us sub-tick band criterion"
}
if (@($spinSc).Count -eq 1) {
  Check ($spinSc.Text.Contains("'-long-wgs', '4096'")) "preempt-mid stage B uses 4096 workgroups so each wave finishes cleanly under 900 ms"
  Check ($spinSc.Text.Contains("'-Contexts', '2', '-Submits', '4'")) "preempt-mid stage B triggers one light short-submit round so job timeout fires before suspend timeout"
}

if ($script:bad -eq 0) { "TEST-PRMT-PREEMPT-LOAD: PASS ($script:n checks)"; exit 0 }
"TEST-PRMT-PREEMPT-LOAD: FAIL ($script:bad of $script:n checks)"
exit 1
