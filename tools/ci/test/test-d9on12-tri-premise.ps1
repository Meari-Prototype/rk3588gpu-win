# test-d9on12-tri-premise.ps1：切片 D12-LAYR-ON12:d9on12-groups 的桌面合成前提（tri_live）与 VID-ENG-RST:slow-reset-decode
# 的收尾重启的回归自测，电脑上运行，不连开发板。
# 读 docs\d3d12\system-layers\on12\board-checks.psd1 里 d9on12-groups 的 Extract 与 Checks 原文，把 d3d9probe 2.17 -tri
# 写出的样子写成临时证据，交 tools\ci\lib\board-checks.ps1 的 Invoke-BoardChecks 判，再按 Get-BoardSliceVerdict 取切片
# 判定。出处是 2026-12-26 的开发板实测：同批前一片的手动整卡慢复位留下 dwm 的死组，-tri 四幅读回
# 全对、屏上 8 个点全是 0,0,0。五段：
#   1. 合成在工作、各幅都上屏（tri_screen_pre … live=1，RESULT fail=0，EXIT 0）：tri.result、tri.exit 都 PASS，
#      没有 premise 行，切片 PASS。
#   2. 合成没在工作（live=0，tri_scr_* 八项 FAIL，RESULT fail=8，EXIT 1，即 12-26 那一次的读数）：只出一行 INVALID
#      tri.premise.tri_live，tri.result 与 tri.exit 不出行，切片判 INVALID 而不是 FAIL；别的六组照常 PASS。
#   3. 合成在工作而帧没上屏（live=1，同样 fail=8）：tri.result 与 tri.exit 判 FAIL，切片 FAIL（呈现回归照旧判红）。
#   4. 2.17 以前的探针（没有 tri_screen_pre 行）：premise 判 INVALID，tri.pre 记一行 INFO 写明没有这一行。
#   5. slow-reset-decode 的步骤：末步 restore 是 restart-gpu 且 Finally = $true，排在 device 之后；切片的扰动档是
#      gpu-device；Seconds 比原来的 180 加了 30。
# 末行：TEST-D9ON12-TRI-PREMISE: PASS (<n> checks) 或 TEST-D9ON12-TRI-PREMISE: FAIL (<n> of <m> checks)。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D12-LAYR-ON12
param([string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) ('test-d9on12-tri-premise-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))))
Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'

$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
. (Join-Path $root 'tools\ci\lib\board-checks.ps1')

$specFile = Join-Path $root 'docs\d3d12\system-layers\on12\board-checks.psd1'
$spec = Import-BoardSpec -Path $specFile
$slice = @($spec.Slices | Where-Object { $null -ne $_ -and $_.ContainsKey('Slice') -and "$($_['Slice'])" -ceq 'd9on12-groups' })[0]
if ($null -eq $slice) { throw "board-checks: $specFile has no slice named 'd9on12-groups'" }
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$script:n = 0
$script:bad = 0
function Check([bool]$Ok, [string]$What) {
  $script:n++
  if (-not $Ok) { $script:bad++; "FAIL $What" }
}

$groups = @('clear', 'tri', 'ff', 'states', 'tex', 'const', 'query')
# 内核日志证据的首行是运行器写的 KLOGR 头（判据库按它认这一份是不是内核日志），后面一行普通的 I 行。
$klog = @('KLOGR from 0 of 1234567', '[36230.123456] I ddi: create device FFFFDF8518E90B10 (rt FFFFBC0860B9F820, flags 0x0)')

# d3d9probe 2.17 -9on12 -tri 的输出：头几行与 12-26 那一次相同，第一帧之前一行 tri_screen_pre。
# $pre 为 $null 时不写这一行（2.17 以前的探针）。$onScreen 为假时四幅的屏上两点都是 0,0,0、对应的八项 FAIL。
function New-TriOut([object]$pre, [bool]$onScreen) {
  $o = [Collections.Generic.List[string]]::new()
  $o.Add('session=1')
  $o.Add('d3d9probe 2.17 (tri compositor premise) mode=9on12')
  $o.Add('TEST d3d12_device  PASS hr=0x00000000')
  $o.Add('TEST runtime       PASS hr=0x00000000')
  $o.Add('TEST adapter_enum  PASS')
  $o.Add('TEST tri_tokens    PASS')
  if ($null -ne $pre) {
    $o.Add("  tri_screen_pre: corner=(8,8)@(80,103) = $($pre.px) want ~64,64,64 (tol 4, $($pre.tries) tries in $($pre.ms) ms, before the first Present) live=$($pre.live)")
  }
  $o.Add('  adapter[0]: CreateDeviceEx(HAL, copy, visible) hr=0x00000000 dev=00000184DD934AE0')
  $o.Add('TEST tri_window    PASS hr=0x00000000')
  $o.Add('  tri_display: active_paths=2 primary_dpi=96 primary_px=1920x1080 primary_logical=1920x1080 window_monitor_dpi=96 window_monitor=primary window_dpi=96 (qdc=0; record only, not judged)')
  $o.Add('TEST tri_decl      PASS')
  $fail = 0
  for ($g = 1; $g -le 4; $g++) {
    $o.Add("TEST tri_draw$g     PASS hr=0x00000000")
    $v = if ($onScreen) { 'PASS' } else { $fail += 2; 'FAIL' }
    $o.Add("TEST tri_scr_in$g   $v")
    $o.Add("TEST tri_scr_bg$g   $v")
    if (-not $onScreen) {
      $o.Add("  tri_late[$($g - 1)]: ms=1281 in=(128,145)@(200,240) px=0,0,0 want=0,255,0 prev=64,64,64 corner=(8,8)@(80,103) px=0,0,0 early=miss late=miss verdict=never (diagnostic only, not judged)")
    }
    $o.Add("TEST tri_read$g     PASS")
  }
  $pass = 22 - $fail
  $exit = if ($fail) { 1 } else { 0 }
  $o.Add("RESULT pass=$pass fail=$fail exit=$exit mode=9on12 adapters=2")
  $o.Add("EXIT $exit")
  $o.Add('BG-END exit=0 end 2026-12-26T10:34:58')
  return , $o.ToArray()
}

# 按这一片的 Extract 与 Checks 判；别的六组都是通过的读数。返回结果行（对象）。
function Invoke-Slice([string[]]$TriOut) {
  $files = @{}
  foreach ($g in $groups) {
    $f = Join-Path $WorkDir "$g.txt"
    $lines = if ($g -ceq 'tri') { $TriOut } else { @('session=1', "TEST ${g}_x PASS", 'RESULT pass=8 fail=0 exit=0 mode=9on12 adapters=2', 'EXIT 0') }
    [IO.File]::WriteAllLines($f, [string[]]$lines)
    $files[$g] = $f
    $k = Join-Path $WorkDir "$g-klog.txt"
    [IO.File]::WriteAllLines($k, [string[]]$klog)
    $files["$g`:klog"] = $k
  }
  $resolver = {
    param($inst, $kind)
    $key = "$inst`:$kind"
    if ($files.ContainsKey($key)) { return $files[$key] }
    if ($files.ContainsKey("$inst")) { return $files["$inst"] }
    return (Join-Path $WorkDir 'absent-evidence.txt')
  }.GetNewClosure()
  return , @(Invoke-BoardChecks -Spec $slice -Facts @{} -Resolve $resolver | ForEach-Object { $_ })
}

# 一条判据的判定：没有出一行记 'missing'。
function Get-Verdict([object[]]$Rows, [string]$Id) {
  $hit = @($Rows | Where-Object { "$($_.Id)" -match ('\.' + [regex]::Escape($Id) + '$') })
  if (-not $hit.Count) { return 'missing' }
  return (@($hit | ForEach-Object { "$($_.Verdict)" } | Sort-Object -Unique) -join '+')
}
function Check-Verdict([object[]]$Rows, [string]$Id, [string]$Want, [string]$What) {
  $got = Get-Verdict $Rows $Id
  Check ($got -ceq $Want) "$What (want $Id $Want, got $got; rows: $(@($Rows | ForEach-Object { "$($_.Verdict) $($_.Id)" }) -join ' | '))"
}
function Get-SliceVerdict([object[]]$Rows) {
  $checks = @($Rows | Where-Object { "$($_.Verdict)" -cne 'INFO' })
  (Get-BoardSliceVerdict -Lines $Rows -Checks $checks).Verdict
}

$live = [pscustomobject]@{ px = '64,64,64'; tries = 2; ms = 113; live = 1 }
$dead = [pscustomobject]@{ px = '0,0,0'; tries = 17; ms = 1004; live = 0 }

# 1. 合成在工作、各幅都上屏。
$rows = Invoke-Slice (New-TriOut $live $true)
Check-Verdict $rows 'tri.result' 'PASS' 'a live compositor and frames on screen pass tri.result'
Check-Verdict $rows 'tri.exit' 'PASS' 'exit code 0 passes tri.exit'
Check-Verdict $rows 'tri.klog' 'PASS' 'a clean kernel log passes tri.klog'
Check-Verdict $rows 'premise.tri_live' 'missing' 'a live compositor gives no premise line'
Check-Verdict $rows 'tri.pre' 'INFO' 'the tri_screen_pre line is recorded'
$v = Get-SliceVerdict $rows
Check ($v -ceq 'PASS') "the slice passes when every group passes (got $v)"

# 2. 合成没在工作（12-26 那一次的读数加上 live=0 的一行）：INVALID，不是 FAIL。
$rows = Invoke-Slice (New-TriOut $dead $false)
Check-Verdict $rows 'premise.tri_live' 'INVALID' 'a dead compositor (live=0) fails the premise'
Check-Verdict $rows 'tri.result' 'missing' 'tri.result is not judged when the compositor is not running'
Check-Verdict $rows 'tri.exit' 'missing' 'tri.exit is not judged when the compositor is not running'
Check-Verdict $rows 'tri.klog' 'PASS' 'the kernel log of the tri step is still judged on its own'
Check-Verdict $rows 'tri.pre' 'INFO' 'the live=0 line is still recorded'
foreach ($g in $groups | Where-Object { $_ -cne 'tri' }) {
  Check-Verdict $rows "$g.result" 'PASS' "the $g group is judged as usual (it reads the back buffer, not the screen)"
}
$v = Get-SliceVerdict $rows
Check ($v -ceq 'INVALID') "a dead compositor makes the slice INVALID, not FAIL (got $v)"

# 3. 合成在工作而帧没上屏：呈现回归，照旧判红。
$rows = Invoke-Slice (New-TriOut $live $false)
Check-Verdict $rows 'premise.tri_live' 'missing' 'a live compositor gives no premise line'
Check-Verdict $rows 'tri.result' 'FAIL' 'frames that never reach the screen fail tri.result (tri_scr_* FAIL)'
Check-Verdict $rows 'tri.exit' 'FAIL' 'exit code 1 fails tri.exit'
$v = Get-SliceVerdict $rows
Check ($v -ceq 'FAIL') "frames missing on a live compositor fail the slice (got $v)"

# 4. 2.17 以前的探针：没有 tri_screen_pre 行。
$rows = Invoke-Slice (New-TriOut $null $true)
Check-Verdict $rows 'premise.tri_live' 'INVALID' 'a probe without the tri_screen_pre line fails the premise'
Check-Verdict $rows 'tri.result' 'missing' 'tri.result waits for the premise'
$pre = @($rows | Where-Object { "$($_.Id)" -match '\.tri\.pre$' })
Check ($pre.Count -eq 1 -and "$($pre[0].Verdict)" -ceq 'INFO' -and "$($pre[0].Text)" -match '^no line matching ') "tri.pre records that the line is missing (got $(@($pre | ForEach-Object { "$($_.Verdict) $($_.Text)" }) -join ' | '))"

# 4b. Pattern 本身：live=0 那一行不命中，live=1 那一行命中。
$x = [regex]::new("$(@($slice['Extract'] | Where-Object { "$($_['Name'])" -ceq 'tri_live' })[0]['Pattern'])")
Check (-not $x.IsMatch('  tri_screen_pre: corner=(8,8)@(80,103) = 0,0,0 want ~64,64,64 (tol 4, 17 tries in 1004 ms, before the first Present) live=0')) 'the premise pattern does not take live=0'
Check ($x.IsMatch('  tri_screen_pre: corner=(8,8)@(80,103) = 64,64,64 want ~64,64,64 (tol 4, 2 tries in 113 ms, before the first Present) live=1')) 'the premise pattern takes live=1'

# 5. slow-reset-decode 的收尾重启。
$rstFile = Join-Path $root 'docs\video\engine\engine-reset\board-checks.psd1'
$rst = Import-BoardSpec -Path $rstFile
$srd = @($rst.Slices | Where-Object { $null -ne $_ -and $_.ContainsKey('Slice') -and "$($_['Slice'])" -ceq 'slow-reset-decode' })[0]
Check ($null -ne $srd) "$rstFile has the slice slow-reset-decode"
if ($null -ne $srd) {
  $steps = @($srd['Steps'] | Where-Object { $null -ne $_ })
  $last = $steps[-1]
  Check ("$($last['Name'])" -ceq 'restore' -and "$($last['Action'])" -ceq 'restart-gpu') "the last step is restore, a GPU device restart (got $($last['Name']) / $($last['Action']))"
  Check ($last.ContainsKey('Finally') -and $last['Finally'] -eq $true) 'the restore step has Finally = $true, so it runs whatever the earlier steps did'
  Check ("$($steps[-2]['Name'])" -ceq 'device') "the restore step comes after the device check (got $($steps[-2]['Name']) before it)"
  $restarts = @($steps | Where-Object { "$($_['Action'])" -ceq 'restart-gpu' })
  Check ($restarts.Count -eq 1) "the slice restarts the GPU device once, at the end (got $($restarts.Count))"
  $d = Get-BoardDisturb -Spec $srd
  Check ($d -ceq 'gpu-device') "the slice now disturbs the board at the gpu-device level (got $d)"
  Check ([int]$srd['Seconds'] -eq 210) "the budget is the earlier 180 s plus 30 s for the restart (got $($srd['Seconds']))"
}

if ($script:bad -eq 0) { "TEST-D9ON12-TRI-PREMISE: PASS ($script:n checks)"; exit 0 }
"TEST-D9ON12-TRI-PREMISE: FAIL ($script:bad of $script:n checks)"
exit 1
