# compare-baseline.ps1：把 results.csv 与 Mesa 在 RK3588 上的清单比对，列出本项目独有的失败。
# 三种口径，由 -Suite 选：
#   vk（缺省，run-deqp-vk.ps1 的结果）：读 panfrost-g610-fails.txt、-flakes.txt、-skips.txt、panvk-skips.txt，
#     只处理 dEQP-VK 条目；asan- 前缀的条目属于 ASAN 作业，本项目的运行不带 ASAN，跳过。
#     fails 的条目按右边的结果类别比（没写结果按 Fail），类别不同（清单 Fail、本次 Crash 等）记独特；
#     flakes 只放过 Fail，Crash、Timeout、DeviceLost 等硬错记独特。
#     dEQP-VK.video.* 单列：结果类别是 ResourceError、日志原文是“打不开片源”的记 video-no-clip，
#     不计入退出码；其余 video 失败照常归独特。日志取自 -LogDir（缺省 results.csv 同级的 logs）。
#   opencl（run-opencl-cts.ps1 的结果）：读前 3 份清单，只留名字（@ 之前的部分）在快速清单第一列里的行；
#     piglit 的 CL 用例（api@…、program@execute@…）不是 CTS，跳过。
#   gl（run-glcts.ps1 的结果）：读 -MesaCi 下全部 zink-*-fails.txt，只处理 KHR-GL 条目；另读本项目的已知失败
#     清单 gl-expect.txt 与上一轮的结果（-Previous）。硬失败按 known、regress、zink-known、unique 归类。
#     zink-known 与 regress 一样计入退出码，除非同一条已在 gl-expect.txt 按相同结果类别登记；
#     zink 清单写 Fail、本次 Crash/Timeout/DeviceLost 的归 unique。
# 清单直接读 mesa 源码树里的原文。
# vk 的清单条目默认按精确名字匹配；只带 * 的按通配符，带正则元字符（\ [ ] ( ) { } | + ? ^ $）的按正则，两种都带时按正则。
# opencl 的名字带括号（例如 Images (clCopyImage 1D)），按正则解释会把括号当成一个分组、名字就匹配不上。
# 所以 opencl 的条目一律不进正则那一支：带 * 的先整条转义、再把 \* 换成 .*，其余按精确名字匹配。
# gl 的清单条目同 opencl：带 * 的按通配符，其余按精确名字匹配。zink 的清单按名字精确查。
# 退出码 0 = 没有本项目独有的失败（gl 口径另要求没有回退与未登记的 zink-known）；2 = 有；1 = 输入有错。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\cts\compare-baseline.ps1 -Results <results.csv> [-OutFile <报告>] [-LogDir <logs>]

  pwsh -NoProfile -File tools\cts\compare-baseline.ps1 -Results <results.csv> -Suite opencl `
    -Profile <快速清单.csv> -MesaCi <mesa 26.2 以后的 src\panfrost\ci>

  pwsh -NoProfile -File tools\cts\compare-baseline.ps1 -Results <results.csv> -Suite gl `
    [-Previous <上一轮的 results.csv>] [-ExpectFile <gl-expect.txt>] [-MesaCi <zink 的 ci 目录>]

.DESCRIPTION
  1. 读 Mesa 清单，按文件名区分 fails / flakes / skips / panvk-skips。-Suite opencl 时没有 panvk-skips。
     -Suite gl 时读目录下全部的 zink-*-fails.txt，条目不分结果。
  2. -Suite opencl 时先读快速清单，取第一列作组名白名单；清单里名字（@ 之前的部分）不在白名单的行丢掉。
  3. 逐行读 results.csv。Pass 且命中 fails 的记“基线里失败、本项目通过”；硬失败且不在任何清单里的记“本项目独有的失败”。
  4. 硬失败 = Fail、Crash、Timeout、ResourceError、InternalError、DeviceLost。NotSupported 与两种 Warning 单独计数，不算硬失败。
  5. -Suite gl 只处理 KHR-GL 开头的用例，硬失败按次序归类：本项目清单（known）、上一轮通过（regress）、
     Mesa 的 zink 清单（zink-known）、其余（unique）；本项目清单写了失败而本次通过的记 stale。
     known 要求本次结果类别与清单登记一致；zink-known 计入退出码。
  6. -Suite vk 把 dEQP-VK.video.* 单列，按 qpa 日志原文认出缺片源的失败，记 video-no-clip，不计入退出码。
  输出三段（vk、opencl）或五段（gl）：本项目独有的失败、基线里失败而本项目通过、汇总数。
