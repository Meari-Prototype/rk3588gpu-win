# run-vconf.ps1：按运行清单 suite.tsv 每段起一个 vdecprobe 进程，收 CONF 或 CONF-SCAN 行，
# 把结论追加到 results.tsv，可续跑。电脑上的扫描方式与开发板上的解码方式共用这一个脚本。
# 本脚本只认运行清单，不认上游套件定义，也不认 ext-src 的目录结构：路径一律来自
# -SuiteDir/-SuiteFile/-Root/-WorkDir/-Exe，因此整个文件可以原样拷到开发板上运行。
# 只用 PowerShell 7 自带的功能（开发板上没有 Python）。
# 结论的判定次序（先中先得）：码流不在 missing（不起进程）→ 超过 -TimeoutSec 杀进程树 timeout →
# 输出里有段名相符的结果行时取它的 result → 没有这样的行而退出码不是 0、1、64 时 crash → 其余 noline。
# 运行方式与命令模板在 $script:ModeTable 一张表里（方式名、参数的拼法、结果行的前缀、结果文件三列
# 取哪几个字段）；脚本主体不按方式名分支，加一种方式只加一行。
# 末行 RUN-VCONF: DONE …；跑完退出码 0（各段结论交给比对脚本），清单、程序或参数出错退出码 1。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode scan -Exe mesa\tests\out\x64\vdecprobe.exe -SuiteDir D:\vconf\full -WorkDir D:\vconf\run-scan

.DESCRIPTION
  1. 读运行清单：-SuiteDir 下的 suite.tsv（清单里的相对路径以它为准），或 -SuiteFile 加 -Root。
     按 -Suite 与 -Filter 取子集。清单末两列 obu 与 ref 可缺省：八列、九列（带 obu）与十列（带 obu、ref）
     的表头都认。
  2. 每段起一个进程，参数按 $script:ModeTable 里那一行的拼法给：现在是 scan 的
     <Exe> -scan <group> -file <file> [-obu <obu>]、
     decode 的 <Exe> <group> -file <file> [-obu <obu>] [-yuvref <ref>] [-md5 <md5>] [-md5all <md5all>]、
     d3d11 的 <Exe> <group> -file <file> [-obu <obu>] -via d3d11 [-md5 <md5>] [-md5all <md5all>] 与
     d3d12 的 <Exe> <group> -file <file> [-obu <obu>] -via d3d12 [-md5 <md5>] [-md5all <md5all>]（Exe 是 d3d12probe.exe）
     （清单里该列为空时不给那一项）；-ExtraArgs 的各项原样附在每段参数的末尾（电脑上给 -anyadapter、-Luid）。-Exe 是 .ps1 时以 pwsh -NoProfile -File 启动它。工作目录设为 -WorkDir；
     标准输出与标准错误写进 <WorkDir>\logs\<suite>\<name>.txt。
  3. 一段的结论按次序判：码流不在 missing；超过 -TimeoutSec（0 表示不限）杀进程树后 timeout；
     输出里有以所取前缀开头、段名等于码流文件名去掉最后一个扩展名的行时，取它的 result，
     其余字段照抄（扫描方式的 frames 列写 decode=/output=）；有多行时取最后一行并在 reason 前加
     "multiple lines;"；没有这样的行、退出码不是 0、1、64 时 crash（reason 写退出码的十六进制与
     输出的最后一个非空行）；其余 noline（reason 写输出的最后一个非空行）。
  4. 每段跑完先写日志，再追加一行到 <WorkDir>\results.tsv。已有 (suite, name, mode) 的段跳过，
     不管结论是什么。-Retry 给出时，先把这些结论的行移进 results.tsv.bak-<时间> 再跑。
  5. -DryRun 只打印每段要运行的命令（含空格的路径加双引号），不起进程、不写结果文件。
  末行 RUN-VCONF: DONE mode=<方式> ran=<n> skipped=<n> total=<n> pass=<n> fail=<n> unsupported=<n> parser=<n> other=<n>。
  本脚本不改码流、不改运行清单，只写 -WorkDir 下的结果与日志。
