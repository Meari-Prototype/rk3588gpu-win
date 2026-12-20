# compare-web-cts.ps1：把一次网页一致性测试的结果与上一次、参照、浏览器已知失败和本项目清单比对。
# 失败 = fail、timeout、hardtimeout、browser-exit、stall、noresult、exception、loaderror；skip 单独计数。
# warn 是 WebGPU CTS 自己的取值，判定表没有列它：单独计数，不算失败，也不算通过。
# 每条失败按下面的次序判定，第一条命中即归类：
#   本项目清单（-ExpectFile，缺省本脚本同目录的 web-expect.txt）有这一条 -> known
#   -Previous 里这一条是 pass                                         -> regress
#   浏览器期望文件有这一条、且那一行的标签全部在 -Tags 里               -> browser-known，原因写 crbug 号与结果
#   -Reference 里也失败、且状态与失败原文（msgs）都与本条一致            -> both
#   -Reference 里通过；没有参照，或参照里没有这一条，或参照也失败但原文不同 -> driver
# 参照也失败不等于同因：参照侧状态或 msgs 不同，说明是另一处问题，按 driver 计，计入退出码。
# 本次失败原文为空（如 timeout 的 msgs 没有内容）时不比，也不再按"参照也失败"放过。
# 另列 stale：本次通过而本项目清单写了 fail 或 skip，表示这一条可以从清单里删掉。
# 名字对齐：WebGL 的结果 url 去掉 sdk/tests/ 后与 Chromium 期望文件的用例名比；WebGPU 直接比查询串。
# 期望文件里带 * 的用例名按通配比，末尾是 * 的等价于前缀匹配。
# 同一用例在结果文件里有多行时（看护照写出的 stall、browser-exit 行与正常结果行共用一个 url），取最后一行。
# 两个版本的 WebGL 里同名页面是不同的用例，按版本与 url 一起区分。
# 报告每段的行用空白分隔：WebGPU 的查询串本身带逗号，逗号不能当分隔符。第一列是用例名。
# 退出码：0 = 没有 regress 与 driver；2 = 有；1 = 输入有错。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\webcts\compare-web-cts.ps1 -Results <results-<版本>.jsonl> [-OutFile <报告>]

  pwsh -NoProfile -File tools\webcts\compare-web-cts.ps1 -Results <本轮> -Suite webgpu `
    -Previous <上一轮> -Reference <参照运行> [-Compat] [-Tags '<标签…>' -ExpectDir <期望文件目录>]

.DESCRIPTION
  1. 读结果文件（每行一个 JSON：version、index、url、status、how、pass、fail、skip、ms、msgs），
     同一版本的同一 url 有多行时取最后一行。
  2. 读本项目清单 web-expect.txt 与浏览器期望文件。WebGL 1.0.4 读 chromium\webgl_conformance_expectations.txt，
     2.0.1 读 chromium\webgl2_conformance_expectations.txt；WebGPU 读 dawn\expectations.txt
     （-Compat 时 dawn\compat-expectations.txt）。文件名先找 <ExpectDir>\chromium（或 dawn）\，再找 <ExpectDir>\。
  3. 逐条失败按文件头的次序归类，另列 stale，输出七段与一行汇总。
#>
# 文档：TST-CONF-WEB
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # run-web-cts.ps1 写出的 results-<版本>[-ref].jsonl
  [string]$Results,
  # 测试套件：webgl（WebGL 一致性测试）或 webgpu（WebGPU CTS）
  [ValidateSet('webgl', 'webgpu')][string]$Suite = 'webgl',
  # 上一次的结果文件。上一次通过、本次失败记 regress
  [string]$Previous,
  # 参照运行的结果文件（WebGL 用 WARP，WebGPU 用回退适配器）。参照里也失败、且状态与
  # 失败原文都与本条一致的记 both，否则记 driver
  [string]$Reference,
  # WebGPU 的兼容模式：浏览器期望文件改用 Dawn 的 compat-expectations.txt
  [switch]$Compat,
  # 浏览器期望文件的一行标签全部落在这一组里时，才认作浏览器已知失败
  [string[]]$Tags,
  # 浏览器期望文件所在目录（其下有 chromium\ 与 dawn\ 两个子目录）。缺省 <ext-src>\chromium-webgl-webgpu-expectations；
  # <ext-src> 取环境变量 RK3588GPU_EXT_SRC，没设时是仓库旁边的 ext-src（docs/external/ext-src.md）
  [string]$ExpectDir,
  # 本项目的已知失败清单，缺省为本脚本同目录的 web-expect.txt
  [string]$ExpectFile,
  # 把同样的报告另写一份到这个文件
  [string]$OutFile
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)

$script:FailStatus = @('fail', 'timeout', 'hardtimeout', 'browser-exit', 'stall', 'noresult', 'exception', 'loaderror')
$script:PassStatus = @('pass')
$script:SkipStatus = @('skip')
$script:WarnStatus = @('warn')
# 期望文件行尾方括号里可能出现的词，见期望文件头部的 "# results: [...]"。
$script:ResultWords = @('Failure', 'Skip', 'Slow', 'RetryOnFailure')
$script:DefaultTags = 'win win11 arch-arm64 angle-d3d11 d3d11 release target-cpu-64 passthrough'
$script:GlExpectFiles = @{ '1.0.4' = 'webgl_conformance_expectations.txt'; '2.0.1' = 'webgl2_conformance_expectations.txt' }

# 中文错误消息经 ssh 传回会乱码，换成 '?'；文件路径与报错正文里的 ASCII 要留着，日志才能单独判读。
function ConvertTo-AsciiText([string]$Text) {
  if ($null -eq $Text) { return '' }
  return ($Text -replace '[^\x20-\x7E]', '?')
}

function Get-CompareErrorText($Err) {
  return (ConvertTo-AsciiText $Err.Exception.Message)
}

# 取结果行里的一个字段。字段缺失或为 null 时返回空串：看护照写出的行字段可能不全，
# 但这些行的 url 与 status 一定有，其余字段用不到。
function Get-RowText($Row, [string]$Name) {
  $p = $Row.PSObject.Properties[$Name]
  if ($null -eq $p -or $null -eq $p.Value) { return '' }
  return [string]$p.Value
}

# 取结果行里的一个列表字段（如 msgs）。字段缺失、为 null 或不是列表时返回空数组。
function Get-RowListText($Row, [string]$Name) {
  $p = $Row.PSObject.Properties[$Name]
  if ($null -eq $p -or $null -eq $p.Value) { return @() }
  $out = [Collections.Generic.List[string]]::new()
  foreach ($v in @($p.Value)) { if ($null -ne $v) { $out.Add([string]$v) } }
  return @($out)
}

# 失败原文归一化：msgs 按行拼起来，换行统一成 \n，整体去首尾空白。
# 只用来判断参照与本次是不是同一条失败：状态或原文不同都算不同因。
function Get-WebFailText([string[]]$Msgs) {
  if (-not $Msgs -or $Msgs.Count -eq 0) { return '' }
  $text = (@($Msgs) -join "`n")
  $text = $text -replace "`r`n", "`n" -replace "`r", "`n"
  return $text.Trim()
}