#>
# 文档：TST-CONF-CTS、TST-CONF-GLCTS、CMP-CTS
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # run-deqp-vk.ps1、run-glcts.ps1 或 run-opencl-cts.ps1 写出的 results.csv
  [string]$Results,
  # 基线口径。vk = dEQP-VK（缺省，读 4 份清单）；opencl = OpenCL CTS（读 3 份，按 -Profile 过滤）；
  # gl = KHR-GL（读 zink 的失败清单、gl-expect.txt 与 -Previous）
  [ValidateSet('vk', 'opencl', 'gl')][string]$Suite = 'vk',
  # opencl 口径的快速清单 CSV，取第一列作组名白名单。mesa 的 opencl_conformance_tests_mesa.csv
  [string]$Profile,
  # Mesa 的 CI 目录。vk 缺省从仓库根的 mesa\src\mesa-26.0.8\src\panfrost\ci 找；
  # opencl 必须显式给（26.0.8 的 CI 没有 OpenCL CTS 的清单）；
  # gl 缺省用 mesa\src\mesa-26.0.8\src\gallium\drivers\zink\ci
  [string]$MesaCi,
  # gl 口径：上一轮的 results.csv。上一轮通过、本轮硬失败的用例记 regress。其他口径给了报错。
  [string]$Previous,
  # gl 口径：本项目的已知失败清单，缺省为脚本同目录的 gl-expect.txt。其他口径给了报错。
  [string]$ExpectFile,
  # vk 口径：run-deqp-vk.ps1 的 logs 目录（b*.qpa）。只用来判定 dEQP-VK.video.* 的失败原因：
  # 片源不存在的报错原文见 Read-VideoFailureMessages 的注释。缺省取 results.csv 同级的 logs 目录
  # （把整个 WorkDir 拷回来就有）；没有日志时不放过任何 video 失败。gl、opencl 口径给了报错。
  [string]$LogDir,
  # 把同样的报告写一份到这个文件（放 logs\board\ 下便于存档）
  [string]$OutFile
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)

$script:KnownStatus = @('Pass', 'Fail', 'QualityWarning', 'CompatibilityWarning', 'NotSupported',
  'ResourceError', 'InternalError', 'Crash', 'Timeout', 'Waiver', 'DeviceLost')
$script:HardFailure = @('Fail', 'Crash', 'Timeout', 'ResourceError', 'InternalError', 'DeviceLost')
$script:MetaChars = [char[]]'*?+[](){}|^$\'

# 读一个 Mesa 清单。fails 的行是“用例,结果”，其余三份只有用例名。
function Read-Baseline([string]$Path, [string]$Kind) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "baseline file not found: $Path" }
  $entries = [Collections.Generic.List[object]]::new()
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = $raw.TrimEnd("`r").Trim()
    if (-not $line -or $line.StartsWith('#')) { continue }
    # 4 份清单混有 OpenGL / piglit 的条目；本项目的运行只产生 dEQP-VK 结果。
    if (-not $line.StartsWith('dEQP-VK')) { continue }
    $pattern = $line
    $expected = ''
    if ($Kind -eq 'fails') {
      $i = $line.LastIndexOf(',')
      if ($i -gt 0) {
        $suffix = $line.Substring($i + 1).Trim()
        if ($script:KnownStatus -contains $suffix) {
          $pattern = $line.Substring(0, $i).Trim()
          $expected = $suffix
        }
      }
      if (-not $expected) { $expected = 'Fail' }   # 旧条目没写结果，按 Fail 处理
    }
    if (-not $pattern) { throw "baseline line ${n} has an empty case name: $Path" }
    $entries.Add([pscustomobject]@{ Kind = $Kind; Pattern = $pattern; Expected = $expected })
  }
  return ,$entries
}

# 读快速清单，取第一列作组名白名单。行格式与 run-opencl-cts.ps1 的 Read-OpenClProfile 相同：
# 缺省 "<名字>,<相对路径> <参数>"；只给某种设备的行多一个前置字段，例如
# "CL_DEVICE_TYPE_CPU, Images (Kernel CL_FILTER_LINEAR),images/kernel_read_write/test_image_streams CL_FILTER_LINEAR"。
function Read-OpenClProfileNames([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "profile file not found: $Path" }
  $names = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = $raw.Trim()
    if (-not $line -or $line.StartsWith('#')) { continue }
    $parts = $raw.Split(',')
    if ($parts.Count -ge 3) {
      [void]$names.Add($parts[1].Trim())
    } elseif ($parts.Count -eq 2) {
      [void]$names.Add($parts[0].Trim())
    } else {
      throw "profile line ${n}: expected 'name,relative path [args]', got $($parts.Count) field(s): $raw"
    }
  }
  if ($names.Count -eq 0) { throw "no group name in profile: $Path" }
  return ,$names
}

# 读一份 OpenCL 口径的清单。fails 的行是“用例,结果”，其余两份只有用例名，解析方式与 Read-Baseline 相同。
# 只留名字（@ 之前的部分）在快速清单第一列里的行；同一份清单里 piglit 的 CL 用例不是 CTS，跳过并计数。
function Read-OpenClBaseline([string]$Path, [string]$Kind, $Names) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "baseline file not found: $Path" }
  $entries = [Collections.Generic.List[object]]::new()
  $piglit = 0
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = $raw.TrimEnd("`r").Trim()
    if (-not $line -or $line.StartsWith('#')) { continue }
    $pattern = $line
    $expected = ''
    if ($Kind -eq 'fails') {
      $i = $line.LastIndexOf(',')
      if ($i -gt 0) {
        $suffix = $line.Substring($i + 1).Trim()
        if ($script:KnownStatus -contains $suffix) {
          $pattern = $line.Substring(0, $i).Trim()
          $expected = $suffix
        }
      }
      if (-not $expected) { $expected = 'Fail' }   # 旧条目没写结果，按 Fail 处理
    }
    # piglit 的 CL 用例以测试程序名开头：api@clgetcommandqueueinfo、program@execute@global-offset。
    # 这两段不是快速清单的组名，光靠白名单也能滤掉；这里单独判一次，好在报告里写出跳过了几行。
    if ($pattern.StartsWith('api@') -or $pattern.StartsWith('program@execute@')) { $piglit++; continue }
    $at = $pattern.IndexOf('@')
    $group = if ($at -lt 0) { $pattern } else { $pattern.Substring(0, $at) }
    # 组名要出现在快速清单的第一列里。组名带 * 的条目（例如 Images (clCopyImage 1D)*）按通配符比组名：
    # 白名单只认逐字相等的话这种写法一律被滤掉，它的子测试就落进“本项目独有的失败”。
    $listed = if ($group.Contains('*')) {
      @($Names | Where-Object { Test-NamePattern $group $_ -Glob }).Count -gt 0
    } else {
      $Names.Contains($group)
    }
    if (-not $listed) { continue }
    $entries.Add([pscustomobject]@{ Kind = $Kind; Pattern = $pattern; Expected = $expected })
  }
  return [pscustomobject]@{ Entries = $entries; Piglit = $piglit }
}