#>
# 文档：VID-TEST-CONF
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 运行方式：取 $script:ModeTable 的 Name 一列（现在是 scan、decode、d3d11 与 d3d12），不区分大小写
  [Parameter(Mandatory = $true)][string]$Mode,
  # vdecprobe.exe 或 d3d12probe.exe 的路径，.exe 或 .ps1。.ps1 用 pwsh -NoProfile -File 启动
  [Parameter(Mandatory = $true)][string]$Exe,
  # 套件目录：里面有 suite.tsv，清单里的相对路径以它为根。与 -SuiteFile、-Root 二选一
  [string]$SuiteDir,
  # 运行清单的路径，需与 -Root 同给
  [string]$SuiteFile,
  # 清单里相对路径的根目录，需与 -SuiteFile 同给
  [string]$Root,
  # 工作目录，放 results.tsv 与 logs\。不存在时建
  [Parameter(Mandatory = $true)][string]$WorkDir,
  # 一段的超时秒数，0 表示不限。超时后杀掉进程树，这一段记 timeout
  [ValidateRange(0, 86400)][int]$TimeoutSec = 300,
  # 先把这些结论的行移进 results.tsv.bak-<时间> 再跑，逗号分隔。用来重跑超时、崩溃一类
  [string[]]$Retry = @(),
  # 只跑这些套件，逗号分隔。不给时跑清单里的全部套件
  [string[]]$Suite = @(),
  # 只跑名字匹配这个通配的段（-like 的写法），例如 *resize*
  [string]$Filter,
  # 只打印每段要运行的命令，不起进程、不写结果文件
  [switch]$DryRun,
  # 原样附在每段参数末尾的各项（选显卡属于运行环境，不进命令模板），例如 -ExtraArgs '-anyadapter'；
  # 不给时参数与不带它时逐字相同，清单与结果文件不变
  [string[]]$ExtraArgs = @()
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$ProgressPreference = 'SilentlyContinue'
$utf8 = [Text.UTF8Encoding]::new($false)
# 运行清单的列，次序即写出的次序。obu 与 ref 是后加的两列：旧清单没有它们，Read-SuiteTable 三种表头都认，
# 旧表头的行按 obu、ref 为空处理（开发板上已有的套件包不用重做）。
$script:SuiteColumns = @('suite', 'name', 'group', 'file', 'md5', 'md5all', 'format', 'note')
$script:SuiteColumnsObu = @('suite', 'name', 'group', 'file', 'md5', 'md5all', 'format', 'note', 'obu')
$script:SuiteColumnsObuRef = @('suite', 'name', 'group', 'file', 'md5', 'md5all', 'format', 'note', 'obu', 'ref')
# 结果文件的列，次序即写出的次序。
$script:ResultColumns = @('suite', 'name', 'mode', 'result', 'frames', 'first_bad', 'md5', 'seconds', 'exit', 'reason')
# 结论的词表：探针的六种，加上脚本自己判的四种，外加扫描的 ok。
$script:KnownResults = @('pass', 'ok', 'fail', 'unsupported', 'parser', 'decoded', 'error', 'timeout', 'crash', 'noline', 'missing')
$script:Groups = @('-h264', '-hevc', '-vp9', '-av1', '-mpeg2', '-mpeg4', '-vp8', '-jpeg')
# 追加结果时文件被别的进程占用（共享冲突）的重试：间隔固定，次数与总时长都有上限。照 tools\cts\run-deqp-vk.ps1。
$script:AppendRetryCount = 20
$script:AppendRetryIntervalMs = 1000
$script:AppendRetryTotalSec = 60
# 运行方式与命令模板：脚本里唯一写方式名的地方。加一种方式（后续的 D3D12 后端与旧格式）
# 只在这张表里加一行，其余代码按行里的四类列取值，不按方式名判断。四类列：
#   Name               -Mode 的取值，也写进结果文件的 mode 列与续跑的键
#   Prefix             结果行的前缀：从这一段进程的输出里找以它开头的行
#   Args               参数的拼法；{花括号}取清单里的值（路径含空格也按一个参数给），
#                      方括号括起来的整组在取值为空时整组省略
#   Frames、FirstBad、Md5
#                      结果文件这三列各取结果行的哪几个字段、按 '/' 拼；空数组表示这一种方式
#                      不比这项参照，结果文件里写 '-'
$script:ModeTable = @(
  [pscustomobject]@{
    Name = 'scan'
    Prefix = 'CONF-SCAN'
    Args = '-scan {group} -file {file} [-obu {obu}]'
    Frames = @('decode', 'output')
    FirstBad = @()
    Md5 = @()
  }
  [pscustomobject]@{
    Name = 'decode'
    Prefix = 'CONF'
    Args = '{group} -file {file} [-obu {obu}] [-yuvref {ref}] [-md5 {md5}] [-md5all {md5all}]'
    Frames = @('frames')
    FirstBad = @('first_bad')
    Md5 = @('md5')
  }
  # 经 D3D11 视频解码接口（vdecprobe -via d3d11）：CONF 行的行形与 decode 相同，三列取法也相同
  [pscustomobject]@{
    Name = 'd3d11'
    Prefix = 'CONF'
    Args = '{group} -file {file} [-obu {obu}] -via d3d11 [-md5 {md5}] [-md5all {md5all}]'
    Frames = @('frames')
    FirstBad = @('first_bad')
    Md5 = @('md5')
  }
  # 经 D3D12 视频解码（d3d12probe -via d3d12，-Exe 给 d3d12probe.exe）：CONF 行的行形与 decode 相同，三列取法
  # 也相同
  [pscustomobject]@{
    Name = 'd3d12'
    Prefix = 'CONF'
    Args = '{group} -file {file} [-obu {obu}] -via d3d12 [-md5 {md5}] [-md5all {md5all}]'
    Frames = @('frames')
    FirstBad = @('first_bad')
    Md5 = @('md5')
  }
)
# 选中的那一行，在 Invoke-Run 里按 -Mode 定下来；函数内用它的四类列。
$script:ModeRow = $null
# 下面几项在 Invoke-Run 里按参数定下来，函数内用。
$script:RootDir = ''
$script:ExePath = ''
# -ExtraArgs 的各项（Invoke-Run 里取自参数），Get-Argv 附在每段参数末尾。
$script:ExtraArgList = @()
$script:Launcher = ''
$script:IsScript = $false
$script:WorkDirFull = ''
$script:ResultsPath = ''
$script:LogRoot = ''

