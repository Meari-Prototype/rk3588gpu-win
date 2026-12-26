# perf-bench.ps1：在开发板上按组运行图形基准程序，每组前后取节点频率与温度，写 perf.csv 与 run-info.txt。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 组表、基准程序与选组库由基准套件提供，与驱动包分开：套件在前后两个驱动包之间保持不变，读数才可比。
# 本脚本做三件事：按选组库算出的计划运行程序、每组前后取样、把读数与核对结果写成记录。
#
# 用法（在开发板上，套件目录里）：
#   pwsh -NoProfile -File perf-bench.ps1 -All
#   pwsh -NoProfile -File perf-bench.ps1 -ChangedFile changes.txt
#   pwsh -NoProfile -File perf-bench.ps1 -Groups vk.compute,d3d11.fill
#   pwsh -NoProfile -File perf-bench.ps1 -Plan -Modules D12-CMD     只打印选组结果与理由
#   pwsh -NoProfile -File perf-bench.ps1 -DryRun -All               只列出每组要跑的命令
#
# 输出：每组一行结论，末行 PERF-BENCH: done groups=<n> pass=<n> fail=<n> workdir=<目录>。
# 退出码：0 = 全部组通过且内核日志没有新增故障；1 = 有组失败或内核日志出现故障；2 = 输入有错（组表、选组库、内核日志判法库或参数）。
#
# 约束：
#   - 读数在固定的时钟下取：运行前打开稳定功耗状态（D3DKMTSetStablePowerState），驱动把 GPU 固定在上限档；全部组跑完
#     （或异常结束）时关闭。不打开时驱动按负载调档：GPU 空闲 50 ms 即降到最低档，每个基准程序起进程、建设备的空闲
#     都会把时钟降下来，程序的前几次正式测量落在低档，组内离散度因此偏大。
#   - 预热缺省 10 s，到节点频率连续 2 次等于最大频率即结束（开发板上约 2 s 到达）；稳定功耗状态打不开时预热仍然照做。
#   - 温度取不到时 perf.csv 留空格子并在 run-info.txt 写原因：驱动可能不报温度（温度字段留 0）。
#   - gl.* 组不设 GALLIUM_DRIVER，按系统 ICD 的缺省路径运行。
<#
.SYNOPSIS
  在开发板上按组运行图形基准。每组一行 PASS/FAIL，末行 PERF-BENCH: done …；-Plan 只打印计划，-DryRun 只列出命令。

.DESCRIPTION
  选组交给 lib/test-select.ps1 的 Get-SelectPlan，判定次序见该文件开头的注释，本脚本不另写一份。
  运行前写 run-info.txt：驱动版本、开机时刻、系统版本、KIT.txt 全文、选组计划；随后预热，
  逐组运行：取样、子进程、取样。Runs 大于 1 时由本脚本取中位数与离散度。
  全部组跑完后等 15 s 读内核日志新写的一段，超时恢复、页错误与新的 E 行各记一行 FAIL。超时恢复与页错误按
  lib\kernel-faults.ps1 的 Get-KernelEventKind 判，与 capture-check.ps1、d9/d11/d12-apps.ps1 同一份判法。
  取样失败不停运行：perf.csv 的对应格子留空，原因写进 run-info.txt。同一原因只写第一次，其后只计数。

.PARAMETER Kit
  套件目录（缺省脚本所在目录）：基准程序、perf-bench-groups.psd1、lib\test-select.ps1 与 lib\kernel-faults.ps1 所在处。

.PARAMETER WorkDir
  本次运行的目录（缺省 <Kit>\runs\<驱动版本>-<yyyyMMdd-HHmmss>）：perf.csv、run-info.txt、每组的输出与内核日志段。

.PARAMETER Modules
  文档号列表，逗号分隔：按中模块号选组。

.PARAMETER Changed
  改动的路径列表，逗号分隔：按组表的 PathRules 选组。

.PARAMETER ChangedFile
  git diff --name-only 输出的文本文件：每行一个路径，与 -Changed 相同处理。

.PARAMETER Groups
  组名列表，逗号分隔：只跑这些组；有不认识的组名时不运行，退出码 1 并写出名字。

.PARAMETER All
  跑全部组。不给任何选组参数时同样跑全部组。

.PARAMETER WarmupSec
  预热时长（秒，缺省 10）。预热跑 vkbench -s alu -T 200 -r 1，直到节点频率连续 2 次等于最大频率或到时。

.PARAMETER TimeoutSec
  每组每次运行的超时秒数（缺省 120）。到时结束整个进程树，该组记失败，原因写 timeout after <n> s。

.PARAMETER KernelLog
  内核日志路径（缺省 C:\rock5t\gpu\logs\rk3588gpu-kernel.log）。

.PARAMETER Plan
  只打印选组结果与理由，不运行程序、不写文件，退出码取选组库给出的值（组名写错时为 1）。

.PARAMETER DryRun
  只打印选组理由与每组要跑的命令，不运行程序、不写文件，退出码 0。

.PARAMETER NoStablePower
  不打开稳定功耗状态，读数在驱动按负载调档的状态下取（用于对照调档本身的影响）。

.EXAMPLE
  pwsh -NoProfile -File perf-bench.ps1 -All
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Kit = $PSScriptRoot,
  [string]$WorkDir = '',
  [string[]]$Modules,
  [string[]]$Changed,
  [string]$ChangedFile = '',
  [string[]]$Groups,
  [switch]$All,
  [ValidateRange(0, 600)][int]$WarmupSec = 10,
  [ValidateRange(10, 3600)][int]$TimeoutSec = 120,
  [string]$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
  [switch]$Plan,
  [switch]$DryRun,
  [switch]$NoStablePower
)

# ---------------------------------------------------------------------------------------------
# 纯函数（单测 tools/test/test-perf-bench.ps1 用 AST 取出逐个核对；不读脚本级变量，参数收全）
# ---------------------------------------------------------------------------------------------

# 不变区域设置的小数换算：程序输出用小数点，按不变区域设置读，避免区域设置把小数点当成分组符。
function ConvertTo-PerfDouble([string]$Text) {
  if (-not $Text) { return $null }
  $v = 0.0
  if ([double]::TryParse($Text, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$v)) { return $v }
  return $null
}

# 非负整数换算，取不到时返回 $null。
function ConvertTo-PerfInt([string]$Text) {
  if (-not $Text) { return $null }
  $v = 0
  if ([int]::TryParse($Text, [Globalization.NumberStyles]::Integer, [Globalization.CultureInfo]::InvariantCulture, [ref]$v)) { return $v }
  return $null
}

# 基准程序开头的 BENCH-INFO 行：api、基准版本、设备名、计时来源（gpu 或 cpu）。没有这一行时字段为空串。
function Get-BenchInfo([string[]]$Lines) {
  $line = ''
  foreach ($l in $Lines) { if ($l -match '^BENCH-INFO\s') { $line = $l } }
  if (-not $line) { return [pscustomobject]@{ Api = ''; Version = ''; Device = ''; Timer = ''; Reason = 'no BENCH-INFO line'; Line = '' } }
  $f = @{}
  foreach ($m in [regex]::Matches($line, '(\w+)=("([^"]*)"|\S+)')) {
    $f[$m.Groups[1].Value] = $(if ($m.Groups[3].Success) { $m.Groups[3].Value } else { $m.Groups[2].Value })
  }
  [pscustomobject]@{ Api = [string]$f['api']; Version = [string]$f['version']; Device = [string]$f['device']; Timer = [string]$f['timer']; Reason = ''; Line = $line }
}

# 一个场景的计时来源。基准程序在单个场景退回 CPU 计时时只打一行 NOTE，BENCH-INFO 仍写 timer=gpu，
# 因此缺省值取 BENCH-INFO 的 timer=；该场景有以 NOTE 开头、含独立词元 scene=<场景> 且含 timer=cpu 的行时，
# 结果为 cpu。scene= 按整词匹配，scene=fill 不命中 scene=fill2；行内 reason= 等其它字段不参与判断。
function Get-BenchTimer([string[]]$Lines, [string]$Scene, [string]$Default) {
  $pat = '^NOTE .*\bscene=' + [regex]::Escape($Scene) + '\b'
  foreach ($l in $Lines) {
    if ($l -notmatch $pat) { continue }
    if ($l -match '\btimer=cpu\b') { return 'cpu' }
  }
  return $Default
}