function Test-IsPattern([string]$Pattern) {
  return ($Pattern.IndexOfAny($script:MetaChars) -ge 0)
}

# 中文错误消息经 ssh 传回会乱码，换成 '?'。整条换成异常类型会把文件路径一起丢掉，日志就不能单独判读了；
# ASCII 正文要留着。中文系统镜像上的报错、路径里有中文都会走到这里。
function ConvertTo-AsciiText([string]$Text) {
  if ($null -eq $Text) { return '' }
  return ($Text -replace '[^\x20-\x7E]', '?')
}

function Get-CompareErrorText($Err) {
  return (ConvertTo-AsciiText $Err.Exception.Message)
}

# 精确名字直接比；含 * 的按通配符；含正则元字符的按正则。匹配区分大小写。
# -Glob：整条始终按通配符处理，不进正则那一支。OpenCL 的名字带括号，只要同时带 * 就把括号当分组，
# 名字匹配不上（Images (clCopyImage 1D)@1D* 匹配不了 Images (clCopyImage 1D)@1D），所以 opencl 用这一支。
function Test-NamePattern([string]$Pattern, [string]$Name, [switch]$Glob) {
  if (-not $Glob -and -not (Test-IsPattern $Pattern)) { return ($Pattern -ceq $Name) }
  $hasRegex = (-not $Glob) -and ($Pattern -match '[\\\[\](){}|+?^$]')
  if ($hasRegex) {
    $rx = $Pattern
  } else {
    # 只有 * 的写法（Mesa 的 piglit 清单里有，例如 "... *gradarb 1d"）按通配符处理。
    $rx = [regex]::Escape($Pattern) -replace '\\\*', '.*'
  }
  if (-not $rx.StartsWith('^')) { $rx = '^' + $rx }
  if (-not $rx.EndsWith('$')) { $rx += '$' }
  return [regex]::IsMatch($Name, $rx)
}

# 返回命中的条目；先查精确表，再按文件里的顺序试通配/正则条目。
function Find-BaselineEntry([string]$Name, $Set) {
  if ($Set.Exact.ContainsKey($Name)) { return $Set.Exact[$Name] }
  foreach ($e in $Set.Patterns) {
    if (Test-NamePattern $e.Pattern $Name -Glob:$Set.Glob) { return $e }
  }
  return $null
}

# dEQP-VK.video.* 的片源缺失：CTS 把打不开的文件记成 ResourceError，结果里的说明就是下面两条原文之一。
# 解码用例在 vktBufferedReader.hpp 的 BufferedReader 构造函数里抛 ResourceError("failed to open input")；
# 编码用例在 vktVideoTestUtils.cpp 的 loadVideoData 里调 tcuResource.cpp 的 FileResource，
# 抛 ResourceError("Failed to open file")。比对只认完整匹配这两条（可带冒号后的细节），
# 其他 ResourceError（程序、内存、视频会话一类）不算缺片源。
function Test-VideoMissingClip([string]$Message) {
  if (-not $Message) { return $false }
  $text = $Message.Trim()
  return ($text -ceq 'failed to open input' -or $text -ceq 'Failed to open file' -or
    $text.StartsWith('failed to open input:', [StringComparison]::Ordinal) -or
    $text.StartsWith('Failed to open file:', [StringComparison]::Ordinal))
}