# 结果文件里一个用例的键。版本一起算进去：两个 WebGL 版本有同名页面，它们是不同的用例。
function Get-WebRowKey([string]$Version, [string]$Url) {
  return "$Version`t$Url"
}

# 读结果文件，返回 键 -> 行（最后一行）。同一用例有多行时后写的覆盖前面的。
# 报错写出文件路径、行号、原因与取值：三个结果文件（-Results、-Previous、-Reference）共用这一个函数，
# 不写路径时操作者无法判断该去查哪一份。
function Read-WebResults([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "results file not found: $Path" }
  $map = [ordered]@{}
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = $raw.Trim()
    if (-not $line) { continue }
    try { $row = $line | ConvertFrom-Json } catch { throw "${Path}:${n}: not a JSON object: $line" }
    if ($null -eq $row) { throw "${Path}:${n}: not a JSON object: $line" }
    $version = Get-RowText $row 'version'
    $url = Get-RowText $row 'url'
    $status = Get-RowText $row 'status'
    if (-not $version) { throw "${Path}:${n}: field 'version' is empty: $line" }
    if (-not $url) { throw "${Path}:${n}: field 'url' is empty: $line" }
    if (-not $status) { throw "${Path}:${n}: field 'status' is empty: $line" }
    if ($script:FailStatus -notcontains $status -and
      $script:PassStatus -notcontains $status -and
      $script:SkipStatus -notcontains $status -and
      $script:WarnStatus -notcontains $status) {
      throw "${Path}:${n}: unknown status '$status' for $url"
    }
    $map[(Get-WebRowKey $version $url)] = [pscustomobject]@{
      Version = $version; Url = $url; Status = $status; Line = $n
      # 失败原文：判 both 时与参照侧比，同一条失败才放过。
      Msgs = @(Get-RowListText $row 'msgs')
    }
  }
  return $map
}