# 一个场景的 BENCH 行。返回读数、单位、GPU 与 CPU 毫秒、K、次数、离散度、核对结论与原因。
# 行里有 FAILED（API 调用失败）时 Value 为空、原因从 FAILED 起；check=fail 时原因从 check= 起（含 at=、got=、want=）。
# 没有这一行时 Check 为 fail、原因为 no BENCH line for scene=<场景>。
function Get-BenchLine([string[]]$Lines, [string]$Scene) {
  $line = ''
  $pat = '^BENCH\s+.*\bscene=' + [regex]::Escape($Scene) + '\b'
  foreach ($l in $Lines) { if ($l -match $pat) { $line = $l } }
  if (-not $line) {
    return [pscustomobject]@{ Ok = $false; Scene = $Scene; Value = $null; Unit = ''; GpuMs = $null; CpuMs = $null;
      K = $null; Reps = $null; Spread = $null; Check = 'fail'; Reason = "no BENCH line for scene=$Scene"; Line = '' }
  }
  $i = $line.IndexOf('FAILED')
  if ($i -ge 0) {
    return [pscustomobject]@{ Ok = $false; Scene = $Scene; Value = $null; Unit = ''; GpuMs = $null; CpuMs = $null;
      K = $null; Reps = $null; Spread = $null; Check = 'fail'; Reason = $line.Substring($i).Trim(); Line = $line }
  }
  $f = @{}
  foreach ($m in [regex]::Matches($line, '(\w+)=(\S+)')) { $f[$m.Groups[1].Value] = $m.Groups[2].Value }
  $check = if ($f['check'] -ceq 'pass') { 'pass' } else { 'fail' }
  $reason = ''
  if ($check -ceq 'pass') {
    if ($null -eq (ConvertTo-PerfDouble $f['value'])) { $check = 'fail'; $reason = 'no value=<number> in the BENCH line' }
  } else {
    # 读出核对不符时原因要带上坐标与两组像素，判读时不回去翻输出。
    $reason = $(if ($line.IndexOf('check=') -ge 0) { $line.Substring($line.IndexOf('check=')).Trim() } else { "check is '$($f['check'])', want pass" })
  }
  [pscustomobject]@{
    Ok = ($check -ceq 'pass'); Scene = $Scene
    Value = (ConvertTo-PerfDouble $f['value']); Unit = [string]$f['unit']
    GpuMs = (ConvertTo-PerfDouble $f['gpu_ms']); CpuMs = (ConvertTo-PerfDouble $f['cpu_ms'])
    K = (ConvertTo-PerfInt $f['k']); Reps = (ConvertTo-PerfInt $f['reps'])
    Spread = (ConvertTo-PerfDouble $f['spread']); Check = $check; Reason = $reason; Line = $line
  }
}

# 按组表的读数项从 vkperf 的输出里取数，每个读数项返回一个对象。
# 每项：Name（perf.csv 的 metric 列）、Unit、Pattern（匹配 RESULT 行的正则）、Field（取哪个字段）、
# PerSecond（为真时把字段当微秒换成每秒次数）、FlagBit（给出时要求那一行 flags=0x… 的对应位为 1）。
# 取不到数（没有命中的行、行里是 FAILED、字段不在行里）时 Value 为空、Ok 为假，
# 原因写出读数名、输出文件路径与那一行或未命中的正则。Timer 取自该行自称的计时来源（含 (cpu, 的行）。
function Get-VkperfMetric([string[]]$Lines, $Readings, [string]$Source) {
  $out = @()
  foreach ($spec in @($Readings)) {
    $name = [string]$spec['Name']
    $res = [pscustomobject]@{ Name = $name; Unit = [string]$spec['Unit']; Value = $null; GpuMs = $null; CpuMs = $null;
      Timer = ''; K = $null; Reps = $null; Spread = $null; Ok = $false; Check = 'fail'; Reason = ''; Line = '' }
    $line = ''
    foreach ($l in $Lines) {
      if ($l -notmatch $spec['Pattern']) { continue }
      if ($spec.ContainsKey('FlagBit')) {
        $fm = [regex]::Match($l, 'flags=0x([0-9A-Fa-f]+)')
        if (-not $fm.Success) { continue }
        if (([Convert]::ToUInt64($fm.Groups[1].Value, 16) -band [uint64]$spec['FlagBit']) -eq 0) { continue }
      }
      $line = $l
      break
    }
    if (-not $line) {
      $res.Reason = "metric $name not found in $Source (no line matching '$($spec['Pattern'])')"
      $out += $res
      continue
    }
    $res.Line = $line
    if ($line -match '\bFAILED\b') {
      $res.Reason = "metric $name failed in $Source`: $line"
      $out += $res
      continue
    }
    $f = @{}
    foreach ($m in [regex]::Matches($line, '(\w+)=(\S+)')) { $f[$m.Groups[1].Value] = $m.Groups[2].Value }
    $raw = ConvertTo-PerfDouble $f[[string]$spec['Field']]
    if ($null -eq $raw) {
      $res.Reason = "metric $name not found in $Source`: field $($spec['Field']) is not in '$line'"
      $out += $res
      continue
    }
    if ($spec.ContainsKey('PerSecond') -and [bool]$spec['PerSecond']) {
      if ($raw -le 0) { $res.Reason = "metric $name not found in $Source`: field $($spec['Field']) is $raw, cannot convert to per second"; $out += $res; continue }
      $res.Value = 1e6 / $raw
    } else {
      $res.Value = $raw
    }
    $res.GpuMs = ConvertTo-PerfDouble $f['gpu_ms']
    $res.CpuMs = ConvertTo-PerfDouble $f['cpu_ms']
    $res.Timer = $(if ($line -match '\(cpu,') { 'cpu' } else { '' })
    $res.Ok = $true
    $res.Check = 'pass'
    $out += $res
  }
  return $out
}

# 一组读数的中位数与离散度：离散度 = (最大值 - 最小值) ÷ 中位数。没有读数或中位数为 0 时离散度为空。
function Get-MedianAndSpread($Values) {
  $v = @(@($Values) | Where-Object { $null -ne $_ })
  if ($v.Count -eq 0) { return [pscustomobject]@{ Median = $null; Spread = $null; Min = $null; Max = $null; Count = 0 } }
  $s = @($v | Sort-Object)
  $n = $s.Count
  $med = $(if ($n % 2 -eq 1) { $s[($n - 1) / 2] } else { ($s[$n / 2 - 1] + $s[$n / 2]) / 2.0 })
  $spread = $(if ($med -ne 0) { ($s[$n - 1] - $s[0]) / $med } else { $null })
  [pscustomobject]@{ Median = $med; Spread = $spread; Min = $s[0]; Max = $s[$n - 1]; Count = $n }
}

# 一组运行的结论：超时、退出码非 0、解析出的失败原因，第一条命中即定，全部命中写在一起。
function Get-GroupVerdict([int[]]$ExitCodes, [bool]$TimedOut, [int]$TimeoutSec, [string[]]$Failures) {
  $why = @()
  if ($TimedOut) { $why += "timeout after $TimeoutSec s" }
  $bad = @(@($ExitCodes) | Where-Object { $_ -ne 0 } | Select-Object -Unique)
  if ($bad.Count -gt 0) { $why += "exit $($bad -join ',') (want 0)" }
  foreach ($f in @($Failures)) { if ($f) { $why += $f } }
  [pscustomobject]@{ Ok = ($why.Count -eq 0); Reason = ($why -join '; ') }
}

# Get-GpuPerfSample 的换算部分。入参是一次查询的原始结果：两个 NTSTATUS、节点 0 的 Frequency 与 MaxFrequency（Hz）、
# 适配器的 Temperature（0.1 °C）。返回 MHz、摄氏度与原因：取不到的一项为空串，原因写出字段与状态码。
# 温度 0 表示驱动不报温度（性能数据的温度字段留 0），与查询失败一样留空格子。
function ConvertFrom-PerfSample {
  param([int]$NodeStatus, [uint64]$FrequencyHz, [uint64]$MaxFrequencyHz, [int]$AdapterStatus, [uint32]$TemperatureDeciC)
  $why = @()
  $freq = ''
  $max = ''
  $temp = ''
  if ($NodeStatus -ne 0) {
    $why += ('node 0 perf data: status 0x{0:X8}, Frequency not taken' -f $NodeStatus)
  } elseif ($FrequencyHz -eq 0) {
    $why += 'node 0 Frequency is 0 (the driver reports no clock)'
  } else {
    $freq = $FrequencyHz / 1e6
    if ($MaxFrequencyHz -ne 0) { $max = $MaxFrequencyHz / 1e6 }
  }
  if ($AdapterStatus -ne 0) {
    $why += ('adapter perf data: status 0x{0:X8}, Temperature not taken' -f $AdapterStatus)
  } elseif ($TemperatureDeciC -eq 0) {
    $why += 'adapter Temperature is 0 (the driver reports no temperature)'
  } else {
    $temp = $TemperatureDeciC / 10.0
  }
  [pscustomobject]@{ FrequencyMhz = $freq; MaxFrequencyMhz = $max; TemperatureC = $temp; Reason = ($why -join '; ') }
}