# 拒绝与失败统一走这里：调用方写一行失败原因（对象、字段、取值），退出码 1。
function Stop-WithReason([string]$Reason) {
  throw [Exception]::new($Reason)
}

# 中文错误消息经 ssh 传回会乱码，换成 '?'；ASCII 正文（路径、字段、取值）留着。
function ConvertTo-AsciiText([string]$Text) {
  if ($null -eq $Text) { return '' }
  return ($Text -replace '[^\x20-\x7E]', '?')
}

# 沿 InnerException 取最里层的消息：追加结果失败时外层只说"调用方法失败"。
function Get-ErrorReason($Err) {
  $e = $Err.Exception
  while ($e.InnerException) { $e = $e.InnerException }
  return (ConvertTo-AsciiText $e.Message)
}

# 共享冲突：另一个进程打开着这个文件（开发板上有人用编辑器或 Get-Content -Wait 看进度）。
# Windows 的错误码是 32（被别的进程占用）与 33（区段被锁）；这两种等一下就好，其余错误不重试。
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

# 退出码按 32 位无符号写十六进制：访问冲突是 0xc0000005，上一层的 -1073741819 是同一个值。
function Format-ExitCode([int]$Code) {
  $unsigned = [BitConverter]::ToUInt32([BitConverter]::GetBytes($Code), 0)
  return ('0x{0:x}' -f $unsigned)
}

# 按 -Mode 在表里找一行。找不到时报错并列出表里有的方式名：这一句与表是仅有的两处写方式名。
function Get-ModeRow([string]$Name) {
  foreach ($row in $script:ModeTable) {
    if ([string]::Equals($row.Name, $Name, [StringComparison]::OrdinalIgnoreCase)) { return $row }
  }
  $known = @($script:ModeTable | ForEach-Object { $_.Name }) -join ', '
  Stop-WithReason "-Mode has '$Name', expected one of $known"
}

# 展开拼法里的一个词：整个词是一个花括号时取清单里的值，否则原样。
function Expand-ModeToken([string]$Token, [hashtable]$Values) {
  if ($Token -match '^\{(\w+)\}$') { return [string]$Values[$Matches[1]] }
  return $Token
}

# 按表里那一行的 Args 拼出参数（不含程序本身）。方括号括起来的整组，其中有一个取值为空时整组省略：
# 清单里没有参照时不给那一项，写一种方式时不必另写"给不给这一项"的判断。
function Get-ModeArgs([object]$ModeRow, [hashtable]$Values) {
  $out = [Collections.Generic.List[string]]::new()
  $tokens = @($ModeRow.Args -split '\s+' | Where-Object { $_ })
  $i = 0
  while ($i -lt $tokens.Count) {
    $token = $tokens[$i]
    if ($token.StartsWith('[')) {
      $group = [Collections.Generic.List[string]]::new()
      while ($i -lt $tokens.Count) {
        $piece = $tokens[$i]
        $group.Add($piece)
        $i++
        if ($piece.EndsWith(']')) { break }
      }
      $text = ($group -join ' ')
      $text = $text.Substring(1, $text.Length - 2)
      $empty = $false
      foreach ($m in [regex]::Matches($text, '\{(\w+)\}')) {
        if (-not $Values[$m.Groups[1].Value]) { $empty = $true }
      }
      if ($empty) { continue }
      foreach ($piece in ($text -split '\s+')) { if ($piece) { $out.Add((Expand-ModeToken $piece $Values)) } }
      continue
    }
    $out.Add((Expand-ModeToken $token $Values))
    $i++
  }
  return $out.ToArray()
}

# 一段要运行的参数（不含程序本身）。拼法取自 $script:ModeRow.Args，路径按单个参数给，
# 含空格也不用拼命令行。
function Get-Argv([object]$Row, [string]$StreamPath) {
  $a = [Collections.Generic.List[string]]::new()
  if ($script:IsScript) {
    $a.Add('-NoProfile')
    $a.Add('-File')
    $a.Add($script:ExePath)
  }
  $values = @{
    group = [string]$Row.Group
    file = $StreamPath
    obu = [string]$Row.Obu
    ref = if ($Row.Ref) { Join-Path $script:RootDir $Row.Ref } else { '' }
    md5 = if ($Row.Md5) { Join-Path $script:RootDir $Row.Md5 } else { '' }
    md5all = [string]$Row.Md5All
  }
  foreach ($x in (Get-ModeArgs $script:ModeRow $values)) { $a.Add($x) }
  foreach ($x in $script:ExtraArgList) { $a.Add($x) }
  return $a.ToArray()
}

# 打印用的命令行：拷下来就能在同一台机器上运行。含空格的参数加双引号。
function Get-CommandLine([object]$Row, [string]$StreamPath) {
  $a = [Collections.Generic.List[string]]::new()
  $a.Add($script:Launcher)
  foreach ($x in (Get-Argv $Row $StreamPath)) { $a.Add($x) }
  $shown = foreach ($x in $a) { if ($x -match '\s') { '"' + $x + '"' } else { $x } }
  return ($shown -join ' ')
}

