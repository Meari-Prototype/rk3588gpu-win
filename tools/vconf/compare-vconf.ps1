# compare-vconf.ps1：把结果文件 results.tsv 对照预期清单与上一轮的结果归类，写一份报告。
# 一份结果文件可能同时有 scans 与 decode 两种方式的行：一个 (suite, name, mode) 一行，各算一次。
# 归类按次序先中先得：
#   本次通过（pass 或 ok）→ 清单里有这一段时 stale（清单过期，可删掉这一行），否则算通过；
#   本次 decoded（两项参照都没有给）→ noref，只列出，不算失败；
#   本次不通过、清单里有这一段且结论相同 → known；结论不同 → changed；
#   清单里没有这一段、上一轮这一段通过 → regress；其余 → unique。
# 清单里有而结果里一段都没有的 → notrun，只列出。
# 扫描方式另有一条：清单登记为 fail、timeout、crash 的段只在解码方式下比，扫描不解码，
# 清单里的这一行在扫描方式下当作没有登记（扫描通过时不算 stale，不通过时归 regress 或 unique）。
# 末行 COMPARE-VCONF: OK (no unexpected results) 或
#   COMPARE-VCONF: FAIL (<n> unexpected: regress=<n> unique=<n> changed=<n>)。
# 退出码：0 没有 regress、unique、changed；2 有；1 输入读不进或行形不对（写出文件与行号）。
# stale、noref、notrun 不影响退出码。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\vconf\compare-vconf.ps1 -Results D:\vconf\run-scan\results.tsv

  pwsh -NoProfile -File tools\vconf\compare-vconf.ps1 -Results C:\rock5t\vconf\run-smoke\results.tsv `
    -Expect C:\rock5t\vconf\vconf-expect.txt -Previous D:\vconf\run-scan\results.tsv

.DESCRIPTION
  1. 读预期清单（-Expect，缺省是脚本同目录的 vconf-expect.txt）：每行 <suite>/<name> 与结论，
     中间是制表符或空格；# 起到行尾是注释。只登记不通过的段，结论词取 unsupported、parser、
     fail、error、timeout、crash 之一。清单不在、结论词不在表里、同一段两行、一行只有段名，都写出行号。
  2. 读结果文件（-Results）与上一轮结果（-Previous）：十列，列名与次序见 docs/video/testing/conformance/reference.md 的
     「运行脚本」一节里的「results.tsv 的列」。缺 result 列或某行的列数不对时报出文件与行号。
     -Previous 按 (suite, name) 配对，不看方式：上一轮扫描的 ok 可以作本轮解码的「上一轮通过」。
  3. 逐行归类，报告按 regress、unique、changed、known、stale、noref、notrun 的次序写：
     每类先一行「<类名>: <个数>」，再逐段「  <suite>/<name> <mode> <本次结论> [expected <清单的结论>] <原因>」。
     known 一类只在给 -ShowKnown 时逐段列出，其余情况只有个数。
     报告的倒数第二行是各类的个数，末行是结论。
  4. -Report 把同一份报告另存一份，内容与屏幕输出相同。
  本脚本只读，不改结果文件与预期清单。
#>
# 文档：VID-TEST-CONF
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 运行脚本写出的结果文件，十列、制表符分隔
  [Parameter(Mandatory = $true)][string]$Results,
  # 预期清单。缺省是脚本同目录的 vconf-expect.txt；它不在时报错，不当成空清单
  [string]$Expect,
  # 上一轮的结果文件，用来判回退（regress）。可缺
  [string]$Previous,
  # 把同样的报告另存一份到这个文件
  [string]$Report,
  # 逐段列出 known 一类（缺省只报个数）
  [switch]$ShowKnown
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
# 结果文件的列，次序即接口文档里的次序。按列名取用，列名缺一个就报错。
$script:ResultColumns = @('suite', 'name', 'mode', 'result', 'frames', 'first_bad', 'md5', 'seconds', 'exit', 'reason')
# 预期清单的结论词只有这六种：pass、ok、decoded 不是清单里的词（清单只登记不通过的段）。
$script:ExpectWords = @('unsupported', 'parser', 'fail', 'error', 'timeout', 'crash')
# 本次通过：解码方式的 pass 与扫描方式的 ok。
$script:PassWords = @('pass', 'ok')
# 只在解码方式下成立的三种结论。扫描不解码，清单登记这三种的段在扫描方式下当作没有登记。
$script:DecodeOnlyWords = @('fail', 'timeout', 'crash')
# 报告的类别与次序。
$script:ClassOrder = @('regress', 'unique', 'changed', 'known', 'stale', 'noref', 'notrun')
# 报告按 CRLF 写：它在 Windows 上编辑与归档，照 tools\cts\compare-baseline.ps1。
$script:ReportNewLine = "`r`n"

# 拒绝与失败统一走这里：调用方写一行失败原因（文件、行号、字段、取值），退出码 1。
function Stop-WithReason([string]$Reason) {
  throw [Exception]::new($Reason)
}

# 中文错误消息经 ssh 传回会乱码，换成 '?'；ASCII 正文（路径、字段、取值）留着。
# 制表符与换行换成空格：失败原因写在末行的一行里，原文里的分隔符不能把那一行断开。
function ConvertTo-AsciiText([string]$Text) {
  if ($null -eq $Text) { return '' }
  $one = $Text -replace "[`t`r`n]", ' '
  return ($one -replace '[^\x20-\x7E]', '?')
}