# 节点频率（MHz）的取样序列里，从第几次取样起"到达最大频率并保持"：连续 Need 次取样等于最大频率时返回其中最后一次的
# 序号（从 1 起），没有出现时返回 0。取样或最大频率为空串、$null 或 0 的一项不算等于（驱动没有报频率时不能判到达）。
function Get-PerfClockHeldAt($FreqMhz, $MaxMhz, [int]$Need = 2) {
  if ($null -eq $MaxMhz -or [string]$MaxMhz -eq '' -or [double]$MaxMhz -le 0) { return 0 }
  $run = 0
  $i = 0
  foreach ($f in @($FreqMhz)) {
    $i++
    if ($null -ne $f -and [string]$f -ne '' -and [double]$f -eq [double]$MaxMhz) { $run++ } else { $run = 0 }
    if ($run -ge $Need) { return $i }
  }
  return 0
}

# 一组读数的时钟说明：组前、组后两次取样都等于最大频率时为空串；否则写 freq not at max (<较低的一次> of <最大> MHz)。
# 任一次取样或最大频率为空时写 freq not reported (start <..>, end <..>, max <..>)。
function Get-PerfClockNote($StartMhz, $EndMhz, $MaxMhz) {
  $txt = { param($v) $(if ($null -eq $v -or [string]$v -eq '') { '?' } else { ([double]$v).ToString('0.###', [Globalization.CultureInfo]::InvariantCulture) }) }
  foreach ($v in @($StartMhz, $EndMhz, $MaxMhz)) {
    if ($null -eq $v -or [string]$v -eq '') { return "freq not reported (start $(& $txt $StartMhz), end $(& $txt $EndMhz), max $(& $txt $MaxMhz) MHz)" }
  }
  if ([double]$StartMhz -eq [double]$MaxMhz -and [double]$EndMhz -eq [double]$MaxMhz) { return '' }
  $low = [math]::Min([double]$StartMhz, [double]$EndMhz)
  return "freq not at max ($(& $txt $low) of $(& $txt $MaxMhz) MHz)"
}

# 一行 CSV：字段含逗号、引号或换行时按 CSV 规则加引号。空值写成空格子。
function Format-PerfRow([string[]]$Values) {
  $cells = foreach ($v in @($Values)) {
    $s = $(if ($null -eq $v) { '' } else { [string]$v })
    if ($s -match '[",\r\n]') { '"' + $s.Replace('"', '""') + '"' } else { $s }
  }
  return ($cells -join ',')
}

# 内核日志的 E 行种类：去掉十六进制与十进制数字，同一类错误不因地址或计数不同算成新种类。
function Get-EKinds([string[]]$Lines) {
  $set = [Collections.Generic.HashSet[string]]::new()
  foreach ($l in $Lines) {
    if ($l -match '\] E (.*)$') {
      $m = $Matches[1]
      $m = $m -replace '0x[0-9a-fA-F]+', '0x#'
      $m = $m -replace '\b\d+\b', '#'
      [void]$set.Add($m)
    }
  }
  return @($set | Sort-Object)
}

# 内核日志新写的一段从哪里读。驱动按大小轮转：当前文件改名为 <日志>.1，再新建一个文件从 0 写起。
# BeforeLen 是开始跑组之前当前文件的长度；CurLen 是此刻的长度（-1 表示文件不在）；OldLen 是此刻 .1 的长度。
# 不变短：当前文件从 BeforeLen 起。变短而 .1 不短于 BeforeLen：轮转过，先读 .1 从 BeforeLen 起，再读当前文件从 0 起。
# 其它情况（.1 不在或更短，即截断或轮转了两次）读不到这一段，Ok 为假，Reason 写原因。
function Get-KlogReadPlan([long]$BeforeLen, [long]$CurLen, [long]$OldLen) {
  if ($CurLen -lt 0) { return [pscustomobject]@{ Ok = $false; Parts = @(); Note = ''; Reason = 'kernel log not found' } }
  if ($CurLen -ge $BeforeLen) { return [pscustomobject]@{ Ok = $true; Parts = @([pscustomobject]@{ Old = $false; From = $BeforeLen }); Note = "read from offset $BeforeLen"; Reason = '' } }
  if ($OldLen -ge $BeforeLen) {
    return [pscustomobject]@{ Ok = $true; Parts = @([pscustomobject]@{ Old = $true; From = $BeforeLen }, [pscustomobject]@{ Old = $false; From = 0L })
      Note = "rotated: offset $BeforeLen is beyond length $CurLen; read .1 from $BeforeLen, then the log from 0"; Reason = '' }
  }
  $old = $(if ($OldLen -lt 0) { '.1 not found' } else { ".1 is $OldLen B" })
  [pscustomobject]@{ Ok = $false; Parts = @(); Note = ''; Reason = "log shorter than the offset $BeforeLen (now $CurLen B) and $old`: truncated or rotated twice, the new lines cannot be read" }
}

# 内核日志里的两类故障：超时恢复与页错误，逐行按 kernel-faults.ps1 的 Get-KernelEventKind 判（只认 W、E 两级、
# 以驱动报这两类事件时的前缀开头的行，前缀表见该文件开头）。每类只取第一行，没有时为空串。跑基准时出现这两类行
# 说明负载把驱动逼到复位或页错误，读数不可用。
function Find-KlogFaults([string[]]$Lines) {
  $timeout = ''
  $page = ''
  foreach ($l in $Lines) {
    $kind = Get-KernelEventKind $l
    if (-not $timeout -and $kind -eq 'tdr') { $timeout = $l.Trim() }
    if (-not $page -and $kind -eq 'fault') { $page = $l.Trim() }
  }
  [pscustomobject]@{ Timeout = $timeout; PageFault = $page }
}

# ---------------------------------------------------------------------------------------------
# 取样：P/Invoke 取结构里的原始字段，换算交给 ConvertFrom-PerfSample
# ---------------------------------------------------------------------------------------------

# 结构照 d3dkmthk.h 自然对齐：D3DKMT_NODE_PERFDATA 56 字节、D3DKMT_ADAPTER_PERFDATA 64 字节、
# D3DKMT_ADAPTERINFO 20 字节、D3DKMT_SETSTABLEPOWERSTATE 8 字节。类型号 15、61、62 与 d3dkmthk.h 的 KMTQAITYPE_* 相同。
$PerfNativeSource = @'
using System;
using System.Runtime.InteropServices;

public static class GpuPerfNative
{
    [StructLayout(LayoutKind.Sequential)]
    public struct Luid { public uint LowPart; public int HighPart; }

    [StructLayout(LayoutKind.Sequential)]
    public struct AdapterInfo { public uint hAdapter; public Luid AdapterLuid; public uint NumOfSources; public int bPrecisePresentRegionsPreferred; }

    [StructLayout(LayoutKind.Sequential)]
    public struct EnumAdapters2 { public uint NumAdapters; public IntPtr pAdapters; }

    [StructLayout(LayoutKind.Sequential)]
    public struct OpenAdapterFromLuid { public Luid AdapterLuid; public uint hAdapter; }

    [StructLayout(LayoutKind.Sequential)]
    public struct QueryAdapterInfo { public uint hAdapter; public int Type; public IntPtr pPrivateDriverData; public uint PrivateDriverDataSize; }

    [StructLayout(LayoutKind.Sequential)]
    public struct CloseAdapter { public uint hAdapter; }

    [StructLayout(LayoutKind.Sequential)]
    public struct AdapterType { public uint Bits; }

    [StructLayout(LayoutKind.Sequential)]
    public struct NodePerfData
    {
        public uint NodeOrdinal;
        public uint PhysicalAdapterIndex;
        public ulong Frequency;
        public ulong MaxFrequency;
        public ulong MaxFrequencyOC;
        public uint Voltage;
        public uint VoltageMax;
        public uint VoltageMaxOC;
        public ulong MaxTransitionLatency;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct AdapterPerfData
    {
        public uint PhysicalAdapterIndex;
        public ulong MemoryFrequency;
        public ulong MaxMemoryFrequency;
        public ulong MaxMemoryFrequencyOC;
        public ulong MemoryBandwidth;
        public ulong PCIEBandwidth;
        public uint FanRPM;
        public uint Power;
        public uint Temperature;
        public byte PowerStateOverride;
    }

