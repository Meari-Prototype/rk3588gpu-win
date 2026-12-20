# compare-perf.ps1：把这一次与上一包的 perf.csv 比对，逐组逐读数给出结论，末行汇总。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 输入：两个工作目录，各含 perf-bench.ps1 写出的 perf.csv 与 run-info.txt；KIT.txt 全文嵌在 run-info.txt 里，
# 本脚本从那里取 BENCH_VERSION 与各程序的 SHA-256，不读套件目录。
# 判定次序（第一条命中即定）：
#   1. 两边 BENCH_VERSION 不同，或该组程序的 SHA-256 不同：incomparable，原因写哪一项不同。
#   2. 这一次 check 不是 pass（含 FAILED），或这一次的 value 为空：broken，原因写运行器给出的那一段或 value empty。
#   3. 两边结束频率不同（任一边为空时不判这一条）：incomparable，原因 clock <o> MHz vs <n> MHz。
#   4. 这一次的离散度大于离散度上限：unstable，原因写出所用的上限与来源。上限取组表该组的 MaxSpread，没有这一项时
#      取缺省 0.15（来源 default）。0.15 没有标定出处，按同一包同一次开机连续运行的标定读数再定，组表可逐组给出。
#   5. 阈值 thr = max(组表 Threshold（缺省 0.05）, 2 × max(旧离散度, 新离散度))；r = 新 ÷ 旧；
#      r < 1 - thr 为 slower，r > 1 + thr 为 faster，其余 same。
# 旧侧的 value 为空且这一次通过时无法算比值，记 incomparable，原因 old value empty。空离散度记 0（运行器在只跑
# 一次时可能留空），不当作输入有错；非空的非数字仍按输入有错处理。
# 只在一边有的组记 missing，不算失败；两边都没有的组不输出。读数一律"越大越好"。
#
# 用法：
#   pwsh -NoProfile -File tools\perf\compare-perf.ps1 -New <目录> -Old <目录>
#   pwsh -NoProfile -File tools\perf\compare-perf.ps1 -New <目录> -Old <目录> -OutFile <报告>
#   pwsh -NoProfile -File tools\perf\compare-perf.ps1 -New <目录> -Old <目录> -Groups <组表>
#
# 输出：每个组每个读数一行 <组> <读数> <旧> -> <新> <单位> r=<比值> thr=<阈值> <结论> (<原因>)；
# 末段 COMPARE-PERF: slower=<n> broken=<n> faster=<n> same=<n> unstable=<n> incomparable=<n> missing=<n>。
# 退出码：0 = 没有 slower 与 broken；2 = 有；1 = 输入有错（缺文件、表头不符、读数不是数、上一包的读数为 0、
# 组名的程序在 KIT.txt 里没有 SHA-256）。输入有错时末行 COMPARE-PERF: FAIL (<原因>)，写出对象、字段与取值。
#
# 约束：本脚本只读两个工作目录与组表，只写 -OutFile 给出的那一个文件。程序输出为英文，经 ssh 与日志传回不乱码。
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 这一次的工作目录（run-info.txt 与 perf.csv 在那里）
  [Parameter(Mandatory)][string]$New,
  # 上一包的工作目录
  [Parameter(Mandatory)][string]$Old,
  # 组表：取每组的 Threshold 与 Command；缺省本脚本所在仓库的 tools\board\perf-bench-groups.psd1
  [string]$Groups = '',
  # 把输出同时写一份到这个文件（例如 logs\board\<时间>-perf\compare.txt）
  [string]$OutFile = ''
)

# ---------------------------------------------------------------------------------------------
# 纯函数（单测 tools/test/test-perf-bench.ps1 用 AST 取出逐个核对；不读脚本级变量，参数收全）
# ---------------------------------------------------------------------------------------------

# 不变区域设置的小数换算：perf.csv 的读数用小数点，按不变区域设置读，避免区域设置把小数点当成分组符。
function ConvertTo-PerfNumber([string]$Text) {
  if ($null -eq $Text -or $Text -eq '') { return $null }
  $v = 0.0
  if ([double]::TryParse($Text, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$v)) { return $v }
  return $null
}

