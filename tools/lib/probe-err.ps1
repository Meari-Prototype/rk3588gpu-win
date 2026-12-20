# probe-err.ps1：板上脚本与诊断工具共用的结构化错误行输出库。
#   契约见 docs\testing\board\criteria.md（"错误行契约与 errors 判据"）与
#   docs\testing\board\graphics-probes\README.md（"错误行契约"）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
#   用法（dot-source 后调用）：
#     . (Join-Path $PSScriptRoot '..\lib\probe-err.ps1')
#     $pe = New-ProbeErrorState -Source 'gpudiag'
#     Write-ProbeError -State $pe -Case 'disp' -Obj 'vop2' -Field 'win_en' -Want '1' -Got '0'
#     Write-ProbeError -State $pe -Kind ENV -Case 'hdr' -Obj 'target0' -Field 'hdr_sink' -Want 'present' -Got 'absent'
#     Write-ProbeErrorSummary -State $pe
#
#   也可无状态直接写出单行：
#     Write-ProbeError -Source 'display-mode' -Case 'set' -Obj 'target1' -Field 'mode' -Want '1920x1080@60' -Got '1280x720@60'
#
#   约束：本文件只定义函数，不运行程序，不读写文件，不改调用方的 StrictMode 或首选项。

# 值的写法：空串或 null 写 '-'；换行折成空格；含空白、双引号或 '=' 时加双引号，内部引号写 '\"'。
# Windows 路径里的反斜杠（如 \\.\DISPLAY1）原样保留。
function Format-ProbeErrorValue {
  param([AllowNull()][AllowEmptyString()][string]$Value)
  if ($null -eq $Value -or $Value -eq '') { return '-' }
  $v = $Value -replace '[\r\n]+', ' '
  if ($v -match '[\s"=]') { return '"' + $v.Replace('"', '\"') + '"' }
  $v
}

# ctx 的写法：字符串直接加双引号；哈希表/有序字典按 k=v 以逗号相接并整体加双引号（非有序表按字典序稳定排序）。
# 空串或空表返回空串（调用方省略 ctx= 字段）。
function Format-ProbeErrorCtx {
  param($Ctx)
  if ($null -eq $Ctx) { return '' }
  if ($Ctx -is [string]) {
    if (-not $Ctx) { return '' }
    $v = $Ctx -replace '[\r\n]+', ' '
    return '"' + $v.Replace('"', '\"') + '"'
  }
  if ($Ctx -is [Collections.IDictionary]) {
    if ($Ctx.Count -eq 0) { return '' }
    $keys = @(if ($Ctx -is [Collections.Specialized.OrderedDictionary]) { @($Ctx.Keys) } else { @($Ctx.Keys | Sort-Object) })
    $parts = [Collections.Generic.List[string]]::new()
    foreach ($k in $keys) {
      $raw = $Ctx[$k]
      $val = if ($null -eq $raw -or "$raw" -eq '') { '-' } else { "$raw" -replace '[\r\n]+', ' ' }
      $parts.Add("$k=$val")
    }
    return '"' + ($parts -join ',').Replace('"', '\"') + '"'
  }
  $s = "$Ctx" -replace '[\r\n]+', ' '
  if (-not $s) { return '' }
  '"' + $s.Replace('"', '\"') + '"'
}

# 建立一次运行的去重与计数状态：同一 (Kind, case, obj, field) 只写第一次，其余计入 Repeats，末行经 Write-ProbeErrorSummary 写出 ERRSUM。
function New-ProbeErrorState {
  param([Parameter(Mandatory)][string]$Source)
  $src = $Source.Trim()
  if (-not $src -or $src -match '\s' -or $src.Contains('=')) {
    throw "probe-err: Source '$Source' must be a non-empty program name without whitespace or '='"
  }
  @{
    Source  = $src
    Err     = 0
    Env     = 0
    Skip    = 0
    Repeats = 0
    Seen    = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  }
}