    [DllImport("gdi32.dll")]
    public static extern int D3DKMTEnumAdapters2(ref EnumAdapters2 data);
    [DllImport("gdi32.dll")]
    public static extern int D3DKMTOpenAdapterFromLuid(ref OpenAdapterFromLuid data);
    [DllImport("gdi32.dll")]
    public static extern int D3DKMTQueryAdapterInfo(ref QueryAdapterInfo data);
    [DllImport("gdi32.dll")]
    public static extern int D3DKMTCloseAdapter(ref CloseAdapter data);

    [StructLayout(LayoutKind.Sequential)]
    public struct SetStablePowerState { public uint hAdapter; public int Enabled; }

    [DllImport("gdi32.dll")]
    public static extern int D3DKMTSetStablePowerState(ref SetStablePowerState data);

    public sealed class Sample
    {
        public int NodeStatus;
        public ulong Frequency;
        public ulong MaxFrequency;
        public int AdapterStatus;
        public uint Temperature;
        public string Luid;
        public string Note;
    }

    private static int QueryRaw(uint hAdapter, int type, IntPtr data, int size)
    {
        QueryAdapterInfo q = new QueryAdapterInfo();
        q.hAdapter = hAdapter;
        q.Type = type;
        q.pPrivateDriverData = data;
        q.PrivateDriverDataSize = (uint)size;
        return D3DKMTQueryAdapterInfo(ref q);
    }

    private static void Close(uint hAdapter)
    {
        CloseAdapter c = new CloseAdapter();
        c.hAdapter = hAdapter;
        D3DKMTCloseAdapter(ref c);
    }

    // 按类型位选本 GPU 的适配器并打开，返回 hAdapter（0 = 没有选中，原因在 note）。
    // 渲染适配器、非软件设备、非间接显示设备：开发板上同名同 ID 的虚拟显示器排在本 GPU 之前。
    private static uint OpenRender(out string luid, out string note)
    {
        luid = "";
        note = "";
        uint want = 16;
        int aiSize = Marshal.SizeOf(typeof(AdapterInfo));
        IntPtr buf = Marshal.AllocHGlobal(aiSize * (int)want);
        try
        {
            EnumAdapters2 e = new EnumAdapters2();
            e.NumAdapters = want;
            e.pAdapters = buf;
            int st = D3DKMTEnumAdapters2(ref e);
            if (st != 0) { note = string.Format("D3DKMTEnumAdapters2 -> 0x{0:X8}", st); return 0; }
            string more = "";
            if (e.NumAdapters > want) { more = string.Format("more than {0} adapters, only the first {0} were looked at; ", want); }
            string seen = "";
            for (uint i = 0; i < e.NumAdapters && i < want; i++)
            {
                AdapterInfo ai = (AdapterInfo)Marshal.PtrToStructure(new IntPtr(buf.ToInt64() + i * (long)aiSize), typeof(AdapterInfo));
                OpenAdapterFromLuid o = new OpenAdapterFromLuid();
                o.AdapterLuid = ai.AdapterLuid;
                int os = D3DKMTOpenAdapterFromLuid(ref o);
                string id = string.Format("{0:x}:{1:x}", ai.AdapterLuid.HighPart, ai.AdapterLuid.LowPart);
                if (os != 0) { seen += string.Format(" luid {0} open 0x{1:X8};", id, os); continue; }
                AdapterType t = new AdapterType();
                int ts;
                IntPtr pt = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(AdapterType)));
                try
                {
                    Marshal.StructureToPtr(t, pt, false);
                    ts = QueryRaw(o.hAdapter, 15, pt, Marshal.SizeOf(typeof(AdapterType)));
                    t = (AdapterType)Marshal.PtrToStructure(pt, typeof(AdapterType));
                }
                finally { Marshal.FreeHGlobal(pt); }
                seen += string.Format(" luid {0} type 0x{1:x} (status 0x{2:X8});", id, t.Bits, ts);
                if ((ts == 0) && ((t.Bits & 1u) != 0) && ((t.Bits & 4u) == 0) && ((t.Bits & 64u) == 0))
                {
                    luid = id;
                    note = more.TrimEnd(' ', ';');
                    return o.hAdapter;
                }
                Close(o.hAdapter);
            }
            note = more + "no adapter with RenderSupported 1, SoftwareDevice 0 and IndirectDisplayDevice 0:" + seen;
            return 0;
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    public static Sample Take()
    {
        Sample s = new Sample();
        s.NodeStatus = -1;
        s.AdapterStatus = -1;
        string luid;
        string note;
        uint h = OpenRender(out luid, out note);
        s.Luid = luid;
        s.Note = note;
        if (h == 0) return s;
        try
        {
            NodePerfData n = new NodePerfData();
            n.NodeOrdinal = 0;
            n.PhysicalAdapterIndex = 0;
            IntPtr pn = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(NodePerfData)));
            try
            {
                Marshal.StructureToPtr(n, pn, false);
                s.NodeStatus = QueryRaw(h, 61, pn, Marshal.SizeOf(typeof(NodePerfData)));
                n = (NodePerfData)Marshal.PtrToStructure(pn, typeof(NodePerfData));
            }
            finally { Marshal.FreeHGlobal(pn); }
            s.Frequency = n.Frequency;
            s.MaxFrequency = n.MaxFrequency;
            AdapterPerfData a = new AdapterPerfData();
            a.PhysicalAdapterIndex = 0;
            IntPtr pa = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(AdapterPerfData)));
            try
            {
                Marshal.StructureToPtr(a, pa, false);
                s.AdapterStatus = QueryRaw(h, 62, pa, Marshal.SizeOf(typeof(AdapterPerfData)));
                a = (AdapterPerfData)Marshal.PtrToStructure(pa, typeof(AdapterPerfData));
            }
            finally { Marshal.FreeHGlobal(pa); }
            s.Temperature = a.Temperature;
        }
        finally { Close(h); }
        return s;
    }

    // 稳定功耗状态（D3DKMTSetStablePowerState，D3D12 的 SetStablePowerState 走同一个系统调用）。
    // 打开时把适配器句柄留到关闭时再关，关闭时用同一个句柄传 Enabled 0。返回 NTSTATUS；-1 表示没有选中适配器
    // 或要关闭时没有打开过，原因在 note。
    private static uint s_stableAdapter = 0;

    public static int SetStable(bool enable, out string note)
    {
        note = "";
        if (enable)
        {
            if (s_stableAdapter != 0) { note = "already enabled"; return 0; }
            string luid;
            uint h = OpenRender(out luid, out note);
            if (h == 0) return -1;
            SetStablePowerState p = new SetStablePowerState();
            p.hAdapter = h;
            p.Enabled = 1;
            int st = D3DKMTSetStablePowerState(ref p);
            note = string.Format("luid {0}", luid);
            if (st != 0) { Close(h); return st; }
            s_stableAdapter = h;
            return 0;
        }
        if (s_stableAdapter == 0) { note = "not enabled"; return -1; }
        SetStablePowerState q = new SetStablePowerState();
        q.hAdapter = s_stableAdapter;
        q.Enabled = 0;
        int qs = D3DKMTSetStablePowerState(ref q);
        Close(s_stableAdapter);
        s_stableAdapter = 0;
        return qs;
    }
}
'@

$script:PerfNativeOk = $false
$script:PerfNativeNote = ''

# 把上面的 C# 编进会话（只做一次）。编译失败时记录原因，取样一律按取不到处理，不停运行。
function Initialize-PerfNative {
  if ($script:PerfNativeOk) { return }
  try {
    Add-Type -TypeDefinition $PerfNativeSource -Language CSharp -ErrorAction Stop
    $script:PerfNativeOk = $true
  } catch {
    $script:PerfNativeNote = "perf sample types failed to compile: $($_.Exception.Message)"
  }
}