# 一行 CSV 拆成字段：字段两侧的引号去掉，成对的引号按 CSV 规则还原成一个引号。
# perf.csv 的 reason 列可能含逗号，运行器会按 CSV 规则加引号。
function Split-PerfCsvLine([string]$Line) {
  $cells = [Collections.Generic.List[string]]::new()
  $sb = [Text.StringBuilder]::new()
  $inQuotes = $false
  for ($i = 0; $i -lt $Line.Length; $i++) {
    $c = $Line[$i]
    if ($inQuotes) {
      if ($c -eq '"') {
        if ($i + 1 -lt $Line.Length -and $Line[$i + 1] -eq '"') { [void]$sb.Append('"'); $i++ } else { $inQuotes = $false }
      } else {
        [void]$sb.Append($c)
      }
    } elseif ($c -eq '"') {
      $inQuotes = $true
    } elseif ($c -eq ',') {
      $cells.Add($sb.ToString())
      [void]$sb.Clear()
    } else {
      [void]$sb.Append($c)
    }
  }
  $cells.Add($sb.ToString())
  return ,$cells.ToArray()
}

# 读 perf.csv 的行，按列名取值，不按列序号：表头必须含运行器写的全部 17 列，少一列即报错并写出缺的列名与表头原文。
# 返回 @{ Ok; Header; Rows = @(@{列名 = 值} …); Reason }。末尾的空行忽略；字段数与表头不符时写出行号。
function Read-PerfCsvRows([string[]]$Lines) {
  $want = @('group', 'metric', 'value', 'unit', 'gpu_ms', 'cpu_ms', 'k', 'reps', 'spread', 'check', 'timer',
    'freq_start_mhz', 'freq_end_mhz', 'temp_start_c', 'temp_end_c', 'exit', 'reason')
  $r = @{ Ok = $false; Header = @(); Rows = @(); Reason = '' }
  $header = ''
  $headerAt = -1
  for ($i = 0; $i -lt @($Lines).Count; $i++) {
    if ([string]$Lines[$i] -ne '' -and ([string]$Lines[$i]).Trim() -ne '') { $header = ([string]$Lines[$i]).TrimStart([char]0xFEFF); $headerAt = $i; break }
  }
  if ($headerAt -lt 0) { $r.Reason = 'perf.csv is empty'; return $r }
  $cols = Split-PerfCsvLine $header
  $missing = @($want | Where-Object { $cols -cnotcontains $_ })
  if ($missing.Count -gt 0) {
    $r.Reason = 'perf.csv header lacks column(s): ' + ($missing -join ', ') + "; header: $header"
    return $r
  }
  $rows = @()
  for ($i = $headerAt + 1; $i -lt @($Lines).Count; $i++) {
    $line = [string]$Lines[$i]
    if ($line.Trim() -eq '') { continue }
    $cells = Split-PerfCsvLine $line
    if ($cells.Count -ne $cols.Count) {
      $r.Reason = "perf.csv line $($i + 1): $($cells.Count) field(s), the header has $($cols.Count): $line"
      return $r
    }
    $h = @{}
    for ($k = 0; $k -lt $cols.Count; $k++) { $h[$cols[$k]] = $cells[$k] }
    $rows += $h
  }
  $r.Ok = $true
  $r.Header = $cols
  $r.Rows = $rows
  return $r
}