# 沿 InnerException 取最里层的消息：读文件失败时外层只说「调用方法失败」。
function Get-ErrorReason($Err) {
  $e = $Err.Exception
  while ($e.InnerException) { $e = $e.InnerException }
  return (ConvertTo-AsciiText $e.Message)
}

function Resolve-FullPath([string]$Path) {
  return [IO.Path]::GetFullPath($Path)
}

# 读预期清单。每行「<suite>/<name>」加结论，中间是制表符或空格；# 起到行尾是注释。
# 返回 段名 -> 一条登记（结论与行号）。清单只登记不通过的段，因此清单里的每一行都是一个期望的不通过。
function Read-ExpectList([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
    Stop-WithReason "expect file $Path not found"
  }
  $map = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
  $lines = [IO.File]::ReadAllLines($Path, $utf8)
  for ($i = 0; $i -lt $lines.Count; $i++) {
    # 行尾可以是 LF 或 CRLF：清单在 Windows 上手改过是 CRLF，脚本写出的可能是 LF。
    $raw = $lines[$i].TrimEnd("`r")
    $hash = $raw.IndexOf('#')
    $text = if ($hash -ge 0) { $raw.Substring(0, $hash) } else { $raw }
    $text = $text.Trim()
    if ($text -eq '') { continue }
    $m = [regex]::Match($text, '^(\S+)[ \t]+(\S+)$')
    if (-not $m.Success) {
      Stop-WithReason "expect file $Path line $($i + 1) is not '<suite>/<name> <result>': $text"
    }
    $segment = $m.Groups[1].Value
    $word = $m.Groups[2].Value
    if (-not $segment.Contains('/')) {
      Stop-WithReason "expect file $Path line $($i + 1) has '$segment' before the result, expected '<suite>/<name>': $text"
    }
    if ($script:ExpectWords -cnotcontains $word) {
      Stop-WithReason "expect file $Path line $($i + 1) has result '$word' for $segment, expected one of unsupported, parser, fail, error, timeout, crash"
    }
    if ($map.ContainsKey($segment)) {
      $first = $map[$segment].Line
      Stop-WithReason "expect file $Path line $($i + 1) repeats segment '$segment' (already at line $first)"
    }
    $map[$segment] = [pscustomobject]@{ Segment = $segment; Word = $word; Line = $i + 1 }
  }
  return $map
}

