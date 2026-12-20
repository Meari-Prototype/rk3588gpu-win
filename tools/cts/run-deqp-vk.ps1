# run-deqp-vk.ps1：在开发板上跑 ARM64 版 deqp-vk.exe（Vulkan CTS），按 Mesa 的抽样方法取用例，结果写 results.csv，支持断点续跑。
# 只用 PowerShell 7 自带功能；不下载、不改 CTS 源码、不操作别的机器。脚本可放在产物目录旁边，也可放在别处用 -PkgDir 指过去。
# 命令行开关、日志格式与退出码取自 CTS 源码：
#   framework/common/tcuCommandLine.cpp（--deqp-caselist-file、--deqp-log-filename、--deqp-archive-dir、日志开关、
#     --deqp-shadercache-filename、--deqp-shadercache-truncate）
#   framework/qphelper/qpTestLog.c（结果名、qpa 容器）
#   framework/platform/tcuMain.cpp（有失败或没跑完时退出码 1）
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File C:\cts\run-deqp-vk.ps1 -PkgDir C:\cts\20261026-173047 -Fraction 3 -Jobs 4

.DESCRIPTION
  1. 读用例清单。首行以 .txt 结尾时按索引处理，逐个读它列出的分组文件；否则按平铺清单读。
  2. 按 -Fraction 抽样：序号从 1 数，取第 Start、Start+Fraction、……条。缺省 1/1 全跑；Mesa 在单分片上用 1/3、起点 1。
  3. 按 -BatchSize 切成批次，每批写一个清单，开 -Jobs 个 deqp-vk.exe 并行跑。
     同时在跑的进程各占一个槽位（0 到 Jobs-1），各用各的着色器缓存文件 <WorkDir>\shadercache\j<槽位>.bin；
     deqp 对缓存文件只有进程内的互斥，几个进程共用一个文件时记录互相覆盖，读回的 SPIR-V 是坏的。
  4. 每批读 qpa 日志与 stdout。进程崩溃或超时（-TestTimeoutSec）时，只有已经开始、没有结果的那一条记 Crash / Timeout；
     其余没开始的用例不写 results.csv，排进新批次接着跑。
     deqp 跑了同批别的用例、报整份清单走完、却没有某条用例的结果时，这条记一次尝试；同一条 3 次都这样才记 Crash。
     一批一条结果都没有、stdout 里却有某条用例的开头行时，这一次只算这条用例的一次尝试，不写结果；
     同一条 3 次都这样才记 Crash，其余用例重排。这样的批次不算零结果。
     连续 3 个批次连用例开头都没有（程序或清单整体出错）才停，
     停下前把在跑的批次收尾、已有结果落盘，退出码 1；停下的那批不排队，剩余用例留到续跑。
  5. 结果追加到 <WorkDir>\results.csv；已有结果的用例在续跑时跳过。原始日志在 <WorkDir>\logs\。
     追加时文件被别的进程占用：按固定间隔重试，次数与总时长都有上限；仍失败才停下，
     停止行写出文件与原因。一批的结果整批写入或整批不写。
     脚本自己写的每一行同时追加到 <WorkDir>\run-deqp-vk.log，续跑时接着写，开头一行写时刻与参数。
     旧版脚本把崩溃批次里没轮到的用例也记成 Crash；加 -DropUnstartedCrash 续跑，先删掉这些行。
  退出码 0 = 跑完（测试失败不算脚本失败）；1 = 脚本或输入出错。
  用 -WhatIf 只统计用例数与批次数，不建目录、不跑测试。