# 纯函数：按统一契约拼出单行 ERR / ENV / SKIP，不执行输出。
function Format-ProbeErrorLine {
  param(
    [Parameter(Mandatory)][string]$Source,
    [ValidateSet('ERR', 'ENV', 'SKIP')][string]$Kind = 'ERR',
    [AllowEmptyString()][string]$Case = '',
    [AllowEmptyString()][string]$Obj = '-',
    [AllowEmptyString()][string]$Field = '-',
    [AllowEmptyString()][string]$Want = '-',
    [AllowEmptyString()][string]$Got = '-',
    [AllowEmptyString()][string]$Rc = '',
    [AllowEmptyString()][string]$Basis = '',
    $Ctx = $null,
    [AllowEmptyString()][string]$Dump = ''
  )
  $src = $Source.Trim()
  if (-not $src -or $src -match '\s' -or $src.Contains('=')) {
    throw "probe-err: Source '$Source' must be a non-empty program name without whitespace or '='"
  }
  $tag = $Kind.ToUpperInvariant()
  $sb = [Text.StringBuilder]::new()
  $null = $sb.Append($tag).Append(' ').Append($src)
  $null = $sb.Append(' case=').Append((Format-ProbeErrorValue $Case))
  $null = $sb.Append(' obj=').Append((Format-ProbeErrorValue $Obj))
  $null = $sb.Append(' field=').Append((Format-ProbeErrorValue $Field))
  $null = $sb.Append(' want=').Append((Format-ProbeErrorValue $Want))
  $null = $sb.Append(' got=').Append((Format-ProbeErrorValue $Got))
  if ($Rc) { $null = $sb.Append(' rc=').Append((Format-ProbeErrorValue $Rc)) }
  if ($Basis) { $null = $sb.Append(' basis=').Append((Format-ProbeErrorValue $Basis)) }
  $ctxStr = Format-ProbeErrorCtx $Ctx
  if ($ctxStr) { $null = $sb.Append(' ctx=').Append($ctxStr) }
  if ($Dump) { $null = $sb.Append(' dump=').Append((Format-ProbeErrorValue $Dump)) }
  $sb.ToString()
}

# 写出一条结构化错误/环境/跳过行。
# 给 -State 时按 (Kind, case, obj, field) 去重并累计 Err/Env/Skip/Repeats（传 -NoDedup 时不去重仍计数）。
# 缺省经 [Console]::WriteLine 写到标准输出（不污染管道返回值）；给 -Sink 时改交脚本块；给 -PassThru 时同时返回该行。
function Write-ProbeError {
  param(
    [AllowEmptyString()][string]$Source = '',
    [ValidateSet('ERR', 'ENV', 'SKIP')][string]$Kind = 'ERR',
    [AllowEmptyString()][string]$Case = '',
    [AllowEmptyString()][string]$Obj = '-',
    [AllowEmptyString()][string]$Field = '-',
    [AllowEmptyString()][string]$Want = '-',
    [AllowEmptyString()][string]$Got = '-',
    [AllowEmptyString()][string]$Rc = '',
    [AllowEmptyString()][string]$Basis = '',
    $Ctx = $null,
    [AllowEmptyString()][string]$Dump = '',
    [hashtable]$State = $null,
    [switch]$NoDedup,
    [scriptblock]$Sink = $null,
    [switch]$PassThru
  )
  $src = if ($Source) { $Source } elseif ($null -ne $State -and $State.ContainsKey('Source')) { "$($State['Source'])" } else { '' }
  if (-not $src) {
    throw 'probe-err: Write-ProbeError needs -Source or a -State created by New-ProbeErrorState'
  }
  $tag = $Kind.ToUpperInvariant()
  if ($null -ne $State) {
    $dedupKey = "$tag|$(Format-ProbeErrorValue $Case)|$(Format-ProbeErrorValue $Obj)|$(Format-ProbeErrorValue $Field)"
    if (-not $NoDedup) {
      if (-not $State.Seen.Add($dedupKey)) {
        $State.Repeats = [int]$State.Repeats + 1
        return
      }
    }
    switch -CaseSensitive ($tag) {
      'ERR'  { $State.Err  = [int]$State.Err  + 1 }
      'ENV'  { $State.Env  = [int]$State.Env  + 1 }
      'SKIP' { $State.Skip = [int]$State.Skip + 1 }
    }
  }
  $line = Format-ProbeErrorLine -Source $src -Kind $tag -Case $Case -Obj $Obj -Field $Field -Want $Want -Got $Got -Rc $Rc -Basis $Basis -Ctx $Ctx -Dump $Dump
  if ($null -ne $Sink) { & $Sink $line } else { [Console]::WriteLine($line) }
  if ($PassThru) { return $line }
}

# 写出末行前的 ERRSUM 汇总行。
function Write-ProbeErrorSummary {
  param(
    [Parameter(Mandatory)][hashtable]$State,
    [scriptblock]$Sink = $null,
    [switch]$PassThru
  )
  $line = "ERRSUM $($State.Source) err=$($State.Err) env=$($State.Env) skip=$($State.Skip) repeats=$($State.Repeats)"
  if ($null -ne $Sink) { & $Sink $line } else { [Console]::WriteLine($line) }
  if ($PassThru) { return $line }
}