# 读运行清单：首行列名、制表符分隔、每行八列、九列（末列 obu）或十列（末两列 obu、ref）。
# 行形不对时写文件、行号与原文。
function Read-SuiteTable([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { Stop-WithReason "suite file $Path not found" }
  $lines = [IO.File]::ReadAllLines($Path, $utf8)
  if ($lines.Count -eq 0) { Stop-WithReason "suite file $Path is empty" }
  $want = $script:SuiteColumns -join "`t"
  $wantObu = $script:SuiteColumnsObu -join "`t"
  $wantObuRef = $script:SuiteColumnsObuRef -join "`t"
  $header = $lines[0].TrimEnd("`r").TrimStart([char]0xFEFF)
  $columns = $null
  if ($header -ceq $want) { $columns = $script:SuiteColumns }
  elseif ($header -ceq $wantObu) { $columns = $script:SuiteColumnsObu }
  elseif ($header -ceq $wantObuRef) { $columns = $script:SuiteColumnsObuRef }
  else {
    Stop-WithReason "suite file $Path line 1 has header '$header', expected '$want', '$wantObu' or '$wantObuRef'"
  }
  $rows = [Collections.Generic.List[object]]::new()
  for ($i = 1; $i -lt $lines.Count; $i++) {
    $text = $lines[$i].TrimEnd("`r")
    if ($text.Trim() -eq '') { continue }
    $f = $text.Split("`t")
    if ($f.Count -ne $columns.Count) {
      Stop-WithReason "suite file $Path line $($i + 1) has $($f.Count) field(s), expected $($columns.Count): $text"
    }
    if ($f[1] -eq '') { Stop-WithReason "suite file $Path line $($i + 1) field 'name' is empty: $text" }
    if ($script:Groups -notcontains $f[2]) {
      Stop-WithReason "suite file $Path line $($i + 1) field 'group' has '$($f[2])', expected one of $($script:Groups -join ', ')"
    }
    if ($f[3] -eq '') { Stop-WithReason "suite file $Path line $($i + 1) field 'file' is empty: $text" }
    # 旧表头没有后面的列：按空处理，命令里不给 -obu 与 -yuvref。
    $obu = if ($columns.Count -gt $script:SuiteColumns.Count) { $f[$script:SuiteColumns.Count] } else { '' }
    $ref = if ($columns.Count -gt $script:SuiteColumnsObu.Count) { $f[$script:SuiteColumnsObu.Count] } else { '' }
    $rows.Add([pscustomobject]@{
        Suite = $f[0]; Name = $f[1]; Group = $f[2]; File = $f[3]
        Md5 = $f[4]; Md5All = $f[5]; Format = $f[6]; Note = $f[7]; Obu = $obu; Ref = $ref; Line = $i + 1
      })
  }
  # 前面加逗号：没有数据行时也返回一张表，调用方不必另判 $null。
  return , $rows.ToArray()
}

# 读已有结果：首行列名，其余每行十列，原样留着（-Retry 移行时要原样写进备份）。
function Read-ResultRows([string]$Path) {
  $rows = [Collections.Generic.List[object]]::new()
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return , $rows.ToArray() }
  $lines = [IO.File]::ReadAllLines($Path, $utf8)
  if ($lines.Count -eq 0) { return , $rows.ToArray() }
  $want = $script:ResultColumns -join "`t"
  $header = $lines[0].TrimEnd("`r").TrimStart([char]0xFEFF)
  if ($header -cne $want) { Stop-WithReason "results file $Path line 1 has header '$header', expected '$want'" }
  for ($i = 1; $i -lt $lines.Count; $i++) {
    $text = $lines[$i].TrimEnd("`r")
    if ($text.Trim() -eq '') { continue }
    $f = $text.Split("`t")
    if ($f.Count -ne $script:ResultColumns.Count) {
      Stop-WithReason "results file $Path line $($i + 1) has $($f.Count) field(s), expected $($script:ResultColumns.Count): $text"
    }
    $rows.Add([pscustomobject]@{ Suite = $f[0]; Name = $f[1]; Mode = $f[2]; Result = $f[3]; Raw = $text })
  }
  return , $rows.ToArray()
}

# 续跑只认已有行，不管结论是什么：超时与崩溃也算有结果，下次不会自动重撞同一段。
function Get-CompletedKeys([object[]]$Rows) {
  $set = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($r in $Rows) { [void]$set.Add("$($r.Suite)`t$($r.Name)`t$($r.Mode)") }
  return , $set
}

# -Retry：把这些结论的行移进结果文件的备份，再把结果文件重写成剩下的行。
# 先写备份再改结果文件：中途断电时备份里仍有被移走的行。
function Move-RetryRows([object[]]$Rows, [object[]]$RetryNames) {
  $moved = [Collections.Generic.List[object]]::new()
  $kept = [Collections.Generic.List[object]]::new()
  foreach ($r in $Rows) {
    if ($RetryNames -ccontains $r.Result) { $moved.Add($r) } else { $kept.Add($r) }
  }
  if ($moved.Count -eq 0) { return [pscustomobject]@{ Moved = 0; Backup = '' } }
  $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
  $backup = "$($script:ResultsPath).bak-$stamp"
  $head = $script:ResultColumns -join "`t"
  $sb = [Text.StringBuilder]::new()
  [void]$sb.Append($head).Append("`n")
  foreach ($r in $moved) { [void]$sb.Append($r.Raw).Append("`n") }
  [IO.File]::WriteAllText($backup, $sb.ToString(), $utf8)
  $sb2 = [Text.StringBuilder]::new()
  [void]$sb2.Append($head).Append("`n")
  foreach ($r in $kept) { [void]$sb2.Append($r.Raw).Append("`n") }
  $tmp = "$($script:ResultsPath).tmp"
  [IO.File]::WriteAllText($tmp, $sb2.ToString(), $utf8)
  [IO.File]::Move($tmp, $script:ResultsPath, $true)
  return [pscustomobject]@{ Moved = $moved.Count; Backup = $backup }
}