# 读结果文件：首行列名，其余每行按制表符切。列名缺一个、某行的列数不对时报出文件与行号。
# -Previous 与 -Results 是同一个格式，用同一个函数读。
function Read-ResultsRows([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
    Stop-WithReason "results file $Path not found"
  }
  $lines = [IO.File]::ReadAllLines($Path, $utf8)
  if ($lines.Count -eq 0) { Stop-WithReason "results file $Path is empty" }
  $header = $lines[0].TrimEnd("`r").TrimStart([char]0xFEFF)
  $names = $header.Split("`t")
  $index = @{}
  for ($c = 0; $c -lt $names.Count; $c++) { $index[$names[$c].Trim()] = $c }
  foreach ($column in $script:ResultColumns) {
    if (-not $index.ContainsKey($column)) {
      Stop-WithReason "results file $Path line 1 has no '$column' column: header '$header'"
    }
  }
  $rows = [Collections.Generic.List[object]]::new()
  for ($i = 1; $i -lt $lines.Count; $i++) {
    $text = $lines[$i].TrimEnd("`r")
    if ($text.Trim() -eq '') { continue }
    $f = $text.Split("`t")
    if ($f.Count -ne $names.Count) {
      Stop-WithReason "results file $Path line $($i + 1) has $($f.Count) field(s), expected $($names.Count): $text"
    }
    $rows.Add([pscustomobject]@{
        Suite = $f[$index['suite']]; Name = $f[$index['name']]; Mode = $f[$index['mode']]
        Result = $f[$index['result']]; Reason = $f[$index['reason']]; Line = $i + 1
      })
  }
  # 前面加逗号：一段结果也没有时也返回一张表，调用方不必另判 $null。
  return , $rows.ToArray()
}

# 报告里一段一行：段名、方式、本次结论，清单里有这一段时加 [expected <清单的结论>]，最后是原因。
# 原因取结果文件 reason 列原文；`-` 表示探针没有给原因，此时不写，行尾不留空格。
function New-ReportLine([string]$Segment, [string]$Mode, [string]$Result, [string]$Expected, [string]$Reason) {
  $text = '  {0} {1} {2}' -f $Segment, $Mode, $Result
  if ($Expected) { $text += " [expected $Expected]" }
  if ($Reason -and $Reason -ne '-') { $text += ' ' + $Reason }
  return $text
}