# WebGPU 的结果固定 version=webgpu、url 以 webgpu: 开头。与 -Suite 不符时判为输入错：
# 否则脚本会拿 WebGL 的页面路径去查 dawn 的期望文件，把对不上的条目全算作通过，退出码给 0。
function Assert-WebGpuResults($Rows, [string]$Path) {
  foreach ($k in $Rows.Keys) {
    $row = $Rows[$k]
    if ($row.Version -cne 'webgpu') {
      throw ("results are version={0} url={1} ({2}:{3}), -Suite webgpu expects version=webgpu" -f `
          $row.Version, $row.Url, $Path, $row.Line)
    }
    if (-not $row.Url.StartsWith('webgpu:')) {
      throw ("results are version={0} url={1} ({2}:{3}), -Suite webgpu expects a url starting with webgpu:" -f `
          $row.Version, $row.Url, $Path, $row.Line)
    }
  }
}

# 期望文件里的一行去掉注释（# 及其后）。这些文件里 # 只出现在行首注释与行尾的 "# CAT:…" 里。
function Get-ExpectLineText([string]$Raw) {
  $h = $Raw.IndexOf('#')
  $line = if ($h -ge 0) { $Raw.Substring(0, $h) } else { $Raw }
  return $line.Trim()
}

# 读本项目的已知失败清单：每行 "<页面或查询串，可带 *> <fail|skip> <模块号> <原因>"。
# 不带 * 的按名字精确查，带 * 的按通配查。
# 报错写出文件路径、行号、原因与取值：清单由 -ExpectFile 指定，可能是别的项目的清单。
function Read-ProjectExpect([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "expect file not found: $Path" }
  $exact = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
  $patterns = [Collections.Generic.List[object]]::new()
  $count = 0
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = Get-ExpectLineText $raw
    if (-not $line) { continue }
    $tok = @($line -split '\s+')
    if ($tok.Count -lt 3) {
      throw "${Path}:${n}: expected '<case> <fail|skip> <module> [reason]', got $($tok.Count) field(s): $raw"
    }
    $pattern = $tok[0]
    $expected = $tok[1]
    if ($expected -cne 'fail' -and $expected -cne 'skip') {
      throw "${Path}:${n}: expected 'fail' or 'skip', got '$expected': $raw"
    }
    $reason = if ($tok.Count -gt 3) { ($tok[3..($tok.Count - 1)] -join ' ') } else { '' }
    $entry = [pscustomobject]@{ Pattern = $pattern; Expected = $expected; Module = $tok[2]; Reason = $reason }
    $count++
    if ($pattern.Contains('*')) { $patterns.Add($entry) } else { $exact[$pattern] = $entry }
  }
  return [pscustomobject]@{ Exact = $exact; Patterns = $patterns; Count = $count }
}

