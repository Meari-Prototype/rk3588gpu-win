# compare-vkd3d.ps1：把一次 vkd3d-proton 测试集的 results.csv 与上一次结果、WARP 参照、已知失败清单比对，分五类输出。
# results.csv 是 run-vkd3d-tests.ps1 写出的表：name,group,status,executed,failures,skipped,todo,todo_succeeded,
# bugs,exit,seconds,attempt,reason。失败 = Fail、Crash、Timeout；Skip 单独计数。
# 五类，每条失败的用例按下面的次序取第一条命中的：
#   ① 回退：上一次结果里通过。这次改动让它失败，先查改动。
#   ② 驱动：WARP 参照里通过，或参照里没有这条（没给参照、参照里跳过的也算这一类）。系统运行时上的软件光栅器
#      能过而本驱动不能，按驱动的问题计。
#   ③ 双方：WARP 参照里也失败，且参照的状态与失败原文（results.csv 的 reason 列）都与本行一致。
#      参照也失败不等于同因：参照侧失败原文不同，说明是另一处问题，按②驱动计，计入退出码。
#   ④ 已知：命中 expect.txt 里的条目。
#   ⑤ 清单过期：本次通过，而 expect.txt 写 Fail。
# ② 在 ③ 之前：参照里既没通过也没失败（Skip）时按没有参照处理，不按"参照也失败"计。
# ③ 要两侧原文相等且有依据：本次失败原文为空时（如参照有原文、本行没有）不比，按②计。
# 退出码 0 = 没有①②两类；2 = 有；1 = 输入有错（文件不存在、列数或状态不认识、清单格式不对）。
# 参考：tools/cts/compare-baseline.ps1 的清单匹配、分段输出与退出码的写法。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\vkd3d\compare-vkd3d.ps1 -Results <results.csv> [-Previous <上一次的 results.csv>] `
    [-Reference <WARP 的 results.csv>] [-Expect <清单>] [-OutFile <报告>]

.EXAMPLE
  pwsh -NoProfile -File tools\vkd3d\compare-vkd3d.ps1 -Results run\results.csv -Previous last\results.csv `
    -Reference warp\results.csv

.DESCRIPTION
  1. 逐行读 results.csv，按用例名建表；失败 = Fail、Crash、Timeout，Skip 只计数。
  2. 按文件开头的次序把每条失败的用例归入①～③或④；另扫本次通过而清单写 Fail 的用例记⑤。
     ③ 要求参照侧的状态与失败原文都和本行一致；参照也失败但原文不同按②驱动计。
  3. 五类各一段，每行写用例名、组、状态、原因；末行
     COMPARE-VKD3D: regress=<n> driver=<n> both=<n> known=<n> stale=<n> skip=<n>。
  4. 退出码：0 = 没有①②两类；2 = 有；1 = 输入有错，末行 COMPARE-VKD3D: FAIL (<原因>)。
#>
# 文档：D12-TEST-SUITE
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # run-vkd3d-tests.ps1 写出的 results.csv（必给）
  [string]$Results,
  # 上一次的 results.csv。给出时，本次失败而上次通过的用例记①回退
  [string]$Previous,
  # WARP 参照的 results.csv。给出时，本次失败而参照里也失败且失败原文一致的用例记③双方，
  # 参照也失败但原文不同记②驱动
  [string]$Reference,
  # 已知失败清单。缺省是脚本所在目录的 expect.txt
  [string]$Expect,
  # 把同样的报告写一份到这个文件
  [string]$OutFile
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)

# run-vkd3d-tests.ps1 的表头，逐字比对，防止把别的脚本的结果表当成测试集结果读
$script:Header = 'name,group,status,executed,failures,skipped,todo,todo_succeeded,bugs,exit,seconds,attempt,reason'
# results.csv 里认得的状态，与 run-vkd3d-tests.ps1 写出的五个相同
$script:Statuses = @('Pass', 'Fail', 'Skip', 'Crash', 'Timeout')
# 算失败的三种状态
$script:Failures = @('Fail', 'Crash', 'Timeout')

# 一行 CSV 拆成字段，认引号。results.csv 的 reason 列带逗号时由运行器加了引号。
# 与 run-vkd3d-tests.ps1 的 ConvertFrom-CsvLine 同一写法：那里拆自己写的行，这里拆同一份表。
function ConvertFrom-CsvLine([string]$Line) {
  $fields = [Collections.Generic.List[string]]::new()
  $sb = [Text.StringBuilder]::new()
  $inQuote = $false
  for ($i = 0; $i -lt $Line.Length; $i++) {
    $c = $Line[$i]
    if ($inQuote) {
      if ($c -eq '"') {
        if (($i + 1) -lt $Line.Length -and $Line[$i + 1] -eq '"') { [void]$sb.Append('"'); $i++ } else { $inQuote = $false }
      } else {
        [void]$sb.Append($c)
      }
    } elseif ($c -eq '"') {
      $inQuote = $true
    } elseif ($c -eq ',') {
      $fields.Add($sb.ToString())
      [void]$sb.Clear()
    } else {
      [void]$sb.Append($c)
    }
  }
  $fields.Add($sb.ToString())
  return , $fields.ToArray()
}

# 读 results.csv，按文件里的次序返回 { Name; Group; Status; Reason } 的数组。
# 表头必须在，且与运行器写的逐字相同；列数不是 13、状态不认识时写出行号。
function Read-ResultsCsv([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "results file not found: $Path" }
  $rows = [Collections.Generic.List[object]]::new()
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = $raw.TrimEnd("`r")
    if (-not $line.Trim()) { continue }
    if ($n -eq 1 -and $line.StartsWith('name,')) {
      if ($line -cne $script:Header) {
        throw "line 1 of ${Path}: header is not the one run-vkd3d-tests.ps1 writes, expected '$($script:Header)', got '$line'"
      }
      continue
    }
    $f = ConvertFrom-CsvLine $line
    if ($f.Count -ne 13) {
      throw "results.csv line ${n}: expected 13 fields (name,group,status,executed,failures,skipped,todo,todo_succeeded,bugs,exit,seconds,attempt,reason), got $($f.Count): $line"
    }
    if ($script:Statuses -cnotcontains $f[2]) {
      throw "results.csv line ${n}: unknown status '$($f[2])' for $($f[0])"
    }
    $rows.Add([pscustomobject]@{ Name = $f[0]; Group = $f[1]; Status = $f[2]; Reason = $f[12] })
  }
  if ($rows.Count -eq 0) { throw "no result rows in $Path" }
  return , $rows
}

