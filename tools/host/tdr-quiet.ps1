# tdr-quiet.ps1：电脑侧读一步取回的 GPU 内核日志，读出挂死组在系统判超时之前节点进展的最长间隔（TDR 挂死切片的前提读数）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
  用法：pwsh -NoProfile -File tools\host\tdr-quiet.ps1 -Path <证据目录>\<步骤>-klog.txt
  由运行器的 host-run 步骤调用（tools\host\registry.psd1 登记名 tdr-quiet.ps1）：切片 KMD-RCV-TDR:softreset-fail-hard-reset
  读 tdr 一步、KMD-RCV-ENG:last-aborted 读 hang 一步取回的内核日志，Args 写 '{evidence}\<步骤>-klog.txt'。

  为什么要这一行：系统在节点 TdrDelay（缺省 2 s）内没有进展时才复位；调度抢占的 DMA_PREEMPTED 与完成上报都推进
  节点进展，计时从那一刻重开。桌面有活动（别的上下文在节点 0 上提交）时，挂死包被调度抢占不断切下、重提交，系统
  一直不判超时，最后是驱动自己的作业超时先杀组——这时切片读不到复位的日志行不是被测功能的错
  （docs\kmd\scheduling\preemption\design.md 第 11 节"系统侧的复位条件"）。

  窗口：从日志里第一行 'ddi: submit fence <n> context <p> (group G, #1)'（挂死组的首次提交）起，到其后第一次出现
  'QueryDependentEngineGroup' 或 'tdr: ResetFromTimeout'（系统开始复位）、该组的作业超时杀组行
  'sched: job timeout: group G … killing the group' 为止。同前缀的续期行（submit.c 的 '… deadline renewed …'，I 级）
  不是杀组，不算终点。都没有时终点取窗口里最后一行带时间戳的行（end=eof）；窗口里出现开机边界（'KLOGR boot'）时
  终点取边界之前的最后一行（end=boot）。
  时刻：首次提交、该组每一行 'resubmission fence <n> on wddm group G'、每一行 'ddi: preempt fence'、窗口终点，
  取行首 [秒.微秒]。maxgap_ms 是相邻两个时刻之差的最大值（微秒差四舍五入到毫秒）。

  输出（一行，退出码总是 0，判定只看这一行）：
    TDR-QUIET tdr=<0|1> maxgap_ms=<n> preempts=<n> resubs=<n> group=<G> end=<query|reset|timeout|boot|eof> gap_lines=<a>-<b>
      tdr=1：窗口止于系统开始复位；preempts、resubs：窗口里 ddi: preempt fence 与该组重提交的行数；
      gap_lines：最长间隔两端在日志文件里的行号（第 1 行是 KLOGR 头）。
    TDR-QUIET none: <原因>
      日志读不到，或日志里没有挂死组的首次提交（切片的判据按前提不成立处理）。
  单测：tools\ci\test\test-tdr-quiet.ps1。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory)][string]$Path
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$leaf = Split-Path -Path $Path -Leaf
if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
  "TDR-QUIET none: no kernel log at $Path"
  return
}
try {
  $lines = [IO.File]::ReadAllLines($Path)
} catch {
  "TDR-QUIET none: cannot read ${leaf}: $($_.Exception.Message)"
  return
}

$tsRx = [regex]'^\[\s*(\d+)\.(\d{1,6})\]'
$firstRx = [regex]'ddi: submit fence \d+ context \S+ \(group (?<g>\d+), #1\)'
$preemptRx = [regex]'ddi: preempt fence \d+'
$tdrRx = [regex]'QueryDependentEngineGroup|tdr: ResetFromTimeout'
$resubRx = $null
$killRx = $null
$group = ''
$tdr = 0
$preempts = 0
$resubs = 0
$end = ''
# 时刻表：每项 Us（微秒）与 Line（文件里的行号，从 1 起）。
$points = [Collections.Generic.List[object]]::new()
$last = $null
for ($i = 0; $i -lt $lines.Count; $i++) {
  $l = $lines[$i]
  if ($group -and $l.StartsWith('KLOGR boot')) { $end = 'boot'; break }
  $m = $tsRx.Match($l)
  if (-not $m.Success) { continue }
  $us = [long]$m.Groups[1].Value * 1000000L + [long]$m.Groups[2].Value.PadRight(6, '0')
  $here = [pscustomobject]@{ Us = $us; Line = $i + 1 }
  if (-not $group) {
    $f = $firstRx.Match($l)
    if (-not $f.Success) { continue }
    $group = $f.Groups['g'].Value
    $resubRx = [regex]"resubmission fence \d+ on wddm group $group\b"
    $killRx = [regex]"sched: job timeout: group $group\b.*killing the group"
    $points.Add($here)
    continue
  }
  $last = $here
  $t = $tdrRx.Match($l)
  if ($t.Success) {
    $tdr = 1
    $end = if ($t.Value -ceq 'QueryDependentEngineGroup') { 'query' } else { 'reset' }
    $points.Add($here)
    break
  }
  if ($killRx.IsMatch($l)) { $end = 'timeout'; $points.Add($here); break }
  if ($resubRx.IsMatch($l)) { $resubs++; $points.Add($here); continue }
  if ($preemptRx.IsMatch($l)) { $preempts++; $points.Add($here) }
}
if (-not $group) {
  "TDR-QUIET none: no first submission of a group ('ddi: submit fence <n> context <p> (group G, #1)') in $($lines.Count) lines of $leaf"
  return
}
# 没有终点行（或碰到开机边界）：终点取窗口里最后一行带时间戳的行。
if (-not $end) { $end = 'eof' }
if (($end -ceq 'eof' -or $end -ceq 'boot') -and $null -ne $last -and $last.Line -gt $points[$points.Count - 1].Line) { $points.Add($last) }
[long]$maxUs = 0
$gapA = $points[0].Line
$gapB = $points[0].Line
for ($k = 1; $k -lt $points.Count; $k++) {
  $d = $points[$k].Us - $points[$k - 1].Us
  if ($d -gt $maxUs) { $maxUs = $d; $gapA = $points[$k - 1].Line; $gapB = $points[$k].Line }
}
$maxMs = [long][Math]::Round($maxUs / 1000.0, [MidpointRounding]::AwayFromZero)
"TDR-QUIET tdr=$tdr maxgap_ms=$maxMs preempts=$preempts resubs=$resubs group=$group end=$end gap_lines=$gapA-$gapB"