# 从 run-deqp-vk.ps1 的 logs 目录取 dEQP-VK.video.* 每条失败的结果说明（qpa 的 <Result> 正文）。
# 先用同名的 b*.out 找哪些批次出现过 video 用例，只扫这些批次的 b*.qpa；一个 .out 都没提到时
# 才扫全部（.out 每批只有几十行，qpa 每批几十 MB）。没有目录、没有 qpa 时返回空表，
# 调用方据此不放过任何 video 失败。返回 Map=用例名 -> 说明、Qpa=实际扫的文件数、Mode=prefilter/all。
function Read-VideoFailureMessages([string]$Dir) {
  $map = [Collections.Generic.Dictionary[string, string]]::new([StringComparer]::Ordinal)
  if (-not $Dir -or -not (Test-Path -LiteralPath $Dir)) {
    return [pscustomobject]@{ Map = $map; Qpa = 0; Mode = 'none' }
  }
  $qpaFiles = @(Get-ChildItem -LiteralPath $Dir -Filter 'b*.qpa' -File | Sort-Object -Property Name)
  if ($qpaFiles.Count -eq 0) { $qpaFiles = @(Get-ChildItem -LiteralPath $Dir -Filter '*.qpa' -File | Sort-Object -Property Name) }
  if ($qpaFiles.Count -eq 0) {
    return [pscustomobject]@{ Map = $map; Qpa = 0; Mode = 'none' }
  }
  $videoBatches = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  $outFiles = @(Get-ChildItem -LiteralPath $Dir -Filter 'b*.out' -File)
  foreach ($f in $outFiles) {
    foreach ($line in [IO.File]::ReadLines($f.FullName, $utf8)) {
      if ($line.StartsWith("Test case 'dEQP-VK.video.", [StringComparison]::Ordinal)) {
        [void]$videoBatches.Add([IO.Path]::GetFileNameWithoutExtension($f.Name))
        break
      }
    }
  }
  # .out 里有 video 批次时只扫这些；否则（.out 缺失或都没提到）扫全部，靠结果说明兜底。
  $only = @()
  if ($videoBatches.Count -gt 0) {
    $only = @($qpaFiles | Where-Object { $videoBatches.Contains([IO.Path]::GetFileNameWithoutExtension($_.Name)) })
  }
  $mode = if ($only.Count -gt 0) { 'prefilter' } else { 'all' }
  $targets = @(if ($only.Count -gt 0) { $only } else { $qpaFiles })
  foreach ($f in $targets) {
    $case = ''
    $sb = [Text.StringBuilder]::new()
    foreach ($raw in [IO.File]::ReadLines($f.FullName, $utf8)) {
      $line = $raw.TrimEnd("`r")
      if ($line -match '^#beginTestCaseResult\s+(.+)$') {
        $case = $Matches[1].Trim()
        [void]$sb.Clear()
        continue
      }
      if ($line -match '^#(?:end|terminate)TestCaseResult') {
        if ($case.StartsWith('dEQP-VK.video.', [StringComparison]::Ordinal)) {
          $m = [regex]::Match($sb.ToString(), '<Result\s+StatusCode="[^"]+"[^>]*>(.*?)</Result>', [Text.RegularExpressions.RegexOptions]::Singleline)
          if ($m.Success) { $map[$case] = $m.Groups[1].Value }
        }
        $case = ''
        [void]$sb.Clear()
        continue
      }
      if ($case -and $case.StartsWith('dEQP-VK.video.', [StringComparison]::Ordinal)) { [void]$sb.AppendLine($line) }
    }
  }
  return [pscustomobject]@{ Map = $map; Qpa = $targets.Count; Mode = $mode }
}

