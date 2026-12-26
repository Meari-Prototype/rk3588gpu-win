# test-tdr-quiet.ps1：TDR 挂死两片的 TdrDelay 前提读数（tools\host\tdr-quiet.ps1 与切片里 Extract quiet 的 Premise）的回归自测，
# 电脑上运行，不连开发板。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：KMD-RCV-TDR
<#
  用法：pwsh -NoProfile -File tools\ci\test\test-tdr-quiet.ps1 [-WorkDir <空目录>]
  切片：docs\kmd\recovery\tdr\board-checks.psd1 的 softreset-fail-hard-reset、docs\kmd\recovery\engine-reset\board-checks.psd1
  的 last-aborted。两片在 tdr/hang 一步之后加一步 host-run quiet（tdr-quiet.ps1 读那一步取回的内核日志，写一行
  TDR-QUIET tdr=<0|1> maxgap_ms=<n> preempts=<n> resubs=<n> …），Extract quiet 只在前提成立（tdr=1 或 maxgap_ms ≥ 2000）
  时取到一项；取不到时判 INVALID premise.quiet，ForEach 它的复位判据不出行。
  夹具 tools\ci\test\fixture\kmd-tdrq\（开发板实测证据；内核日志只留 KLOGR 头与下列各行，行的字节原样，其余步骤输出整份原样）：
    tdr-1225  2026-12-25 那批的 KMD-RCV-TDR:softreset-fail-hard-reset（通过的一次）
    tdr-1226  2026-12-26 那批的 KMD-RCV-TDR:softreset-fail-hard-reset（判 FAIL 的一次）
    eng-1226  2026-12-26 同一批的 KMD-RCV-ENG:last-aborted（同包 10:53 整板重启之后通过的一次）
    内核日志留下的行：挂死组首次提交 (group G, #1)、resubmission fence、ddi: preempt fence、QueryDependentEngineGroup、
    tdr: ResetFromTimeout、sched: job timeout: group，以及两片判据读的复位行（注入、脉冲、断电再上电、重载、MCU 启动、
    RestartFromTimeout done、Failed to boot MCU、leftover、tdr: ResetEngine、sched: engine-reset group）。窗口与读数只用
    这些行，判据要的行也都在，所以读数与判定同整份日志一致（整份日志上的读数写在下面每条期望的说明里）。
  核对：
    1. 读数：三份日志各读一次（12-25 tdr=1 2037 ms；12-26 tdr=0 968 ms、29 次 preempt fence、26 次重提交、终点是作业
       超时杀组；last-aborted tdr=1 2052 ms）；读不到日志、没有首次提交、作业超时的续期行不算终点、开机边界与日志末尾
       作终点、tdr: ResetFromTimeout 作终点各一条构造的日志。12-26 按含 ddi: preempt fence 的口径是 968 ms：
       只算重提交时最长是 969 ms（37175.588641 → 37176.557659），其间 37176.556910 有一行 ddi: preempt fence。
    2. 经运行器的 host-run（board-exec.ps1 的 Invoke-BoardHostRun，按 tools\host\registry.psd1 登记名起 pwsh）跑一次，
       证据目录里的 quiet.txt 是读数一行加 exit=0。
    3. 判定：12-25 与 last-aborted 全部 PASS、切片 PASS；12-26 只出 INVALID premise.quiet（原文带前提与读到的那一行），
       没有 FAIL，切片 INVALID；同一份证据交给去掉前提的旧写法判 FAIL（inject 等）；tdr=0 而 maxgap_ms ≥ 2000（构造）
       时前提成立，照旧 FAIL；读数 none 判 INVALID；门槛 1999/2000 两边；last-aborted 读 12-26 那份没有复位的日志时判
       INVALID、reset 不取（aborted 出 SKIP）、没有 FAIL。
    4. 两片的步骤：quiet 是 host-run，程序 tdr-quiet.ps1 已登记、能解析到 tools\host\ 下，紧跟在取内核日志的那一步之后，
       参数读的就是那一步的 <步骤>-klog.txt。
  末行：TEST-TDR-QUIET: PASS (<n> checks) 或 TEST-TDR-QUIET: FAIL (<m> of <n> checks)。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) ('test-tdr-quiet-' + (Get-Date -Format 'yyyyMMdd-HHmmss')))
)
Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
. (Join-Path $root 'tools\ci\lib\board-checks.ps1')
. (Join-Path $root 'tools\ci\lib\board-exec.ps1')
$tool = Join-Path $root 'tools\host\tdr-quiet.ps1'
$fix = Join-Path $PSScriptRoot 'fixture\kmd-tdrq'
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$WorkDir = (Resolve-Path -LiteralPath $WorkDir).Path

