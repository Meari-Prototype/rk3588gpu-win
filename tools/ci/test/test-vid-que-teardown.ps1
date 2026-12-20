# test-vid-que-teardown.ps1：切片 VID-D12V-QUE:worker-default 与 worker-probe 的拆除判据的回归自测，电脑上运行，不连开发板。
# 读 docs\video\d3d12-video\queue\board-checks.psd1 的 Extract 与 teardown.* 判据原文，把开发板实测的建成行与拆除行写成
# 临时证据，交 tools\ci\lib\board-checks.ps1 的 Invoke-BoardChecks 判。四段：
#   1. 开发板实测的读数：20 条解码、16 条编码、10 条视频处理队列；36 行 worker_queue=1（contexts 6 与 2 两种），
#      10 行 worker_queue=0（contexts=2）。四条 teardown 判据都 PASS。判据按两类队列计时（{#decq}+{#encq}）这一段判 FAIL
#      （46 对 36），所以这一条复现的就是修之前的读数。
#   2. RGA3 与 IEP2 都不可用、视频处理队列不建组：36 行 worker_queue=1、没有 worker_queue=0 的行，仍 PASS（不判失败）。
#   3. 一条解码队列的组没有 W 专用队列（35 行 worker_queue=1、11 行 worker_queue=0）：teardown.wq 判 FAIL。
#   4. 一行 companion=0：teardown.fields 判 FAIL。
# 末行：TEST-VID-QUE-TEARDOWN: PASS (<n> checks) 或 TEST-VID-QUE-TEARDOWN: FAIL (<n> of <m> checks)。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-D12V-QUE
param([string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) ('test-vid-que-teardown-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))))
Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'

$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
. (Join-Path $root 'tools\ci\lib\board-checks.ps1')

$spec = Import-PowerShellDataFile -LiteralPath (Join-Path $root 'docs\video\d3d12-video\queue\board-checks.psd1')
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$script:n = 0
$script:bad = 0
function Check([bool]$Ok, [string]$What) {
  $script:n++
  if (-not $Ok) { $script:bad++; "FAIL $What" }
}

# 一条队列的建成行：判据只按类型认队列，句柄是任意值。
function New-QueueLines([string]$type, [int]$count, [int]$first = 1) {
  for ($i = $first; $i -lt $first + $count; $i++) {
    "pfnCreateCommandQueue: queue {0:x16} created: type $type, flags 0x0000, node 0" -f (0x1F4300 + $i)
  }
}

# 一条拆除行：开发板实测的字段（解码与编码的组 contexts=6 或 2，视频处理的组 contexts=2）。
function New-GroupLine([int]$workerQueue, [int]$contexts) {
  "video group destroyed: contexts=$contexts fences=3 companion=1 worker_queue=$workerQueue skip_wait=0 vm_paging_noted=0"
}

# 把一份日志写成临时证据，按两个切片的 From 各指一份，交这一份切片的 teardown 判据判。只取这几条判据引用的 Extract：
# worker-probe 那一片还有 wprobe、sprobe 两条探针行，本自测不造它们。
function Invoke-Teardown([string[]]$Lines) {
  $file = Join-Path $WorkDir 'teardown.txt'
  [IO.File]::WriteAllLines($file, [string[]]$Lines)
  $out = @()
  foreach ($slice in @($spec.Slices)) {
    $checks = @($slice.Checks | Where-Object { $null -ne $_ -and "$($_.Id)".StartsWith('teardown.') })
    if (-not $checks.Count) { continue }
    $need = @{}
    foreach ($c in $checks) {
      foreach ($k in 'Id', 'Pattern', 'Value', 'Min', 'Max', 'Equals', 'Count') {
        if (-not $c.ContainsKey($k)) { continue }
        foreach ($m in [regex]::Matches("$($c[$k])", '\{#([a-z0-9_]+)\}')) { $need[$m.Groups[1].Value] = 1 }
      }
    }
    $ext = @($slice.Extract | Where-Object { $null -ne $_ -and $need.ContainsKey("$($_.Name)") })
    $body = @{
      Module  = "$($spec.Module):$($slice.Name)"
      Prefix  = "$($spec.Module):$($slice.Name)"
      Visible = 'none'
      Steps   = @(@{ Name = 'plain'; Exe = 'd3d12probe.exe'; Args = @() }, @{ Name = 'probe'; Exe = 'd3d12probe.exe'; Args = @() })
      Extract = $ext
      Checks  = $checks
    }
    $resolver = { param($inst, $kind) $file }.GetNewClosure()
    foreach ($r in @(Invoke-BoardChecks -Spec $body -Facts @{} -Resolve $resolver | ForEach-Object { $_ })) {
      $out += "$($r.Verdict) $($r.Id)"
    }
  }
  return , $out
}

# 两个切片各判一遍，同一条判据因此有两行：两行都要是期望的判定，且不能一行都没有。
function Get-Verdicts([string[]]$Rows, [string]$Id) {
  $hit = @($Rows | Where-Object { $_ -match ('^(PASS|FAIL|SKIP|INVALID) \S*\.' + [regex]::Escape($Id) + '$') })
  if (-not $hit.Count) { return 'missing' }
  return (@($hit | ForEach-Object { ($_ -split ' ')[0] } | Sort-Object -Unique) -join '+')
}

# 期望每一行都是 $Want：判据没有出一行、或有一行的判定不是 $Want，都算不通过。
function Check-Verdict([string[]]$Rows, [string]$Id, [string]$Want, [string]$What) {
  $got = Get-Verdicts $Rows $Id
  Check ($got -ceq $Want) "$What (got $Id $got; rows: $($Rows -join ' | '))"
}

# 1. 开发板实测的读数：三类队列各建一个组，视频处理的组没有 W 专用队列。判据按两类计时这一段是 FAIL（46 对 36）。
$boarding = @()
$boarding += New-QueueLines 'video_decode' 20
$boarding += New-QueueLines 'video_encode' 16
$boarding += New-QueueLines 'video_process' 10
for ($i = 0; $i -lt 20; $i++) { $boarding += New-GroupLine 1 6 }
for ($i = 0; $i -lt 16; $i++) { $boarding += New-GroupLine 1 2 }
for ($i = 0; $i -lt 10; $i++) { $boarding += New-GroupLine 0 2 }
$rows = Invoke-Teardown $boarding
foreach ($id in 'teardown.count', 'teardown.wq', 'teardown.no-wq', 'teardown.fields') {
  Check-Verdict $rows $id 'PASS' "the 12-12 reading passes $id"
}
Check ($rows.Count -eq 10) "both slices judge the four checks and the paging line (got $($rows.Count) result line(s): $($rows -join ' | '))"

# 2. 视频处理的组一个也没有（RGA3 与 IEP2 都不可用）：不因 worker_queue=0 一条也没有而判失败。
$noVp = @()
$noVp += New-QueueLines 'video_decode' 20
$noVp += New-QueueLines 'video_encode' 16
$noVp += New-QueueLines 'video_process' 10
for ($i = 0; $i -lt 20; $i++) { $noVp += New-GroupLine 1 6 }
for ($i = 0; $i -lt 16; $i++) { $noVp += New-GroupLine 1 2 }
$rows = Invoke-Teardown $noVp
foreach ($id in 'teardown.count', 'teardown.wq', 'teardown.no-wq', 'teardown.fields') {
  Check-Verdict $rows $id 'PASS' "a board without the RGA3 and IEP2 groups passes $id"
}

# 3. 一条解码队列的组没有 W 专用队列：teardown.wq 判 FAIL。
$lostW = @()
$lostW += New-QueueLines 'video_decode' 20
$lostW += New-QueueLines 'video_encode' 16
$lostW += New-QueueLines 'video_process' 10
for ($i = 0; $i -lt 19; $i++) { $lostW += New-GroupLine 1 6 }
for ($i = 0; $i -lt 16; $i++) { $lostW += New-GroupLine 1 2 }
for ($i = 0; $i -lt 11; $i++) { $lostW += New-GroupLine 0 2 }
$rows = Invoke-Teardown $lostW
Check-Verdict $rows 'teardown.wq' 'FAIL' 'a decode group without its worker queue fails teardown.wq'
Check-Verdict $rows 'teardown.no-wq' 'FAIL' 'one worker_queue=0 line too many fails teardown.no-wq'

# 4. 一行 companion=0：teardown.fields 判 FAIL。
$noCompanion = $boarding + 'video group destroyed: contexts=2 fences=3 companion=0 worker_queue=0 skip_wait=0 vm_paging_noted=0'
$rows = Invoke-Teardown $noCompanion
Check-Verdict $rows 'teardown.fields' 'FAIL' 'a companion=0 line fails teardown.fields'

if ($script:bad -eq 0) { "TEST-VID-QUE-TEARDOWN: PASS ($script:n checks)"; exit 0 }
"TEST-VID-QUE-TEARDOWN: FAIL ($script:bad of $script:n checks)"
exit 1