#>
# 文档：TST-CONF-CTS
#Requires -Version 7.0
[CmdletBinding(SupportsShouldProcess = $true, PositionalBinding = $false)]
param(
  # 产物目录，含 deqp-vk.exe、vulkan\、vk-default.txt。缺省是脚本所在目录
  [string]$PkgDir,
  # deqp-vk.exe 的路径。缺省 <PkgDir>\deqp-vk.exe；相对路径按 PkgDir 解释
  [string]$Exe,
  # 用例清单。缺省 <PkgDir>\vk-default.txt
  [string]$Caselist,
  # 抽样分母：每 Fraction 条取 1 条。Mesa 在单分片上用 3
  [ValidateRange(1, 100000)][int]$Fraction = 1,
  # 抽样起点，从 1 数到 Fraction。Mesa 单分片用 1
  [ValidateRange(1, 100000)][int]$FractionStart = 1,
  # 并行的 deqp-vk.exe 进程数。缺省 4，与 Mesa 的 FDO_CI_CONCURRENT 一致
  [ValidateRange(1, 64)][int]$Jobs = 4,
  # 每批用例数。缺省 10000，与 Mesa 的 tests_per_group 一致
  [ValidateRange(1, 1000000)][int]$BatchSize = 10000,
  # 单条用例的超时秒数。0 = 不限制。超时后杀掉进程树，记 Timeout，从下一条接着跑
  [ValidateRange(0, 86400)][int]$TestTimeoutSec = 300,
  # 工作目录，放 results.csv、caselists\、logs\。缺省 <PkgDir>\run-<时间>；续跑时给同一个目录
  [string]$WorkDir,
  # 把图像也写进 qpa 日志。缺省关掉，日志会小很多；着色器源码始终不记
  [switch]$LogImages,
  # 续跑前删掉 results.csv 里从没开始过的用例的 Crash 行，原文件另存为 results.csv.bak-<时间>。
  # 旧版脚本把崩溃批次里没轮到的用例也记成 Crash，续跑会当作已有结果跳过，这些用例就再也不跑
  [switch]$DropUnstartedCrash,
  # 追加给每个 deqp 进程的参数，按空格分开。glcts 用它给表面大小、种子与隐藏窗口
  [string]$ExtraArgs = '',
  # 只跑名字以这些前缀开头的用例，逗号分开。在展开清单之后、抽样之前过滤；不给时跑整份清单
  [string[]]$Include = @()
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$ProgressPreference = 'SilentlyContinue'
$utf8 = [Text.UTF8Encoding]::new($false)
$inv = [Globalization.CultureInfo]::InvariantCulture
# CTS 的最终结果名，见 framework/qphelper/qpTestLog.c:163
$script:HardFailure = @('Fail', 'Crash', 'Timeout', 'ResourceError', 'InternalError', 'DeviceLost')
# 重复的警告只打第一条，末尾给总数；免得一个系统性错误刷满日志。
$script:UnknownLogCaseCount = 0
$script:UnknownLogCaseFirst = ''
$script:NoStartCount = 0
$script:NoStartFirst = ''
# stdout 有用例开头、这一批却一条结果都没有的用例，3 次后记 Crash 的条数。
$script:NoResultCount = 0
$script:NoResultFirst = ''
# 进度日志。开工时设成 <WorkDir>\run-deqp-vk.log，Write-Out 的每一行跟着追加进去。
$script:LogPath = ''
$script:LogFailed = $false
# 追上 results.csv 时文件被别的进程占用（共享冲突）的重试：间隔固定，次数与总时长都有上限。
$script:AppendRetryCount = 20
$script:AppendRetryIntervalMs = 1000
$script:AppendRetryTotalSec = 60
# 子进程不开控制台（CreateNoWindow），窄字符输出按系统 ANSI 代码页编码：deqp 与系统报错是这样，没有控制台的 pwsh 也是。
# 不指定时 .NET 按父进程控制台的代码页解码；经 ssh 或 UTF-8 控制台运行时两边对不上，.err 里的中文就丢了。
# 系统代码页取自注册表（只读）；区域格式可以与系统区域不同，所以不用 CurrentCulture，读不到时才退回它。
function Get-ChildEncoding {
  $acp = 0
  try { $acp = [int](Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\Nls\CodePage' -Name ACP).ACP } catch {
  }
  if ($acp -le 0) { $acp = [Globalization.CultureInfo]::CurrentCulture.TextInfo.ANSICodePage }
  try { return [Text.Encoding]::GetEncoding($acp) } catch { return [Text.UTF8Encoding]::new($false) }
}
$script:ChildEncoding = Get-ChildEncoding

function Write-Out([string]$Text) {
  [Console]::WriteLine($Text)
  [Console]::Out.Flush()
  if (-not $script:LogPath -or $script:LogFailed) { return }
  # 计划任务里用 *>> 重定向时，同一进程里调脚本的写法留不下 [Console]::WriteLine 的行；
  # 脚本自己写进文件，板上就有进度可看。
  try {
    [IO.File]::AppendAllText($script:LogPath, $Text + "`r`n", $utf8)
  } catch {
    $script:LogFailed = $true
    [Console]::WriteLine(("warn: cannot append to progress log {0}: {1}" -f $script:LogPath, (Get-RunErrorText $_)))
    [Console]::Out.Flush()
  }
}

# 中文错误消息经 ssh 传回会乱码，换成 '?'。整条换成异常类型会把批次号、退出码和路径一起丢掉，
# 日志就不能单独判读了；ASCII 正文要留着。中文系统镜像上的加载器报错、路径里有中文都会走到这里。
function ConvertTo-AsciiText([string]$Text) {
  if ($null -eq $Text) { return '' }
  return ($Text -replace '[^\x20-\x7E]', '?')
}

function Get-RunErrorText($Err) {
  return (ConvertTo-AsciiText $Err.Exception.Message)
}

# 沿 InnerException 取最里层的消息。调用 .NET 方法失败时外层只说"调用方法失败"，
# 真正的原因（文件被别的进程占用一类）在最里层，停止行要写出来。
function Get-ErrorReason($Err) {
  $e = $Err.Exception
  while ($e.InnerException) { $e = $e.InnerException }
  return (ConvertTo-AsciiText $e.Message)
}

# 进程 stderr 的末几行，压成一行 ASCII，放进日志。截断是为了不把整屏报错写进一行。
function Get-StderrTail([string]$Path, [int]$Lines = 3, [int]$Width = 300) {
  if (-not (Test-Path -LiteralPath $Path)) { return '' }
  $text = ''
  try { $text = [IO.File]::ReadAllText($Path, $utf8) } catch { return '' }
  $parts = @($text -split "`r?`n" | Where-Object { $_.Trim() } | Select-Object -Last $Lines)
  $one = (ConvertTo-AsciiText ($parts -join ' | ')).Trim()
  if ($one.Length -gt $Width) { $one = $one.Substring(0, $Width) + '...' }
  return $one
}

# 读 results.csv 第一列。续跑只认已有行，不管结果是 Pass 还是 Crash。
function Read-CompletedCases([string]$Path) {
  $set = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  if (-not (Test-Path -LiteralPath $Path)) { return ,$set }
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = $raw.TrimEnd("`r")
    if (-not $line) { continue }
    if ($n -eq 1 -and $line.StartsWith('case,')) { continue }
    $parts = $line.Split(',')
    if ($parts.Count -lt 2) { throw "results.csv line ${n}: expected at least 2 fields, got $($parts.Count): $line" }
    [void]$set.Add($parts[0])
  }
  return ,$set
}

# 展开清单并按 Fraction 抽样。首行以 .txt 结尾的清单是索引，每行指向一个分组文件；分组文件按平铺清单读。
# -Include 给定时只在名字以前缀开头的用例里抽样：序号与总数都按筛过的清单算，否则 -WhatIf 的统计与实际不符。
# CTS 的判断见 framework/common/tcuCommandLine.cpp:843-863（读首行，以 .txt 结尾 → parseGroupFile）。
function Write-SelectedCases {
  param(
    [string]$ListPath,
    [int]$Fraction,
    [int]$Start,
    [Collections.Generic.HashSet[string]]$Completed,
    [string]$OutFile,
    [string[]]$Include = @()
  )
  if (-not (Test-Path -LiteralPath $ListPath)) { throw "case list not found: $ListPath" }
  $firstLine = $null
  foreach ($l in [IO.File]::ReadLines($ListPath, $utf8)) { $firstLine = $l.TrimEnd("`r"); break }
  if ($null -eq $firstLine) { throw "case list is empty: $ListPath" }
  $groupMode = $firstLine.EndsWith('.txt', [StringComparison]::Ordinal)

  $files = [Collections.Generic.List[string]]::new()
  if ($groupMode) {
    $base = Split-Path -Path $ListPath -Parent
    foreach ($raw in [IO.File]::ReadLines($ListPath, $utf8)) {
      $f = $raw.Trim()
      if (-not $f -or $f.StartsWith('#')) { continue }
      $p = Join-Path $base $f
      if (-not (Test-Path -LiteralPath $p)) { throw "case list file not found: $p (listed in $ListPath)" }
      $files.Add($p)
    }
  } else {
    $files.Add($ListPath)
  }

  $total = [long]0
  $sampled = [long]0
  $skipped = [long]0
  $written = [long]0
  # 清单序号从 1 数，与 Mesa 的 --fraction-start 一致；内部数组下标从 0 数。
  $startZero = ($Start - 1) % $Fraction
  $writer = $null
  if ($OutFile) {
    $writer = [IO.StreamWriter]::new($OutFile, $false, $utf8)
    $writer.NewLine = "`n"
  }
  try {
    foreach ($file in $files) {
      foreach ($raw in [IO.File]::ReadLines($file, $utf8)) {
        $name = $raw.Trim()
        if (-not $name -or $name.StartsWith('#')) { continue }
        # 组选出来的是少数几组时，整份清单的用例不必都进批次文件。
        if (@($Include).Count -gt 0) {
          $keep = $false
          foreach ($p in $Include) {
            if ($name.StartsWith($p, [StringComparison]::Ordinal)) { $keep = $true; break }
          }
          if (-not $keep) { continue }
        }
        # 序号从 1 数：第 1、1+Fraction、……条对应数组下标 0、Fraction、……
        $index = $total
        $total++
        if (($index % $Fraction) -ne $startZero) { continue }
        $sampled++
        if ($Completed -and $Completed.Contains($name)) { $skipped++; continue }
        if ($writer) { $writer.WriteLine($name) }
        $written++
      }
    }
  } finally {
    if ($writer) { $writer.Dispose() }
  }
  [pscustomobject]@{
    Total = $total; Sampled = $sampled; Skipped = $skipped; Written = $written
    Files = $files.Count; GroupMode = $groupMode
  }
}

# 把抽样后的清单切成批次文件，返回批次描述（Id、Path、Count）。
function New-BatchFiles {
  param([string]$ListFile, [int]$BatchSize, [string]$Dir, [int]$StartSeq)
  $batches = [Collections.Generic.List[object]]::new()
  $seq = $StartSeq
  $writer = $null
  $count = 0
  $path = ''
  try {
    foreach ($raw in [IO.File]::ReadLines($ListFile, $utf8)) {
      $name = $raw.TrimEnd("`r")
      if (-not $name) { continue }
      if ($null -eq $writer) {
        $path = Join-Path $Dir ('b{0:D4}.txt' -f $seq)
        $writer = [IO.StreamWriter]::new($path, $false, $utf8)
        $writer.NewLine = "`n"
        $count = 0
      }
      $writer.WriteLine($name)
      $count++
      if ($count -ge $BatchSize) {
        $writer.Dispose()
        $writer = $null
        $batches.Add([pscustomobject]@{ Id = ('b{0:D4}' -f $seq); Path = $path; Count = $count })
        $seq++
      }
    }
  } finally {
    if ($writer) {
      $writer.Dispose()
      $batches.Add([pscustomobject]@{ Id = ('b{0:D4}' -f $seq); Path = $path; Count = $count })
    }
  }
  return ,$batches
}

# 续跑时从已有日志名接着编号，免得覆盖上一次的 qpa、out 与 err。
# 零结果批次不写 qpa，只看 qpa 会让编号从 b0001 重来，Start-Batch 就删掉上一次的 .err，
# 而那是判断为什么停的唯一完整证据（控制台只有摘要，stderr 已换成 ASCII）。
function Get-NextBatchSeq([string]$LogDir) {
  $max = 0
  if (Test-Path -LiteralPath $LogDir) {
    foreach ($pattern in @('b*.qpa', 'b*.err', 'b*.out')) {
      foreach ($f in [IO.Directory]::EnumerateFiles($LogDir, $pattern)) {
        $leaf = Split-Path -Path $f -Leaf
        if ($leaf -match '^b(\d+)\.(qpa|err|out)$') {
          $v = [int]$Matches[1]
          if ($v -gt $max) { $max = $v }
        }
      }
    }
  }
  return $max + 1
}

# 从 qpa 读新增的行。qpa 由子进程以 fopen("wb") 打开，这里用共享读打开；读不到就等下一次轮询。
function Read-LogChunk([string]$Path, [ref]$Position) {
  if (-not (Test-Path -LiteralPath $Path)) { return '' }
  $fs = $null
  try {
    $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    $pos = [long]$Position.Value
    if ($fs.Length -le $pos) { return '' }
    [void]$fs.Seek($pos, [IO.SeekOrigin]::Begin)
    $max = [int][Math]::Min([long]($fs.Length - $pos), 16777216)
    $buf = [byte[]]::new($max)
    $read = $fs.Read($buf, 0, $max)
    $Position.Value = $pos + $read
    return [Text.Encoding]::UTF8.GetString($buf, 0, $read)
  } catch {
    return ''
  } finally {
    if ($fs) { $fs.Dispose() }
  }
}

function Get-CaseStatus([string]$Xml, [string]$Fallback) {
  $m = [regex]::Match($Xml, '<Result\s+StatusCode="([^"]+)"')
  if ($m.Success) { return $m.Groups[1].Value }
  return $Fallback
}

# TestDuration 由 framework/common/tcuTestSessionExecutor.cpp:293 写成微秒，单位 us。
function Get-CaseSeconds([string]$Xml) {
  $m = [regex]::Match($Xml, '<Number[^>]*Name="TestDuration"[^>]*>(-?\d+)</Number>')
  if (-not $m.Success) { return '' }
  [long]$us = 0
  if (-not [long]::TryParse($m.Groups[1].Value, [Globalization.NumberStyles]::Integer, $inv, [ref]$us)) { return '' }
  return ([Math]::Round($us / 1000000.0, 3)).ToString('0.000', $inv)
}

# 按 qpa 容器格式解析一个批次的日志。一条用例在 #beginTestCaseResult 与 #endTestCaseResult 之间；
# 进程中途退出时没有 #endTestCaseResult，这条按 Crash 记（CTS 自带的 scripts/log/log_parser.py:114 也这样做）。
function Read-QpaResults([string]$Path) {
  $out = [Collections.Generic.List[object]]::new()
  if (-not (Test-Path -LiteralPath $Path)) { return ,$out }
  $case = $null
  $sb = [Text.StringBuilder]::new()
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $line = $raw.TrimEnd("`r")
    if ($line -match '^#beginTestCaseResult\s+(.+)$') {
      if ($case) {
        $xml = $sb.ToString()
        $out.Add([pscustomobject]@{ Case = $case; Status = (Get-CaseStatus $xml 'Crash'); Seconds = (Get-CaseSeconds $xml); Complete = $false })
      }
      $case = $Matches[1].Trim()
      [void]$sb.Clear()
      continue
    }
    if ($line -match '^#endTestCaseResult\s*$') {
      if ($case) {
        $xml = $sb.ToString()
        $out.Add([pscustomobject]@{ Case = $case; Status = (Get-CaseStatus $xml 'Crash'); Seconds = (Get-CaseSeconds $xml); Complete = $true })
        $case = $null
        [void]$sb.Clear()
      }
      continue
    }
    if ($line -match '^#terminateTestCaseResult\s+(\w+)') {
      if ($case) {
        $xml = $sb.ToString()
        $out.Add([pscustomobject]@{ Case = $case; Status = $Matches[1]; Seconds = (Get-CaseSeconds $xml); Complete = $true })
        $case = $null
        [void]$sb.Clear()
      }
      continue
    }
    if ($case) { [void]$sb.AppendLine($line) }
  }
  if ($case) {
    # 没有结束标记。若已经写了 Result，就按 Result 记；否则说明进程死在用例里。
    $xml = $sb.ToString()
    $out.Add([pscustomobject]@{ Case = $case; Status = (Get-CaseStatus $xml 'Crash'); Seconds = (Get-CaseSeconds $xml); Complete = $false })
  }
  return ,$out
}

