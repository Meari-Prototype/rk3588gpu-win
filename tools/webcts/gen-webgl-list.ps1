# gen-webgl-list.ps1：按官方运行器的规则展开 WebGL 一致性测试的 00_test_list.txt 层级，按版本过滤后写出页面清单。
# 规则取自 sdk/tests/js/webgl-test-harness.js 的 getFileList：逐行读清单，以 -- 开头的词是选项
# （--min-version、--max-version 各带一个参数，--slow 不带参数），其余词用空格接起来成为路径；
# 以 .txt 结尾的行递归展开，其余是测试页。min-version 与 max-version 只在本层没有显式给出时
# 从上一层继承（缺省 1.0 与无限大）。清单里的路径以 sdk/tests/ 开头，次序与官方运行器取到的相同。
# 只读源码树，不打开网页、不联网；输出是一个 JSON 数组，末行写版本与页数。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\webcts\gen-webgl-list.ps1 -Root <WEBGL> -Version 1.0.4 -Out <文件>

.DESCRIPTION
  1. 从 <WEBGL>\sdk\tests\00_test_list.txt 开始递归展开，每层按行序深度优先。
  2. 测试页按 -Version 过滤：缺省的 min-version 为 1.0，显式给出时看该行自己或它所在的那一层。
  3. 写出 JSON 数组（UTF-8 无 BOM，一行一个路径，换行 LF），与运行器的 __list-<版本>.json 同格式。
  退出码 0 = 成功；1 = 输入有错（清单缺文件、选项认不出）。
#>
# 文档：TST-CONF-WEB
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # WebGL 一致性测试的源码根（含 sdk\tests\00_test_list.txt）
  [Parameter(Mandatory)][string]$Root,
  # 要生成的版本，形如 1.0.4 或 2.0.1；只影响过滤，不要求是真实存在的发行版
  [Parameter(Mandatory)][string]$Version,
  # 输出的清单文件；所在目录不存在时创建
  [Parameter(Mandatory)][string]$Out
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)

function Stop-List([string]$Msg) { [Console]::WriteLine("GEN-WEBGL-LIST: FAIL ($Msg)"); exit 1 }

# 版本的一段转成整数，照 JavaScript 的 parseInt：取开头的数字，取不到时返回 $null（对应 NaN，比较时不算大也不算小）。
function ConvertTo-VersionNum([string]$Part) {
  if ([string]::IsNullOrEmpty($Part)) { return 0 }
  $m = [regex]::Match($Part, '^[+-]?[0-9]+')
  if (-not $m.Success) { return $null }
  $n = 0L
  if ([long]::TryParse($m.Value, [ref]$n)) { return $n }
  return $null
}

# 版本比较，照 greaterThanOrEqualToVersion：先取空白之前的一段，再按点分段，逐段按整数比。
# 段数不等时短的一侧缺段按 0 参与比较；有段解析不成整数时该段视为相等，继续比下一段。
function Test-VersionAtLeast([string]$Have, [string]$Want) {
  $h = $Have.Split(' ')[0].Split('.')
  $w = $Want.Split(' ')[0].Split('.')
  for ($i = 0; $i -lt $w.Count; $i++) {
    $wn = ConvertTo-VersionNum $w[$i]
    $hn = if ($i -lt $h.Count) { ConvertTo-VersionNum $h[$i] } else { 0L }
    if ($null -eq $wn -or $null -eq $hn) { continue }
    if ($hn -gt $wn) { return $true }
    if ($hn -lt $wn) { return $false }
  }
  return $true
}

$script:Pages = [Collections.Generic.List[string]]::new()

# 展开一个清单：$Prefix 是它所在目录（以 / 结尾），$DefaultMin 与 $DefaultMax 是上一层传下来的缺省版本。
function Expand-TestList([string]$Prefix, [string]$ListPath, [string]$DefaultMin, [string]$DefaultMax) {
  $full = Join-Path $Root ($ListPath -replace '/', [IO.Path]::DirectorySeparatorChar)
  if (-not (Test-Path -LiteralPath $full -PathType Leaf)) { Stop-List "test list not found: $full" }
  foreach ($raw in [IO.File]::ReadAllLines($full)) {
    $line = $raw.Trim()
    # 官方运行器跳过长度不足 5 的行、注释行（#、;、// 开头）
    if ($line.Length -le 4) { continue }
    if ($line[0] -eq '#' -or $line[0] -eq ';' -or $line.StartsWith('//')) { continue }
    $min = ''
    $max = ''
    $names = [Collections.Generic.List[string]]::new()
    $tokens = $line -split '\s+'
    for ($i = 0; $i -lt $tokens.Count; $i++) {
      $tok = $tokens[$i]
      if (-not $tok.StartsWith('-')) { $names.Add($tok); continue }
      if (-not $tok.StartsWith('--')) { Stop-List "bad option in ${ListPath}: $tok" }
      $opt = $tok.Substring(2)
      switch -CaseSensitive ($opt) {
        'slow' { }
        'min-version' { if ($i + 1 -lt $tokens.Count) { $i++; $min = $tokens[$i] } }
        'max-version' { if ($i + 1 -lt $tokens.Count) { $i++; $max = $tokens[$i] } }
        default { Stop-List "bad unknown option in ${ListPath}: $tok" }
      }
    }
    $rel = $Prefix + ($names -join ' ')
    if ($rel.EndsWith('.txt')) {
      # 子层的缺省只在本行显式给出时改变
      $childMin = if ($min) { $min } else { $DefaultMin }
      $childMax = if ($max) { $max } else { $DefaultMax }
      $slash = $rel.LastIndexOf('/')
      $childPrefix = if ($slash -ge 0) { $rel.Substring(0, $slash + 1) } else { '' }
      Expand-TestList $childPrefix $rel $childMin $childMax
      continue
    }
    $useMin = if ($min) { $min } else { $DefaultMin }
    $useMax = if ($max) { $max } else { $DefaultMax }
    $keep = Test-VersionAtLeast $Version $useMin
    if ($keep -and $useMax) { $keep = Test-VersionAtLeast $useMax $Version }
    if ($keep) { $script:Pages.Add($rel) }
  }
}

if (-not (Test-Path -LiteralPath $Root -PathType Container)) { Stop-List "source root not found: $Root" }
$Root = [IO.Path]::GetFullPath($Root)
Expand-TestList 'sdk/tests/' 'sdk/tests/00_test_list.txt' '1.0' ''

$sb = [Text.StringBuilder]::new()
# 一个路径一行，逗号与换行放在两项之间，末项之后直接写方括号（与运行器的清单同字节）
[void]$sb.Append('[')
for ($i = 0; $i -lt $script:Pages.Count; $i++) {
  $p = $script:Pages[$i].Replace('\', '\\').Replace('"', '\"')
  if ($i -gt 0) { [void]$sb.Append(",`n") }
  [void]$sb.Append('"').Append($p).Append('"')
}
[void]$sb.Append("]`n")
$outFull = [IO.Path]::GetFullPath($Out)
$outDir = Split-Path -Parent $outFull
if ($outDir -and -not (Test-Path -LiteralPath $outDir)) { New-Item -ItemType Directory -Force $outDir | Out-Null }
[IO.File]::WriteAllText($outFull, $sb.ToString(), $utf8)

[Console]::WriteLine("GEN-WEBGL-LIST: version=$Version pages=$($script:Pages.Count)")
exit 0