# 从 run-info.txt（或 KIT.txt 本身）取套件信息：BENCH_VERSION、KIT_VERSION、GIT_HEAD 与各文件的 SHA-256。
# run-info.txt 把 KIT.txt 全文逐行缩进写出，因此按行的内容认，不按缩进层级或段落位置认。
# 返回 @{ Ok; Version; KitVersion; Head; Sha = @{文件名 = 小写 sha256}; Reason }；缺项时 Ok 为假，原因写出缺哪一项。
function Get-PerfKitInfo([string[]]$Lines) {
  $r = @{ Ok = $false; Version = ''; KitVersion = ''; Head = ''; Sha = @{}; Reason = '' }
  foreach ($l in @($Lines)) {
    $m = [regex]::Match([string]$l, '^\s*BENCH_VERSION\s+(\S+)\s*$')
    if ($m.Success) { $r.Version = $m.Groups[1].Value; continue }
    $m = [regex]::Match([string]$l, '^\s*KIT_VERSION\s+(\S+)\s*$')
    if ($m.Success) { $r.KitVersion = $m.Groups[1].Value; continue }
    $m = [regex]::Match([string]$l, '^\s*GIT_HEAD\s+([0-9A-Fa-f]{40})\s*$')
    if ($m.Success) { $r.Head = $m.Groups[1].Value.ToLowerInvariant(); continue }
    $m = [regex]::Match([string]$l, '^\s*([0-9A-Fa-f]{64})\s\s+(\S.*?)\s*$')
    if ($m.Success) { $r.Sha[$m.Groups[2].Value] = $m.Groups[1].Value.ToLowerInvariant() }
  }
  $why = @()
  if (-not $r.Version) { $why += 'no BENCH_VERSION line' }
  if ($r.Sha.Count -eq 0) { $why += 'no <sha256>  <file> line' }
  if ($why.Count -gt 0) {
    $r.Reason = 'KIT.txt not found in run-info.txt: ' + ($why -join ', ')
  } else {
    $r.Ok = $true
  }
  return $r
}

# 一个读数（一组的一行）的结论。判定次序照文件头，第一条命中即定。
# 读数的原文由调用方交给本函数，由本函数按判定次序决定何时解析：先判这一次是否失败、读数为空，再看频率与离散度，
# 最后才算比值。旧侧读数为空且这一次通过时记 incomparable。非空的非数字返回 Verdict 为 input，由调用方按输入有错退出 1。
# 返回 @{ Verdict; Ratio; Threshold; Reason }：Ratio 与 Threshold 算不出时为 $null；Verdict 为 input 时 Side 写出哪一侧，
# Reason 写出字段与原文，由调用方按输入有错退出 1。
function Get-PerfVerdict {
  param(
    [string]$OldValue = '',
    [string]$NewValue = '',
    [string]$OldSpread = '',
    [string]$NewSpread = '',
    [double]$Threshold = 0.05,
    [string]$OldClock = '',
    [string]$NewClock = '',
    [string]$NewCheck = 'pass',
    [string]$NewReason = '',
    [string]$VersionOld = '',
    [string]$VersionNew = '',
    [string]$Program = '',
    [string]$ShaOld = '',
    [string]$ShaNew = '',
    [double]$MaxSpread = 0.15,
    [string]$MaxSpreadSource = 'default'
  )
  if ($VersionOld -ne $VersionNew) {
    return @{ Verdict = 'incomparable'; Ratio = $null; Threshold = $null; Reason = "BENCH_VERSION $VersionOld vs $VersionNew" }
  }
  if ($ShaOld -ne $ShaNew) {
    $so = $(if ($ShaOld) { $ShaOld.Substring(0, [math]::Min(12, $ShaOld.Length)) } else { '(none)' })
    $sn = $(if ($ShaNew) { $ShaNew.Substring(0, [math]::Min(12, $ShaNew.Length)) } else { '(none)' })
    return @{ Verdict = 'incomparable'; Ratio = $null; Threshold = $null; Reason = "sha256 of $Program $so vs $sn" }
  }
  if ($NewCheck -ne 'pass') {
    # 运行器的 reason 列前面可能带 "run N: " 或超时说明，具体原因从 check= 或 FAILED 起；都没有时保留整条。
    $i = $NewReason.IndexOf('check=')
    if ($i -lt 0) { $i = $NewReason.IndexOf('FAILED') }
    $why = $(if ($i -ge 0) { $NewReason.Substring($i).Trim() }
      elseif ($NewReason) { "check=$NewCheck $NewReason" }
      else { "check=$NewCheck" })
    return @{ Verdict = 'broken'; Ratio = $null; Threshold = $null; Reason = $why }
  }
  if ($NewValue -eq '') {
    return @{ Verdict = 'broken'; Ratio = $null; Threshold = $null; Reason = 'value empty' }
  }
  $nv = ConvertTo-PerfNumber $NewValue
  if ($null -eq $nv) {
    return @{ Verdict = 'input'; Ratio = $null; Threshold = $null; Reason = "new value '$NewValue' is not a number"; Side = 'new' }
  }
  # 下面算的比值与阈值只用于输出行：空离散度记 0，旧侧读数为空或非数时留空，判定仍按次序在下面给出。
  $ov = ConvertTo-PerfNumber $OldValue
  $os = $(if ($OldSpread -eq '') { 0.0 } else { ConvertTo-PerfNumber $OldSpread })
  $ns = $(if ($NewSpread -eq '') { 0.0 } else { ConvertTo-PerfNumber $NewSpread })
  $r = $(if ($null -ne $ov -and $ov -gt 0) { $nv / $ov } else { $null })
  $thr = $(if ($null -ne $os -and $null -ne $ns) { [math]::Max($Threshold, 2 * [math]::Max($os, $ns)) } else { $null })
  if ($OldClock -and $NewClock) {
    $oc = ConvertTo-PerfNumber $OldClock
    $nc = ConvertTo-PerfNumber $NewClock
    if ($null -ne $oc -and $null -ne $nc -and $oc -ne $nc) {
      $inv = [Globalization.CultureInfo]::InvariantCulture
      return @{ Verdict = 'incomparable'; Ratio = $r; Threshold = $thr
        Reason = ('clock {0} MHz vs {1} MHz' -f $oc.ToString('0.###', $inv), $nc.ToString('0.###', $inv)) }
    }
  }
  if ($NewSpread -ne '' -and $null -eq $ns) {
    return @{ Verdict = 'input'; Ratio = $null; Threshold = $null; Reason = "new spread '$NewSpread' is not a number"; Side = 'new' }
  }
  if ($ns -gt $MaxSpread) {
    $inv = [Globalization.CultureInfo]::InvariantCulture
    return @{ Verdict = 'unstable'; Ratio = $r; Threshold = $thr
      Reason = ('spread {0} is greater than {1} ({2})' -f $ns.ToString('0.0000', $inv), $MaxSpread.ToString('0.####', $inv), $MaxSpreadSource) }
  }
  if ($OldValue -eq '') {
    return @{ Verdict = 'incomparable'; Ratio = $null; Threshold = $null; Reason = 'old value empty' }
  }
  if ($null -eq $ov) {
    return @{ Verdict = 'input'; Ratio = $null; Threshold = $null; Reason = "old value '$OldValue' is not a number"; Side = 'old' }
  }
  if ($ov -le 0) {
    return @{ Verdict = 'input'; Ratio = $null; Threshold = $null; Reason = "old value '$OldValue' is not positive, cannot compute a ratio"; Side = 'old' }
  }
  if ($null -eq $os) {
    return @{ Verdict = 'input'; Ratio = $null; Threshold = $null; Reason = "old spread '$OldSpread' is not a number"; Side = 'old' }
  }
  $verdict = $(if ($r -lt 1 - $thr) { 'slower' } elseif ($r -gt 1 + $thr) { 'faster' } else { 'same' })
  return @{ Verdict = $verdict; Ratio = $r; Threshold = $thr; Reason = '' }
}