# 期望文件里的用例名比对：不带 * 的按逐字相等；带 * 的按通配，末尾是 * 时不锚定结尾（等价于前缀匹配）。
function Test-WebNamePattern([string]$Pattern, [string]$Name) {
  if ($Pattern.IndexOf('*') -lt 0) { return ($Pattern -ceq $Name) }
  $rx = ([regex]::Escape($Pattern) -replace '\\\*', '.*')
  $rx = '^' + $rx
  if (-not $Pattern.EndsWith('*')) { $rx += '$' }
  return [regex]::IsMatch($Name, $rx)
}

# 找一个用例在本项目清单里的条目，没有时返回 $null。精确名字先查，再按清单里的顺序试通配条目。
function Find-ProjectExpect([string]$Name, $Set) {
  if ($Set.Exact.ContainsKey($Name)) { return $Set.Exact[$Name] }
  foreach ($e in $Set.Patterns) {
    if (Test-WebNamePattern $e.Pattern $Name) { return $e }
  }
  return $null
}

# 读浏览器期望文件：每行 "crbug.com/<号> [ <标签…> ] <用例> [ <结果…> ]"。
# 标签段与 crbug 都可以没有（没有标签段表示对全部平台适用）；没有 crbug 的行只写结果。
# 结果在行尾的最后一个方括号里；用例名自己也可能带方括号参数（Dawn 的 …:params[0,1]），
# 括号里的词全是四种结果之一时才把它当结果，否则整个尾部算是用例名。
function Read-BrowserExpect([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "browser expectation file not found: $Path" }
  $exact = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
  $patterns = [Collections.Generic.List[object]]::new()
  $count = 0
  $skipped = 0
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = Get-ExpectLineText $raw
    if (-not $line) { continue }
    $crbug = ''
    $m = [regex]::Match($line, '^crbug\.com/(\S+)\s+')
    if ($m.Success) {
      $crbug = 'crbug.com/' + $m.Groups[1].Value
      $line = $line.Substring($m.Length)
    }
    $tags = @()
    if ($line.StartsWith('[')) {
      $close = $line.IndexOf(']')
      if ($close -lt 0) { throw "expectation line ${n}: tag list is not closed: $raw" }
      $tags = @($line.Substring(1, $close - 1).Trim() -split '\s+' | Where-Object { $_ })
      $line = $line.Substring($close + 1).Trim()
    }
    $rest = $line
    $name = $rest
    $result = @()
    if ($rest.EndsWith(']')) {
      $lb = $rest.LastIndexOf('[')
      if ($lb -gt 0) {
        $inner = $rest.Substring($lb + 1, $rest.Length - $lb - 2).Trim()
        $words = @($inner -split '\s+' | Where-Object { $_ })
        $unknown = @($words | Where-Object { $script:ResultWords -notcontains $_ })
        if ($words.Count -gt 0 -and $unknown.Count -eq 0) {
          $result = $words
          $name = $rest.Substring(0, $lb).Trim()
        }
      }
    }
    if (-not $name) { throw "expectation line ${n} has an empty case name: $Path" }
    if ($result.Count -eq 0) { $skipped++; continue }   # 没有结果词的行不表示已知失败
    $entry = [pscustomobject]@{ Name = $name; Tags = $tags; Result = $result; Crbug = $crbug }
    $count++
    if ($name.Contains('*')) {
      $patterns.Add($entry)
    } elseif ($exact.ContainsKey($name)) {
      [void]$exact[$name].Add($entry)
    } else {
      $list = [Collections.Generic.List[object]]::new()
      $list.Add($entry)
      $exact[$name] = $list
    }
  }
  return [pscustomobject]@{ Exact = $exact; Patterns = $patterns; Count = $count; Skipped = $skipped }
}