# 追加一行结果。文件头只在新建时写一次。文件被占用时重试，次数与总时长都有上限；
# 仍写不进去时报错停下整轮，写出文件与原因——不丢行。
function Add-ResultRow([object]$Row) {
  $path = $script:ResultsPath
  $new = (-not (Test-Path -LiteralPath $path)) -or ((Get-Item -LiteralPath $path).Length -eq 0)
  $sb = [Text.StringBuilder]::new()
  if ($new) { [void]$sb.Append(($script:ResultColumns -join "`t")).Append("`n") }
  $fields = @($Row.Suite, $Row.Name, $Row.Mode, $Row.Result, $Row.Frames, $Row.FirstBad, $Row.Md5, $Row.Seconds, $Row.Exit, $Row.Reason)
  [void]$sb.Append(($fields -join "`t")).Append("`n")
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
      if ($tries -gt 1) {
        [Console]::WriteLine(("RUN-VCONF: results.tsv: append retried {0} time(s) in {1:0.0}s, another process had it open: {2}" -f `
              ($tries - 1), ((Get-Date) - $start).TotalSeconds, $path))
      }
      return
    } catch {
      $reason = Get-ErrorReason $_
      $elapsed = ((Get-Date) - $start).TotalSeconds
      $retry = (Test-ShareViolation $_) -and ($tries -lt $script:AppendRetryCount) -and ($elapsed -lt $script:AppendRetryTotalSec)
      if (-not $retry) {
        Stop-WithReason ("cannot append to results file {0} after {1} try or tries in {2:0.0}s: {3}" -f $path, $tries, $elapsed, $reason)
      }
      Start-Sleep -Milliseconds $script:AppendRetryIntervalMs
    } finally {
      if ($fs) { $fs.Dispose() }
    }
  }
}

# 一行结果行切成段名与 key=value。reason= 之后到行尾都是原因（可含空格、逗号与等号），
# 因此先切出 reason= 再解析前面的字段，不按空格整行切。
function Split-ResultLine([string]$Line, [string]$LogPath) {
  $rest = $Line.Substring($script:ModeRow.Prefix.Length + 1)
  $sp = $rest.IndexOf(' ')
  if ($sp -lt 1) {
    Stop-WithReason "result line has no fields after the segment name; line: $Line; log: $LogPath"
  }
  $name = $rest.Substring(0, $sp)
  $tail = $rest.Substring($sp + 1)
  $m = [regex]::Match($tail, '(^|\s)reason=')
  $fields = @{}
  $reason = '-'
  if ($m.Success) {
    $head = $tail.Substring(0, $m.Index)
    $reason = $tail.Substring($m.Index + $m.Length)
  } else {
    $head = $tail
  }
  foreach ($token in ($head -split '\s+')) {
    if (-not $token) { continue }
    $eq = $token.IndexOf('=')
    if ($eq -lt 1) {
      Stop-WithReason "result line field '$token' is not key=value; line: $Line; log: $LogPath"
    }
    $fields[$token.Substring(0, $eq)] = $token.Substring($eq + 1)
  }
  if ($reason -eq '') { $reason = '-' }
  return [pscustomobject]@{ Name = $name; Fields = $fields; Reason = $reason; Raw = $Line }
}

# 取一段结果行的一个字段。缺这一项时写出段名、字段、那一行与日志的路径，不靠猜。
function Get-LineField([object]$Line, [string]$Key, [string]$Segment, [string]$LogPath) {
  if (-not $Line.Fields.ContainsKey($Key)) {
    Stop-WithReason ("result line for '{0}' has no '{1}=' field, needed for the result file; line: {2}; log: {3}" -f `
        $Segment, $Key, $Line.Raw, $LogPath)
  }
  return [string]$Line.Fields[$Key]
}

# 结果文件的一列：按表里那一行给的字段名取值、按 '/' 拼；字段表为空时这一种方式不比这项，写 '-'。
function Get-LineColumn([object]$Line, [object[]]$Fields, [string]$Segment, [string]$LogPath) {
  if ($Fields.Count -eq 0) { return '-' }
  $values = [Collections.Generic.List[string]]::new()
  foreach ($field in $Fields) { $values.Add((Get-LineField $Line $field $Segment $LogPath)) }
  return ($values -join '/')
}

# 把一行里的制表符与换行换成空格：结果文件是制表符分隔的，原因列里不能有制表符。
function ConvertTo-FieldText([string]$Text) {
  if ($null -eq $Text) { return '' }
  return ($Text -replace "`t", ' ' -replace "`r", ' ' -replace "`n", ' ')
}

# 跑一段：起进程、收输出、写日志、按次序判结论。返回写进结果文件的六个字段与日志路径。
function Invoke-OneSegment([object]$Row) {
  $streamPath = Join-Path $script:RootDir $Row.File
  # 1. 码流不在：不起进程，也没有日志。
  if (-not (Test-Path -LiteralPath $streamPath -PathType Leaf)) {
    return [pscustomobject]@{
      Result = 'missing'; Frames = '-'; FirstBad = '-'; Md5 = '-'; Seconds = '0.000'; Exit = '-'
      Reason = "stream file not found: $streamPath"
    }
  }
  $logDir = Join-Path $script:LogRoot $Row.Suite
  $logPath = Join-Path $logDir ($Row.Name + '.txt')
  $start = Get-Date
  $psi = [Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = $script:Launcher
  # 工作目录设为 -WorkDir：探针的相对路径不落到别处。
  $psi.WorkingDirectory = $script:WorkDirFull
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  # 探针的行是 ASCII；编码固定下来，回读日志时不带上系统的代码页。
  $psi.StandardOutputEncoding = $utf8
  $psi.StandardErrorEncoding = $utf8
  $psi.CreateNoWindow = $true
  foreach ($a in (Get-Argv $Row $streamPath)) { [void]$psi.ArgumentList.Add($a) }
  $proc = [Diagnostics.Process]::new()
  $proc.StartInfo = $psi
  try {
    if (-not $proc.Start()) { Stop-WithReason "failed to start $($script:Launcher) for $($Row.Suite)/$($Row.Name)" }
  } catch {
    Stop-WithReason "failed to start $($script:Launcher) for $($Row.Suite)/$($Row.Name): $($_.Exception.Message)"
  }
  # 两个管道同时读走，进程写满管道时不会卡住。
  $outTask = $proc.StandardOutput.ReadToEndAsync()
  $errTask = $proc.StandardError.ReadToEndAsync()
  $timedOut = $false
  if ($script:TimeoutSec -gt 0) {
    if (-not $proc.WaitForExit($script:TimeoutSec * 1000)) {
      # 超时：杀掉进程树。-Exe 是 .ps1 时被杀的是 pwsh，只杀一个进程会留下它的子进程。
      $timedOut = $true
      try { $proc.Kill($true) } catch {
      }
      try { [void]$proc.WaitForExit(30000) } catch {
      }
    }
  } else {
    $proc.WaitForExit()
  }
  if (-not $proc.HasExited) {
    try { $proc.Kill($true) } catch {
    }
    try { [void]$proc.WaitForExit(30000) } catch {
    }
  }
  [void]$outTask.Wait(10000)
  [void]$errTask.Wait(10000)
  $stdout = if ($outTask.IsCompleted) { $outTask.Result } else { '' }
  $stderr = if ($errTask.IsCompleted) { $errTask.Result } else { '' }
  $elapsed = ((Get-Date) - $start).TotalSeconds
  $seconds = '{0:0.000}' -f $elapsed
  $exitCode = $null
  if ($proc.HasExited) { $exitCode = $proc.ExitCode }
  # 2. 先写日志，再让调用方追加结果。
  $text = $stdout
  if ($stderr) {
    if ($text -and -not $text.EndsWith("`n")) { $text += "`n" }
    $text += $stderr
  }
  if (-not (Test-Path -LiteralPath $logDir -PathType Container)) {
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
  }
  [IO.File]::WriteAllText($logPath, $text, $utf8)
  $exitText = if ($null -eq $exitCode) { '-' } else { [string]$exitCode }
  $lines = @($text -split "`r?`n")
  $lastNonEmpty = ''
  foreach ($l in $lines) { if ($l.Trim() -ne '') { $lastNonEmpty = $l.Trim() } }

  # 3. 超时：这一段的结论是 timeout，原因写出等了多少秒与被杀前的末行。
  if ($timedOut) {
    # 杀掉进程树之后的退出码不是探针给的，exit 列写 '-'，与 missing 一样。
    $reason = "no exit within $($script:TimeoutSec) s; killed the process tree"
    if ($lastNonEmpty) { $reason += "; last output: $lastNonEmpty" }
    return [pscustomobject]@{
      Result = 'timeout'; Frames = '-'; FirstBad = '-'; Md5 = '-'; Seconds = $seconds; Exit = '-'
      Reason = (ConvertTo-FieldText $reason)
    }
  }

  # 4. 有段名相符的结果行：取最后一行，其余字段照抄。
  $segment = [IO.Path]::GetFileNameWithoutExtension($streamPath)
  $hits = [Collections.Generic.List[object]]::new()
  foreach ($l in $lines) {
    $t = $l.TrimEnd("`r")
    if ($t.StartsWith($script:ModeRow.Prefix + ' ', [StringComparison]::Ordinal)) {
      $parsed = Split-ResultLine $t $logPath
      if ([string]::Equals($parsed.Name, $segment, [StringComparison]::Ordinal)) { $hits.Add($parsed) }
    }
  }
  if ($hits.Count -gt 0) {
    $line = $hits[$hits.Count - 1]
    # 结果文件的三列各取结果行的哪几个字段，由表里那一行给出：扫描没有逐帧与整段摘要，后两列写 '-'。
    $result = Get-LineField $line 'result' $segment $logPath
    $frames = Get-LineColumn $line $script:ModeRow.Frames $segment $logPath
    $firstBad = Get-LineColumn $line $script:ModeRow.FirstBad $segment $logPath
    $md5 = Get-LineColumn $line $script:ModeRow.Md5 $segment $logPath
    $reason = $line.Reason
    if ($hits.Count -gt 1) { $reason = "multiple lines; $reason" }
    return [pscustomobject]@{
      Result = $result; Frames = (ConvertTo-FieldText $frames); FirstBad = (ConvertTo-FieldText $firstBad)
      Md5 = (ConvertTo-FieldText $md5); Seconds = $seconds; Exit = $exitText; Reason = (ConvertTo-FieldText $reason)
    }
  }

  # 5. 没有这样的行：退出码不是 0、1、64 时是崩溃，其余是没写行。
  if ($null -ne $exitCode -and $exitCode -ne 0 -and $exitCode -ne 1 -and $exitCode -ne 64) {
    $reason = "exit $(Format-ExitCode $exitCode)"
    if ($lastNonEmpty) { $reason += " $lastNonEmpty" }
    return [pscustomobject]@{
      Result = 'crash'; Frames = '-'; FirstBad = '-'; Md5 = '-'; Seconds = $seconds; Exit = $exitText
      Reason = (ConvertTo-FieldText $reason)
    }
  }
  $reason = if ($lastNonEmpty) { $lastNonEmpty } else { '-' }
  return [pscustomobject]@{
    Result = 'noline'; Frames = '-'; FirstBad = '-'; Md5 = '-'; Seconds = $seconds; Exit = $exitText
    Reason = (ConvertTo-FieldText $reason)
  }
}

function Invoke-Run {
  # 0. 运行方式：在表里找那一行，找不到时列出表里有的方式名。
  $script:ModeRow = Get-ModeRow $Mode
  # 经 pwsh -File 启动时，PowerShell 的数组写法 '-anyadapter','-Luid','<LUID>' 到达这里是一个带引号与逗号的
  # 字符串（以 - 开头的单项则原样到达）：每项按逗号拆开、去掉两端成对的引号、丢掉空项。进程内调用给的数组照常逐项取。
  $script:ExtraArgList = @(foreach ($item in $ExtraArgs) {
      foreach ($piece in ([string]$item -split ',')) {
        $t = $piece.Trim()
        if ($t.Length -ge 2 -and (($t[0] -eq "'" -and $t[-1] -eq "'") -or ($t[0] -eq '"' -and $t[-1] -eq '"'))) {
          $t = $t.Substring(1, $t.Length - 2)
        }
        if ($t -ne '') { $t }
      }
    })

  # 1. 输入：运行清单的根、程序、工作目录。
  $suitePath = ''
  $rootDir = ''
  if ($SuiteDir) {
    if ($SuiteFile -or $Root) {
      $given = [Collections.Generic.List[string]]::new()
      if ($SuiteFile) { $given.Add("-SuiteFile '$SuiteFile'") }
      if ($Root) { $given.Add("-Root '$Root'") }
      Stop-WithReason ("-SuiteDir '$SuiteDir' cannot be combined with {0}" -f ($given -join ' and '))
    }
    $dirFull = [IO.Path]::GetFullPath($SuiteDir)
    if (-not (Test-Path -LiteralPath $dirFull -PathType Container)) { Stop-WithReason "suite directory $dirFull not found" }
    $suitePath = Join-Path $dirFull 'suite.tsv'
    $rootDir = $dirFull
  } else {
    if (-not $SuiteFile) { Stop-WithReason 'give -SuiteDir, or both -SuiteFile and -Root' }
    if (-not $Root) { Stop-WithReason "-SuiteFile $SuiteFile needs -Root, the directory the relative paths in the suite file start from" }
    $suitePath = [IO.Path]::GetFullPath($SuiteFile)
    $rootDir = [IO.Path]::GetFullPath($Root)
    if (-not (Test-Path -LiteralPath $rootDir -PathType Container)) { Stop-WithReason "root directory $rootDir not found" }
  }
  $script:RootDir = $rootDir
  $exePath = [IO.Path]::GetFullPath($Exe)
  if (-not (Test-Path -LiteralPath $exePath -PathType Leaf)) { Stop-WithReason "exe file $exePath not found" }
  $script:ExePath = $exePath
  $script:IsScript = ([IO.Path]::GetExtension($exePath) -ieq '.ps1')
  if ($script:IsScript) {
    $script:Launcher = Join-Path $PSHOME $(if ($IsWindows) { 'pwsh.exe' } else { 'pwsh' })
    if (-not (Test-Path -LiteralPath $script:Launcher -PathType Leaf)) {
      Stop-WithReason "pwsh to run $exePath not found at $($script:Launcher)"
    }
  } else {
    $script:Launcher = $exePath
  }
  $workFull = [IO.Path]::GetFullPath($WorkDir)
  if (Test-Path -LiteralPath $workFull -PathType Leaf) { Stop-WithReason "work directory $workFull is a file" }
  $script:WorkDirFull = $workFull
  $script:ResultsPath = Join-Path $workFull 'results.tsv'
  $script:LogRoot = Join-Path $workFull 'logs'
  # 工作目录是子进程的当前目录，起进程之前必须存在。-DryRun 不起进程，也不建目录。
  if (-not $DryRun -and -not (Test-Path -LiteralPath $workFull -PathType Container)) {
    New-Item -ItemType Directory -Force -Path $workFull | Out-Null
  }

  # -Retry 的结论名要在词表里：拼错的结论名会一节都不重跑。
  # 命令行上 -Retry crash,timeout 传进来的是一个字符串，按逗号拆开（-Suite 同样）。
  $retryNames = [Collections.Generic.List[string]]::new()
  foreach ($name in $Retry) {
    foreach ($piece in ($name -split ',')) {
      $n = $piece.Trim()
      if (-not $n) { continue }
      if ($script:KnownResults -cnotcontains $n) {
        Stop-WithReason "-Retry has '$n', expected one of $($script:KnownResults -join ', ')"
      }
      $retryNames.Add($n)
    }
  }

  # 2. 清单与子集：-Suite 按套件名，-Filter 按 name 的通配。
  $rows = Read-SuiteTable $suitePath
  $suiteSet = $null
  if ($Suite.Count -gt 0) {
    $suiteSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($s in $Suite) {
      foreach ($piece in ($s -split ',')) { if ($piece.Trim()) { [void]$suiteSet.Add($piece.Trim()) } }
    }
    if ($suiteSet.Count -eq 0) { Stop-WithReason '-Suite has no suite name' }
  }
  $selected = [Collections.Generic.List[object]]::new()
  foreach ($row in $rows) {
    if ($null -ne $suiteSet -and -not $suiteSet.Contains($row.Suite)) { continue }
    if ($Filter -and -not ($row.Name -like $Filter)) { continue }
    $selected.Add($row)
  }
  if ($selected.Count -eq 0) {
    $chosen = if ($null -ne $suiteSet) { @($suiteSet) -join ', ' } else { 'all suites' }
    $reason = "no test vector selected from suite file $suitePath (suites: $chosen"
    if ($Filter) { $reason += ", filter: $Filter" }
    Stop-WithReason ($reason + ')')
  }

  # 3. 已有结果与 -Retry：-DryRun 不碰结果文件。
  $existing = Read-ResultRows $script:ResultsPath
  if (-not $DryRun -and $retryNames.Count -gt 0) {
    $moved = Move-RetryRows $existing $retryNames.ToArray()
    if ($moved.Moved -gt 0) {
      [Console]::WriteLine(("RUN-VCONF: moved {0} row(s) with result {1} to {2}" -f `
            $moved.Moved, ($retryNames -join ','), $moved.Backup))
      $existing = Read-ResultRows $script:ResultsPath
    }
  }
  $completed = Get-CompletedKeys $existing

  # 4. 逐段运行。串行：开发板只有一组解码核，并行时用时与超时都失去意义。
  $counts = @{ pass = 0; fail = 0; unsupported = 0; parser = 0; other = 0 }
  $ran = 0
  $skipped = 0
  $index = 0
  foreach ($row in $selected) {
    $index++
    $streamPath = Join-Path $script:RootDir $row.File
    $key = "$($row.Suite)`t$($row.Name)`t$($script:ModeRow.Name)"
    $done = $completed.Contains($key)
    if ($DryRun) {
      [Console]::WriteLine(("[{0}/{1}] {2}/{3}: {4}" -f $index, $selected.Count, $row.Suite, $row.Name, (Get-CommandLine $row $streamPath)))
      if ($done) { $skipped++ }
      continue
    }
    if ($done) { $skipped++; continue }
    $res = Invoke-OneSegment $row
    $out = [pscustomobject]@{
      Suite = $row.Suite; Name = $row.Name; Mode = $script:ModeRow.Name; Result = $res.Result; Frames = $res.Frames
      FirstBad = $res.FirstBad; Md5 = $res.Md5; Seconds = $res.Seconds; Exit = $res.Exit; Reason = $res.Reason
    }
    Add-ResultRow $out
    $ran++
    # 扫描方式的 ok 计入 pass；其余各结论（含 decoded、error、timeout、crash、noline、missing）计入 other。
    switch ($res.Result) {
      'pass' { $counts.pass++ }
      'ok' { $counts.pass++ }
      'fail' { $counts.fail++ }
      'unsupported' { $counts.unsupported++ }
      'parser' { $counts.parser++ }
      default { $counts.other++ }
    }
    [Console]::WriteLine(("[{0}/{1}] {2}/{3} {4} {5}s" -f $index, $selected.Count, $row.Suite, $row.Name, $res.Result, $res.Seconds))
  }

  if ($DryRun) {
    [Console]::WriteLine(("RUN-VCONF: DRYRUN mode={0} total={1} skipped={2} (no process started, no results written)" -f `
          $script:ModeRow.Name, $selected.Count, $skipped))
    return 0
  }
  # 各结论的计数只算本次跑的段：整份结果文件的行数与结论另由比对脚本读。
  [Console]::WriteLine(("RUN-VCONF: DONE mode={0} ran={1} skipped={2} total={3} pass={4} fail={5} unsupported={6} parser={7} other={8}" -f `
        $script:ModeRow.Name, $ran, $skipped, $selected.Count, $counts.pass, $counts.fail, $counts.unsupported, $counts.parser, $counts.other))
  return 0
}

# 被 test\run-tests.ps1 点源时只加载表与函数，不运行（照 tools\cts\run-deqp-vk.ps1 的做法）：
# 自测按 $script:ModeTable 逐行核对前缀与参数的拼法。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    $code = Invoke-Run
  } catch {
    $reason = $_.Exception.Message -replace "(`r`n|`n|`r)", ' '
    [Console]::WriteLine("RUN-VCONF: FAIL ($reason)")
    exit 1
  }
  exit $code
}