$script:n = 0
$script:bad = 0
function Check([bool]$Ok, [string]$What, [string]$Got = '') {
  $script:n++
  if (-not $Ok) { $script:bad++; "FAIL $What$(if ($Got) { " :: got $Got" })" }
}

# 读数：在本进程里调用脚本（与 host-run 起的 pwsh -File 是同一份脚本）。
function Get-Quiet([string]$Path) { @(& $tool -Path $Path) -join ' | ' }
function Save-Lines([string]$Name, [string[]]$Lines) {
  $p = Join-Path $WorkDir $Name
  New-Item -ItemType Directory -Force (Split-Path $p -Parent) | Out-Null
  [IO.File]::WriteAllText($p, (($Lines -join "`n") + "`n"))
  $p
}

# ---- 1. 读数 ----
$q1225 = Get-Quiet (Join-Path $fix 'tdr-1225\tdr-klog.txt')
Check ($q1225 -ceq 'TDR-QUIET tdr=1 maxgap_ms=2037 preempts=20 resubs=20 group=4105 end=query gap_lines=42-43') `
  '12-25 tdr-klog: tdr=1, 2037 ms from the last resubmission (320.634721) to QueryDependentEngineGroup (322.672119)' $q1225
$q1226 = Get-Quiet (Join-Path $fix 'tdr-1226\tdr-klog.txt')
Check ($q1226 -ceq 'TDR-QUIET tdr=0 maxgap_ms=968 preempts=29 resubs=26 group=4106 end=timeout gap_lines=12-13') `
  '12-26 tdr-klog: tdr=0, 968 ms at most, 26 resubmissions, ended by the 5 s job timeout of group 4106' $q1226
$qEng = Get-Quiet (Join-Path $fix 'eng-1226\hang-klog.txt')
Check ($qEng -ceq 'TDR-QUIET tdr=1 maxgap_ms=2052 preempts=18 resubs=18 group=4104 end=query gap_lines=39-40') `
  '12-26 last-aborted hang-klog: tdr=1, 2052 ms from the last resubmission (149.624935) to QueryDependentEngineGroup (151.676609)' $qEng
$q = Get-Quiet (Join-Path $WorkDir 'no-such-klog.txt')
Check ($q -like 'TDR-QUIET none: no kernel log at *') 'a missing kernel log reads none' $q

# 构造的日志：行的写法照 driver\ddi_submit.c、submit.c、ddi.c、ddi_tdr.c 的格式串。
$sub1 = '[  100.000000] I ddi: submit fence 10 context FFFF000000000001 (group 4200, #1) flags 0x0 dma va 10000 size 24; private FFFF000000000002 kmd 336 umd 336 head 00000001534b4752; pid 0000000000000004'
$resub = { param([string]$T, [int]$F) "[  $T] I preempt: resubmission fence $F on wddm group 4200 takes over held fence $($F - 1) (partially executed: the group resumes where it was suspended); 0 still held, no new job, ring not rewritten" }
$pre = { param([string]$T, [int]$F) "[  $T] I ddi: preempt fence $F node 0: request handed to the scheduler" }
$renew = '[  103.000000] I sched: job timeout: group 4200 CSG 2 queue 0 waits in SYNC_WAIT with no progress for 3000 ms while queue(s) 00 of the same group can still run (in flight 01, idle 00, blocked 01, executing 00): progress is judged per group, deadline renewed by 5000 ms, renewal 1 of this queue (renewal #1)'
$kill = '[  105.000000] W sched: job timeout: group 4200 CSG 2 queue 0 seqno 1..1, extract 28 insert 80, blocked reason 3 scoreboards 00000000, idle 00 blocked 01, waited 5000 ms, suspends 1, deadline 1050000000 (100 ns); killing the group'
$p = Save-Lines 'synth\nofirst-klog.txt' @('KLOGR from 0 of 10', '[  100.000000] I ddi: submit fence 10: 1 queue submission(s), q[0] index 0 stream 10000+24 flush 0 (#1)')
$q = Get-Quiet $p
Check ($q -like 'TDR-QUIET none: no first submission of a group*in 2 lines of nofirst-klog.txt') 'a log without a first submission reads none' $q
$p = Save-Lines 'synth\renew-klog.txt' @('KLOGR from 0 of 10', $sub1, (& $pre '100.400000' 1), (& $resub '100.500000' 11), $renew, $kill)
$q = Get-Quiet $p
Check ($q -ceq 'TDR-QUIET tdr=0 maxgap_ms=4500 preempts=1 resubs=1 group=4200 end=timeout gap_lines=4-6') `
  'a job-timeout renewal line (same prefix, no killing the group) is not the end of the window' $q