# ---------------------------------------------------------------------------------------------
# 比对
# ---------------------------------------------------------------------------------------------
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
$inv = [Globalization.CultureInfo]::InvariantCulture
$report = [Collections.Generic.List[string]]::new()
$counts = @{ slower = 0; broken = 0; faster = 0; same = 0; unstable = 0; incomparable = 0; missing = 0 }

# 一行输出：同时写屏幕与报告（-OutFile 给了时）。
function Write-Compare([string]$Text = '') {
  [Console]::Out.WriteLine($Text)
  if ($OutFile) { $report.Add($Text) }
}

# 输入有错：写出对象与原因，退出码 1。原因里带着文件路径、组名、字段名与取值。
function Stop-Input([string]$Message) {
  [Console]::Out.WriteLine("COMPARE-PERF: FAIL ($Message)")
  exit 1
}

$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
if (-not $Groups) { $Groups = Join-Path $root 'tools\board\perf-bench-groups.psd1' }
if (-not (Test-Path -LiteralPath $Groups -PathType Leaf)) {
  Stop-Input "group table not found: $Groups (use -Groups to give the perf-bench-groups.psd1 path)"
}
try {
  $table = Import-PowerShellDataFile -LiteralPath $Groups
} catch {
  Stop-Input "cannot read group table $($Groups): $($_.Exception.Message)"
}
if (-not $table.ContainsKey('Groups')) { Stop-Input "group table $($Groups) has no Groups key" }
$groupOf = @{}
foreach ($g in $table.Groups) { $groupOf[[string]$g['Name']] = $g }

