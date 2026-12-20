# vmon-log.ps1：板上（pwsh 7）取虚拟显示器驱动日志里的一段行，并按台汇总，供开发板切片判定。
#   驱动每个宿主进程写一份 C:\rock5t\idd\logs\rk3588idd-<进程号>.log：行首是 HH:mm:ss.fff（没有日期）；每写一行
#   开关一次文件；满 16 MiB 改名为 <同名>.1（覆盖旧的 .1）再开新文件。进程号会被之后的宿主重用，新宿主接着旧文件追加。
#   所以按行首时刻截取会混进前几天同名文件里的行，也取不到截取时刻之前已经写下的行；本脚本按文件与字节位置截取：
#     -Mode mark     记下每份日志此刻的字节数，写进标记文件 -MarkFile；输出一行 VMON-MARK。
#     -Mode since    标记之后写入的行。标记里有的文件从记下的字节数读起，没有的从头读；文件比记下的短（标记之后满
#                    16 MiB 改过名）时，先读 .1 里记下的字节数之后的部分，再从头读新文件。
#     -Mode current  最新一份日志（按最后写入时刻）里最后一行 D0_ENTRY 起的行，即当前宿主、当前适配器的全部经过，
#                    与切片何时开始无关；这份日志里没有 D0_ENTRY 时连同它的 .1 一起找。
#   -From <正则>：按上面取出的行再从最后一条匹配行起截取（含这一行）；没有匹配行时一行不留（不退回全部行：截取范围
#   是判定的一部分）。汇总里多一行 VMON-FROM found=<yes|no> skipped=<去掉的行数>，写在最前。用于 -Mode current 里
#   只看某件事之后的经过：同一宿主里更早的同类行（例如前一个切片引起的到达）不算进汇总、-Count 与 -Order。
#   输出：先是日志行，每行 "VMONLOG <文件名> <原行>"（-Match 只留匹配的行，-NoLines 一行不写）；再是汇总行，按所取的
#   全部行（给了 -From 时是截取之后的行）计算，不受 -Match 与 -NoLines 影响。汇总行的写法与含义见
#   docs/virtual-display/driver/monitors/testing.md 的"开发板切片"一节。
#   -Count <名=正则>,…：在所取的全部行里数每个正则匹配的行数，汇总里多一行 VMON-COUNTS <名>=<行数> …（按给出的先后）。
#   -Order <名=正则>,…：同样计数，另判这几种行的第一次出现是否按给出的先后、一个比一个晚：汇总里多一行
#   VMON-ORDER ok=<yes|no> 与一行 VMON-ORDER-AT <名>=<第几行|-> …（从 0 起，只数所取的行；没出现写 -）。两者都给时
#   VMON-COUNTS 先列 -Order 的名字。切片要判"某种行至少几行""几种行依次出现"时用它们，不在步骤里另写计数循环。
#   名字是小写字母、数字与 -，以字母开头，同一次调用里不重复。数组参数要在 pwsh 里以 & 调用本脚本传入。
#   -WaitFor <正则>：每 0.5 秒重取一次，直到某一行日志（按 VMONLOG 的写法，不受 -Match 影响）或汇总行匹配，最多等
#   -WaitSec 秒；末尾多一行 VMON-WAIT。
#   退出码：0 正常；1 -WaitFor 没等到；2 参数不对、日志目录或标记文件不存在。
#   只读日志，不改注册表与设备；只写 -MarkFile。电脑上的自测见 idd\test\test-vmon-log.ps1。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-DRV-MON
<#
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\idd\vmon-log.ps1 -Mode mark
  pwsh -NoProfile -File C:\rock5t\idd\vmon-log.ps1 -Mode since -Match 'MONITOR_STOP|MONITOR_DEPART'
  pwsh -NoProfile -File C:\rock5t\idd\vmon-log.ps1 -Mode current -NoLines -WaitFor '^VMON-SLOT 0 state=arrived ' -WaitSec 30
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Mode = '',                                   # mark | since | current
  [string]$LogDir = 'C:\rock5t\idd\logs',
  [string]$MarkFile = 'C:\rock5t\tmp\vmon-logmark.txt',
  [string]$Match = '',                                  # 只写出匹配的日志行；空 = 全写
  [string]$From = '',                                   # 从最后一条匹配行起截取；空 = 不截取
  [switch]$NoLines,
  [string]$WaitFor = '',
  [int]$WaitSec = 30,
  [string[]]$Count = @(),                               # <名>=<正则>：只计数
  [string[]]$Order = @()                                # <名>=<正则>：计数并判第一次出现的先后
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }

$MarkHead = '# vmon-log mark '
$NameRx = [regex]'^rk3588idd-\d+\.log$'
# 驱动的日志行（格式串见 idd\rk3588idd.cpp）。行首时刻之后紧跟事件名，所以都从 "^\S+ " 起配。
$Rx = @{
  D0Entry  = [regex]'^\d{2}:\d{2}:\d{2}\.\d{3} D0_ENTRY$'
  D0Done   = [regex]'^\S+ D0_EXIT done: '
  WdStop   = [regex]'^\S+ D0_EXIT poll timer, work items and watchdog stopped '
  Create   = [regex]'^\S+ MONITOR_CREATE 0x(?<code>[0-9a-fA-F]{8}) slot=(?<slot>\d+) '
  CreateNo = [regex]'^\S+ MONITOR_CREATE slot=(?<slot>\d+) failed'
  Arrive   = [regex]'^\S+ MONITOR_ARRIVE 0x(?<code>[0-9a-fA-F]{8}) slot=(?<slot>\d+)(?: |$)'
  First    = [regex]'^\S+ FIRST_FRAME mode=\S+ tid=\d+ slot=(?<slot>\d+)$'
  RunIn    = [regex]'^\S+ RUN enter tid=(?<tid>\d+) slot=(?<slot>\d+)$'
  RunOut   = [regex]'^\S+ RUN exit tid=(?<tid>\d+)$'
  Stop     = [regex]'^\S+ MONITOR_STOP slot=(?<slot>\d+):'
  Depart   = [regex]'^\S+ MONITOR_DEPART 0x[0-9a-fA-F]{8} slot=(?<slot>\d+) '
  Cleanup  = [regex]'^\S+ MONITOR_CLEANUP slot=\d+ '
  Handoff  = [regex]'^\S+ THREAD_HANDOFF slot=(?<slot>\d+) by=cleanup '
  WdfNone  = [regex]'^\S+ WDF_DELETE before tid=\d+ swapchain=\S+ slot=(?<slot>\d+) stopped_by=none$'
  Armed    = [regex]'^\S+ WATCHDOG armed'
}

function Stop-Usage([string]$Why) { Write-Output "ERROR: $Why"; exit 2 }

function New-Regex([string]$Text, [string]$Name) {
  if (-not $Text) { return $null }
  try { return [regex]::new($Text) } catch { Stop-Usage "$Name is not a valid regular expression: $($_.Exception.Message)" }
}