# 取一次性能数据：节点 0 的 Frequency 与 MaxFrequency、适配器的 Temperature。
# 适配器按类型位选（RenderSupported 为 1、SoftwareDevice 为 0、IndirectDisplayDevice 为 0），不按名称或序号 0。
# 取不到时不抛异常：返回的空格子与原因由运行器记进 perf.csv 与 run-info.txt。
function Get-GpuPerfSample {
  Initialize-PerfNative
  if (-not $script:PerfNativeOk) {
    $r = ConvertFrom-PerfSample -NodeStatus -1 -FrequencyHz 0 -MaxFrequencyHz 0 -AdapterStatus -1 -TemperatureDeciC 0
    $r.Reason = (@($r.Reason, $script:PerfNativeNote) | Where-Object { $_ }) -join '; '
    $r | Add-Member -NotePropertyName Luid -NotePropertyValue ''
    return $r
  }
  try {
    $s = [GpuPerfNative]::Take()
    $r = ConvertFrom-PerfSample -NodeStatus $s.NodeStatus -FrequencyHz $s.Frequency -MaxFrequencyHz $s.MaxFrequency `
      -AdapterStatus $s.AdapterStatus -TemperatureDeciC $s.Temperature
    if ($s.Note) { $r.Reason = (@($r.Reason, $s.Note) | Where-Object { $_ }) -join '; ' }
    # 取样来自哪个适配器：开发板上同名同 ID 的虚拟显示器排在本 GPU 之前，记录 LUID 才能判读这一列是谁的。
    $r | Add-Member -NotePropertyName Luid -NotePropertyValue $s.Luid
    return $r
  } catch {
    $r = ConvertFrom-PerfSample -NodeStatus -1 -FrequencyHz 0 -MaxFrequencyHz 0 -AdapterStatus -1 -TemperatureDeciC 0
    $r.Reason = (@($r.Reason, "perf sample failed: $($_.Exception.Message)") | Where-Object { $_ }) -join '; '
    $r | Add-Member -NotePropertyName Luid -NotePropertyValue ''
    return $r
  }
}

# 开发者模式的开关值：HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock 的
# AllowDevelopmentWithoutDevLicense。D3D12 的 SetStablePowerState 只在开发者模式下有效（不在时设备被移除）。
function Get-DevModeText {
  try {
    $v = Get-ItemPropertyValue -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock' -Name 'AllowDevelopmentWithoutDevLicense' -ErrorAction Stop
    return "AllowDevelopmentWithoutDevLicense=$v"
  } catch {
    return 'AllowDevelopmentWithoutDevLicense not set'
  }
}

# 打开稳定功耗状态：本驱动收到后把 GPU 固定在上限档（温控上限档仍然生效），不再按负载调档。
# 打开后每 100 ms 取一次节点频率，最多等 WaitMs，直到等于最大频率。返回 Ok（系统调用成功）、AtMax 与一行说明。
function Enable-PerfStablePower([int]$WaitMs = 2000) {
  Initialize-PerfNative
  if (-not $script:PerfNativeOk) { return [pscustomobject]@{ Ok = $false; AtMax = $false; Text = "not enabled: $($script:PerfNativeNote)" } }
  $note = ''
  $st = [GpuPerfNative]::SetStable($true, [ref]$note)
  if ($st -ne 0) {
    $code = $(if ($st -eq -1) { 'no render adapter' } else { 'D3DKMTSetStablePowerState status 0x{0:X8}' -f $st })
    return [pscustomobject]@{ Ok = $false; AtMax = $false; Text = "not enabled: $code; $note; $(Get-DevModeText)" }
  }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $s = Get-GpuPerfSample
  while ($sw.ElapsedMilliseconds -lt $WaitMs) {
    if ((Get-PerfClockNote $s.FrequencyMhz $s.FrequencyMhz $s.MaxFrequencyMhz) -eq '') { break }
    Start-Sleep -Milliseconds 100
    $s = Get-GpuPerfSample
  }
  $clock = Get-PerfClockNote $s.FrequencyMhz $s.FrequencyMhz $s.MaxFrequencyMhz
  $at = $(if ($clock) { "$clock after $($sw.ElapsedMilliseconds) ms" } else { "node 0 at $($s.FrequencyMhz) of $($s.MaxFrequencyMhz) MHz after $($sw.ElapsedMilliseconds) ms" })
  return [pscustomobject]@{ Ok = $true; AtMax = ($clock -eq ''); Text = "enabled ($note, $(Get-DevModeText)); $at" }
}

# 关闭稳定功耗状态（打开过时），回到按负载调档。返回一行说明。
function Disable-PerfStablePower {
  if (-not $script:PerfNativeOk) { return 'not enabled' }
  $note = ''
  $st = [GpuPerfNative]::SetStable($false, [ref]$note)
  if ($st -eq -1) { return $note }
  if ($st -ne 0) { return ('disable failed: D3DKMTSetStablePowerState status 0x{0:X8}' -f $st) }
  return 'disabled'
}

# ---------------------------------------------------------------------------------------------
# 运行部分
# ---------------------------------------------------------------------------------------------
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$Inv = [Globalization.CultureInfo]::InvariantCulture
$script:InfoPath = ''
$script:Notes = [ordered]@{}
$script:GroupCount = 0
$script:PassCount = 0
$script:FailCount = 0
$script:KlogFails = 0
$script:CsvWriter = $null
$script:StableOn = $false

# 一行输出同时写到屏幕与 run-info.txt（已建立时）。
function Say([string]$s = '') {
  [Console]::Out.WriteLine($s)
  [Console]::Out.Flush()
  if ($script:InfoPath) { try { [IO.File]::AppendAllText($script:InfoPath, $s + "`n", $Utf8) } catch { } }
}

# 同一个原因只写第一次，其后只计数，末了按次数汇总：取样失败在每组都会出现，逐组重复会把记录占满。
function Note([string]$Text) {
  if (-not $script:Notes.Contains($Text)) {
    $script:Notes[$Text] = 1
    Say "  note: $Text"
  } else {
    $script:Notes[$Text] = $script:Notes[$Text] + 1
  }
}

# 按行写一个无 BOM 的 UTF-8 文件。$Lines 为 $null 或空列表时写出 0 字节的文件。
function Write-LineFile([string]$Path, $Lines) {
  [IO.File]::WriteAllLines($Path, [string[]]@(if ($null -ne $Lines) { $Lines }), $Utf8)
}

# 文件长度（字节），不在为 -1。驱动正在写的文件按共享读写打开。
function Get-FileLength([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return -1L }
  $fs = [IO.FileStream]::new($Path, 'Open', 'Read', 'ReadWrite')
  try { return [long]$fs.Length } finally { $fs.Dispose() }
}

# 从 From 字节读到文件末尾，只取整行（驱动按块落盘，末尾可能有半行）。End 是最后一个整行之后的字节偏移。
function Read-LogFrom([string]$Path, [long]$From) {
  $fs = [IO.FileStream]::new($Path, 'Open', 'Read', 'ReadWrite')
  try { [void]$fs.Seek($From, 'Begin'); $txt = [IO.StreamReader]::new($fs, [Text.Encoding]::ASCII).ReadToEnd() } finally { $fs.Dispose() }
  if ($txt.Length -and -not $txt.EndsWith("`n")) { $txt = $txt.Substring(0, $txt.LastIndexOf("`n") + 1) }
  [pscustomobject]@{ Lines = @($txt -split "`r?`n" | Where-Object { $_ -ne '' }); End = $From + $txt.Length }
}

# 运行前的快照：整行结束处的长度与整份文件里的 E 行种类。文件不在时返回 $null。
function Get-KernelSnapshot([string]$Path) {
  if ((Get-FileLength $Path) -lt 0) { return $null }
  $r = Read-LogFrom $Path 0
  [pscustomobject]@{ Length = $r.End; Kinds = @(Get-EKinds $r.Lines) }
}

# 一个子进程：输出逐行打屏并存档，有超时；到时结束整个进程树。EnvVars 只加在这个子进程的环境里。
# Quiet 为真时只存档不打屏（预热用：它的输出不进结果）。
function Invoke-BenchExe([string]$Exe, [string[]]$ArgList, [string]$SaveTo, [int]$Limit, [hashtable]$EnvVars = $null, [switch]$Quiet) {
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
  if ($EnvVars) { foreach ($k in $EnvVars.Keys) { $psi.Environment[$k] = [string]$EnvVars[$k] } }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $Utf8
  $out = [Collections.Generic.List[string]]::new()
  $p = [Diagnostics.Process]::Start($psi)
  $errTask = $p.StandardError.ReadToEndAsync()
  $deadline = [DateTime]::UtcNow.AddSeconds($Limit)
  $timedOut = $false
  $exitedAt = $null
  $pending = $p.StandardOutput.ReadLineAsync()
  while ($true) {
    if ($pending.Wait(500)) {
      $l = $pending.Result
      if ($null -eq $l) { break }
      $out.Add($l)
      if (-not $Quiet) { Say "    | $l" }
      $pending = $p.StandardOutput.ReadLineAsync()
      continue
    }
    if ($p.HasExited) {
      # 进程退了而管道仍被它的子进程占着：再等 5 s 就不等了。
      if ($null -eq $exitedAt) { $exitedAt = [DateTime]::UtcNow } elseif (([DateTime]::UtcNow - $exitedAt).TotalSeconds -ge 5) { break }
    }
    if ([DateTime]::UtcNow -ge $deadline) { $timedOut = $true; break }
  }
  if ($timedOut) {
    Say "    ! $(Split-Path -Leaf $Exe) $($ArgList -join ' ') still running after $Limit s: terminating it"
    try { $p.Kill($true) } catch { Say "    ! kill failed: $($_.Exception.Message)" }
  }
  [void]$p.WaitForExit(10000)
  $code = if ($p.HasExited) { $p.ExitCode } else { -1 }
  if ($errTask.Wait(1000) -and $errTask.Result) {
    foreach ($l in ($errTask.Result -split "`r?`n")) { if ($l) { $out.Add($l); if (-not $Quiet) { Say "    ! $l" } } }
  }
  if ($SaveTo) { Write-LineFile $SaveTo $out }
  return [pscustomobject]@{ Code = $code; Lines = $out.ToArray(); TimedOut = $timedOut }
}

# 预热：跑 vkbench 的 alu 场景，直到节点频率连续 2 次等于最大频率或满 $Seconds。输出存 warmup.txt，不进结果。
function Invoke-Warmup([string]$Exe, [int]$Seconds, [int]$Limit, [string]$SaveTo) {
  if (-not $Exe) { return 'vkbench.exe not found: warmup skipped (the first group may run before the top clock step)' }
  if ($Seconds -le 0) { return 'warmup disabled (-WarmupSec 0)' }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $lines = [Collections.Generic.List[string]]::new()
  $freqs = [Collections.Generic.List[object]]::new()
  $max = ''
  $heldAt = 0
  $rounds = 0
  $note = ''
  $first = Get-GpuPerfSample
  while ($sw.Elapsed.TotalSeconds -lt $Seconds) {
    $r = Invoke-BenchExe $Exe @('-s', 'alu', '-T', '200', '-r', '1') '' $Limit $null -Quiet
    $rounds++
    foreach ($l in $r.Lines) { $lines.Add($l) }
    if ($r.TimedOut) { $note = "a warmup run timed out after $Limit s"; break }
    $s = Get-GpuPerfSample
    $freqs.Add($s.FrequencyMhz)
    if ([string]$s.MaxFrequencyMhz -ne '') { $max = $s.MaxFrequencyMhz }
    $heldAt = Get-PerfClockHeldAt $freqs.ToArray() $max 2
    if ($heldAt -gt 0) { break }
  }
  if ($SaveTo) { Write-LineFile $SaveTo $lines }
  $last = Get-GpuPerfSample
  $f = "$($first.FrequencyMhz) -> $($last.FrequencyMhz) MHz"
  $seq = (@($freqs | ForEach-Object { if ([string]$_ -eq '') { '?' } else { "$_" } }) -join ',')
  $why = $(if ($heldAt -gt 0) { "node 0 at MaxFrequency in samples $($heldAt - 1) and $heldAt" }
    else { "stopped after $([math]::Round($sw.Elapsed.TotalSeconds, 1)) s, $(Get-PerfClockNote $last.FrequencyMhz $last.FrequencyMhz $max)" })
  return "$rounds run(s) in $([math]::Round($sw.Elapsed.TotalSeconds, 1)) s, freq $f (samples $seq of max $max MHz), $why$(if ($note) { "; $note" })"
}

# 本 GPU 的驱动版本与名字。按设备实例号找控制器，找不到时不猜别的控制器，写原因并留空。
function Get-GpuDriverInfo([string]$InstanceId) {
  $r = [pscustomobject]@{ Version = ''; Name = ''; PnpId = ''; Note = '' }
  try {
    $ctrls = @(Get-CimInstance -ClassName Win32_VideoController -OperationTimeoutSec 15 -ErrorAction Stop)
  } catch {
    $r.Note = "Win32_VideoController not readable: $($_.Exception.Message)"
    return $r
  }
  $hit = @($ctrls | Where-Object { [string]$_.PNPDeviceID -like "$InstanceId*" }) | Select-Object -First 1
  if (-not $hit) {
    $seen = @($ctrls | ForEach-Object { "$($_.Name) [$($_.PNPDeviceID)] driver $($_.DriverVersion)" })
    $r.Note = "no Win32_VideoController with PNPDeviceID ${InstanceId}*; controllers: $($seen -join '; ')"
    return $r
  }
  $r.Version = [string]$hit.DriverVersion
  $r.Name = [string]$hit.Name
  $r.PnpId = [string]$hit.PNPDeviceID
  return $r
}

function Format-PerfNum($Value, [string]$Format = '0.######') {
  if ($null -eq $Value) { return '' }
  $s = [string]$Value
  if ($s -eq '') { return '' }
  return ([double]$Value).ToString($Format, $Inv)
}

# 选组：读组表与库、算出计划。输入有错时写出原因并退出 2。
$tablePath = Join-Path $Kit 'perf-bench-groups.psd1'
if (-not (Test-Path -LiteralPath $tablePath -PathType Leaf)) { Say "PERF-BENCH: FAIL (group table not found: $tablePath)"; exit 2 }
try {
  $table = Import-PowerShellDataFile -LiteralPath $tablePath
} catch {
  Say "PERF-BENCH: FAIL (cannot read group table $tablePath`: $($_.Exception.Message))"
  exit 2
}
$libCandidates = @(
  (Join-Path $Kit 'lib\test-select.ps1'),
  (Join-Path $Kit 'tools\lib\test-select.ps1'),
  (Join-Path (Split-Path $Kit -Parent) 'lib\test-select.ps1'),
  (Join-Path $PSScriptRoot '..\lib\test-select.ps1')
)
$lib = @($libCandidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf }) | Select-Object -First 1
if (-not $lib) {
  Say "PERF-BENCH: FAIL (test-select.ps1 not found; looked in: $($libCandidates -join '; '))"
  exit 2
}
. $lib
# 内核日志的页错误与超时恢复判法与板上其它脚本共用，套件里由 pack-perf-kit.ps1 拷成 <套件>\lib\kernel-faults.ps1。
# 在运行任何一组之前找它：跑完全部组才发现判不了内核日志时，这一轮的读数无法判定。
$faultsCandidates = @($libCandidates | ForEach-Object { Join-Path (Split-Path $_ -Parent) 'kernel-faults.ps1' })
$faultsLib = @($faultsCandidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf }) | Select-Object -First 1
if (-not $faultsLib) {
  Say "PERF-BENCH: FAIL (kernel-faults.ps1 not found; looked in: $($faultsCandidates -join '; '))"
  exit 2
}
. $faultsLib