# 读一边的工作目录：perf.csv 与 run-info.txt 都必须存在。
function Read-WorkDir([string]$Path, [string]$Side) {
  if (-not (Test-Path -LiteralPath $Path -PathType Container)) {
    Stop-Input "$Side work directory not found: $Path"
  }
  $csvPath = Join-Path $Path 'perf.csv'
  $infoPath = Join-Path $Path 'run-info.txt'
  if (-not (Test-Path -LiteralPath $csvPath -PathType Leaf)) { Stop-Input "$Side work directory has no perf.csv: $csvPath" }
  if (-not (Test-Path -LiteralPath $infoPath -PathType Leaf)) { Stop-Input "$Side work directory has no run-info.txt: $infoPath" }
  $csv = Read-PerfCsvRows ([IO.File]::ReadAllLines($csvPath))
  if (-not $csv.Ok) { Stop-Input "$Side perf.csv $($csvPath): $($csv.Reason)" }
  $kit = Get-PerfKitInfo ([IO.File]::ReadAllLines($infoPath))
  if (-not $kit.Ok) { Stop-Input "$Side run-info.txt $($infoPath): $($kit.Reason)" }
  $byGroup = @{}
  foreach ($row in $csv.Rows) {
    $name = [string]$row['group']
    if (-not $groupOf.ContainsKey($name)) {
      Stop-Input "$Side perf.csv $($csvPath) has group '$name', which is not in the group table $($Groups); known groups: $($groupOf.Keys.Count)"
    }
    if (-not $byGroup.ContainsKey($name)) { $byGroup[$name] = @() }
    $metric = [string]$row['metric']
    foreach ($other in $byGroup[$name]) {
      if ([string]$other['metric'] -ceq $metric) {
        Stop-Input "$Side perf.csv $($csvPath) has two rows for group '$name' metric '$metric'"
      }
    }
    $byGroup[$name] += $row
  }
  return [pscustomobject]@{ Path = $Path; Csv = $csvPath; Kit = $kit; Groups = $byGroup }
}

$oldSide = Read-WorkDir $Old 'old'
$newSide = Read-WorkDir $New 'new'

$names = @(@($oldSide.Groups.Keys) + @($newSide.Groups.Keys) | Select-Object -Unique)
[Array]::Sort($names, [StringComparer]::Ordinal)