# 驱动只以 FILE_SHARE_READ 开着日志写一行；这里允许写与删除共享：打得开，也不挡驱动满 16 MiB 时的改名。
function Open-Log([string]$Path) {
  [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
}

# 文件此刻的字节数；文件不在（刚被改名）时为 -1。按文件本身读，目录项里的大小在驱动写着时可能滞后。
function Get-LogLength([string]$Path) {
  $fs = $null
  try { $fs = Open-Log $Path; return $fs.Length } catch { return -1L } finally { if ($fs) { $fs.Dispose() } }
}

# 从字节位置 Start 起的完整行（末尾没写完的半行不要）。Start 不在行首时（标记恰好记在驱动写一行的中途）跳过那半行。
function Read-LogLines([string]$Path, [long]$Start) {
  $fs = $null
  try { $fs = Open-Log $Path } catch { return }
  try {
    $from = [Math]::Max(0L, $Start - 1)
    $len = $fs.Length
    if ($Start -ge $len) { return }
    [void]$fs.Seek($from, [IO.SeekOrigin]::Begin)
    $buf = [byte[]]::new([int]($len - $from))
    $got = 0
    while ($got -lt $buf.Length) {
      $n = $fs.Read($buf, $got, $buf.Length - $got)
      if ($n -le 0) { break }
      $got += $n
    }
    $begin = 0
    if ($Start -gt 0) {
      $begin = [Array]::IndexOf($buf, [byte]10, 0, $got) + 1
      if ($begin -le 0) { return }
    }
    $end = $got - 1
    while ($end -ge $begin -and $buf[$end] -ne 10) { $end-- }
    if ($end -lt $begin) { return }
    foreach ($l in [Text.Encoding]::UTF8.GetString($buf, $begin, $end + 1 - $begin).Split("`n")) {
      $t = $l.TrimEnd("`r")
      if ($t) { $t }
    }
  } finally { $fs.Dispose() }
}

# 各宿主的日志，按最后写入时刻从旧到新。改名出来的 .log.1 不在其中。
function Get-MainLogs {
  @(Get-ChildItem -LiteralPath $LogDir -File -ErrorAction SilentlyContinue |
      Where-Object { $NameRx.IsMatch($_.Name) } | Sort-Object LastWriteTimeUtc, Name)
}

function Add-Entries([Collections.Generic.List[object]]$To, [string]$Name, [string[]]$Lines) {
  foreach ($l in $Lines) { $To.Add([pscustomobject]@{ Name = $Name; Line = $l }) }
}

function Write-Mark {
  $files = @(Get-MainLogs)
  $text = [Collections.Generic.List[string]]::new()
  $text.Add($MarkHead + (Get-Date).ToString('o'))
  $total = 0L
  foreach ($f in $files) {
    $n = Get-LogLength $f.FullName
    if ($n -lt 0) { continue }
    $text.Add("$($f.Name)`t$n")
    $total += $n
  }
  $dir = Split-Path -Parent $MarkFile
  if ($dir) { [void][IO.Directory]::CreateDirectory($dir) }
  [IO.File]::WriteAllLines($MarkFile, $text, [Text.UTF8Encoding]::new($false))
  Write-Output "VMON-MARK files=$($text.Count - 1) bytes=$total file=$MarkFile"
}

function Read-Mark {
  if (-not (Test-Path -LiteralPath $MarkFile -PathType Leaf)) { Stop-Usage "the mark file $MarkFile does not exist; run -Mode mark first" }
  $lines = @([IO.File]::ReadAllLines($MarkFile))
  if (-not $lines.Count -or -not $lines[0].StartsWith($MarkHead)) { Stop-Usage "$MarkFile is not a vmon-log mark file (no '$MarkHead' line)" }
  $m = @{}
  foreach ($l in $lines) { if ($l -match '^(rk3588idd-\d+\.log)\t(\d+)$') { $m[$Matches[1]] = [long]$Matches[2] } }
  $m
}

function Select-Since([hashtable]$Marks) {
  $out = [Collections.Generic.List[object]]::new()
  foreach ($f in Get-MainLogs) {
    $start = 0L
    if ($Marks.ContainsKey($f.Name)) {
      $start = $Marks[$f.Name]
      $now = Get-LogLength $f.FullName
      if ($now -ge 0 -and $now -lt $start) {
        # 标记之后满 16 MiB 改过名：记下的位置在 .1 里，新文件从头都是标记之后写的
        $old = "$($f.FullName).1"
        if (Test-Path -LiteralPath $old -PathType Leaf) { Add-Entries $out "$($f.Name).1" @(Read-LogLines $old $start) }
        $start = 0L
      }
    }
    Add-Entries $out $f.Name @(Read-LogLines $f.FullName $start)
  }
  , $out
}

# -From：从最后一条匹配行起的行（含这一行）；没有匹配行时为空。
function Select-From([Collections.Generic.List[object]]$Entries, [regex]$Rx) {
  $out = [Collections.Generic.List[object]]::new()
  $k = $Entries.Count - 1
  while ($k -ge 0 -and -not $Rx.IsMatch($Entries[$k].Line)) { $k-- }
  if ($k -ge 0) { for ($i = $k; $i -lt $Entries.Count; $i++) { $out.Add($Entries[$i]) } }
  , $out
}

function Find-LastD0([string[]]$Lines) {
  for ($i = $Lines.Count - 1; $i -ge 0; $i--) { if ($Rx.D0Entry.IsMatch($Lines[$i])) { return $i } }
  -1
}

function Select-Current {
  $out = [Collections.Generic.List[object]]::new()
  $files = @(Get-MainLogs)
  if (-not $files.Count) { return , $out }
  $f = $files[-1]
  $cur = @(Read-LogLines $f.FullName 0)
  $at = Find-LastD0 $cur
  $old = @()
  if ($at -lt 0 -and (Test-Path -LiteralPath "$($f.FullName).1" -PathType Leaf)) {
    $old = @(Read-LogLines "$($f.FullName).1" 0)
    $k = Find-LastD0 $old
    $old = if ($k -ge 0) { @($old[$k..($old.Count - 1)]) } else { @() }
  }
  if ($at -gt 0) { $cur = @($cur[$at..($cur.Count - 1)]) }
  Add-Entries $out "$($f.Name).1" $old
  Add-Entries $out $f.Name $cur
  , $out
}

# 汇总行。台的状态在每个 D0_ENTRY 处清空（新适配器从头报台）；拆除计数里"交接之后的删除"与"停看门狗之后的武装"
# 只在同一个宿主的同一次 D0 之内配对，换文件（换宿主）或遇到 D0_ENTRY 时重新开始。
function Get-Summary([Collections.Generic.List[object]]$Entries) {
  $create = [Collections.Generic.SortedSet[int]]::new()
  $arrive = [Collections.Generic.SortedSet[int]]::new()
  $first = [Collections.Generic.SortedSet[int]]::new()
  $stops = [Collections.Generic.List[int]]::new()
  $departs = [Collections.Generic.List[int]]::new()
  $slots = [Collections.Generic.SortedDictionary[int, hashtable]]::new()
  $files = [Collections.Generic.List[string]]::new()
  $d0 = 0; $cleanup = 0; $handoff = 0; $wdf = 0; $watch = 0
  $hostName = ''; $handed = @{}; $wdStopped = $false
  # 这台在所取的行里第一次出现、之前没有 MONITOR_CREATE 时记为 earlier：它是在所取的行之前建的
  $slot = {
    param([int]$n)
    if (-not $slots.ContainsKey($n)) { $slots[$n] = @{ State = 'earlier'; Create = '-'; Arrive = '-'; First = 'no'; Thread = 'none'; Running = 'no' } }
    $slots[$n]
  }
  foreach ($e in $Entries) {
    if (-not $files.Contains($e.Name)) { $files.Add($e.Name) }
    $h = $e.Name -replace '\.1$', ''
    if ($h -cne $hostName) { $hostName = $h; $handed = @{}; $wdStopped = $false }
    $l = $e.Line
    if ($Rx.D0Entry.IsMatch($l)) { $d0++; $slots.Clear(); $handed = @{}; $wdStopped = $false; continue }
    $m = $Rx.Create.Match($l)
    if ($m.Success) {
      $n = [int]$m.Groups['slot'].Value; $code = $m.Groups['code'].Value
      $ok = ($code -eq '00000000')
      $slots[$n] = @{ State = $(if ($ok) { 'created' } else { 'failed' }); Create = "0x$code"; Arrive = '-'; First = 'no'; Thread = 'none'; Running = 'no' }
      if ($ok) { [void]$create.Add($n) }
      continue
    }
    $m = $Rx.CreateNo.Match($l)
    if ($m.Success) { (& $slot ([int]$m.Groups['slot'].Value)).State = 'failed'; continue }
    $m = $Rx.Arrive.Match($l)
    if ($m.Success) {
      $n = [int]$m.Groups['slot'].Value; $code = $m.Groups['code'].Value
      $s = & $slot $n
      $s.Arrive = "0x$code"
      if ($code -eq '00000000') { $s.State = 'arrived'; [void]$arrive.Add($n) } else { $s.State = 'failed' }
      continue
    }
    $m = $Rx.First.Match($l)
    if ($m.Success) { $n = [int]$m.Groups['slot'].Value; (& $slot $n).First = 'yes'; [void]$first.Add($n); continue }
    $m = $Rx.RunIn.Match($l)
    if ($m.Success) { $s = & $slot ([int]$m.Groups['slot'].Value); $s.Thread = $m.Groups['tid'].Value; $s.Running = 'yes'; continue }
    $m = $Rx.RunOut.Match($l)
    if ($m.Success) {
      foreach ($s in $slots.Values) { if ($s.Thread -ceq $m.Groups['tid'].Value) { $s.Running = 'no' } }
      continue
    }
    $m = $Rx.Stop.Match($l)
    if ($m.Success) { $n = [int]$m.Groups['slot'].Value; $stops.Add($n); (& $slot $n).State = 'stopping'; continue }
    $m = $Rx.Depart.Match($l)
    if ($m.Success) { $n = [int]$m.Groups['slot'].Value; $departs.Add($n); (& $slot $n).State = 'departed'; continue }
    if ($Rx.D0Done.IsMatch($l)) { foreach ($s in $slots.Values) { $s.State = 'cleared' }; continue }
    if ($Rx.WdStop.IsMatch($l)) { $wdStopped = $true; continue }
    if ($Rx.Cleanup.IsMatch($l)) { $cleanup++; continue }
    $m = $Rx.Handoff.Match($l)
    if ($m.Success) { $handoff++; $handed[$m.Groups['slot'].Value] = $true; continue }
    $m = $Rx.WdfNone.Match($l)
    if ($m.Success) { if ($handed.ContainsKey($m.Groups['slot'].Value)) { $wdf++ }; continue }
    if ($Rx.Armed.IsMatch($l) -and $wdStopped) { $watch++ }
  }
  $set = { param($x) if ($x.Count) { @($x) -join ',' } else { 'none' } }
  "VMON-LOGSEL mode=$Mode files=$(& $set $files) lines=$($Entries.Count)"
  "VMON-D0-ENTRY $d0"
  "VMON-CREATE-SLOTS $(& $set $create)"
  "VMON-ARRIVE-SLOTS $(& $set $arrive)"
  "VMON-FIRST-SLOTS $(& $set $first)"
  "VMON-STOP-ORDER $(& $set $stops)"
  "VMON-DEPART-ORDER $(& $set $departs)"
  foreach ($k in $slots.Keys) {
    $s = $slots[$k]
    "VMON-SLOT $k state=$($s.State) create=$($s.Create) arrive=$($s.Arrive) first=$($s.First) thread=$($s.Thread) running=$($s.Running)"
  }
  "VMON-TEARDOWN cleanup=$cleanup handoff=$handoff wdf=$wdf watch=$watch"
}

# -Count、-Order 的一项 "<名>=<正则>" 拆成名字与正则。写错的一项返回一句原因（字符串，写明哪个选项的哪一项），
# 由调用处以退出码 2 报出：在数组子表达式里直接 exit 会丢掉已写出的 ERROR 行。
function Read-Tally([string[]]$Items, [string]$Option, [hashtable]$Seen) {
  foreach ($it in $Items) {
    if ("$it" -cnotmatch '^([a-z][a-z0-9-]*)=(.+)$') { return "$Option item '$it' is not <name>=<regex> (name: lower-case letters, digits and -, starting with a letter)" }
    $name = $Matches[1]; $text = $Matches[2]
    if ($Seen.ContainsKey($name)) { return "$Option item '$it' repeats the name '$name'" }
    $Seen[$name] = $true
    $rx = $null
    try { $rx = [regex]::new($text) } catch { return "$Option item '$name' is not a valid regular expression: $($_.Exception.Message)" }
    [pscustomobject]@{ Name = $name; Rx = $rx; Ordered = ($Option -ceq '-Order') }
  }
}

# 计数与先后：数所取的全部行（不受 -Match、-NoLines 影响），记下每种行第一次出现的位置。
function Get-Tally([Collections.Generic.List[object]]$Entries, [object[]]$Items) {
  if (-not $Items.Count) { return }
  $n = @{}; $at = @{}
  foreach ($t in $Items) { $n[$t.Name] = 0; $at[$t.Name] = -1 }
  for ($i = 0; $i -lt $Entries.Count; $i++) {
    foreach ($t in $Items) {
      if ($t.Rx.IsMatch($Entries[$i].Line)) { $n[$t.Name]++; if ($at[$t.Name] -lt 0) { $at[$t.Name] = $i } }
    }
  }
  'VMON-COUNTS ' + (@($Items | ForEach-Object { "$($_.Name)=$($n[$_.Name])" }) -join ' ')
  $ord = @($Items | Where-Object Ordered)
  if (-not $ord.Count) { return }
  # 第一项要出现；其后每一项的第一次出现都要晚于前一项的第一次出现（没出现记 -1，不会晚于前一项）
  $ok = ($at[$ord[0].Name] -ge 0)
  for ($k = 1; $k -lt $ord.Count; $k++) { if ($at[$ord[$k].Name] -le $at[$ord[$k - 1].Name]) { $ok = $false } }
  "VMON-ORDER ok=$(if ($ok) { 'yes' } else { 'no' })"
  'VMON-ORDER-AT ' + (@($ord | ForEach-Object { "$($_.Name)=$(if ($at[$_.Name] -ge 0) { $at[$_.Name] } else { '-' })" }) -join ' ')
}

# ---- 参数 --------------------------------------------------------------------------------------------------------
if (@('mark', 'since', 'current') -cnotcontains $Mode) { Stop-Usage "-Mode must be mark, since or current (got '$Mode')" }
if ($WaitSec -lt 0) { Stop-Usage "-WaitSec must be 0 or more (got $WaitSec)" }
$matchRx = New-Regex $Match '-Match'
$fromRx = New-Regex $From '-From'
$waitRx = New-Regex $WaitFor '-WaitFor'
$seen = @{}
$tally = @(@(Read-Tally $Order '-Order' $seen) + @(Read-Tally $Count '-Count' $seen))
foreach ($t in $tally) { if ($t -is [string]) { Stop-Usage $t } }
if (-not (Test-Path -LiteralPath $LogDir -PathType Container)) { Stop-Usage "the log directory $LogDir does not exist" }

if ($Mode -ceq 'mark') { Write-Mark; exit 0 }

$marks = if ($Mode -ceq 'since') { Read-Mark } else { @{} }
$clock = [Diagnostics.Stopwatch]::StartNew()
$found = $false
while ($true) {
  $entries = if ($Mode -ceq 'since') { Select-Since $marks } else { Select-Current }
  $head = @()
  if ($fromRx) {
    $all = $entries.Count
    $entries = Select-From $entries $fromRx
    $head = @("VMON-FROM found=$(if ($entries.Count) { 'yes' } else { 'no' }) skipped=$($all - $entries.Count)")
  }
  $summary = @($head + @(Get-Summary $entries) + @(Get-Tally $entries $tally))
  if (-not $waitRx) { break }
  foreach ($e in $entries) { if ($waitRx.IsMatch("VMONLOG $($e.Name) $($e.Line)")) { $found = $true; break } }
  if (-not $found) { foreach ($s in $summary) { if ($waitRx.IsMatch($s)) { $found = $true; break } } }
  if ($found -or $clock.Elapsed.TotalSeconds -ge $WaitSec) { break }
  Start-Sleep -Milliseconds 500
}

if (-not $NoLines) {
  foreach ($e in $entries) { if (-not $matchRx -or $matchRx.IsMatch($e.Line)) { "VMONLOG $($e.Name) $($e.Line)" } }
}
$summary
if ($waitRx) {
  "VMON-WAIT found=$(if ($found) { 'yes' } else { 'no' }) ms=$([long]$clock.Elapsed.TotalMilliseconds)"
  if (-not $found) { exit 1 }
}
exit 0