# 按用例名建查表。同一名字有多行时以最后一行为准：重跑的行写在后面，attempt 列是第二次的。
function ConvertTo-RowMap($Rows) {
  $map = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
  foreach ($r in $Rows) { $map[$r.Name] = $r }
  return , $map
}

# 读已知失败清单。每行四列，以空白分隔：<用例名或带 * 的通配> <Fail|Skip> <中模块号> <原因>。
# 原因可以含空格，取到行末。# 开头的行是注释。格式不对时写出行号并抛出。
function Read-ExpectList([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "expect file not found: $Path" }
  $exact = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
  $patterns = [Collections.Generic.List[object]]::new()
  $count = 0
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = $raw.TrimEnd("`r").Trim()
    if (-not $line -or $line.StartsWith('#')) { continue }
    if ($line -notmatch '^(\S+)\s+(Fail|Skip)\s+(\S+)\s+(\S.*)$') {
      throw "expect.txt line ${n}: expected '<case or *pattern> <Fail|Skip> <module> <reason>', got: $line"
    }
    $entry = [pscustomobject]@{ Pattern = $Matches[1]; Status = $Matches[2]; Module = $Matches[3]; Reason = $Matches[4].Trim() }
    $count++
    if ($entry.Pattern.Contains('*')) { $patterns.Add($entry) } else { $exact[$entry.Pattern] = $entry }
  }
  return [pscustomobject]@{ Exact = $exact; Patterns = $patterns; Count = $count }
}

# 清单条目与用例名比：带 * 的按通配符（* 匹配任意个字符），其余按整名相同。区分大小写。
function Test-ExpectPattern([string]$Pattern, [string]$Name) {
  if (-not $Pattern.Contains('*')) { return ($Pattern -ceq $Name) }
  $rx = '^' + ([regex]::Escape($Pattern) -replace '\\\*', '.*') + '$'
  return [regex]::IsMatch($Name, $rx)
}

# 返回命中的清单条目；先查精确表，再按文件里的次序试通配条目。
function Find-ExpectEntry($Set, [string]$Name) {
  if ($Set.Exact.ContainsKey($Name)) { return $Set.Exact[$Name] }
  foreach ($e in $Set.Patterns) {
    if (Test-ExpectPattern $e.Pattern $Name) { return $e }
  }
  return $null
}

# 报告里的一行：用例名、组、状态、原因。原因先写分类依据，其后接 results.csv 的失败原因。
function Format-CompareLine($Row, [string]$Evidence) {
  $reason = if ($Row.Reason) { $Evidence + '; ' + $Row.Reason } else { $Evidence }
  return ("  {0},{1},{2},{3}" -f $Row.Name, $Row.Group, $Row.Status, $reason)
}