# 找一个用例在浏览器期望文件里的条目：标签全部在 -Tags 里才算。同一用例可能有多行（不同标签），
# 精确名字的行先查，再按文件里的顺序试通配行。没有时返回 $null。
function Find-BrowserKnownEntry([string]$Name, $Set, $TagSet) {
  $cand = [Collections.Generic.List[object]]::new()
  if ($Set.Exact.ContainsKey($Name)) {
    foreach ($e in $Set.Exact[$Name]) { $cand.Add($e) }
  }
  foreach ($p in $Set.Patterns) {
    if (Test-WebNamePattern $p.Name $Name) { $cand.Add($p) }
  }
  foreach ($e in $cand) {
    $bad = @($e.Tags | Where-Object { -not $TagSet.Contains($_) })
    if ($bad.Count -eq 0) { return $e }
  }
  return $null
}

# 这一版结果对应的浏览器期望文件名。
function Get-BrowserExpectFile([string]$Suite, [string]$Version, [switch]$Compat) {
  if ($Suite -eq 'webgpu') {
    return $(if ($Compat) { 'compat-expectations.txt' } else { 'expectations.txt' })
  }
  if (-not $script:GlExpectFiles.ContainsKey($Version)) {
    throw "unknown webgl version '$Version': expected 1.0.4 or 2.0.1"
  }
  return $script:GlExpectFiles[$Version]
}

# 期望文件的实际路径：先找 <Dir>\chromium\（WebGPU 为 dawn\），再找 <Dir>\。
function Resolve-BrowserExpectPath([string]$Dir, [string]$Suite, [string]$File) {
  $sub = if ($Suite -eq 'webgpu') { 'dawn' } else { 'chromium' }
  foreach ($cand in @((Join-Path (Join-Path $Dir $sub) $File), (Join-Path $Dir $File))) {
    if (Test-Path -LiteralPath $cand -PathType Leaf) { return [IO.Path]::GetFullPath($cand) }
  }
  throw "browser expectation file not found: $File (looked in $Dir\$sub and $Dir)"
}