function Invoke-Compare {
  $resultsPath = Resolve-FullPath $Results
  if (-not (Test-Path -LiteralPath $resultsPath -PathType Leaf)) {
    Stop-WithReason "results file $resultsPath not found"
  }
  $expectPath = if ($Expect) { Resolve-FullPath $Expect } else { Join-Path $PSScriptRoot 'vconf-expect.txt' }
  # 预期清单不在时报错，不当成空清单：空清单会把每一个不通过的段都算成本项目独有，
  # 判读时看不出是清单没找到。
  $expect = Read-ExpectList $expectPath

  # 上一轮的结果只用 (suite, name) 配对，留下通过的段名即可：上一轮扫描的 ok 也能作本轮解码的「上一轮通过」。
  $previousPath = ''
  $previousRows = 0
  $previousPass = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  if ($Previous) {
    $previousPath = Resolve-FullPath $Previous
    $prev = Read-ResultsRows $previousPath
    $previousRows = $prev.Count
    foreach ($row in $prev) {
      if ($script:PassWords -ccontains $row.Result) { [void]$previousPass.Add("$($row.Suite)/$($row.Name)") }
    }
  }

  $rows = Read-ResultsRows $resultsPath
  $lines = @{}
  foreach ($class in $script:ClassOrder) { $lines[$class] = [Collections.Generic.List[string]]::new() }
  $passCount = 0
  # 结果里出现过的段名，用来算 notrun。两种方式各一行时只算一个段。
  $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($row in $rows) {
    $segment = "$($row.Suite)/$($row.Name)"
    [void]$seen.Add($segment)
    $entry = $null
    if ($expect.ContainsKey($segment)) { $entry = $expect[$segment] }
    if ($null -ne $entry) {
      # 扫描不解码：清单登记为 fail、timeout、crash 的段在扫描方式下当作清单里没有登记。
      if ($script:DecodeOnlyWords -ccontains $entry.Word -and
        [string]::Equals($row.Mode, 'scan', [StringComparison]::OrdinalIgnoreCase)) {
        $entry = $null
      }
    }
    if ($script:PassWords -ccontains $row.Result) {
      if ($null -ne $entry) {
        $lines['stale'].Add((New-ReportLine $segment $row.Mode $row.Result $entry.Word $row.Reason))
      } else {
        $passCount++
      }
      continue
    }
    if ([string]::Equals($row.Result, 'decoded', [StringComparison]::OrdinalIgnoreCase)) {
      $lines['noref'].Add((New-ReportLine $segment $row.Mode $row.Result '' $row.Reason))
      continue
    }
    if ($null -ne $entry) {
      $same = [string]::Equals($entry.Word, $row.Result, [StringComparison]::OrdinalIgnoreCase)
      $class = if ($same) { 'known' } else { 'changed' }
      $lines[$class].Add((New-ReportLine $segment $row.Mode $row.Result $entry.Word $row.Reason))
      continue
    }
    if ($previousPass.Contains($segment)) {
      $lines['regress'].Add((New-ReportLine $segment $row.Mode $row.Result '' $row.Reason))
    } else {
      $lines['unique'].Add((New-ReportLine $segment $row.Mode $row.Result '' $row.Reason))
    }
  }
  # 清单里有、结果里一段都没有的段。按段名排序，输出与结果的次序无关。
  $missing = @($expect.Keys | Where-Object { -not $seen.Contains($_) } | Sort-Object)
  foreach ($segment in $missing) {
    $lines['notrun'].Add((New-ReportLine $segment '-' 'notrun' $expect[$segment].Word 'no result row'))
  }

  # 报表逐行攒在这里。变量名不能叫 $report：PowerShell 的变量名不分大小写，
  # 会与 -Report 参数变成同一个变量，`if ($Report)` 就成了判断这份报表非空。
  $out = [Collections.Generic.List[string]]::new()
  $out.Add("compare: results=$resultsPath")
  $out.Add("compare: expect=$expectPath")
  if ($previousPath) { $out.Add("compare: previous=$previousPath") }
  $out.Add(("compare: rows={0} expect={1} previous={2}" -f $rows.Count, $expect.Count, $previousRows))
  foreach ($class in $script:ClassOrder) {
    $out.Add(("{0}: {1}" -f $class, $lines[$class].Count))
    # known 缺省只报个数：本项目已知的失败可以有几十段，要逐段看时给 -ShowKnown。
    if ($class -ne 'known' -or $ShowKnown) {
      foreach ($line in $lines[$class]) { $out.Add($line) }
    }
  }
  $regress = $lines['regress'].Count
  $unique = $lines['unique'].Count
  $changed = $lines['changed'].Count
  $unexpected = $regress + $unique + $changed
  $out.Add(("summary: pass={0} known={1} stale={2} noref={3} notrun={4} regress={5} unique={6} changed={7}" -f `
        $passCount, $lines['known'].Count, $lines['stale'].Count, $lines['noref'].Count, $lines['notrun'].Count,
      $regress, $unique, $changed))
  $code = 0
  if ($unexpected -gt 0) {
    $out.Add(("COMPARE-VCONF: FAIL ({0} unexpected: regress={1} unique={2} changed={3})" -f `
          $unexpected, $regress, $unique, $changed))
    $code = 2
  } else {
    $out.Add('COMPARE-VCONF: OK (no unexpected results)')
  }

  $text = ($out -join $script:ReportNewLine) + $script:ReportNewLine
  [Console]::Write($text)
  [Console]::Out.Flush()
  if ($Report) {
    $reportPath = Resolve-FullPath $Report
    $dir = Split-Path -Path $reportPath -Parent
    if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force $dir | Out-Null }
    [IO.File]::WriteAllText($reportPath, $text, $utf8)
  }
  return $code
}

# 被 test\run-tests.ps1 点源时只加载函数，不运行：自测按各函数的行为核对归类（照 tools\cts\compare-baseline.ps1）。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    $code = Invoke-Compare
  } catch {
    $reason = Get-ErrorReason $_
    [Console]::WriteLine("COMPARE-VCONF: FAIL ($reason)")
    exit 1
  }
  exit $code
}