$p = Save-Lines 'synth\eof-klog.txt' @('KLOGR from 0 of 10', $sub1, (& $resub '100.500000' 11), '[  101.250000] I sched: stall kick #64: doorbell 0 (group 4200 queue 0 no progress for 750 ms; firmware re-evaluates SYNC_WAIT)')
$q = Get-Quiet $p
Check ($q -ceq 'TDR-QUIET tdr=0 maxgap_ms=750 preempts=0 resubs=1 group=4200 end=eof gap_lines=3-4') 'without an end line the last timestamped line ends the window' $q
$p = Save-Lines 'synth\boot-klog.txt' @('KLOGR from 0 of 10', $sub1, (& $resub '100.500000' 11), '[  101.000000] I sched: stall kick #64: doorbell 0 (group 4200 queue 0 no progress for 500 ms; firmware re-evaluates SYNC_WAIT)', 'KLOGR boot: the timestamp went back from 101.000000 to 3.000000', '[    3.000000] I rk3588gpu 30.26.1226.941 loaded (')
$q = Get-Quiet $p
Check ($q -ceq 'TDR-QUIET tdr=0 maxgap_ms=500 preempts=0 resubs=1 group=4200 end=boot gap_lines=2-3') 'a boot boundary ends the window at the last line before it' $q
$p = Save-Lines 'synth\reset-klog.txt' @('KLOGR from 0 of 10', $sub1, (& $pre '100.100000' 1), '[  102.300000] E tdr: ResetFromTimeout: engine 1, HwState FW_RUNNING, fence submitted 10 completed 9', $kill)
$q = Get-Quiet $p
Check ($q -ceq 'TDR-QUIET tdr=1 maxgap_ms=2200 preempts=1 resubs=0 group=4200 end=reset gap_lines=3-4') 'tdr: ResetFromTimeout ends the window with tdr=1' $q