# 结果里的 url 换成与浏览器期望文件比对的名字。WebGL 去掉 sdk/tests/ 前缀；WebGPU 直接比查询串。
function Get-WebCaseName([string]$Suite, [string]$Url) {
  if ($Suite -eq 'webgpu') { return $Url }
  $p = $Url.Replace('\', '/')
  $i = $p.IndexOf('sdk/tests/')
  if ($i -ge 0) { return $p.Substring($i + 'sdk/tests/'.Length) }
  return $p.TrimStart('/')
}

# -Tags 收 string[]，每个元素里可能用空格或逗号分隔多个标签。
function Expand-Tags($Tags) {
  if (-not $Tags) { return @($script:DefaultTags -split '\s+') }
  $out = @()
  foreach ($t in @($Tags)) {
    foreach ($part in ($t -split '[\s,]+')) { if ($part) { $out += $part } }
  }
  return $out
}

function Invoke-CompareWeb {
  if (-not $Results) { throw '-Results is required' }
  if (-not (Test-Path -LiteralPath $Results)) { throw "results file not found: $Results" }
  if ($Compat -and $Suite -ne 'webgpu') { throw '-Compat applies to webgpu only' }
  $Results = [IO.Path]::GetFullPath($Results)
  $expectPath = if ($ExpectFile) { $ExpectFile } else { Join-Path $PSScriptRoot 'web-expect.txt' }
  $expectPath = [IO.Path]::GetFullPath($expectPath)
  $expectDir = $ExpectDir
  if (-not $expectDir) {
    $extSrc = if ($env:RK3588GPU_EXT_SRC) { $env:RK3588GPU_EXT_SRC } else { Join-Path $PSScriptRoot '..\..\..\ext-src' }
    $expectDir = Join-Path $extSrc 'chromium-webgl-webgpu-expectations'
  }
  $expectDir = [IO.Path]::GetFullPath($expectDir)
  $previousPath = ''
  $referencePath = ''
  if ($Previous) {
    if (-not (Test-Path -LiteralPath $Previous)) { throw "previous results file not found: $Previous" }
    $previousPath = [IO.Path]::GetFullPath($Previous)
  }
  if ($Reference) {
    if (-not (Test-Path -LiteralPath $Reference)) { throw "reference results file not found: $Reference" }
    $referencePath = [IO.Path]::GetFullPath($Reference)
  }

  $rows = Read-WebResults $Results
  if ($rows.Count -eq 0) { throw "no result rows in $Results" }
  if ($Suite -eq 'webgpu') { Assert-WebGpuResults $rows $Results }
  $expect = Read-ProjectExpect $expectPath
  $tagList = @(Expand-Tags $Tags)
  $tagSet = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($t in $tagList) { [void]$tagSet.Add($t) }

  # 结果里出现的版本，按出现的次序；每个版本读一份浏览器期望文件。
  $versions = [Collections.Generic.List[string]]::new()
  foreach ($k in $rows.Keys) {
    $v = $rows[$k].Version
    if (-not $versions.Contains($v)) { $versions.Add($v) }
  }
  $browserSets = @{}
  $browserFiles = [ordered]@{}
  foreach ($v in $versions) {
    $file = Get-BrowserExpectFile $Suite $v -Compat:$Compat
    $full = Resolve-BrowserExpectPath $expectDir $Suite $file
    $browserSets[$v] = Read-BrowserExpect $full
    $browserFiles[$v] = $full
  }

  # 上一次的结果只用来判回退，留下通过的用例键即可。
  $previousPass = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  if ($previousPath) {
    $prevRows = Read-WebResults $previousPath
    if ($Suite -eq 'webgpu') { Assert-WebGpuResults $prevRows $previousPath }
    foreach ($k in $prevRows.Keys) {
      if ($prevRows[$k].Status -ceq 'pass') { [void]$previousPass.Add($k) }
    }
  }
  $referenceRows = $null
  if ($referencePath) {
    $referenceRows = Read-WebResults $referencePath
    if ($Suite -eq 'webgpu') { Assert-WebGpuResults $referenceRows $referencePath }
  }

  $total = 0
  $passCount = 0
  $skipCount = 0
  $warnCount = 0
  $failCount = 0
  $regress = [Collections.Generic.List[string]]::new()
  $driver = [Collections.Generic.List[string]]::new()
  $both = [Collections.Generic.List[string]]::new()
  $browserKnown = [Collections.Generic.List[string]]::new()
  $known = [Collections.Generic.List[string]]::new()
  $stale = [Collections.Generic.List[string]]::new()

  foreach ($k in $rows.Keys) {
    $row = $rows[$k]
    $status = $row.Status
    $url = $row.Url
    $total++
    if ($status -ceq 'pass') {
      $passCount++
      # 本项目清单写了这一条会失败或跳过，本次却通过了：清单过期，列出来供人工删。
      $name = Get-WebCaseName $Suite $url
      $e = Find-ProjectExpect $name $expect
      if ($e) { $stale.Add(("{0} pass expect={1}" -f $url, $e.Expected)) }
      continue
    }
    if ($status -ceq 'skip') { $skipCount++; continue }
    if ($status -ceq 'warn') { $warnCount++; continue }
    $failCount++

    $name = Get-WebCaseName $Suite $url
    $e = Find-ProjectExpect $name $expect
    if ($e) {
      $known.Add(("{0} {1} expect={2}" -f $url, $status, $e.Expected))
      continue
    }
    if ($previousPass.Contains($k)) {
      $regress.Add(("{0} {1}" -f $url, $status))
      continue
    }
    $hit = Find-BrowserKnownEntry $name $browserSets[$row.Version] $tagSet
    if ($hit) {
      $crbug = if ($hit.Crbug) { $hit.Crbug } else { '(no-crbug)' }
      $browserKnown.Add(("{0} {1} {2} {3}" -f $url, $status, $crbug, (@($hit.Result) -join ',')))
      continue
    }
    $refText = 'none'
    $refRow = $null
    if ($null -ne $referenceRows -and $referenceRows.Contains($k)) {
      $refRow = $referenceRows[$k]
      $refText = $refRow.Status
    }
    if ($null -ne $refRow -and $script:FailStatus -contains $refText) {
      # 参照 WARP 也失败不等于同因：状态与失败原文（msgs）都一致，才是同一条失败，归 both。
      # 状态或原文不同说明是另一处问题，归 driver 并计入退出码；本次原文为空时不比，也不放过。
      $curText = Get-WebFailText $row.Msgs
      $refFailText = Get-WebFailText $refRow.Msgs
      if ($refText -ceq $status -and $curText -and $refFailText -and $curText -ceq $refFailText) {
        $both.Add(("{0} {1} ref={2}" -f $url, $status, $refText))
        continue
      }
      $driver.Add(("{0} {1} ref={2} different-failure" -f $url, $status, $refText))
      continue
    }
    $driver.Add(("{0} {1} ref={2}" -f $url, $status, $refText))
  }

  $report = [Collections.Generic.List[string]]::new()
  $report.Add(("compare: suite={0} results={1}" -f $Suite, $Results))
  $report.Add(("compare: expect={0}" -f $expectPath))
  if ($previousPath) { $report.Add(("compare: previous={0}" -f $previousPath)) }
  if ($referencePath) { $report.Add(("compare: reference={0}" -f $referencePath)) }
  foreach ($v in $versions) {
    $report.Add(("compare: browser={0} version={1} tags={2}" -f $browserFiles[$v], $v, (@($tagList) -join ' ')))
    $report.Add(("baseline: version={0} project-expect={1} browser-expect={2} (rows without a result word: {3})" -f `
          $v, $expect.Count, $browserSets[$v].Count, $browserSets[$v].Skipped))
  }
  $report.Add(("results: total={0} pass={1} skip={2} warn={3} fail={4}" -f `
        $total, $passCount, $skipCount, $warnCount, $failCount))
  $report.Add(("regress: {0}" -f $regress.Count))
  foreach ($r in $regress) { $report.Add("  $r") }
  $report.Add(("driver: {0}" -f $driver.Count))
  foreach ($d in $driver) { $report.Add("  $d") }
  $report.Add(("both: {0}" -f $both.Count))
  foreach ($b in $both) { $report.Add("  $b") }
  $report.Add(("browser-known: {0}" -f $browserKnown.Count))
  foreach ($b in $browserKnown) { $report.Add("  $b") }
  $report.Add(("known: {0}" -f $known.Count))
  foreach ($k in $known) { $report.Add("  $k") }
  $report.Add(("stale: {0}" -f $stale.Count))
  foreach ($s in $stale) { $report.Add("  $s") }
  $report.Add(("COMPARE-WEB-CTS: {0} regress={1} driver={2} both={3} browser_known={4} known={5} stale={6} pass={7} skip={8}" -f `
        $Suite, $regress.Count, $driver.Count, $both.Count, $browserKnown.Count, $known.Count, $stale.Count,
        $passCount, $skipCount))

  $text = ($report -join "`r`n") + "`r`n"
  [Console]::Write($text)
  [Console]::Out.Flush()
  if ($OutFile) {
    $dir = Split-Path -Path $OutFile -Parent
    if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force $dir | Out-Null }
    [IO.File]::WriteAllText($OutFile, $text, $utf8)
  }
  if ($regress.Count -gt 0 -or $driver.Count -gt 0) { return 2 }
  return 0
}

# 被单测点源时只加载函数，不运行比对。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    exit (Invoke-CompareWeb)
  } catch {
    [Console]::WriteLine(("COMPARE-WEB-CTS: FAIL ({0})" -f (Get-CompareErrorText $_)))
    exit 1
  }
}
