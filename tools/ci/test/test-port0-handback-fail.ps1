# test-port0-handback-fail.ps1：切片 DSP-SCAN-PORT0:handback-fail 的失败注入判据的回归自测，电脑上运行，不连开发板。
# 读 docs\display\scanout\port0-takeover\board-checks.psd1 里 handback-fail 那一片的 Extract 与 Checks 原文，把驱动
# （driver\device.c 的 armed 行、driver\dispout_core.c 的注入行与失败分支的 E 行）写出的样子写成临时证据，交
# tools\ci\lib\board-checks.ps1 的 Invoke-BoardChecks 判。五段：
#   1. 注入装上、第一个口在出图、写回一步按没读回确认处理：inject 与 failed 两条各命中一次，与它们配对的两条
#      （used「注入没用上」与 nowb「走了成功写回」）都不命中，armed 取到的值就是 1，prep.p0 与 taken 命中。
#   2. 判据能判红：把注入行与 E 行改一处（状态码不是 0xc00000b5、泄漏计数是 0、换行文字），inject 与 failed 各不命中
#      一次，两条都判 FAIL。
#   3. 开机闸门：只有上一次开机留下的值那一行（`left over from the previous boot`）时 armed 取不到，本片判 INVALID
#      （前提），inject 与 failed 也不出判定——那一次停设备按关走，注入没装上。
#   4. 注入装上却没被用掉（第一个口不在出图）：`not used: port 0 is not scanning` 出现时 used 判 FAIL。
#   5. 结构：From=\<步骤名\>[:klog] 与切片里的步骤名、开关（Parameters + Restart = gpu-device）、Extract 的 From 对得上
#      （Import-BoardSpec 读这一片时的核对）。
# 末行：TEST-PORT0-HANDBACK-FAIL: PASS (<n> checks) 或 TEST-PORT0-HANDBACK-FAIL: FAIL (<n> of <m> checks)。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：DSP-SCAN-PORT0
param([string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) ('test-port0-handback-fail-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))))
Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'

$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
. (Join-Path $root 'tools\ci\lib\board-checks.ps1')

$specFile = Join-Path $root 'docs\display\scanout\port0-takeover\board-checks.psd1'
$spec = Import-BoardSpec -Path $specFile
# Import-BoardSpec 把各片的名字放在 Slice 键里，并补出 Prefix 等键：这一片本身就是一次判定要用的 Spec。
$slice = @($spec.Slices | Where-Object { $null -ne $_ -and $_.ContainsKey('Slice') -and "$($_['Slice'])" -ceq 'handback-fail' })[0]
if ($null -eq $slice) { throw "board-checks: $specFile has no slice named 'handback-fail'" }
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$script:n = 0
$script:bad = 0
function Check([bool]$Ok, [string]$What) {
  $script:n++
  if (-not $Ok) { $script:bad++; "FAIL $What" }
}

# 驱动写出的样子：driver\device.c 的 `start device: HandbackFailAt %lu armed (fault injection: …`（Pt = 1）、
# 上一次开机留下的值那一行、driver\dispout_core.c 的注入行（%s = confirmed）、E 行（status = STATUS_IO_TIMEOUT）、
# 以及重启之后重新接管那一行。地址取一个 16 位十六进制值，与开发板上的一样。
$fwpa = '00000000fe800000'
$held = '00000000fd600000'
function New-Armed([int]$value = 1) {
  "start device: HandbackFailAt $value armed (fault injection: the hand back of the first port reports its write back " +
  "as not confirmed; nothing is written): the stop of this device fails on purpose; delete the value and restart the " +
  "device to recover"
}
$leftover = 'start device: HandbackFailAt 0x1 left over from the previous boot: ignored on this boot''s first start ' +
            '(Parameters\HandbackFailAt; the value stays, it is not deleted)'
function New-Inject([string]$addr = '0000000000000000') {
  "disp: port 0 release: fault injection HandbackFailAt 1: the write back of 0x$fwpa is reported as not " +
  "confirmed, rollback confirmed (nothing was written, the port keeps scanning 0x$addr)"
}
function New-Failed([string]$status = '0xc00000b5', [int]$leaks = 1, [string]$was = '00000000fd600000') {
  "disp: port 0 release FAILED: write back 0x$fwpa over 0x$was (status $status), rollback confirmed; the " +
  "scanout block is kept (leaked on purpose, VOP2 may still scan it): reboot required (scanout block leaks $leaks)"
}
$notUsed = 'disp: port 0 release: fault injection HandbackFailAt 1 not used: port 0 is not scanning, so this ' +
           'stop never reaches the write back step (nothing was injected)'
$releasedNotScanning = 'disp: port 0 released while not scanning (PortPowerOff 0, Port0LeftOff 0, Port0VpStandby 1): ' +
                       'vp2 has no pixel clock, firmware scan address 0x00000000fe800000 already in esmart2 mst and cache ' +
                       '(readback 0x00000000fe800000, cached 0x00000000fe800000), no wait and nothing is leaked'
$loaded = '[ 7008.123456] I rk3588gpu 30.26.1215.1515 loaded (FirstPortModeset 1, HwSch 1)'
# 内核日志证据的首行是运行器写的 KLOGR 头（判据库按它认这一份是不是内核日志）。
$klogHead = 'KLOGR from 0 of 1234567'
$taken = "disp: port 0 taken over: the acquire receipt 0x$fwpa recorded as the firmware scan address"
$writeback = "disp: port 0 released: the firmware scan address 0x$fwpa went in with the write back's cfg_done " +
             "(was 0x$held), settled 34 ms"

# 这一片的步骤原样拿来（判据只按名字取证据，步骤本身不执行）：盘上的步骤名、Capture 前提与 restart 这个动作
# 都按切片原文判，另加组首写开关之后的 restart.on（切片的 Switches 带 Restart = gpu-device）。
function New-Body {
  @{
    Module   = "$($spec['Module']):handback-fail"
    Prefix   = "$($spec['Module']):handback-fail"
    Schema   = $spec['Schema']
    Visible  = 'none'
    Switches = $slice['Switches']
    Steps    = $slice['Steps']
    Extract  = $slice['Extract']
    Checks   = $slice['Checks']
  }
}

# 把样本写进临时证据并按这一片的 Extract 与 Checks 判。armed 取 restart.on:klog（组首重启后的这一次加载），
# 注入行、E 行与重新接管那一行都在 restart:klog（切片自己那一次重启）。
function Invoke-Slice([string[]]$OnKlog, [string[]]$Klog, [string[]]$Prep) {
  $files = @{
    'restart.on:klog' = Join-Path $WorkDir 'restart-on-klog.txt'
    'restart:klog'    = Join-Path $WorkDir 'restart-klog.txt'
    'prep'            = Join-Path $WorkDir 'prep.txt'
    'save'            = Join-Path $WorkDir 'save.txt'
    'resback'         = Join-Path $WorkDir 'resback.txt'
  }
  [IO.File]::WriteAllLines($files['restart.on:klog'], [string[]]$OnKlog)
  [IO.File]::WriteAllLines($files['restart:klog'], [string[]]$Klog)
  [IO.File]::WriteAllLines($files['prep'], [string[]]$Prep)
  [IO.File]::WriteAllLines($files['save'], [string[]]@('RES TOPO RESULT mode=save validate=none apply=none verify=ok'))
  [IO.File]::WriteAllLines($files['resback'], [string[]]@('RES BACK RESULT mode=restore validate=none apply=none verify=ok'))
  $resolver = {
    param($inst, $kind)
    $k = "$inst`:$kind"
    if ($files.ContainsKey($k)) { return $files[$k] }
    if ($files.ContainsKey("$inst")) { return $files["$inst"] }
    return (Join-Path $WorkDir 'absent-evidence.txt')            # 这一步没有证据：判据按来源无效处理
  }.GetNewClosure()
  $out = @()
  foreach ($r in @(Invoke-BoardChecks -Spec (New-Body) -Facts @{} -Resolve $resolver | ForEach-Object { $_ })) {
    $out += "$($r.Verdict) $($r.Id)"
  }
  return , $out
}

# 一条判据的判定：没有出一行记 'missing'，出了就取判定。
function Get-Verdict([string[]]$Rows, [string]$Id) {
  $hit = @($Rows | Where-Object { $_ -match ('^(PASS|FAIL|SKIP|INVALID|INFO) \S*\.' + [regex]::Escape($Id) + '$') })
  if (-not $hit.Count) { return 'missing' }
  return (@($hit | ForEach-Object { ($_ -split ' ')[0] } | Sort-Object -Unique) -join '+')
}

function Check-Verdict([string[]]$Rows, [string]$Id, [string]$Want, [string]$What) {
  $got = Get-Verdict $Rows $Id
  Check ($got -ceq $Want) "$What (want $Id $Want, got $got; rows: $($Rows -join ' | '))"
}

$prepOk = @('P0 target=0 gdi=\\.\DISPLAY1 mode=1920x1080@60')
$prepDark = @('T0 none: the first HDMI port is still not in the desktop after the wake (no active path to it); ' +
              'the stop hand back would take its no-scan branch and the injection would never run')

# 1. 注入装上、第一个口在出图：inject 与 failed 各命中一次，配对的 used 与 nowb 都不命中，其余各条都 PASS。
$onOk = @($klogHead, $loaded, (New-Armed 1))
$kOk = @($klogHead, $loaded, (New-Armed 1), (New-Inject $held), (New-Failed '0xc00000b5' 1 $held), $loaded, $taken)
$rows = Invoke-Slice $onOk $kOk $prepOk
foreach ($id in 'armed', 'prep.p0', 'inject', 'failed', 'used', 'nowb', 'taken') {
  Check-Verdict $rows $id 'PASS' 'the injected hand back passes the check'
}
# 只记录不判定的三条：判定是 INFO，带不带这一行都不改变本片的红绿。
foreach ($id in 'leaks', 'topo.saved', 'topo.restored') {
  Check-Verdict $rows $id 'INFO' 'the recorded line is INFO only'
}
Check ($rows.Count -eq 10) "the slice judges ten checks (got $($rows.Count) result line(s): $($rows -join ' | '))"

# 2. 能判红：状态码换成 0xc0000001、泄漏计数 0、注入行的地址大小写不同（大写十六进制不是驱动写的 16 位小写）。
$kBad = @($klogHead, $loaded, (New-Armed 1), (New-Inject $held).Replace('rollback confirmed', 'rollback NOT confirmed'),
          (New-Failed '0xc0000001' 0 $held), $taken)
$rows = Invoke-Slice $onOk $kBad $prepOk
Check-Verdict $rows 'inject' 'FAIL' 'a report with the rollback NOT confirmed fails inject (it is the value-2 wording here)'
Check-Verdict $rows 'failed' 'FAIL' 'a status other than 0xc00000b5 and a leak count of 0 fail failed'
Check-Verdict $rows 'nowb' 'PASS' 'the successful write back line is still absent'
Check-Verdict $rows 'used' 'PASS' 'the not-used line is still absent'

# 3. 开机闸门：只有上一次开机留下的值那一行时 armed 取不到（前提判 INVALID），inject 与 failed 也不出判定。
$onStale = @($klogHead, $loaded, $leftover)
$kStale = @($klogHead, $loaded, $leftover)
$rows = Invoke-Slice $onStale $kStale $prepOk
Check-Verdict $rows 'premise.armed' 'INVALID' 'a value left over from the previous boot arms nothing (premise INVALID)'
Check-Verdict $rows 'armed' 'INVALID' 'nothing to judge the armed value against'
Check-Verdict $rows 'inject' 'FAIL' 'no injection line is a FAIL; the premise line above says the injection never armed'
Check-Verdict $rows 'failed' 'FAIL' 'no failing branch line is a FAIL'
Check-Verdict $rows 'prep.p0' 'PASS' 'the first port reading is judged on its own'

# 4. 注入装上却没被用掉（第一个口不在出图）：used 判 FAIL，inject 与 failed 不命中（判 FAIL）。
$kUnused = @($klogHead, $loaded, (New-Armed 1), $releasedNotScanning, $notUsed, $loaded, $taken)
$rows = Invoke-Slice $onOk $kUnused $prepOk
Check-Verdict $rows 'used' 'FAIL' 'the injection armed but not used fails used'
Check-Verdict $rows 'inject' 'FAIL' 'no injection line means inject fails'
Check-Verdict $rows 'failed' 'FAIL' 'no failing branch line means failed fails'
Check-Verdict $rows 'prep.p0' 'PASS' 'prep saw the first port lit; the stop found it not scanning, which is what used records'

# 5. 第一个口一开始就不在出图（上一次上板判 FAIL 的原因）：prep 的前提判 INVALID，本片不出别的判定。
$rows = Invoke-Slice $onOk $kOk $prepDark
Check-Verdict $rows 'premise.p0' 'INVALID' 'a dark first port fails the prep premise'
Check-Verdict $rows 'prep.p0' 'missing' 'the dark first port gives no P0 line, so prep.p0 is not judged'
Check-Verdict $rows 'inject' 'missing' 'no check is judged when the prep premise fails'
Check ($rows.Count -eq 1) "a failed prep premise judges the slice INVALID and nothing else (got $($rows.Count) result line(s): $($rows -join ' | '))"

# 6. 结构：From= 与步骤名、开关与切片对得上。逐条判据的来源要么是这一片的步骤（可带 :klog），要么是 restart.on:klog
#    （切片的 Switches 必须有 Restart = gpu-device）；Extract 的来源同样。
$stepNames = @('save', 'prep', 'restart', 'resback')
$badRefs = @()
foreach ($c in @($slice['Checks'])) {
  if ($null -eq $c -or -not $c.ContainsKey('From')) { continue }
  $f = "$($c['From'])"
  $inst = ($f -split ':')[0]
  if ($f -ceq 'restart.on:klog') {
    if (-not (@($slice['Switches'] | Where-Object { $null -ne $_ -and $_.ContainsKey('Restart') -and "$($_['Restart'])" -ceq 'gpu-device' })).Count) {
      $badRefs += "check $($c['Id']) reads restart.on:klog but the slice has no Restart = gpu-device switch"
    }
    continue
  }
  if ($stepNames -cnotcontains $inst) { $badRefs += "check $($c['Id']) reads '$f', which is not a step of the slice" }
}
foreach ($e in @($slice['Extract'])) {
  if ($null -eq $e -or -not $e.ContainsKey('From')) { continue }
  $inst = ("$($e['From'])" -split ':')[0]
  if ("$($e['From'])" -ceq 'restart.on:klog') { continue }
  if ($stepNames -cnotcontains $inst) { $badRefs += "extract $($e['Name']) reads '$($e['From'])', which is not a step of the slice" }
}
Check ($badRefs.Count -eq 0) ("every From= names a step of the slice (got: " + ($badRefs -join '; ') + ')')
$sw = @($slice['Switches'] | Where-Object { $null -ne $_ -and $_.ContainsKey('Name') -and "$($_['Name'])" -ceq 'HandbackFailAt' })
Check ($sw.Count -eq 1) "the slice writes HandbackFailAt (got $($sw.Count) switch(es))"
if ($sw.Count -eq 1) {
  Check ("$($sw[0]['Value'])" -ceq '1') "HandbackFailAt is set to 1, the write back reports it as not confirmed (got $($sw[0]['Value']))"
  Check ("$($sw[0]['Scope'])" -ceq 'Parameters') "HandbackFailAt goes to Parameters\HandbackFailAt (got $($sw[0]['Scope']))"
  Check ("$($sw[0]['Restart'])" -ceq 'gpu-device') "the switch restart is a GPU device restart, so the injection arms on the load after it (got $($sw[0]['Restart']))"
}

if ($script:bad -eq 0) { "TEST-PORT0-HANDBACK-FAIL: PASS ($script:n checks)"; exit 0 }
"TEST-PORT0-HANDBACK-FAIL: FAIL ($script:bad of $script:n checks)"
exit 1