# deqp 开始一条用例时先在 stdout 打 "Test case '<名字>'.."，再写 qpa 的 #beginTestCaseResult；跑完打 "  <结果> (<说明>)"
# [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuTestSessionExecutor.cpp:223-232、:307]。
# 最后一条 "Test case" 后面没有结果行，说明进程死在这条里。qpa 没写上或读不到这条时，用它补记 Crash。
function Get-OutOpenCase([string]$Text) {
  if (-not $Text) { return '' }
  $m = [regex]::Match($Text, "(?m)^Test case '(.+)'\.\.\r?$", [Text.RegularExpressions.RegexOptions]::RightToLeft)
  if (-not $m.Success) { return '' }
  if ($Text.Substring($m.Index + $m.Length) -match '(?m)^  [A-Za-z]+ \(') { return '' }
  return $m.Groups[1].Value
}

# deqp 把整份清单走完才打 "Test run totals:"；中途中止（ResourceError、致命错误）还会打 "Test run was ABORTED!"
# [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuApp.cpp:251、:264-265]。崩溃或被杀的进程两行都没有。
function Test-RunComplete([string]$Text) {
  if (-not $Text) { return $false }
  return (($Text -match '(?m)^Test run totals:') -and -not ($Text -match 'Test run was ABORTED!'))
}