$changedList = @(@($Changed) | Where-Object { $_ })
if ($ChangedFile) {
  try { $changedList += @(Read-ChangedFile $ChangedFile) } catch { Say "PERF-BENCH: FAIL ($($_.Exception.Message))"; exit 2 }
}
$runAll = [bool]$All.IsPresent
$selectPlan = Get-SelectPlan $table -Groups $Groups -All:$runAll -Modules $Modules -Changed $changedList -Have @()
if ($selectPlan.Exit -ne 0) {
  foreach ($l in (Format-SelectPlan $selectPlan)) { Say $l }
  exit $selectPlan.Exit
}
$selected = @($selectPlan.Items | Where-Object { $_['Selected'] })
$byName = @{}
foreach ($g in $table.Groups) { $byName[[string]$g['Name']] = $g }

if ($Plan) {
  foreach ($l in (Format-SelectPlan $selectPlan)) { Say $l }
  exit $selectPlan.Exit
}

if ($selected.Count -eq 0) {
  # 选出来是空集时不运行任何程序，也不建目录。
  foreach ($l in (Format-SelectPlan $selectPlan)) { Say $l }
  exit 0
}

if ($DryRun) {
  Say 'Perf bench (dry run: nothing is run, nothing is written)'
  Say "  kit: $Kit"
  foreach ($l in (Format-SelectPlan $selectPlan)) { if ($l -like 'PATH *' -or $l -like 'SKIP *') { Say "  $l" } }
  foreach ($it in $selected) {
    $g = $byName[[string]$it['Name']]
    Say ("  {0}: {1} (runs={2})" -f $it['Name'], $g['Command'], [int]$g['Runs'])
  }
  exit 0
}