# ---- 2. 经运行器的 host-run 跑一次 ----
$hrDir = Join-Path $WorkDir 'hostrun'
New-Item -ItemType Directory -Force $hrDir | Out-Null
Copy-Item -LiteralPath (Join-Path $fix 'tdr-1226\tdr-klog.txt') -Destination (Join-Path $hrDir 'tdr-klog.txt')
$tdrSpec = Import-BoardSpec (Join-Path $root 'docs\kmd\recovery\tdr\board-checks.psd1')
$engSpec = Import-BoardSpec (Join-Path $root 'docs\kmd\recovery\engine-reset\board-checks.psd1')
$tdrSlice = @($tdrSpec.Slices | Where-Object { $_.Key -ceq 'KMD-RCV-TDR:softreset-fail-hard-reset' })[0]
$engSlice = @($engSpec.Slices | Where-Object { $_.Key -ceq 'KMD-RCV-ENG:last-aborted' })[0]
$quietStep = @($tdrSlice.Steps | Where-Object { $_.Name -ceq 'quiet' })[0]
$said = [Collections.Generic.List[string]]::new()
$sayFn = { param($r) $said.Add("$($r.Verdict) $($r.Id): $($r.Text)") }.GetNewClosure()
$hOk = Invoke-BoardHostRun -Spec $tdrSlice -Inst ([pscustomobject]@{ Name = 'quiet'; Step = $quietStep }) -Facts @{} -Dir $hrDir -Evidence $WorkDir -Say $sayFn -HostRoot $root
$hrOut = @(if (Test-Path -LiteralPath (Join-Path $hrDir 'quiet.txt')) { [IO.File]::ReadAllLines((Join-Path $hrDir 'quiet.txt')) })
Check ($hOk -and $said.Count -eq 0) 'host-run of tdr-quiet.ps1 is accepted by the registry and runs' "ok=$hOk said=$($said -join ' | ')"
Check (($hrOut -join ' | ') -ceq 'TDR-QUIET tdr=0 maxgap_ms=968 preempts=29 resubs=26 group=4106 end=timeout gap_lines=12-13 | exit=0') `
  'host-run writes quiet.txt: the reading line and exit=0' ($hrOut -join ' | ')

# ---- 3. 判定 ----
function Invoke-Judge($Slice, [hashtable]$Files) {
  $resolve = {
    param($inst, $kind)
    $k = if ($kind -eq 'klog') { "${inst}:klog" } else { "$inst" }
    if ($Files.ContainsKey($k)) { $Files[$k] } else { Join-Path $WorkDir 'absent-evidence.txt' }
  }.GetNewClosure()
  $rows = @(Invoke-BoardChecks -Spec $Slice -Facts @{} -Resolve $resolve | ForEach-Object { $_ })
  $v = Get-BoardSliceVerdict -Lines $rows -Checks $rows
  [pscustomobject]@{ Rows = $rows; Lines = @($rows | ForEach-Object { Format-BoardLine $_ }); Verdict = $v.Verdict }
}
function Save-Quiet([string]$Name, [string]$KlogPath) {
  Save-Lines "quiet\$Name.txt" (@(& $tool -Path $KlogPath) + @('exit=0'))
}
function Get-TdrFiles([string]$Case, [string]$KlogPath) {
  $d = Join-Path $fix $Case
  @{ 'armed' = (Join-Path $d 'armed.txt'); 'tdr' = (Join-Path $d 'tdr.txt'); 'tdr:klog' = $KlogPath
     'quiet' = (Save-Quiet "tdr-$Case-$(Split-Path $KlogPath -Leaf)" $KlogPath); 'again' = (Join-Path $d 'again.txt') }
}
$resetIds = 'inject|hardreset|pulse|cycle|reload|boot|resetdone|restartdone'
$tdrPre = 'KMD-RCV-TDR:softreset-fail-hard-reset'

$j = Invoke-Judge $tdrSlice (Get-TdrFiles 'tdr-1225' (Join-Path $fix 'tdr-1225\tdr-klog.txt'))
Check ($j.Verdict -ceq 'PASS') '12-25: the slice passes with the premise reading' "$($j.Verdict): $($j.Lines -join ' | ')"
Check (@($j.Lines | Where-Object { $_ -match "^PASS $tdrPre\.($resetIds): " }).Count -eq 8) '12-25: the eight reset checks are judged and pass' ($j.Lines -join ' | ')
Check (@($j.Lines | Where-Object { $_ -match "^INFO $tdrPre\.quiet: .*TDR-QUIET tdr=1 maxgap_ms=2037 " }).Count -eq 1) '12-25: the TDR-QUIET line is reported as INFO' ($j.Lines -join ' | ')

$klog1226 = Join-Path $fix 'tdr-1226\tdr-klog.txt'
$j = Invoke-Judge $tdrSlice (Get-TdrFiles 'tdr-1226' $klog1226)
$prem = @($j.Lines | Where-Object { $_ -match "^INVALID $tdrPre\.premise\.quiet: " })
Check ($j.Verdict -ceq 'INVALID') '12-26: the slice is INVALID, not FAIL' "$($j.Verdict): $($j.Lines -join ' | ')"
Check (@($j.Lines | Where-Object { $_ -match '^FAIL ' }).Count -eq 0) '12-26: no FAIL line' ($j.Lines -join ' | ')
Check ($prem.Count -eq 1 -and $prem[0].Contains('TdrDelay premise does not hold (the desktop is active)') -and $prem[0].Contains('TDR-QUIET tdr=0 maxgap_ms=968 preempts=29 resubs=26')) `
  '12-26: the premise line says why and quotes the reading' ($prem -join ' | ')