# 删掉 results.csv 里从没开始过的用例的 Crash 行，返回删了哪些。旧版脚本在崩溃批次里给没轮到的用例累计尝试次数，
# 满 3 次就整批记 Crash；续跑把它们当已有结果跳过。开始过没有，以 logs\b*.out 的 "Test case" 行为准：
# deqp 先打这一行再写 qpa，每批收尾又是先写 .out 再追加 results.csv，所以写过结果的批次都有 .out。
# 只读 .out 不读 qpa：qpa 每批几十 MB，整轮上 GB。
function Remove-UnstartedCrashRows {
  param([string]$ResultsPath, [string]$LogDir, [bool]$DryRun)
  $started = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  $outFiles = 0
  if (Test-Path -LiteralPath $LogDir) {
    foreach ($f in [IO.Directory]::EnumerateFiles($LogDir, 'b*.out')) {
      $outFiles++
      foreach ($line in [IO.File]::ReadLines($f, $utf8)) {
        if ($line.Length -gt 14 -and $line.StartsWith("Test case '", [StringComparison]::Ordinal) -and $line.EndsWith("'..", [StringComparison]::Ordinal)) {
          [void]$started.Add($line.Substring(11, $line.Length - 14))
        }
      }
    }
  }
  # 一个 .out 都没有时分不清哪条开始过，照删会把真崩溃也删掉；多半是 -WorkDir 给错了。
  if ($outFiles -eq 0) { throw "-DropUnstartedCrash: no b*.out under $LogDir, cannot tell which cases started" }
  $header = 'case,result,seconds'
  $kept = [Collections.Generic.List[string]]::new()
  $dropped = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  $droppedRows = 0
  if (Test-Path -LiteralPath $ResultsPath) {
    $n = 0
    foreach ($raw in [IO.File]::ReadLines($ResultsPath, $utf8)) {
      $n++
      $line = $raw.TrimEnd("`r")
      if (-not $line) { continue }
      if ($n -eq 1 -and $line.StartsWith('case,')) { $header = $line; continue }
      $parts = $line.Split(',')
      if ($parts.Count -ge 2 -and $parts[1] -ceq 'Crash' -and -not $started.Contains($parts[0])) {
        [void]$dropped.Add($parts[0])
        $droppedRows++
        continue
      }
      $kept.Add($line)
    }
  }
  $backup = ''
  if (-not $DryRun -and $droppedRows -gt 0) {
    # 先留原文件，再写临时文件换上去；中途出错时 results.csv 仍是完整的旧版。
    $backup = $ResultsPath + '.bak-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
    [IO.File]::Copy($ResultsPath, $backup, $false)
    $sb = [Text.StringBuilder]::new()
    [void]$sb.Append($header).Append("`r`n")
    foreach ($l in $kept) { [void]$sb.Append($l).Append("`r`n") }
    $tmpPath = $ResultsPath + '.tmp'
    [IO.File]::WriteAllText($tmpPath, $sb.ToString(), $utf8)
    [IO.File]::Move($tmpPath, $ResultsPath, $true)
  }
  return [pscustomobject]@{
    Dropped = $dropped; DroppedRows = $droppedRows; Kept = $kept.Count
    Started = $started.Count; OutFiles = $outFiles; Backup = $backup
  }
}

function Stop-JobProcess($Job) {
  try {
    if (-not $Job.Proc.HasExited) { $Job.Proc.Kill($true) }
  } catch {
  }
  try { [void]$Job.Proc.WaitForExit(30000) } catch {
  }
}

# 轮询一批：读 qpa 新增内容，记当前用例与开始时间；超过 -TestTimeoutSec 就杀掉进程树。
function Update-Job($Job, [int]$TestTimeoutSec) {
  if ($Job.Proc.HasExited) { return }
  $now = Get-Date
  # 文件写入时间当心跳。qpa 由子进程以 fopen("wb") 打开；即使读不到共享内容，也能看出它有没有在写。
  if (Test-Path -LiteralPath $Job.QpaPath) {
    try {
      $mtime = [IO.File]::GetLastWriteTimeUtc($Job.QpaPath)
      if ($mtime -ne $Job.LastWriteUtc) {
        $Job.LastWriteUtc = $mtime
        $Job.LastWriteAt = $now
      }
    } catch {
    }
  }
  $pos = [long]$Job.QpaPos
  $text = Read-LogChunk $Job.QpaPath ([ref]$pos)
  $Job.QpaPos = $pos
  if ($text) {
    $Job.LineBuf += $text
    $parts = $Job.LineBuf -split "`n"
    $Job.LineBuf = $parts[$parts.Count - 1]
    for ($i = 0; $i -lt $parts.Count - 1; $i++) {
      $line = $parts[$i].TrimEnd("`r")
      if ($line -match '^#beginTestCaseResult\s+(.+)$') {
        $Job.CurrentCase = $Matches[1].Trim()
        $Job.CaseStart = Get-Date
        $Job.SawCase = $true
      } elseif ($line -match '^#endTestCaseResult\s*$' -or $line -match '^#terminateTestCaseResult\b') {
        $Job.CurrentCase = $null
        $Job.CaseStart = $null
      }
    }
  }
  if ($TestTimeoutSec -le 0) { return }
  if ($Job.CurrentCase) {
    if ($Job.CaseStart -and (($now - $Job.CaseStart).TotalSeconds -ge $TestTimeoutSec)) {
      $Job.TimeoutCase = $Job.CurrentCase
      $Job.Killed = 'Timeout'
      Stop-JobProcess $Job
    }
    return
  }
  # 还没开始第一条，或停在两条用例之间：从最后一次日志写入算起。
  if ((($now - $Job.LastWriteAt).TotalSeconds -ge $TestTimeoutSec)) {
    $hasData = (Test-Path -LiteralPath $Job.QpaPath) -and ((Get-Item -LiteralPath $Job.QpaPath).Length -gt 0)
    $Job.Killed = if ($Job.SawCase -or $hasData) { 'Timeout' } else { 'Startup' }
    Stop-JobProcess $Job
  }
}

# 一个槽位的着色器缓存文件。槽位是同时在跑的进程的序号，0 到 Jobs-1。
# deqp 的缓存文件只有进程内的互斥，索引也在进程内存里
# [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:422-425、:634-654]；
# 几个进程追加同一个文件时互相覆盖对方的块，读回时只校验记录头的哈希与记录尾的源码文本（同文件 :516-541），
# 中间被盖住的 SPIR-V 照样交给驱动，驱动报 "SPIR-V parsing FAILED ... out-of-bounds"。
# 按槽位分而不按批分：整轮只留 Jobs 个文件。
function Get-ShaderCachePath([string]$WorkDir, [int]$Slot) {
  return (Join-Path (Join-Path $WorkDir 'shadercache') ('j{0}.bin' -f $Slot))
}

# 取一个没有被在跑的批次占用的槽位，从小到大找。批次收尾后从 $Active 里移走，它的槽位随之空出来。
function Get-FreeJobSlot($Active, [int]$Jobs) {
  $used = [Collections.Generic.HashSet[int]]::new()
  foreach ($j in $Active) { [void]$used.Add([int]$j.Slot) }
  for ($s = 0; $s -lt $Jobs; $s++) {
    if (-not $used.Contains($s)) { return $s }
  }
  throw "no free job slot: $($used.Count) batches running, jobs $Jobs"
}