# 意外的异常（程序起不来、日志读写出错）也要有汇总与末行：记一行 FAIL 并写异常与位置，再按已有计数退出。
trap {
  $where = $_.InvocationInfo.PositionMessage -replace '\s*\r?\n\s*', ' '
  Say ''
  Say "  [FAIL] aborted - $($_.Exception.Message) at $where"
  if ($script:CsvWriter) { try { $script:CsvWriter.Dispose() } catch { } }
  # 先清标志再关：trap 里的 exit 仍会走下面主体的 finally，标志已清就不再关第二次。
  if ($script:StableOn) {
    $script:StableOn = $false
    try { Say "  stable power: $(Disable-PerfStablePower)" } catch { Say "  stable power: disable failed: $($_.Exception.Message)" }
  }
  Say ("PERF-BENCH: done groups={0} pass={1} fail={2} workdir={3}" -f $script:GroupCount, $script:PassCount, $script:FailCount, $WorkDir)
  exit 1
}

$InstanceId = 'ACPI\RKCP3005\0'
$KlogWaitSec = 15
$driver = Get-GpuDriverInfo $InstanceId
if (-not $WorkDir) {
  $WorkDir = Join-Path (Join-Path $Kit 'runs') "$(if ($driver.Version) { $driver.Version } else { 'unknown-driver' })-$(Get-Date -Format 'yyyyMMdd-HHmmss')"
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$script:InfoPath = Join-Path $WorkDir 'run-info.txt'
$csvPath = Join-Path $WorkDir 'perf.csv'

$boot = ''
$system = ''
try {
  $os = Get-CimInstance -ClassName Win32_OperatingSystem -OperationTimeoutSec 15 -ErrorAction Stop
  $boot = ([datetime]$os.LastBootUpTime).ToString('yyyy-MM-dd HH:mm:ss', $Inv)
  $system = "$($os.Caption) $($os.Version) build $($os.BuildNumber)"
} catch {
  Note "Win32_OperatingSystem not readable: $($_.Exception.Message)"
}

Say 'Perf bench'
Say "  kit: $Kit"
Say "  work dir: $WorkDir"
Say "  group table: $tablePath"
if ($driver.Version) {
  Say "  driver: $($driver.Version) ($($driver.Name), $($driver.PnpId))"
} else {
  Say '  driver: (unknown)'
  if ($driver.Note) { Note $driver.Note }
}
Say "  boot: $boot"
Say "  system: $system"
Say "  warmup: up to $WarmupSec s, until node 0 is at MaxFrequency in 2 samples in a row"
Say '  gl env: none (no GALLIUM_DRIVER is set; gl.* groups run on the system ICD default)'
Say "  kernel log: $KernelLog"
Say '  plan:'
foreach ($l in (Format-SelectPlan $selectPlan)) { Say "    $l" }
$kitTxt = Join-Path $Kit 'KIT.txt'
Say '  KIT.txt:'
if (Test-Path -LiteralPath $kitTxt -PathType Leaf) {
  foreach ($l in [IO.File]::ReadAllLines($kitTxt)) { Say "    $l" }
} else {
  Say "    (missing: $kitTxt)"
}

Initialize-PerfNative
if (-not $script:PerfNativeOk) { Note $script:PerfNativeNote }
$probe = Get-GpuPerfSample
if ($probe.Luid) {
  $fnow = $(if ($null -eq $probe.FrequencyMhz -or '' -eq [string]$probe.FrequencyMhz) { '(not reported)' } else { "$(Format-PerfNum $probe.FrequencyMhz) MHz" })
  $fmax = $(if ($null -eq $probe.MaxFrequencyMhz -or '' -eq [string]$probe.MaxFrequencyMhz) { '(not reported)' } else { "$(Format-PerfNum $probe.MaxFrequencyMhz) MHz" })
  Say "  perf sample adapter: luid $($probe.Luid), Frequency $fnow, MaxFrequency $fmax"
  if ($probe.Reason) { Note $probe.Reason }
} else {
  Say '  perf sample adapter: (none)'
  Note "perf sample: $($probe.Reason)"
}
$kBefore = Get-KernelSnapshot $KernelLog
if ($null -eq $kBefore) {
  Note "kernel log not found at start: $KernelLog; the run per-group samples and the log checks will be empty"
} else {
  Say "  kernel log offset: $($kBefore.Length) B, E kinds before: $($kBefore.Kinds.Count)"
}

$script:CsvWriter = [IO.StreamWriter]::new($csvPath, $false, $Utf8)
$script:CsvWriter.NewLine = "`n"
$script:CsvWriter.WriteLine((Format-PerfRow @('group', 'metric', 'value', 'unit', 'gpu_ms', 'cpu_ms', 'k', 'reps', 'spread',
      'check', 'timer', 'freq_start_mhz', 'freq_end_mhz', 'temp_start_c', 'temp_end_c', 'exit', 'reason')))
$script:CsvWriter.Flush()

Say ''
# 打开稳定功耗状态到关闭之间包在 try/finally 里：trap 只接异常，接不到 Ctrl+C 与停止管道；
# 运行器被中断时 finally 照样关闭稳定功耗状态，驱动不会一直停在上限档。
try {
  # 稳定功耗状态：打开失败不停运行，读数照取，原因写进 run-info.txt，各组的结果行另写时钟说明。
  if ($NoStablePower) {
    Say '  stable power: off (-NoStablePower); readings are taken under the load governor'
  } else {
    $sp = Enable-PerfStablePower
    $script:StableOn = $sp.Ok
    if (-not $sp.Ok) { Note "stable power: $($sp.Text); readings are taken under the load governor" }
    elseif (-not $sp.AtMax) { Note "stable power: $($sp.Text)" }
    else { Say "  stable power: $($sp.Text)" }
  }
  $warmupExe = Join-Path $Kit 'vkbench.exe'
  if (-not (Test-Path -LiteralPath $warmupExe -PathType Leaf)) { $warmupExe = '' }
  $warmNote = Invoke-Warmup $warmupExe $WarmupSec $TimeoutSec (Join-Path $WorkDir 'warmup.txt')
  Say "  warmup: $warmNote"
  if ($warmNote -like '*not found*' -or $warmNote -like '*timed out*') { Note "warmup: $warmNote" }

  foreach ($it in $selected) {
    $name = [string]$it['Name']
    $g = $byName[$name]
    $cmd = [string]$g['Command']
    $parts = @($cmd -split '\s+', 2)
    $argList = $(if ($parts.Count -gt 1) { @($parts[1] -split '\s+') } else { @() })
    $exe = $(if ([IO.Path]::IsPathRooted($parts[0])) { $parts[0] } else { Join-Path $Kit $parts[0] })
    $envVars = @{}
    if ($g['Env']) { foreach ($k in @($g['Env'].Keys)) { $envVars[$k] = [string]$g['Env'][$k] } }
    $runs = [int]$g['Runs']
    if ($runs -lt 1) { $runs = 1 }
    $metric = $g['Metric']
    $kind = [string]$metric['Kind']
    $order = $(if ($kind -ceq 'bench') { @([string]$metric['Scene']) } else { @($metric['Readings'] | ForEach-Object { [string]$_['Name'] }) })

    $script:GroupCount++
    Say ''
    Say "=== $name ($cmd, $runs run(s))"

    if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
      $why = "program not found: $exe"
      $script:FailCount++
      Say "  [FAIL] $name - $why"
      Note $why
      foreach ($n in $order) {
        $script:CsvWriter.WriteLine((Format-PerfRow @($name, $n, '', '', '', '', '', '', '', 'fail', '', '', '', '', '', '', $why)))
      }
      $script:CsvWriter.Flush()
      continue
    }

    $s0 = Get-GpuPerfSample
    if ($s0.Reason) { Note "$name start sample: $($s0.Reason)" }
    $codes = @()
    $anyTimeout = $false
    $perRun = @()
    for ($i = 1; $i -le $runs; $i++) {
      $save = Join-Path $WorkDir "$name-$i.txt"
      $r = Invoke-BenchExe $exe $argList $save $TimeoutSec $envVars
      $codes += $r.Code
      if ($r.TimedOut) { $anyTimeout = $true }
      if ($kind -ceq 'bench') {
        $b = Get-BenchLine $r.Lines ([string]$metric['Scene'])
        $timer = Get-BenchTimer $r.Lines ([string]$metric['Scene']) (Get-BenchInfo $r.Lines).Timer
        $perRun += , @([pscustomobject]@{ Name = [string]$metric['Scene']; Unit = $b.Unit; Value = $b.Value; GpuMs = $b.GpuMs;
            CpuMs = $b.CpuMs; K = $b.K; Reps = $b.Reps; Spread = $b.Spread; Check = $b.Check; Ok = $b.Ok; Reason = $b.Reason; Timer = $timer })
      } else {
        $perRun += , @(Get-VkperfMetric $r.Lines $metric['Readings'] $save)
      }
    }
    $s1 = Get-GpuPerfSample
    if ($s1.Reason) { Note "$name end sample: $($s1.Reason)" }

    # 按读数名汇总各次：值、GPU 与 CPU 毫秒取中位数，离散度由中位数与极差算，核对失败或取不到数即失败。
    $agg = [ordered]@{}
    foreach ($n in $order) {
      $agg[$n] = @{ Unit = ''; Values = @(); GpuMs = @(); CpuMs = @(); K = $null; Reps = $null; Spread = $null; Timer = ''; Checks = @(); Reasons = @() }
    }
    for ($i = 0; $i -lt $perRun.Count; $i++) {
      foreach ($rr in @($perRun[$i])) {
        if (-not $agg.Contains($rr.Name)) { continue }
        $a = $agg[$rr.Name]
        if ($rr.Unit) { $a.Unit = $rr.Unit }
        if ($null -ne $rr.Value) { $a.Values += $rr.Value }
        if ($null -ne $rr.GpuMs) { $a.GpuMs += $rr.GpuMs }
        if ($null -ne $rr.CpuMs) { $a.CpuMs += $rr.CpuMs }
        if ($null -ne $rr.K) { $a.K = $rr.K }
        if ($null -ne $rr.Reps) { $a.Reps = $rr.Reps }
        # 程序自己报的离散度（基准程序的 spread=）在只跑 1 次时就是这一次的离散度，跑多次时由下面的极差代替。
        if ($null -ne $rr.Spread) { if ($null -eq $a.Spread -or $rr.Spread -gt $a.Spread) { $a.Spread = $rr.Spread } }
        if ($rr.Timer) { $a.Timer = $rr.Timer }
        $a.Checks += $rr.Check
        if ($rr.Reason) { $a.Reasons += "run $($i + 1): $($rr.Reason)" }
      }
    }

    $failList = @()
    foreach ($n in $order) { foreach ($rs in $agg[$n].Reasons) { $failList += $rs } }
    $verdict = Get-GroupVerdict $codes $anyTimeout $TimeoutSec $failList
    $lastCode = $(if ($codes.Count -gt 0) { [int]$codes[$codes.Count - 1] } else { -1 })

    $text = @()
    foreach ($n in $order) {
      $a = $agg[$n]
      $ms = Get-MedianAndSpread $a.Values
      $gm = Get-MedianAndSpread $a.GpuMs
      $cm = Get-MedianAndSpread $a.CpuMs
      $check = $(if ($a.Checks.Count -gt 0 -and @($a.Checks | Where-Object { $_ -ne 'pass' }).Count -eq 0) { 'pass' } else { 'fail' })
      # 读数只跑 1 次时离散度取程序自己报的 spread=；跑多次时取各次读数极差与中位数之比。
      $spread = $(if ($a.Values.Count -ge 2) { $ms.Spread } else { $a.Spread })
      $reason = $(if ($verdict.Ok) { '' } else { $verdict.Reason })
      $script:CsvWriter.WriteLine((Format-PerfRow @(
        $name, $n, (Format-PerfNum $ms.Median), $a.Unit,
        (Format-PerfNum $gm.Median '0.###'), (Format-PerfNum $cm.Median '0.###'),
        $(if ($null -ne $a.K) { [string]$a.K } else { '' }), $(if ($null -ne $a.Reps) { [string]$a.Reps } else { '' }),
        (Format-PerfNum $spread '0.0000'), $check, $a.Timer,
        (Format-PerfNum $s0.FrequencyMhz), (Format-PerfNum $s1.FrequencyMhz),
        (Format-PerfNum $s0.TemperatureC), (Format-PerfNum $s1.TemperatureC),
        [string]$lastCode, $reason)))
      $shown = $(if ($null -eq $ms.Median) { '(none)' } else { "$(Format-PerfNum $ms.Median) $($a.Unit)".TrimEnd() })
      $text += "$n=$shown spread=$(Format-PerfNum $spread '0.0000') check=$check"
    }
    $script:CsvWriter.Flush()

    if ($verdict.Ok) { $script:PassCount++ } else { $script:FailCount++ }
    $tag = $(if ($verdict.Ok) { 'PASS' } else { 'FAIL' })
    $freq = "freq=$(Format-PerfNum $s0.FrequencyMhz)->$(Format-PerfNum $s1.FrequencyMhz) MHz"
    # 组前、组后的节点频率不等于最大频率时写明：此时读数不是在上限档取得，比对按结束频率判 incomparable。
    $clk = Get-PerfClockNote $s0.FrequencyMhz $s1.FrequencyMhz $(if ([string]$s1.MaxFrequencyMhz -ne '') { $s1.MaxFrequencyMhz } else { $s0.MaxFrequencyMhz })
    if ($clk) { $freq += ", $clk" }
    # 组名与读数之间（以及本脚本其余 [PASS]/[FAIL] 行）的分隔符是 ASCII 的 " - "：运行器的步骤脚本按控制台代码页转写
    # 本脚本的输出，破折号（UTF-8 三字节）在单字节 OEM 代码页上读成 ΓÇö，在 936 一类双字节代码页上往返有损（变成 "??"
    # 并吞掉其后的空格），判据按字面匹配就会失败。
    $line = "  [$tag] $name - $($text -join '; '), $freq"
    if ($verdict.Ok) { Say $line } else { Say "$line ($($verdict.Reason))" }
  }
} finally {
  # 全部组跑完（或被中断）即关闭稳定功耗状态，驱动回到按负载调档。
  if ($script:StableOn) {
    $script:StableOn = $false
    try { Say ''; Say "  stable power: $(Disable-PerfStablePower)" } catch { }
  }
}