# 一条失败的用例归入哪一类，以及报告里为此写的依据。纯函数：不读脚本级变量，不读写文件。
# 次序为命中即返回：清单命中 → ④；上次通过 → ①；参照通过 → ②；参照也失败且同因 → ③；其余 → ②。
# -Reference 是参照里这条的状态；-ReferenceReason 是参照里这条的失败原文（results.csv 的 reason 列）。
# 参照 WARP 也失败不等于同因：状态与失败原文都一致才归③，否则归②并计入退出码。
# -ReferenceReason 为 $null 表示调用方没有给出参照的失败原文（纯函数的既有调用），此时只能按状态判；
# 实际比对的入口总是给出这一列（含空串）。
function Get-VkdCompareClass {
  param(
    # 本次的状态
    [string]$Status,
    # 上一次结果里这条的状态，没有上次或没有这条时为空
    [string]$Previous,
    # 参照里这条的状态，没给参照或参照里没有这条时为空
    [string]$Reference,
    # 是否给了参照文件
    [switch]$HasReference,
    # 命中的清单条目，没有命中时为空
    $Known,
    # 本次这行的失败原文（results.csv 的 reason 列），没有时为空串
    $Reason = $null,
    # 参照里这行的失败原文；$null 表示调用方没有给出，见上面注释
    $ReferenceReason = $null,
    # 算失败的三种状态
    [string[]]$FailureStatuses = @('Fail', 'Crash', 'Timeout')
  )
  if ($Known) {
    # ④ 已知。条目写 Skip 而本次失败时，依据里写明两者不同，便于发现清单与实际不符。
    $note = "known {0}: {1}" -f $Known.Module, $Known.Reason
    if ($Known.Status -cne 'Fail') { $note += (" (expects {0}, got {1})" -f $Known.Status, $Status) }
    return [pscustomobject]@{ Class = 4; Evidence = $note }
  }
  # ① 回退：上次通过、这次失败。回退优先于驱动问题：先查这次改动。
  if ($Previous -ceq 'Pass') { return [pscustomobject]@{ Class = 1; Evidence = 'previous Pass' } }
  # ② 驱动：参照里通过，或参照里没有结论（没给参照、参照里没有这条、参照里跳过）。
  if ($Reference -ceq 'Pass') { return [pscustomobject]@{ Class = 2; Evidence = 'reference Pass' } }
  # ③ 双方：参照里也失败，且状态与失败原文都与本行一致，才是同一条失败行。
  if ($FailureStatuses -ccontains $Reference) {
    if ($null -eq $ReferenceReason) {
      return [pscustomobject]@{ Class = 3; Evidence = ("reference {0}" -f $Reference) }
    }
    $curText = ([string]$Reason).Trim()
    $refText = ([string]$ReferenceReason).Trim()
    # 原文为空时无法证明同因，不放行到③。
    if ($curText -and $refText -and $Reference -ceq $Status -and $curText -ceq $refText) {
      return [pscustomobject]@{ Class = 3; Evidence = ("reference {0}" -f $Reference) }
    }
    $evidence = "reference {0}, different failure" -f $Reference
    if ($refText) { $evidence += ": " + $refText }
    return [pscustomobject]@{ Class = 2; Evidence = $evidence }
  }
  # 其余归②，依据写明为什么没有参照的结论。
  $why = if (-not $HasReference) { 'no reference' } elseif ($Reference) { "reference $Reference" } else { 'not in the reference' }
  return [pscustomobject]@{ Class = 2; Evidence = $why }
}

# 清单过期的用例：本次通过而清单写 Fail 的那些。清单写 Skip 的条目不在这一类的范围内。
# 纯函数：不读脚本级变量，不读写文件。返回 { Row; Entry } 的数组，次序与 -Rows 相同。
function Get-VkdStaleCase {
  param($Rows, $ExpectSet)
  $out = [Collections.Generic.List[object]]::new()
  foreach ($row in $Rows) {
    if ($row.Status -cne 'Pass') { continue }
    $entry = Find-ExpectEntry $ExpectSet $row.Name
    if ($entry -and $entry.Status -ceq 'Fail') { $out.Add([pscustomobject]@{ Row = $row; Entry = $entry }) }
  }
  return , $out
}

# 报错文本原样输出：本脚本在电脑上运行，不经 ssh 传回，路径里的中文不必换成 '?'。
function Get-VkdCompareErrorText($Err) {
  return $Err.Exception.Message
}