# 启动一批。参数用 ArgumentList 逐个传，路径里有空格也不用拼命令行。
function Start-Batch {
  param($Batch, [string]$PkgDir, [string]$Exe, [string]$WorkDir, [bool]$LogImages, [int]$TestTimeoutSec, [int]$Slot)
  $names = [IO.File]::ReadAllLines($Batch.Path, $utf8)
  $logDir = Join-Path $WorkDir 'logs'
  $qpa = Join-Path $logDir ($Batch.Id + '.qpa')
  $outPath = Join-Path $logDir ($Batch.Id + '.out')
  $errPath = Join-Path $logDir ($Batch.Id + '.err')
  # 批次号取自 logs\ 下已有的最大序号（qpa、out、err 都算），正常不会命中上一次的文件；
  # 删是为了同一批号重跑时不把新旧两轮的 stdout 接在一起。
  foreach ($p in @($qpa, $outPath, $errPath)) {
    if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force }
  }

  $psi = [Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = $Exe
  $psi.WorkingDirectory = $PkgDir
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $script:ChildEncoding
  $psi.StandardErrorEncoding = $script:ChildEncoding
  $psi.CreateNoWindow = $true
  foreach ($a in @(
      "--deqp-caselist-file=$($Batch.Path)",
      "--deqp-log-filename=$qpa",
      "--deqp-archive-dir=$PkgDir"
    )) {
    [void]$psi.ArgumentList.Add($a)
  }
  # 图像与着色器源码会让日志涨到几 GB；排查图像对比时再开 -LogImages。
  [void]$psi.ArgumentList.Add('--deqp-log-shader-sources=disable')
  if (-not $LogImages) { [void]$psi.ArgumentList.Add('--deqp-log-images=disable') }
  # 缓存文件给绝对路径：相对路径按进程的当前目录（PkgDir）解释，各进程会落到同一个文件上。
  # 进程启动时把自己的文件截成 0 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:432-438]。这是 deqp 的缺省值，这里写明，不依赖缺省：
  # 同一槽位的上一个进程崩溃时可能留下半条记录，截掉之后下一个进程读不到它。
  $cachePath = Get-ShaderCachePath $WorkDir $Slot
  [void]$psi.ArgumentList.Add("--deqp-shadercache-filename=$cachePath")
  [void]$psi.ArgumentList.Add('--deqp-shadercache-truncate=enable')
  # 追加的参数（glcts 的表面大小、种子与隐藏窗口）。按空格拆开逐个加入，不拼命令行，路径里有空格也不出错。
  foreach ($a in ($ExtraArgs -split '\s+')) { if ($a) { [void]$psi.ArgumentList.Add($a) } }
  # Mesa 的 panfrost-g610-vk 作业设这个变量；非 Mesa 驱动会忽略它。
  $psi.Environment['MESA_VK_IGNORE_CONFORMANCE_WARNING'] = '1'

  $proc = [Diagnostics.Process]::new()
  $proc.StartInfo = $psi
  if (-not $proc.Start()) { throw "failed to start $Exe" }
  $outTask = $proc.StandardOutput.ReadToEndAsync()
  $errTask = $proc.StandardError.ReadToEndAsync()
  $now = Get-Date
  return [pscustomobject]@{
    Batch = $Batch; Names = $names; Proc = $proc; OutTask = $outTask; ErrTask = $errTask
    QpaPath = $qpa; OutPath = $outPath; ErrPath = $errPath
    QpaPos = [long]0; LineBuf = ''; CurrentCase = $null; CaseStart = $null
    LastWriteAt = $now; LastWriteUtc = [DateTime]::MinValue
    StartAt = $now; SawCase = $false
    Killed = ''; TimeoutCase = $null
    Slot = $Slot; ShaderCachePath = $cachePath
  }
}

# 共享冲突：另一个进程打开着这个文件，不允许别人写。Windows 的错误码是 32（被别的进程占用）与 33（区段被锁）。
# 这两种等一下就好（例如板上同时有别的进程在读 results.csv 统计行数），不当作失败；其余错误不重试。
# 调用方法失败时外层是 MethodInvocationException，错误码在里层的 IOException 上，要沿 InnerException 找。
function Test-ShareViolation($Err) {
  $e = $Err.Exception
  while ($e) {
    $code = 0
    try { $code = $e.HResult -band 0xFFFF } catch {
    }
    if ($code -eq 32 -or $code -eq 33) { return $true }
    $e = $e.InnerException
  }
  return $false
}

# 追加结果。文件头只在新建时写一次。文件被占用时重试，次数与总时长都有上限。
# 返回 $null 表示写进去了；否则返回失败的对象，由调用者停下整轮并写出文件与原因。
# 一批的结果一次写入：写到一半出错时把文件退回到追加之前的位置，不留半行。
function Add-ResultRows($Rows, [string]$WorkDir) {
  if (-not $Rows -or @($Rows).Count -eq 0) { return $null }
  $path = Join-Path $WorkDir 'results.csv'
  $new = (-not (Test-Path -LiteralPath $path)) -or ((Get-Item -LiteralPath $path).Length -eq 0)
  $sb = [Text.StringBuilder]::new()
  if ($new) { [void]$sb.Append("case,result,seconds`r`n") }
  foreach ($r in $Rows) {
    [void]$sb.Append(('{0},{1},{2}' -f $r.Case, $r.Status, $r.Seconds)).Append("`r`n")
  }
  $bytes = $utf8.GetBytes($sb.ToString())
  $tries = 0
  $start = Get-Date
  $reason = ''
  while ($true) {
    $tries++
    $fs = $null
    try {
      # 共享读：别的进程仍可以读这份结果表。
      $fs = [IO.FileStream]::new($path, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::Read)
      $begin = $fs.Length
      try {
        $fs.Write($bytes, 0, $bytes.Length)
        $fs.Flush()
      } catch {
        try { $fs.SetLength($begin) } catch {
        }
        throw
      }
      $elapsed = ((Get-Date) - $start).TotalSeconds
      if ($tries -gt 1) {
        Write-Out ("results.csv: append retried {0} times in {1:0.0}s, another process had it open: {2}" -f ($tries - 1), $elapsed, $path)
      }
      return $null
    } catch {
      $reason = Get-ErrorReason $_
      $elapsed = ((Get-Date) - $start).TotalSeconds
      $retry = (Test-ShareViolation $_) -and ($tries -lt $script:AppendRetryCount) -and ($elapsed -lt $script:AppendRetryTotalSec)
      if (-not $retry) {
        return [pscustomobject]@{ Path = $path; Reason = $reason; Tries = $tries; Seconds = $elapsed }
      }
      Start-Sleep -Milliseconds $script:AppendRetryIntervalMs
    } finally {
      if ($fs) { $fs.Dispose() }
    }
  }
}