Check (@($j.Lines | Where-Object { $_ -match "^\S+ $tdrPre\.($resetIds): " }).Count -eq 0) '12-26: the reset checks give no line' ($j.Lines -join ' | ')
Check (@($j.Lines | Where-Object { $_ -match "^PASS $tdrPre\.usable: " }).Count -eq 1) '12-26: the device-usable check is still judged (RESULT PASS)' ($j.Lines -join ' | ')

# 去掉前提的旧写法（没有 Extract、判据不 ForEach）：同一份证据判 FAIL，正是 2026-12-26 开发板实测时的判定。
$old = @{} + $tdrSlice
$old.Remove('Extract')
$old['Checks'] = @($tdrSlice.Checks | ForEach-Object { $c = @{} + $_; $c.Remove('ForEach'); $c })
$j = Invoke-Judge $old (Get-TdrFiles 'tdr-1226' $klog1226)
Check ($j.Verdict -ceq 'FAIL' -and @($j.Lines | Where-Object { $_ -match "^FAIL $tdrPre\.inject: " }).Count -eq 1) `
  '12-26 without the premise: the old checks fail on the missing injection line' "$($j.Verdict): $($j.Lines -join ' | ')"

# tdr=0 而 maxgap_ms ≥ 2000（构造：首次提交之后 0.5 s 一次重提交，5 s 作业超时）：前提成立，复位判据照常判，读不到注入行照旧 FAIL。
$p = Save-Lines 'synth\long-klog.txt' @('KLOGR from 0 of 10', $sub1, (& $resub '100.500000' 11), $kill)
$j = Invoke-Judge $tdrSlice (Get-TdrFiles 'tdr-1226' $p)
Check ($j.Verdict -ceq 'FAIL' -and @($j.Lines | Where-Object { $_ -match "^FAIL $tdrPre\.inject: " }).Count -eq 1 -and
  @($j.Lines | Where-Object { $_ -match "^INVALID $tdrPre\.premise" }).Count -eq 0) `
  'tdr=0 with maxgap_ms 4500: the premise holds and the slice fails as before' "$($j.Verdict): $($j.Lines -join ' | ')"

# 读数 none（日志里没有首次提交）：前提不成立，判 INVALID。
$p = Save-Lines 'synth\none-klog.txt' @('KLOGR from 0 of 10', $kill)
$j = Invoke-Judge $tdrSlice (Get-TdrFiles 'tdr-1226' $p)
Check ($j.Verdict -ceq 'INVALID' -and @($j.Lines | Where-Object { $_ -match "^INVALID $tdrPre\.premise\.quiet: .*TDR-QUIET none: " }).Count -eq 1) `
  'a none reading is an INVALID premise that quotes the reason' "$($j.Verdict): $($j.Lines -join ' | ')"

# 门槛两边：maxgap_ms 1999 不成立，2000 成立（tdr=0）。
foreach ($pair in @(@(1999, 'INVALID'), @(2000, 'FAIL'), @(10015, 'FAIL'))) {
  $files = Get-TdrFiles 'tdr-1226' $klog1226
  $files['quiet'] = Save-Lines "quiet\gate-$($pair[0]).txt" @("TDR-QUIET tdr=0 maxgap_ms=$($pair[0]) preempts=3 resubs=3 group=4106 end=timeout gap_lines=1-2", 'exit=0')
  $j = Invoke-Judge $tdrSlice $files
  Check ($j.Verdict -ceq $pair[1]) "tdr=0 maxgap_ms=$($pair[0]): the slice is $($pair[1])" "$($j.Verdict): $($j.Lines -join ' | ')"
}

# last-aborted：12-26 通过的一次全部 PASS。
$engPre = 'KMD-RCV-ENG:last-aborted'
function Get-EngFiles([string]$KlogPath) {
  $d = Join-Path $fix 'eng-1226'
  @{ 'hang' = (Join-Path $d 'hang.txt'); 'hang:klog' = $KlogPath
     'quiet' = (Save-Quiet "eng-$(Split-Path (Split-Path $KlogPath -Parent) -Leaf)-$(Split-Path $KlogPath -Leaf)" $KlogPath); 'again' = (Join-Path $d 'again.txt') }
}
$j = Invoke-Judge $engSlice (Get-EngFiles (Join-Path $fix 'eng-1226\hang-klog.txt'))
Check ($j.Verdict -ceq 'PASS') 'last-aborted 12-26: the slice passes with the premise reading' "$($j.Verdict): $($j.Lines -join ' | ')"
Check (@($j.Lines | Where-Object { $_ -match "^PASS $engPre\.(done|aborted|noescalate|nofail|usable): " }).Count -eq 5) `
  'last-aborted 12-26: done, aborted, noescalate, nofail and usable pass' ($j.Lines -join ' | ')