function Invoke-VkdCompare {
  if (-not $Results) { throw '-Results is required' }
  $resultsPath = [IO.Path]::GetFullPath($Results)
  $prevPath = if ($Previous) { [IO.Path]::GetFullPath($Previous) } else { '' }
  $refPath = if ($Reference) { [IO.Path]::GetFullPath($Reference) } else { '' }
  $expectPath = if ($Expect) { [IO.Path]::GetFullPath($Expect) } else { Join-Path $PSScriptRoot 'expect.txt' }

  $curRows = Read-ResultsCsv $resultsPath
  $prev = if ($prevPath) { ConvertTo-RowMap (Read-ResultsCsv $prevPath) } else { $null }
  $ref = if ($refPath) { ConvertTo-RowMap (Read-ResultsCsv $refPath) } else { $null }
  $expect = Read-ExpectList $expectPath

  $regress = [Collections.Generic.List[string]]::new()
  $driver = [Collections.Generic.List[string]]::new()
  $both = [Collections.Generic.List[string]]::new()
  $known = [Collections.Generic.List[string]]::new()
  $stale = [Collections.Generic.List[string]]::new()
  $pass = 0
  $skip = 0
  $failed = 0

  foreach ($row in $curRows) {
    if ($row.Status -ceq 'Pass') { $pass++; continue }
    if ($row.Status -ceq 'Skip') { $skip++; continue }
    $failed++

    $entry = Find-ExpectEntry $expect $row.Name
    $prevStatus = if ($prev -and $prev.ContainsKey($row.Name)) { $prev[$row.Name].Status } else { '' }
    $refRow = if ($ref -and $ref.ContainsKey($row.Name)) { $ref[$row.Name] } else { $null }
    $refStatus = if ($refRow) { $refRow.Status } else { '' }
    $refReason = if ($refRow) { $refRow.Reason } else { $null }
    # ③ 要同用例名 + 同状态 + 同失败原文：只传参照里的状态会把"参照也失败"当成"同因"放过。
    $class = Get-VkdCompareClass -Status $row.Status -Previous $prevStatus -Reference $refStatus `
      -HasReference:([bool]$ref) -Known $entry -FailureStatuses $script:Failures `
      -Reason $row.Reason -ReferenceReason $refReason
    $line = Format-CompareLine $row $class.Evidence
    switch ($class.Class) {
      1 { $regress.Add($line) }
      2 { $driver.Add($line) }
      3 { $both.Add($line) }
      4 { $known.Add($line) }
    }
  }

  foreach ($s in (Get-VkdStaleCase $curRows $expect)) {
    $stale.Add((Format-CompareLine $s.Row ("stale: expect {0}: {1}" -f $s.Entry.Module, $s.Entry.Reason)))
  }

  $report = [Collections.Generic.List[string]]::new()
  $report.Add(("compare: results={0}" -f $resultsPath))
  $report.Add(("compare: previous={0}" -f $(if ($prevPath) { $prevPath } else { '-' })))
  $report.Add(("compare: reference={0}" -f $(if ($refPath) { $refPath } else { '-' })))
  $report.Add(("compare: expect={0} ({1} entries)" -f $expectPath, $expect.Count))
  $report.Add(("rows: total={0} pass={1} failed={2} skip={3}" -f $curRows.Count, $pass, $failed, $skip))
  $report.Add(("1. regressed (pass in the previous run, fail now): {0}" -f $regress.Count))
  foreach ($l in $regress) { $report.Add($l) }
  $report.Add(("2. driver (pass in the WARP reference or no reference, fail now): {0}" -f $driver.Count))
  foreach ($l in $driver) { $report.Add($l) }
  $report.Add(("3. both (the WARP reference fails the same way): {0}" -f $both.Count))
  foreach ($l in $both) { $report.Add($l) }
  $report.Add(("4. known (in expect.txt): {0}" -f $known.Count))
  foreach ($l in $known) { $report.Add($l) }
  $report.Add(("5. stale (pass now, expect.txt says Fail): {0}" -f $stale.Count))
  foreach ($l in $stale) { $report.Add($l) }

  # 退出码只看①②两类：③是测试或系统运行时一侧、④⑤是清单与报告的内容。
  $code = 0
  if (($regress.Count + $driver.Count) -gt 0) { $code = 2 }
  $report.Add(("COMPARE-VKD3D: regress={0} driver={1} both={2} known={3} stale={4} skip={5}" -f `
        $regress.Count, $driver.Count, $both.Count, $known.Count, $stale.Count, $skip))

  $text = ($report -join "`r`n") + "`r`n"
  [Console]::Write($text)
  [Console]::Out.Flush()
  if ($OutFile) {
    $dir = Split-Path -Path $OutFile -Parent
    if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force $dir | Out-Null }
    [IO.File]::WriteAllText($OutFile, $text, $utf8)
  }
  return $code
}

# 被单测点源时只加载函数，不退出。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    $code = Invoke-VkdCompare
    exit $code
  } catch {
    [Console]::WriteLine(("COMPARE-VKD3D: FAIL ({0})" -f (Get-VkdCompareErrorText $_)))
    exit 1
  }
}