# 收一批：写原始日志与结果，返回要重新排队的用例。
# Rows 是这一批写进 results.csv 的行，Requeue 是没有结果、要排进新批次的用例；两者不重叠，加起来是这一批的条数。
function Complete-Batch {
  param($Job, [string]$WorkDir, [Collections.Generic.HashSet[string]]$Completed, [hashtable]$Attempts)
  if (-not $Job.Proc.HasExited) { Stop-JobProcess $Job }
  try { [void]$Job.Proc.WaitForExit(30000) } catch {
  }
  if (-not $Job.Proc.HasExited) { throw "deqp-vk process did not exit: $($Job.Batch.Id)" }
  $stdout = ''
  $stderr = ''
  try { $stdout = $Job.OutTask.GetAwaiter().GetResult() } catch {
  }
  try { $stderr = $Job.ErrTask.GetAwaiter().GetResult() } catch {
  }
  [IO.File]::WriteAllText($Job.OutPath, $stdout, $utf8)
  [IO.File]::WriteAllText($Job.ErrPath, $stderr, $utf8)

  $logRows = Read-QpaResults $Job.QpaPath
  $byCase = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
  foreach ($r in $logRows) {
    if (-not $byCase.ContainsKey($r.Case)) { $byCase[$r.Case] = $r }
  }
  # qpa 里没有、stdout 却显示已经开始的最后一条。qpa 里已经有别的结果时，它就是死在里面的那条，记 Crash；
  # qpa 一条结果都没有时（进程在第一条用例里就中断，写进 qpa 的那点内容随 abort 一起丢掉，
  # 板上 b0419、b0421、b0423 都是这样），分不清是这条用例崩的，还是被前一批留下的设备丢失带下去的：
  # 这一次只算它的一次尝试，见下面 $startedNoResult 的用法。
  $openOut = Get-OutOpenCase $stdout
  $startedNoResult = ''
  if ($openOut -and -not $byCase.ContainsKey($openOut)) {
    if ($logRows.Count -gt 0) {
      $r = [pscustomobject]@{ Case = $openOut; Status = 'Crash'; Seconds = ''; Complete = $false }
      $logRows.Add($r)
      $byCase[$openOut] = $r
    } else {
      $startedNoResult = $openOut
    }
  }
  # 读不到共享内容时，超时那一刻不知道用例名；从日志末尾没有结束标记的那条找回来。
  if ($Job.Killed -eq 'Timeout' -and -not $Job.TimeoutCase) {
    $open = @($logRows | Where-Object { -not $_.Complete })
    if ($open.Count -gt 0) { $Job.TimeoutCase = $open[$open.Count - 1].Case }
  }
  if ($Job.Killed -eq 'Timeout' -and $Job.TimeoutCase) {
    $seconds = ''
    if ($byCase.ContainsKey($Job.TimeoutCase)) { $seconds = $byCase[$Job.TimeoutCase].Seconds }
    $byCase[$Job.TimeoutCase] = [pscustomobject]@{ Case = $Job.TimeoutCase; Status = 'Timeout'; Seconds = $seconds }
  }

  $rows = [Collections.Generic.List[object]]::new()
  $unrun = [Collections.Generic.List[string]]::new()
  foreach ($name in $Job.Names) {
    if ($byCase.ContainsKey($name)) {
      if ($Completed.Contains($name)) { continue }
      $rows.Add($byCase[$name])
      [void]$Completed.Add($name)
    } else {
      $unrun.Add($name)
    }
  }
  # 日志里有、批次清单里没有的用例不改结果，只提示；出现它说明清单或日志对不上。
  $nameSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($n in $Job.Names) { [void]$nameSet.Add($n) }
  foreach ($k in $byCase.Keys) {
    if (-not $nameSet.Contains($k)) {
      $script:UnknownLogCaseCount++
      if (-not $script:UnknownLogCaseFirst) {
        $script:UnknownLogCaseFirst = $k
        Write-Out ("warn: case in log but not in batch list: {0} (further cases counted)" -f $k)
      }
    }
  }

  # 没有结果的用例一律重新排队，不写 results.csv。进程死在某一条上时，排在后面的用例只是没轮到；
  # deqp 按测试树的顺序跑，不按清单顺序，所以也说不出"下一条"是谁，不能替它们记 Crash。
  # 两种情形算某条用例自己的一次尝试，同一条 3 次都这样才记它自己为 Crash：
  #   - deqp 跑了这一批里别的用例、报整份清单走完、唯独没有这一条（清单里有、程序里没有一类）；
  #   - 这一批只有它的开头行、一条结果都没有：它排在第一批就中断，见上面 $startedNoResult。
  # 整批一条都没跑的不算尝试：那是程序或清单整体出了问题，交给主循环的连续零结果判断停下，
  # 不然 3 轮之后会把整批记成 Crash。
  $runComplete = (-not $Job.Killed) -and (Test-RunComplete $stdout)
  $countAttempts = $runComplete -and ($rows.Count -gt 0)
  $requeue = [Collections.Generic.List[string]]::new()
  $attemptCase = ''
  $attemptNo = 0
  foreach ($name in $unrun) {
    if ($Completed.Contains($name)) { continue }
    $crashed = $name -ceq $startedNoResult
    if (-not $crashed -and -not $countAttempts) { $requeue.Add($name); continue }
    $a = 1
    if ($Attempts.ContainsKey($name)) { $a = [int]$Attempts[$name] + 1 }
    $Attempts[$name] = $a
    if ($a -lt 3) {
      $requeue.Add($name)
      if ($crashed) { $attemptCase = $name; $attemptNo = $a }
      continue
    }
    $rows.Add([pscustomobject]@{ Case = $name; Status = 'Crash'; Seconds = '' })
    [void]$Completed.Add($name)
    if ($crashed) {
      $script:NoResultCount++
      if (-not $script:NoResultFirst) {
        $script:NoResultFirst = $name
        Write-Out ("warn: case crashed with no result after {0} attempts, recorded as Crash: {1} (further cases counted)" -f $a, $name)
      }
      continue
    }
    $script:NoStartCount++
    if (-not $script:NoStartFirst) {
      $script:NoStartFirst = $name
      Write-Out ("warn: case did not start after {0} attempts, recorded as Crash: {1} (further cases counted)" -f $a, $name)
    }
  }
  $writeError = $null
  if ($rows.Count) { $writeError = Add-ResultRows $rows $WorkDir }
  # 一条结果都没有、stdout 里连用例开头都没有：进程在初始化或加载阶段就死了，连 #beginTestCaseResult 都没写
  # [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/qphelper/qpTestLog.c:441-451]。连续几批都这样的判断在主循环里做。
  # 有用例开头的批次不算零结果：那是崩在那条用例里，按上面的一次尝试处理。
  $anyStarted = ($byCase.Count -gt 0) -or $stdout.Contains("Test case '")
  return [pscustomobject]@{
    Rows = $rows; Requeue = $requeue; Killed = $Job.Killed; ExitCode = $Job.Proc.ExitCode
    Empty = ($rows.Count -eq 0 -and $requeue.Count -gt 0 -and -not $anyStarted); RunComplete = $runComplete
    AttemptCase = $attemptCase; AttemptNo = $attemptNo; WriteError = $writeError
  }
}