function Invoke-Compare {
  if (-not $Results) { throw '-Results is required' }
  if (-not (Test-Path -LiteralPath $Results)) { throw "results file not found: $Results" }
  # 这两个参数只有 gl 口径用到；在 vk、opencl 上给了就是写错了命令行，停下比默默忽略好。
  if ($Previous) { throw '-Previous is only valid for -Suite gl' }
  if ($ExpectFile) { throw '-ExpectFile is only valid for -Suite gl' }
  if ($LogDir -and $Suite -ne 'vk') { throw '-LogDir is only valid for -Suite vk' }
  $isOpenCl = ($Suite -eq 'opencl')
  # video 失败原因只在 vk 口径用；缺省找 results.csv 同级的 logs（run-deqp-vk.ps1 的 WorkDir 布局）。
  $videoLogDir = $null
  if ($Suite -eq 'vk') {
    $resultsDir = Split-Path -Path ([IO.Path]::GetFullPath($Results)) -Parent
    $videoLogDir = if ($LogDir) { [IO.Path]::GetFullPath($LogDir) } else { Join-Path $resultsDir 'logs' }
  }
  # OpenCL 口径不给缺省：仓库里的 26.0.8 CI 没有 OpenCL CTS 的清单，猜一份会把 0 条基线当成全部通过。
  if ($isOpenCl -and -not $Profile) {
    throw '-Profile is required for -Suite opencl: the quick profile csv (opencl_conformance_tests_mesa.csv) lists the group names to keep'
  }
  if ($isOpenCl -and -not $MesaCi) {
    throw ('-MesaCi is required for -Suite opencl: give the panfrost ci directory of mesa 26.2 or newer ' +
      '(for example tools-dl\mesa-26.3.0-rc2\src\mesa-26.3.0-rc2\src\panfrost\ci)')
  }
  if (-not $MesaCi) {
    $repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
    $MesaCi = Join-Path $repo 'mesa\src\mesa-26.0.8\src\panfrost\ci'
  }
  $MesaCi = [IO.Path]::GetFullPath($MesaCi)
  $fileMap = if ($isOpenCl) {
    [ordered]@{
      fails  = 'panfrost-g610-fails.txt'
      flakes = 'panfrost-g610-flakes.txt'
      skips  = 'panfrost-g610-skips.txt'
    }
  } else {
    [ordered]@{
      fails   = 'panfrost-g610-fails.txt'
      flakes  = 'panfrost-g610-flakes.txt'
      skips   = 'panfrost-g610-skips.txt'
      panvk   = 'panvk-skips.txt'
    }
  }
  $profileNames = $null
  if ($isOpenCl) { $profileNames = Read-OpenClProfileNames $Profile }
  $sets = @{}
  $piglitRows = 0
  foreach ($kind in $fileMap.Keys) {
    $path = Join-Path $MesaCi $fileMap[$kind]
    if ($isOpenCl) {
      $read = Read-OpenClBaseline $path $kind $profileNames
      $entries = $read.Entries
      $piglitRows += $read.Piglit
    } else {
      $entries = Read-Baseline $path $kind
    }
    $exact = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
    $patterns = [Collections.Generic.List[object]]::new()
    foreach ($e in $entries) {
      # OpenCL 的名字带括号，按 vk 的规则会被当成正则，所以只认带 * 的写法（带 * 的也按通配符，见 Test-NamePattern 的 -Glob）。
      $isPattern = if ($isOpenCl) { $e.Pattern.Contains('*') } else { Test-IsPattern $e.Pattern }
      if ($isPattern) { $patterns.Add($e) } else { $exact[$e.Pattern] = $e }
    }
    $sets[$kind] = [pscustomobject]@{ Exact = $exact; Patterns = $patterns; Count = $entries.Count; Glob = $isOpenCl }
  }

  $report = [Collections.Generic.List[string]]::new()
  $report.Add(("compare: results={0}" -f $Results))
  if ($isOpenCl) { $report.Add(("compare: profile={0}" -f ([IO.Path]::GetFullPath($Profile)))) }
  $report.Add(("compare: mesa-ci={0}" -f $MesaCi))
  if ($isOpenCl) {
    $report.Add(("baseline: fails={0} flakes={1} skips={2} (OpenCL CTS entries of the quick profile; piglit rows skipped: {3})" -f `
          $sets['fails'].Count, $sets['flakes'].Count, $sets['skips'].Count, $piglitRows))
  } else {
    $report.Add(("baseline: fails={0} flakes={1} skips={2} panvk-skips={3} (dEQP-VK entries)" -f `
          $sets['fails'].Count, $sets['flakes'].Count, $sets['skips'].Count, $sets['panvk'].Count))
  }
  $kinds = @($fileMap.Keys)

  $total = [long]0
  $statusCounts = @{}
  $unique = [Collections.Generic.List[string]]::new()
  $improved = [Collections.Generic.List[string]]::new()
  $knownFails = [long]0
  $knownFlakes = [long]0
  $skipped = [long]0
  $notSupported = [long]0
  $warnings = [long]0
  $videoFailures = [Collections.Generic.List[object]]::new()
  $videoNoClip = [Collections.Generic.List[string]]::new()
  $lineNo = 0
  foreach ($raw in [IO.File]::ReadLines($Results, $utf8)) {
    $lineNo++
    $line = $raw.TrimEnd("`r")
    if (-not $line) { continue }
    if ($lineNo -eq 1 -and $line.StartsWith('case,')) { continue }
    $parts = $line.Split(',')
    if ($parts.Count -ne 3) {
      throw "results.csv line ${lineNo}: expected 3 fields (case,result,seconds), got $($parts.Count): $line"
    }
    $name = $parts[0]
    $status = $parts[1]
    if (-not $script:KnownStatus -contains $status) {
      throw "results.csv line ${lineNo}: unknown result '$status' for $name"
    }
    $total++
    if ($statusCounts.ContainsKey($status)) { $statusCounts[$status] = [long]$statusCounts[$status] + 1 } else { $statusCounts[$status] = [long]1 }

    if ($status -eq 'Pass') {
      # 基线里明确失败的用例，这里通过了：记下来，供人工看是否基线过期。
      if (Find-BaselineEntry $name $sets['fails']) { $improved.Add($name) }
      continue
    }
    if ($status -eq 'NotSupported') { $notSupported++; continue }
    if ($status -eq 'QualityWarning' -or $status -eq 'CompatibilityWarning') { $warnings++; continue }
    if ($script:HardFailure -notcontains $status) { continue }   # Waiver 等，不算失败
    # video 组单列：不按 Mesa 的 fails/flakes/skips 放行，只在下面用日志原文认出“片源文件不存在”。
    if ($Suite -eq 'vk' -and $name.StartsWith('dEQP-VK.video.', [StringComparison]::Ordinal)) {
      $videoFailures.Add([pscustomobject]@{ Name = $name; Status = $status })
      continue
    }
    $found = $null
    $foundKind = ''
    foreach ($kind in $kinds) {
      $found = Find-BaselineEntry $name $sets[$kind]
      if ($found) { $foundKind = $kind; break }
    }
    if (-not $found) {
      $unique.Add(("{0},{1}" -f $name, $status))
      continue
    }
    # 命中清单只说明 Mesa 见过这一条，不等于本次的失败类别相同。fails 的条目按右边的结果比较
    # （没写结果的按 Fail），类别不同（清单 Fail、本次 Crash/DeviceLost/Timeout 等）记本项目独有；
    # flakes 只放过 Pass/Fail 之间的翻转，Crash、DeviceLost、Timeout 等硬错不算不稳定。
    switch ($foundKind) {
      'fails' {
        $expected = if ($found.Expected) { $found.Expected } else { 'Fail' }
        if ($status -ceq $expected) {
          $knownFails++
        } else {
          $unique.Add(("{0},{1},baseline={2}" -f $name, $status, $expected))
        }
      }
      'flakes' {
        if ($status -ceq 'Fail') {
          $knownFlakes++
        } else {
          $unique.Add(("{0},{1},baseline=flake" -f $name, $status))
        }
      }
      'skips' { $skipped++ }
      'panvk' { $skipped++ }
    }
  }
  if ($total -eq 0) { throw "no result rows in $Results" }

  # video 组：只有结果类别是 ResourceError、且日志说明是 CTS 的“打不开文件”原文时才记 video-no-clip，
  # 这一类不计入退出码；其余 video 硬失败照常进 unique。没有 qpa 或找不到说明时不放过。
  $videoLog = [pscustomobject]@{ Map = @{}; Qpa = 0; Mode = 'none' }
  if ($videoFailures.Count -gt 0) { $videoLog = Read-VideoFailureMessages $videoLogDir }
  foreach ($vf in $videoFailures) {
    $msg = if ($videoLog.Map.ContainsKey($vf.Name)) { ([string]$videoLog.Map[$vf.Name]).Trim() } else { '' }
    $oneLine = $msg -replace "`r", ' ' -replace "`n", ' '
    if ($vf.Status -ceq 'ResourceError' -and (Test-VideoMissingClip $oneLine)) {
      $videoNoClip.Add(("{0},{1},reason={2}" -f $vf.Name, $vf.Status, $oneLine))
    } else {
      $reason = if ($oneLine) { ",reason=$oneLine" } else { '' }
      $unique.Add(("{0},{1}{2}" -f $vf.Name, $vf.Status, $reason))
    }
  }

  $passCount = if ($statusCounts.ContainsKey('Pass')) { [long]$statusCounts['Pass'] } else { [long]0 }
  $hardCount = [long]0
  foreach ($s in $script:HardFailure) {
    if ($statusCounts.ContainsKey($s)) { $hardCount += [long]$statusCounts[$s] }
  }

  $report.Add(("unique failures: {0}" -f $unique.Count))
  foreach ($u in $unique) { $report.Add("  $u") }
  $report.Add(("baseline failures that pass here: {0}" -f $improved.Count))
  foreach ($i in $improved) { $report.Add("  $i") }
  if ($videoFailures.Count -gt 0) {
    $logText = if ($videoLog.Mode -eq 'none') { 'none (no b*.qpa under the log dir, so no video failure is passed)' } else { "$videoLogDir ($($videoLog.Mode), qpa=$($videoLog.Qpa))" }
    $report.Add(("video: failures={0} no_clip={1} logs={2}" -f $videoFailures.Count, $videoNoClip.Count, $logText))
    foreach ($v in $videoNoClip) { $report.Add("  $v") }
  }
  $report.Add('summary:')
  $report.Add(("  total={0}" -f $total))
  $report.Add(("  pass={0}" -f $passCount))
  $report.Add(("  hard_failures={0}" -f $hardCount))
  $report.Add(("  fail={0}" -f $(if ($statusCounts.ContainsKey('Fail')) { $statusCounts['Fail'] } else { 0 })))
  $report.Add(("  crash={0}" -f $(if ($statusCounts.ContainsKey('Crash')) { $statusCounts['Crash'] } else { 0 })))
  $report.Add(("  timeout={0}" -f $(if ($statusCounts.ContainsKey('Timeout')) { $statusCounts['Timeout'] } else { 0 })))
  $report.Add(("  known_baseline_failure={0}" -f $knownFails))
  $report.Add(("  known_flake={0}" -f $knownFlakes))
  $report.Add(("  skipped_by_mesa={0}" -f $skipped))
  $report.Add(("  not_supported={0}" -f $notSupported))
  $report.Add(("  warnings={0}" -f $warnings))
  $report.Add(("  unique_failures={0}" -f $unique.Count))
  $report.Add(("  baseline_fails_passed={0}" -f $improved.Count))
  if ($Suite -eq 'vk') {
    $report.Add(("  video_failures={0}" -f $videoFailures.Count))
    $report.Add(("  video_no_clip={0}" -f $videoNoClip.Count))
  }

  $code = 0
  if ($unique.Count -gt 0) {
    $report.Add(("COMPARE-BASELINE: FAIL ({0} unique failures)" -f $unique.Count))
    $code = 2
  } else {
    $report.Add('COMPARE-BASELINE: OK (no unique failures)')
  }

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

# 读本项目的 GL 已知失败清单。一行“用例或带 * 的通配,结果”，# 及其后是注释（模块号与原因）。
# 结果取 KnownStatus 里的值；清单记的是本项目的失败，本次通过的条目由调用者记进 stale。
# 匹配只用 * 通配，不进正则：GL 的用例名里没有正则写法，写出的 . 与 () 都按字面比。
function Read-GlExpect([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { throw "expect file not found: $Path" }
  $exact = [Collections.Generic.Dictionary[string, string]]::new([StringComparer]::Ordinal)
  $patterns = [Collections.Generic.List[object]]::new()
  $count = 0
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $hash = $raw.IndexOf('#')
    $line = if ($hash -ge 0) { $raw.Substring(0, $hash) } else { $raw }
    $line = $line.TrimEnd("`r").Trim()
    if (-not $line) { continue }
    $i = $line.LastIndexOf(',')
    if ($i -le 0) { throw "expect line ${n}: expected 'case,result': $raw" }
    $pattern = $line.Substring(0, $i).Trim()
    $expected = $line.Substring($i + 1).Trim()
    if (-not $pattern) { throw "expect line ${n} has an empty case name: $Path" }
    if ($script:KnownStatus -notcontains $expected) { throw "expect line ${n}: unknown result '$expected': $raw" }
    $count++
    if ($pattern.Contains('*')) {
      $patterns.Add([pscustomobject]@{ Pattern = $pattern; Expected = $expected })
    } else {
      $exact[$pattern] = $expected
    }
  }
  return [pscustomobject]@{ Exact = $exact; Patterns = $patterns; Count = $count }
}

# 精确名字先查，再按清单里的顺序试通配条目。返回这一条写的预期结果；清单里没有这一条时返回空串。
function Find-GlExpectEntry([string]$Name, $Set) {
  if ($Set.Exact.ContainsKey($Name)) { return [string]$Set.Exact[$Name] }
  foreach ($e in $Set.Patterns) {
    if (Test-NamePattern $e.Pattern $Name -Glob) { return [string]$e.Expected }
  }
  return ''
}

# 读 Mesa 的 zink 失败清单：-MesaCi 目录下全部 zink-*-fails.txt。一行“用例,结果”，没写结果的按 Fail 处理；
# # 开头的行是注释。这些文件里没有 * 条目，所以按名字精确查。
# 返回 用例名 -> 命中它的文件（File=文件名，Expected=该行写的结果类别），以及读到的条目数与文件数。
function Read-ZinkFails([string]$Dir) {
  $files = @(Get-ChildItem -LiteralPath $Dir -Filter 'zink-*-fails.txt' -File | Sort-Object -Property Name)
  if ($files.Count -eq 0) { throw "no zink-*-fails.txt under $Dir" }
  $map = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
  $count = [long]0
  foreach ($f in $files) {
    foreach ($raw in [IO.File]::ReadLines($f.FullName, $utf8)) {
      $line = $raw.TrimEnd("`r").Trim()
      if (-not $line -or $line.StartsWith('#')) { continue }
      $pattern = $line
      $expected = 'Fail'
      $i = $line.LastIndexOf(',')
      if ($i -gt 0) {
        $suffix = $line.Substring($i + 1).Trim()
        if ($script:KnownStatus -contains $suffix) {
          $pattern = $line.Substring(0, $i).Trim()
          $expected = $suffix
        }
      }
      if (-not $pattern) { continue }
      $count++
      if (-not $map.ContainsKey($pattern)) {
        $map[$pattern] = [Collections.Generic.List[object]]::new()
      }
      $hits = [Collections.Generic.List[object]]$map[$pattern]
      # 同一文件里同一条重复出现时只留一条。
      if (-not ($hits | Where-Object { $_.File -ceq $f.Name })) {
        $hits.Add([pscustomobject]@{ File = $f.Name; Expected = $expected })
      }
    }
  }
  return [pscustomobject]@{ Map = $map; Count = $count; Files = $files.Count }
}

# GL 口径。只处理 KHR-GL 开头的用例；每条硬失败按次序第一条命中即归类：
#   gl-expect.txt 里有这一条且结果类别一致                        -> known（本项目已知，属驱动以外或已登记的失败）
#   -Previous 里这一条是 Pass                                     -> regress（上一轮通过、本轮失败）
#   名字把 KHR-GL<数字>. 换成 KHR-GL46. 后在 zink-*-fails.txt 里   -> zink-known（Mesa 已登记，原因写命中的文件名；
#                                                                     类别不同则归 unique）
#   其余                                                          -> unique（本项目独有）
# zink-known 与 regress 一样计入退出码；要在退出码上放过一条，必须按相同结果类别登记进 gl-expect.txt。
# 另列 stale：本次 Pass 而 gl-expect.txt 写了失败，表示这一条可以从清单里删掉。
function Invoke-CompareGl {
  if (-not $Results) { throw '-Results is required' }
  if (-not (Test-Path -LiteralPath $Results)) { throw "results file not found: $Results" }
  if ($LogDir) { throw '-LogDir is only valid for -Suite vk' }
  $expectPath = if ($ExpectFile) { $ExpectFile } else { Join-Path $PSScriptRoot 'gl-expect.txt' }
  $expectPath = [IO.Path]::GetFullPath($expectPath)
  if ($Previous) {
    if (-not (Test-Path -LiteralPath $Previous)) { throw "previous results file not found: $Previous" }
    $Previous = [IO.Path]::GetFullPath($Previous)
  }
  # 缺省读仓库里 mesa 源码树的 zink 清单；本项目的运行就是 zink 经 PanVK，兼容包的 Dozen 设备不参与。
  if (-not $MesaCi) {
    $repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
    $MesaCi = Join-Path $repo 'mesa\src\mesa-26.0.8\src\gallium\drivers\zink\ci'
  }
  $MesaCi = [IO.Path]::GetFullPath($MesaCi)
  if (-not (Test-Path -LiteralPath $MesaCi)) { throw "mesa ci directory not found: $MesaCi" }

  $expect = Read-GlExpect $expectPath
  $zink = Read-ZinkFails $MesaCi

  # 上一轮的结果只用来判回退，留下 Pass 的用例名即可。
  $previousPass = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  if ($Previous) {
    $lineNo = 0
    foreach ($raw in [IO.File]::ReadLines($Previous, $utf8)) {
      $lineNo++
      $line = $raw.TrimEnd("`r")
      if (-not $line) { continue }
      if ($lineNo -eq 1 -and $line.StartsWith('case,')) { continue }
      $parts = $line.Split(',')
      if ($parts.Count -ne 3) {
        throw "previous results line ${lineNo}: expected 3 fields (case,result,seconds), got $($parts.Count): $line"
      }
      if (-not $script:KnownStatus -contains $parts[1]) {
        throw "previous results line ${lineNo}: unknown result '$($parts[1])' for $($parts[0])"
      }
      if ($parts[1] -ceq 'Pass') { [void]$previousPass.Add($parts[0]) }
    }
  }

  $total = [long]0
  $other = [long]0
  $passCount = [long]0
  $notSupported = [long]0
  $unique = [Collections.Generic.List[string]]::new()
  $regress = [Collections.Generic.List[string]]::new()
  $zinkKnown = [Collections.Generic.List[string]]::new()
  $known = [Collections.Generic.List[string]]::new()
  $stale = [Collections.Generic.List[string]]::new()
  $lineNo = 0
  foreach ($raw in [IO.File]::ReadLines($Results, $utf8)) {
    $lineNo++
    $line = $raw.TrimEnd("`r")
    if (-not $line) { continue }
    if ($lineNo -eq 1 -and $line.StartsWith('case,')) { continue }
    $parts = $line.Split(',')
    if ($parts.Count -ne 3) {
      throw "results.csv line ${lineNo}: expected 3 fields (case,result,seconds), got $($parts.Count): $line"
    }
    $name = $parts[0]
    $status = $parts[1]
    if (-not $script:KnownStatus -contains $status) {
      throw "results.csv line ${lineNo}: unknown result '$status' for $name"
    }
    # 同一份 results.csv 里可能混有别的套件的结果（例如续跑前留下的 dEQP-VK 行），不算进 GL 的计数。
    if (-not $name.StartsWith('KHR-GL')) { $other++; continue }
    $total++

    if ($status -eq 'Pass') {
      $passCount++
      # 清单写了这一条会失败，本次通过了：清单过期，列出来供人工删。
      $expected = Find-GlExpectEntry $name $expect
      if ($expected -and $expected -cne 'Pass') { $stale.Add(("{0},Pass,expected={1}" -f $name, $expected)) }
      continue
    }
    if ($status -eq 'NotSupported') { $notSupported++; continue }
    if ($status -eq 'QualityWarning' -or $status -eq 'CompatibilityWarning') { continue }
    if ($script:HardFailure -notcontains $status) { continue }   # Waiver 等，不算失败

    # gl-expect.txt 登记了结果类别：只有本次类别与登记一致才算 known；不一致时继续往下判，
    # 不能拿“登记过”盖住更重的失败（例如登记 Fail、本次 Crash）。
    $expected = Find-GlExpectEntry $name $expect
    if ($expected -and $expected -ceq $status) {
      $known.Add(("{0},{1}" -f $name, $status))
      continue
    }
    if ($previousPass.Contains($name)) {
      $regress.Add(("{0},{1}" -f $name, $status))
      continue
    }
    # Mesa 把同一份测试的登记都写在 4.6 的名字下；不同 GL 版本的名字换成 4.6 再查。
    # zink 清单的每条写着结果类别（这些文件里都是 Fail）；本次类别不同（Crash/Timeout/DeviceLost）
    # 说明失败比清单登记的更重，归 unique，不能算 zink-known。
    $gl46 = $name -replace '^KHR-GL\d+\.', 'KHR-GL46.'
    if ($zink.Map.ContainsKey($gl46)) {
      $hits = $zink.Map[$gl46]
      $matching = @($hits | Where-Object { $_.Expected -ceq $status })
      if ($matching.Count -gt 0) {
        $zinkKnown.Add(("{0},{1},{2}" -f $name, $status, (($matching | ForEach-Object { $_.File }) -join ';')))
        continue
      }
      $listed = @($hits | ForEach-Object { $_.Expected } | Sort-Object -Unique) -join ';'
      $unique.Add(("{0},{1},zink-expected={2}" -f $name, $status, $listed))
      continue
    }
    $unique.Add(("{0},{1}" -f $name, $status))
  }
  if ($total -eq 0) { throw "no KHR-GL result rows in $Results" }

  $report = [Collections.Generic.List[string]]::new()
  $report.Add(("compare: results={0}" -f $Results))
  $report.Add(("compare: expect={0}" -f $expectPath))
  if ($Previous) { $report.Add(("compare: previous={0}" -f $Previous)) }
  $report.Add(("compare: mesa-ci={0}" -f $MesaCi))
  $report.Add(("baseline: expect={0} zink-fails={1} files={2}" -f $expect.Count, $zink.Count, $zink.Files))
  $report.Add(("results: khr-gl={0} other={1}" -f $total, $other))
  $report.Add(("unique: {0}" -f $unique.Count))
  foreach ($u in $unique) { $report.Add("  $u") }
  $report.Add(("regress: {0}" -f $regress.Count))
  foreach ($r in $regress) { $report.Add("  $r") }
  $report.Add(("zink-known: {0}" -f $zinkKnown.Count))
  foreach ($z in $zinkKnown) { $report.Add("  $z") }
  $report.Add(("known: {0}" -f $known.Count))
  foreach ($k in $known) { $report.Add("  $k") }
  $report.Add(("stale: {0}" -f $stale.Count))
  foreach ($s in $stale) { $report.Add("  $s") }
  $report.Add(("COMPARE-BASELINE: gl unique={0} regress={1} zink_known={2} known={3} stale={4} pass={5} not_supported={6}" -f `
        $unique.Count, $regress.Count, $zinkKnown.Count, $known.Count, $stale.Count, $passCount, $notSupported))
  $report.Add('note: zink-known counts toward the exit code; register the case in gl-expect.txt with the same result to pass it')

  $code = 0
  if ($unique.Count -gt 0 -or $regress.Count -gt 0 -or $zinkKnown.Count -gt 0) {
    $report.Add(("COMPARE-BASELINE: FAIL ({0} unique failures, {1} regressions, {2} unregistered zink-known)" -f `
          $unique.Count, $regress.Count, $zinkKnown.Count))
    $code = 2
  } else {
    $report.Add('COMPARE-BASELINE: OK (no unique failures)')
  }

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

# 被 test\run-tests.ps1 点源时只加载函数，不退出。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    $code = if ($Suite -eq 'gl') { Invoke-CompareGl } else { Invoke-Compare }
    exit $code
  } catch {
    [Console]::WriteLine(("COMPARE-BASELINE: FAIL ({0})" -f (Get-CompareErrorText $_)))
    exit 1
  }
}