foreach ($g in $names) {
  $inOld = $oldSide.Groups.ContainsKey($g)
  $inNew = $newSide.Groups.ContainsKey($g)
  if (-not $inOld -or -not $inNew) {
    $side = $(if ($inOld) { 'old' } else { 'new' })
    $rows = $(if ($inOld) { $oldSide.Groups[$g] } else { $newSide.Groups[$g] })
    foreach ($row in $rows) {
      $counts['missing']++
      $oldText = $(if ($inOld) { [string]$row['value'] } else { '-' })
      $newText = $(if ($inNew) { [string]$row['value'] } else { '-' })
      Write-Compare ("{0} {1} {2} -> {3} {4} r=- thr=- missing (only in {5})" -f $g, $row['metric'], $oldText, $newText, $row['unit'], $side)
    }
    continue
  }
  $metrics = @(@($oldSide.Groups[$g] | ForEach-Object { [string]$_['metric'] }) +
    @($newSide.Groups[$g] | ForEach-Object { [string]$_['metric'] }) | Select-Object -Unique)
  [Array]::Sort($metrics, [StringComparer]::Ordinal)
  $spec = $groupOf[$g]
  $command = [string]$spec['Command']
  $program = @($command -split '\s+', 2)[0]
  $threshold = $(if ($spec.ContainsKey('Threshold')) { [double]$spec['Threshold'] } else { 0.05 })
  $maxSpread = 0.15
  $maxSpreadSource = 'default'
  if ($spec.ContainsKey('MaxSpread')) {
    $ms = ConvertTo-PerfNumber ([string]$spec['MaxSpread'])
    if ($null -eq $ms -or $ms -le 0) { Stop-Input "group table $($Groups): group '$g' MaxSpread '$($spec['MaxSpread'])' is not a positive number" }
    $maxSpread = $ms
    $maxSpreadSource = 'group table'
  }
  foreach ($metric in $metrics) {
    $oRow = @($oldSide.Groups[$g] | Where-Object { [string]$_['metric'] -ceq $metric }) | Select-Object -First 1
    $nRow = @($newSide.Groups[$g] | Where-Object { [string]$_['metric'] -ceq $metric }) | Select-Object -First 1
    if ($null -eq $oRow -or $null -eq $nRow) {
      $counts['missing']++
      $which = $(if ($null -eq $oRow) { "old perf.csv has no row for group '$g' metric '$metric'" } else { "new perf.csv has no row for group '$g' metric '$metric'" })
      Write-Compare ("{0} {1} {2} -> {3} {4} r=- thr=- missing ({5})" -f $g, $metric,
        $(if ($null -eq $oRow) { '-' } else { [string]$oRow['value'] }),
        $(if ($null -eq $nRow) { '-' } else { [string]$nRow['value'] }),
        $(if ($null -eq $nRow) { [string]$oRow['unit'] } else { [string]$nRow['unit'] }), $which)
      continue
    }
    if (-not $oldSide.Kit.Sha.ContainsKey($program)) {
      Stop-Input "old run-info.txt $($oldSide.Path): KIT.txt has no sha256 for '$program' (group '$g')"
    }
    if (-not $newSide.Kit.Sha.ContainsKey($program)) {
      Stop-Input "new run-info.txt $($newSide.Path): KIT.txt has no sha256 for '$program' (group '$g')"
    }
    $v = Get-PerfVerdict -OldValue ([string]$oRow['value']) -NewValue ([string]$nRow['value']) `
      -OldSpread ([string]$oRow['spread']) -NewSpread ([string]$nRow['spread']) -Threshold $threshold `
      -OldClock ([string]$oRow['freq_end_mhz']) -NewClock ([string]$nRow['freq_end_mhz']) `
      -NewCheck ([string]$nRow['check']) -NewReason ([string]$nRow['reason']) `
      -VersionOld $oldSide.Kit.Version -VersionNew $newSide.Kit.Version `
      -Program $program -ShaOld $oldSide.Kit.Sha[$program] -ShaNew $newSide.Kit.Sha[$program] `
      -MaxSpread $maxSpread -MaxSpreadSource $maxSpreadSource
    if ($v.Verdict -eq 'input') {
      $csvPath = $(if ($v.Side -eq 'new') { $newSide.Csv } else { $oldSide.Csv })
      Stop-Input "$($v.Reason), group '$g' metric '$metric', file $csvPath"
    }
    $counts[[string]$v.Verdict]++
    $rText = $(if ($null -ne $v.Ratio) { $v.Ratio.ToString('0.0000', $inv) } else { '-' })
    $tText = $(if ($null -ne $v.Threshold) { $v.Threshold.ToString('0.0000', $inv) } else { '-' })
    $line = "{0} {1} {2} -> {3} {4} r={5} thr={6} {7}" -f $g, $metric, $oRow['value'], $nRow['value'], $nRow['unit'], $rText, $tText, $v.Verdict
    if ($v.Reason) { $line += " ($($v.Reason))" }
    Write-Compare $line
  }
}

Write-Compare ''
Write-Compare ("COMPARE-PERF: slower={0} broken={1} faster={2} same={3} unstable={4} incomparable={5} missing={6}" -f
  $counts['slower'], $counts['broken'], $counts['faster'], $counts['same'], $counts['unstable'], $counts['incomparable'], $counts['missing'])
if ($OutFile) {
  try {
    [IO.File]::WriteAllText($OutFile, (($report -join "`n") + "`n"), $utf8)
  } catch {
    Stop-Input "cannot write -OutFile $($OutFile): $($_.Exception.Message)"
  }
}
exit $(if ($counts['slower'] -gt 0 -or $counts['broken'] -gt 0) { 2 } else { 0 })