function Invoke-RunDeqpVk {
  $script:UnknownLogCaseCount = 0
  $script:UnknownLogCaseFirst = ''
  $script:NoStartCount = 0
  $script:NoStartFirst = ''
  $script:NoResultCount = 0
  $script:NoResultFirst = ''
  $script:LogPath = ''
  $script:LogFailed = $false
  if ($FractionStart -gt $Fraction) { throw "-FractionStart ($FractionStart) must be between 1 and -Fraction ($Fraction)" }
  if (-not $PkgDir) { $PkgDir = $PSScriptRoot }
  $PkgDir = [IO.Path]::GetFullPath($PkgDir)
  if (-not $Exe) {
    $Exe = Join-Path $PkgDir 'deqp-vk.exe'
  } elseif (-not [IO.Path]::IsPathRooted($Exe)) {
    $Exe = Join-Path $PkgDir $Exe
  }
  $Exe = [IO.Path]::GetFullPath($Exe)
  if (-not $Caselist) { $Caselist = Join-Path $PkgDir 'vk-default.txt' }
  $Caselist = [IO.Path]::GetFullPath($Caselist)
  if (-not $WorkDir) { $WorkDir = Join-Path $PkgDir ('run-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
  $WorkDir = [IO.Path]::GetFullPath($WorkDir)
  if (-not (Test-Path -LiteralPath $Caselist)) { throw "case list not found: $Caselist" }
  # -Include 的前缀列表：一个参数里用逗号连写也可以。
  $includeList = @(foreach ($v in @($Include)) { foreach ($p in ($v -split ',')) { $t = $p.Trim(); if ($t) { $t } } })
  $resultsPath = Join-Path $WorkDir 'results.csv'
  $logsDir = Join-Path $WorkDir 'logs'
  $caseDir = Join-Path $WorkDir 'caselists'
  # -WhatIf 不建目录。平时先建好，进度日志从第一行起就落进去。
  if (-not $WhatIfPreference) {
    New-Item -ItemType Directory -Force $WorkDir, $logsDir, $caseDir, (Join-Path $WorkDir 'shadercache') | Out-Null
    $script:LogPath = Join-Path $WorkDir 'run-deqp-vk.log'
    $script:LogFailed = $false
    $argText = "-PkgDir {0} -Exe {1} -Caselist {2} -Fraction {3} -FractionStart {4} -Jobs {5} -BatchSize {6} -TestTimeoutSec {7} -WorkDir {8}" -f `
      $PkgDir, $Exe, $Caselist, $Fraction, $FractionStart, $Jobs, $BatchSize, $TestTimeoutSec, $WorkDir
    if ($LogImages) { $argText += ' -LogImages' }
    if ($DropUnstartedCrash) { $argText += ' -DropUnstartedCrash' }
    if (@($includeList).Count -gt 0) { $argText += " -Include $($includeList -join ',')" }
    if ($ExtraArgs) { $argText += " -ExtraArgs $ExtraArgs" }
    # 续跑接着写同一个文件；这一行分出每一次运行，并留下参数。
    Write-Out ("==== {0} run-deqp-vk: {1}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $argText)
  }
  # -WhatIf 只统计要删几行，不改文件；统计用例数时把这些行当作已删。
  $dropNames = $null
  if ($DropUnstartedCrash) {
    $drop = Remove-UnstartedCrashRows -ResultsPath $resultsPath -LogDir $logsDir -DryRun ([bool]$WhatIfPreference)
    if ($WhatIfPreference) {
      $dropNames = $drop.Dropped
      Write-Out ("drop unstarted crash: would drop {0} Crash rows, keep {1} rows ({2} started cases in {3} .out files)" -f `
          $drop.DroppedRows, $drop.Kept, $drop.Started, $drop.OutFiles)
    } elseif ($drop.DroppedRows -gt 0) {
      Write-Out ("drop unstarted crash: dropped {0} Crash rows, kept {1} rows ({2} started cases in {3} .out files), backup {4}" -f `
          $drop.DroppedRows, $drop.Kept, $drop.Started, $drop.OutFiles, $drop.Backup)
    } else {
      Write-Out ("drop unstarted crash: nothing to drop, results.csv unchanged ({0} rows)" -f $drop.Kept)
    }
  }
  $completed = Read-CompletedCases $resultsPath
  if ($dropNames) { foreach ($n in $dropNames) { [void]$completed.Remove($n) } }

  if ($WhatIfPreference) {
    $stats = Write-SelectedCases -ListPath $Caselist -Fraction $Fraction -Start $FractionStart -Completed $completed -OutFile '' -Include $includeList
    $batchCount = if ($stats.Written -gt 0) { [long][Math]::Ceiling($stats.Written / [double]$BatchSize) } else { 0 }
    Write-Out ("caselist: {0}" -f $Caselist)
    Write-Out ("source files: {0} ({1})" -f $stats.Files, $(if ($stats.GroupMode) { 'group index' } else { 'flat list' }))
    Write-Out ("cases: {0}" -f $stats.Total)
    Write-Out ("fraction: {0}/{1} (start {2})" -f $FractionStart, $Fraction, $FractionStart)
    Write-Out ("sampled: {0}" -f $stats.Sampled)
    Write-Out ("resume: {0}" -f $stats.Skipped)
    Write-Out ("selected: {0}" -f $stats.Written)
    Write-Out ("batches: {0} ({1} per batch)" -f $batchCount, $BatchSize)
    Write-Out 'DRY-RUN: nothing executed'
    return 0
  }

  if (-not (Test-Path -LiteralPath $Exe)) { throw "deqp-vk.exe not found: $Exe" }
  # glcts 的运行数据在 gl_cts\ 下，deqp-vk 在 vulkan\ 下；两者共用同一个 -PkgDir（产物目录）。
  $dataDir = Join-Path $PkgDir $(if ([IO.Path]::GetFileName($Exe) -ieq 'glcts.exe') { 'gl_cts' } else { 'vulkan' })
  if (-not (Test-Path -LiteralPath $dataDir)) { throw "runtime data dir not found: $dataDir (package incomplete)" }

  if (-not (Test-Path -LiteralPath $resultsPath)) {
    [IO.File]::WriteAllText($resultsPath, "case,result,seconds`r`n", $utf8)
  }
  $completed = Read-CompletedCases $resultsPath

  $allFile = Join-Path $caseDir 'all.txt'
  $stats = Write-SelectedCases -ListPath $Caselist -Fraction $Fraction -Start $FractionStart -Completed $completed -OutFile $allFile -Include $includeList
  Write-Out ("cases: {0}, fraction {1}/{2} (start {3}), sampled {4}, already done {5}, selected {6}" -f `
      $stats.Total, $FractionStart, $Fraction, $FractionStart, $stats.Sampled, $stats.Skipped, $stats.Written)
  if ($stats.Written -eq 0) {
    Write-Out 'RUN-DEQP-VK: DONE (nothing to run)'
    return 0
  }

  $nextSeq = Get-NextBatchSeq $logsDir
  $batches = New-BatchFiles -ListFile $allFile -BatchSize $BatchSize -Dir $caseDir -StartSeq $nextSeq
  $nextSeq += $batches.Count
  $queue = [Collections.Generic.List[object]]::new()
  foreach ($b in $batches) { $queue.Add($b) }
  $active = [Collections.Generic.List[object]]::new()
  $attempts = @{}
  $counts = @{}
  $writtenRows = [long]0
  $emptyRuns = 0          # 连续零结果批次数
  $stopReason = ''

  Write-Out ("batches: {0}, jobs: {1}, batch size: {2}, test timeout: {3}s" -f $queue.Count, $Jobs, $BatchSize, $TestTimeoutSec)
  try {
    while (-not $stopReason -and ($queue.Count -gt 0 -or $active.Count -gt 0)) {
      while ($active.Count -lt $Jobs -and $queue.Count -gt 0) {
        $b = $queue[0]
        $queue.RemoveAt(0)
        $names = @([IO.File]::ReadAllLines($b.Path, $utf8) | Where-Object { -not $completed.Contains($_) })
        if ($names.Count -eq 0) { continue }
        if ($names.Count -ne $b.Count) {
          [IO.File]::WriteAllLines($b.Path, $names, $utf8)
          $b = [pscustomobject]@{ Id = $b.Id; Path = $b.Path; Count = $names.Count }
        }
        $slot = Get-FreeJobSlot $active $Jobs
        # 缓存文件写成相对 WorkDir 的路径：行短，WorkDir 里有中文时也不变成 '?'。
        Write-Out ("start {0}: {1} cases, shader cache shadercache\j{2}.bin" -f $b.Id, $b.Count, $slot)
        $active.Add((Start-Batch -Batch $b -PkgDir $PkgDir -Exe $Exe -WorkDir $WorkDir -LogImages:$LogImages.IsPresent -TestTimeoutSec $TestTimeoutSec -Slot $slot))
      }
      Start-Sleep -Milliseconds 500
      for ($i = $active.Count - 1; $i -ge 0; $i--) {
        $j = $active[$i]
        Update-Job $j $TestTimeoutSec
        if (-not $j.Proc.HasExited) { continue }
        $active.RemoveAt($i)
        # 超时被杀与正常退出都走收尾；一条结果都没有时整批重新排队，不抛错：
        # 抛错会连累同时在跑的批次，整轮停在第一批。
        $res = Complete-Batch -Job $j -WorkDir $WorkDir -Completed $completed -Attempts $attempts
        if ($res.WriteError) {
          # 结果表写不进去就停：接着跑只会再丢结果，停止行写出文件与原因。
          $stopReason = ("cannot append {0} results to {1} after {2} tries in {3:0.0}s: {4}" -f `
              $res.Rows.Count, $res.WriteError.Path, $res.WriteError.Tries, $res.WriteError.Seconds, $res.WriteError.Reason)
          Write-Out ("append {0}: failed after {1} tries in {2:0.0}s, {3} results not written: {4}" -f `
              $j.Batch.Id, $res.WriteError.Tries, $res.WriteError.Seconds, $res.Rows.Count, $res.WriteError.Reason)
          break
        }
        foreach ($r in $res.Rows) {
          if ($counts.ContainsKey($r.Status)) { $counts[$r.Status] = [int]$counts[$r.Status] + 1 } else { $counts[$r.Status] = 1 }
        }
        $writtenRows += $res.Rows.Count
        $seconds = [int]((Get-Date) - $j.StartAt).TotalSeconds
        $extra = if ($res.Killed) { ", killed=$($res.Killed)" } else { '' }
        if ($res.AttemptCase) {
          # 这一批只有这条用例的开头行、一条结果都没有：只算它的一次尝试，不写结果，也不算零结果。
          # 它排在重排批的第一条，再崩两次才记 Crash。
          $emptyRuns = 0
          Write-Out ("attempt {0}: exit {1}, {2} results, case without result {3}/3: {4}, {5} queued again, {6} s{7}; stderr: {8}" -f `
              $j.Batch.Id, $res.ExitCode, $res.Rows.Count, $res.AttemptNo, $res.AttemptCase, $res.Requeue.Count, $seconds, $extra,
              (Get-StderrTail $j.ErrPath))
        } elseif ($res.Empty) {
          $emptyRuns++
          # break 在重排队之前，停下的这批并不排队。照写 "N queued again" 会与日志不符，
          # 也会让人以为续跑不用管；这里改写剩余条数与去处。
          $stopNow = $emptyRuns -ge 3
          $queued = if ($stopNow) {
            '{0} left for next run (stopping)' -f $res.Requeue.Count
          } else {
            '{0} queued again' -f $res.Requeue.Count
          }
          Write-Out ("empty {0}: exit {1}, no case results{2}, {3}, streak {4}/3; stderr: {5}" -f `
              $j.Batch.Id, $res.ExitCode, $extra, $queued, $emptyRuns, (Get-StderrTail $j.ErrPath))
          if ($stopNow) {
            $stopReason = ("no case results from {0} batches in a row (last {1}, exit {2})" -f $emptyRuns, $j.Batch.Id, $res.ExitCode)
            break
          }
        } else {
          $emptyRuns = 0
          # results 是写进 results.csv 的行数，failed 是其中的硬失败，not run 是没有结果、下面重排的条数。
          $failed = @($res.Rows | Where-Object { $script:HardFailure -contains $_.Status }).Count
          Write-Out ("done {0}: {1} results, {2} failed, {3} not run, {4} s{5}" -f $j.Batch.Id, $res.Rows.Count, $failed, $res.Requeue.Count, $seconds, $extra)
        }
        if ($res.Requeue.Count) {
          $newId = 'b{0:D4}' -f $nextSeq
          $nextSeq++
          $newPath = Join-Path $caseDir ($newId + '.txt')
          [IO.File]::WriteAllLines($newPath, @($res.Requeue), $utf8)
          $queue.Insert(0, [pscustomobject]@{ Id = $newId; Path = $newPath; Count = $res.Requeue.Count })
          Write-Out ("requeue {0}: {1} cases" -f $newId, $res.Requeue.Count)
        }
      }
    }
    # 停下之前先把在跑的批次收尾，已经产生的结果落盘，不给 finally 一杀了之。
    if ($stopReason) {
      foreach ($j in $active) {
        $res = Complete-Batch -Job $j -WorkDir $WorkDir -Completed $completed -Attempts $attempts
        if ($res.WriteError) {
          Write-Out ("drained {0}: {1} results not written, cannot append to {2}: {3}" -f `
              $j.Batch.Id, $res.Rows.Count, $res.WriteError.Path, $res.WriteError.Reason)
          continue
        }
        foreach ($r in $res.Rows) {
          if ($counts.ContainsKey($r.Status)) { $counts[$r.Status] = [int]$counts[$r.Status] + 1 } else { $counts[$r.Status] = 1 }
        }
        $writtenRows += $res.Rows.Count
        Write-Out ("drained {0}: {1} results, {2} left for next run, exit {3}" -f $j.Batch.Id, $res.Rows.Count, $res.Requeue.Count, $res.ExitCode)
      }
      $active.Clear()
    }
  } finally {
    foreach ($j in $active) {
      try { if (-not $j.Proc.HasExited) { $j.Proc.Kill($true) } } catch {
      }
    }
  }

  $statusText = (($counts.GetEnumerator() | Sort-Object Key | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ', ')
  if ($script:UnknownLogCaseCount -gt 0) {
    Write-Out ("warn: cases in log but not in batch list: {0} total (first: {1})" -f $script:UnknownLogCaseCount, $script:UnknownLogCaseFirst)
  }
  if ($script:NoStartCount -gt 0) {
    Write-Out ("warn: cases recorded as Crash after 3 attempts: {0} total (first: {1})" -f $script:NoStartCount, $script:NoStartFirst)
  }
  if ($script:NoResultCount -gt 0) {
    Write-Out ("warn: cases crashed without result in 3 batches: {0} total (first: {1})" -f $script:NoResultCount, $script:NoResultFirst)
  }
  Write-Out ("results: {0} rows this run, {1} cases with results in {2}" -f $writtenRows, $completed.Count, $resultsPath)
  Write-Out ("status: {0}" -f $statusText)
  Write-Out ("logs: {0}" -f $logsDir)
  if ($script:LogPath) { Write-Out ("progress log: {0}" -f $script:LogPath) }
  if ($stopReason) {
    Write-Out ("RUN-DEQP-VK: FAIL ({0})" -f $stopReason)
    return 1
  }
  Write-Out 'RUN-DEQP-VK: DONE'
  return 0
}

# 被 test\run-tests.ps1 点源时只加载函数，不启动。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    $code = Invoke-RunDeqpVk
    exit $code
  } catch {
    Write-Out ("RUN-DEQP-VK: FAIL ({0})" -f (Get-RunErrorText $_))
    exit 1
  }
}