Check (@($j.Lines | Where-Object { $_ -match "^INFO $engPre\.quiet: .*TDR-QUIET tdr=1 maxgap_ms=2052 " }).Count -eq 1) 'last-aborted 12-26: the TDR-QUIET line is reported as INFO' ($j.Lines -join ' | ')
# 同一块板、桌面有活动时的那份日志（12-26 tdr 一步，没有 ResetEngine）当作 hang 一步的：前提不成立，判 INVALID，reset 不取。
$j = Invoke-Judge $engSlice (Get-EngFiles $klog1226)
Check ($j.Verdict -ceq 'INVALID' -and @($j.Lines | Where-Object { $_ -match '^FAIL ' }).Count -eq 0) `
  'last-aborted with an active desktop: INVALID and no FAIL (no extract.reset FAIL either)' "$($j.Verdict): $($j.Lines -join ' | ')"
Check (@($j.Lines | Where-Object { $_ -match "^INVALID $engPre\.premise\.quiet: .*maxgap_ms=968" }).Count -eq 1 -and
  @($j.Lines | Where-Object { $_ -match "^SKIP $engPre\.aborted: the TdrDelay premise does not hold" }).Count -eq 1 -and
  @($j.Lines | Where-Object { $_ -match "^\S+ $engPre\.done: " }).Count -eq 0) `
  'last-aborted with an active desktop: premise.quiet INVALID, aborted SKIP, done gives no line' ($j.Lines -join ' | ')

# ---- 4. 两片的步骤 ----
foreach ($pair in @(@($tdrSlice, 'tdr'), @($engSlice, 'hang'))) {
  $sl = $pair[0]; $src = $pair[1]
  $names = @($sl.Steps | ForEach-Object { "$($_.Name)" })
  $qi = [array]::IndexOf($names, 'quiet')
  $qs = $sl.Steps[$qi]
  Check ($qi -gt 0 -and $names[$qi - 1] -ceq $src -and [bool]$sl.Steps[$qi - 1]['KernelLog']) "$($sl.Key): quiet comes right after the $src step, which takes the kernel log" ($names -join ',')
  Check ("$($qs['Action'])" -ceq 'host-run' -and "$($qs['Program'])" -ceq 'tdr-quiet.ps1' -and (@($qs['Args']) -join ' ') -ceq "-Path {evidence}\$src-klog.txt") `
    "$($sl.Key): quiet runs tdr-quiet.ps1 on {evidence}\$src-klog.txt" "$($qs['Action']) $($qs['Program']) $(@($qs['Args']) -join ' ')"
  $res = Resolve-BoardHostProgram -Program "$($qs['Program'])" -Root $root
  Check ($res.Allowed -and $res.FullPath -ceq $tool) "$($sl.Key): tdr-quiet.ps1 is registered and resolves to tools\host\tdr-quiet.ps1" "$($res.Allowed) $($res.FullPath) $($res.Reason)"
  $ex = @($sl.Extract | Where-Object { $_.Name -ceq 'quiet' })
  Check ($ex.Count -eq 1 -and "$($ex[0]['From'])" -ceq 'quiet' -and "$($ex[0]['Premise'])".Contains('the desktop is active')) "$($sl.Key): Extract quiet reads the quiet step and carries the Premise"
}

if ($script:bad -eq 0) { "TEST-TDR-QUIET: PASS ($script:n checks)"; exit 0 }
"TEST-TDR-QUIET: FAIL ($script:bad of $script:n checks)"
exit 1