# 全部组跑完后读内核日志新写的一段：超时恢复、页错误与新的 E 行各记一行 FAIL。
Say ''
Say '=== kernel log'
Start-Sleep -Seconds $KlogWaitSec
$kBeforeLen = $(if ($kBefore) { $kBefore.Length } else { 0L })
$beforeKinds = @($(if ($kBefore) { $kBefore.Kinds } else { @() }))
$kp = Get-KlogReadPlan $kBeforeLen (Get-FileLength $KernelLog) (Get-FileLength "$KernelLog.1")
if (-not $kp.Ok) {
  $script:KlogFails++
  Say "  [FAIL] klog - $($kp.Reason): $KernelLog"
} else {
  $seg = @(foreach ($pt in $kp.Parts) { (Read-LogFrom $(if ($pt.Old) { "$KernelLog.1" } else { $KernelLog }) $pt.From).Lines })
  Write-LineFile (Join-Path $WorkDir 'klog-segment.txt') $seg
  $faults = Find-KlogFaults $seg
  if ($faults.Timeout) { $script:KlogFails++; Say "  [FAIL] klog timeout recovery - $($faults.Timeout)" }
  if ($faults.PageFault) { $script:KlogFails++; Say "  [FAIL] klog page fault - $($faults.PageFault)" }
  $segKinds = @(Get-EKinds $seg)
  $newKinds = @($segKinds | Where-Object { $beforeKinds -notcontains $_ })
  if ($newKinds.Count) { $script:KlogFails++; Say "  [FAIL] klog E lines - new kinds: $($newKinds -join ' | ')" }
  if ($script:KlogFails -eq 0) { Say "  [PASS] klog - $($kp.Note); $($seg.Count) new line(s), no timeout recovery, no page fault, no new E kind" }
}

if ($script:Notes.Count -gt 0) {
  $repeats = @($script:Notes.Keys | Where-Object { $script:Notes[$_] -gt 1 })
  if ($repeats.Count) {
    Say ''
    Say '=== notes (repeated causes; the first occurrence was written above)'
    foreach ($k in $repeats) { Say "  $k ($($script:Notes[$k]) times)" }
  }
}

$script:CsvWriter.Dispose()
$script:CsvWriter = $null
Say ''
Say ("PERF-BENCH: done groups={0} pass={1} fail={2} workdir={3}" -f $script:GroupCount, $script:PassCount, $script:FailCount, $WorkDir)
exit $(if ($script:FailCount -gt 0 -or $script:KlogFails -gt 0) { 1 } else { 0 })
