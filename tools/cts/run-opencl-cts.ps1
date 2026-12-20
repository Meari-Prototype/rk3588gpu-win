# run-opencl-cts.ps1：在开发板上按 mesa 的快速清单逐项运行 ARM64 版 OpenCL CTS，结果写 results.csv，
# 每一组的原始输出与 CTS 自己写的 JSON 结果各存一份。串行跑，一个进程只跑一组。
# 只用 PowerShell 7 自带的功能；不下载、不改 CTS 源码、不操作别的机器。
# 平台序号不写死：先用 clprobe -loader 列出各平台的 driver version，按里面的提交号选出被测的那个。
# 环境变量与输出格式取自 CTS 源码：
#   test_common/harness/testHarness.cpp:328（CL_PLATFORM_INDEX 选平台）
#   test_common/harness/testHarness.cpp:99（CL_CONFORMANCE_RESULTS_FILENAME 写 JSON 结果）
#   test_common/harness/testHarness.cpp:1004（开跑前打 "<名字>..."）
#   test_common/harness/testHarness.cpp:1087、:1093（结果行 "<名字> passed" / "<名字> FAILED"）
#   test_common/harness/testHarness.cpp:1079（"<名字> test not supported"）
#   test_common/harness/testHarness.cpp:195、:796-811（总结行 "PASSED|FAILED|SKIPPED ... tests."）
#   test_common/harness/errorHelpers.h（log_error 就是 printf，全部走 stdout，没有前缀）
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File C:\cts\run-opencl-cts.ps1 -CtsDir C:\cts\20261029-041929 `
    -Icd C:\cts\bin\RusticlOpenCL.dll -ExpectDriver 0e128d7e5b

.DESCRIPTION
  1. 设 OCL_ICD_FILENAMES 指向 -Icd，用 clprobe -loader 列出各平台的 driver version，
     选出 driver version 里含 -ExpectDriver 的那个平台，设 CL_PLATFORM_INDEX。
     匹配到多个平台时，driver version 完全相同就取第一个，并写一行说明看到几个、取了哪一个；
     同一个 DLL 既已向系统注册又被 -Icd 指定时，加载器会把同一份实现列成两个平台。
     driver version 不同的多个匹配仍然停下，把看到的平台序号、名称、driver version 打出来。
  2. 按 -Profile 的清单逐行运行，一组一个进程。跳过 CPU 专用行、OpenCL-GL Sharing、
     包内没有对应 exe 的行，并写出跳过原因。
     串行运行，所以 mesa 的 panfrost-g610-single-thread.txt 里那几个吃内存的组天然一个一个跑。
  3. 每组一个超时（-TimeoutSec，缺省 5000 秒，与 mesa 的作业同值）。超时杀掉整个进程树，记 Timeout。
  4. 每组的 stdout、stderr 与 CTS 自己写的 JSON 各存一份。
  5. 结果写 <OutDir>\results.csv，列与 Vulkan 的相同：case,result,seconds。
     case 是 "<组名>@<子测试>"，另有一行只有组名。
     缺省每次运行重写这个文件；给 -Append 时接在已有结果后面，并在本轮结果前写一行 "# run <时间>"。
  6. 给 -Resume 时接着跑同一个 -OutDir 里中途停下的那一轮：results.csv 里有组名一行的组算已完成，本轮跳过，
     其余组照常跑，结果接在已有结果后面（隐含 -Append）。先按 -Filter 选组，再去掉已完成的。
     日志与 JSON 的序号按该组在选出的组里的位置编，已完成的组也占号，所以不覆盖已完成组的日志。
     run-info.txt 追加一段，不重写；本轮 ICD 的 sha256 与 run-info.txt 里记的不同时停下。
     results.csv 不存在或没有结果行时等同全新运行。
  末行 RESULT groups=<n> pass=<n> fail=<n> notsupported=<n> crash=<n> timeout=<n> platform="<名字>" driver="<版本>"。
  给 -Resume 时 RESULT 统计整份 results.csv 里的组（以前跑完的加本轮的），前面另有一行 "resume: ..." 写跳过了几组。
  退出码 0 = 跑完（测试失败不算脚本失败）；1 = 脚本或输入出错（选不出平台、清单为空等）。
#>
# 文档：CMP-CTS
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # CTS 产物目录，含 basic\、images\ 等模块目录与 OpenCL.dll
  [string]$CtsDir,
  # 被测实现的 DLL 全路径，写进 OCL_ICD_FILENAMES
  [string]$Icd,
  # 期望在被测设备的 driver version 里出现的提交号（短提交，例如 0e128d7e5b）
  [string]$ExpectDriver,
  # 快速清单 CSV。缺省 <CtsDir>\opencl_conformance_tests_mesa.csv
  [string]$Profile,
  # 只跑组名匹配这条正则的行。缺省全跑
  [string]$Filter,
  # 单组超时秒数。0 = 不限制。超时后杀掉进程树，记 Timeout
  [ValidateRange(0, 86400)][int]$TimeoutSec = 5000,
  # 输出目录，放 results.csv、logs\、json\、skipped.txt、run-info.txt。缺省 <CtsDir>\run-<时间>
  [string]$OutDir,
  # 往已有的 results.csv 追加，不重写。缺省每次运行重写结果表：同名 case 分属两轮时看不出哪行是哪一轮
  [switch]$Append,
  # 接着跑 -OutDir 里中途停下的那一轮：results.csv 里已有组名一行的组跳过，其余组照常跑。隐含 -Append，必须给 -OutDir
  [switch]$Resume,
  # clprobe.exe 的路径。缺省在 CtsDir 与 CtsDir 的上级目录里找 clprobe.exe
  [string]$ClProbe
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$ProgressPreference = 'SilentlyContinue'
$utf8 = [Text.UTF8Encoding]::new($false)
$inv = [Globalization.CultureInfo]::InvariantCulture
# 结果取值，按严重程度排序，用来取一组里最差的那条。
$script:OpenClSeverity = @{ Pass = 0; NotSupported = 1; Fail = 2; Crash = 3; Timeout = 4 }

function Write-OpenClOut([string]$Text) {
  [Console]::WriteLine($Text)
  [Console]::Out.Flush()
}

# 中文错误消息经 ssh 传回会乱码，换成 '?'。整条换成异常类型会把路径一起丢掉，日志就不能单独判读了。
# CTS 的输出本身是英文；带中文的只有自己拼的错误消息与中文目录名，所以只对消息这样做。
function ConvertTo-OpenClText([string]$Text) {
  if ($null -eq $Text) { return '' }
  return ($Text -replace '[^\x20-\x7E]', '?')
}

function Get-OpenClErrorText($Err) {
  return (ConvertTo-OpenClText $Err.Exception.Message)
}

# 子进程不开控制台（CreateNoWindow），窄字符输出按系统 ANSI 代码页编码。
# 不指定时 .NET 按父进程控制台的代码页解码；经 ssh 或 UTF-8 控制台运行时两边对不上，中文就丢了。
# 系统代码页取自注册表（只读），读不到时退回 CurrentCulture 的代码页。
function Get-OpenClChildEncoding {
  $acp = 0
  try { $acp = [int](Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\Nls\CodePage' -Name ACP).ACP } catch {
  }
  if ($acp -le 0) { $acp = [Globalization.CultureInfo]::CurrentCulture.TextInfo.ANSICodePage }
  try { return [Text.Encoding]::GetEncoding($acp) } catch { return [Text.UTF8Encoding]::new($false) }
}
$script:OpenClChildEncoding = Get-OpenClChildEncoding

# 清单第二列给的是不带扩展名的路径（例如 basic/test_basic），CTS 的产物里是 <路径>.exe。
# 找不到 .exe 时再看同名的文件本身：清单里已经写了扩展名（例如 .cmd）时按原样用。返回空串表示包里没有。
function Resolve-OpenClExe([string]$CtsDir, [string]$RelPath) {
  $withExe = Join-Path $CtsDir ($RelPath + '.exe')
  if (Test-Path -LiteralPath $withExe -PathType Leaf) { return $withExe }
  $asIs = Join-Path $CtsDir $RelPath
  if (Test-Path -LiteralPath $asIs -PathType Leaf) { return $asIs }
  return ''
}

# 组名里可能有空格与括号（例如 "Images (clCopyImage 1D)"），直接拼进文件名不方便看，换成下划线。
function Get-OpenClSafeName([string]$Name) {
  return ($Name -replace '[^A-Za-z0-9._-]', '_')
}

# 读写清单。每行 "<名字>,<相对路径> <参数>"；以 CL_DEVICE_TYPE_* 开头的行多一个前置字段，
# 只给那种设备跑，例如 "CL_DEVICE_TYPE_CPU, Images (Kernel CL_FILTER_LINEAR),images/... CL_FILTER_LINEAR"。
# 相对路径从产物目录算起，第二列的行号与 CTS 源码树的 test_conformance\ 一致。
function Read-OpenClProfile([string]$Path) {
  $rows = [Collections.Generic.List[object]]::new()
  $n = 0
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $n++
    $line = $raw.Trim()
    if (-not $line -or $line.StartsWith('#')) { continue }
    $parts = $raw.Split(',')
    $deviceType = ''
    $name = ''
    $rest = ''
    if ($parts.Count -ge 3) {
      $deviceType = $parts[0].Trim()
      $name = $parts[1].Trim()
      $rest = (@($parts[2..($parts.Count - 1)]) -join ',').Trim()
    } elseif ($parts.Count -eq 2) {
      $name = $parts[0].Trim()
      $rest = $parts[1].Trim()
    } else {
      throw "profile line ${n}: expected 'name,relative path [args]', got $($parts.Count) field(s): $raw"
    }
    # 第二列是"相对路径 + 参数"，路径不含空格（模块目录名与 exe 名都不含），空格之后是参数。
    $sp = $rest.IndexOf(' ')
    $rel = if ($sp -lt 0) { $rest } else { $rest.Substring(0, $sp) }
    $argText = if ($sp -lt 0) { '' } else { $rest.Substring($sp + 1).Trim() }
    $argv = @()
    if ($argText) { $argv = @($argText -split '\s+' | Where-Object { $_ }) }
    $rows.Add([pscustomobject]@{
        Line = $n; Name = $name; DeviceType = $deviceType; RelPath = $rel.Trim(); Args = $argv
      })
  }
  return ,$rows
}

# 从 clprobe -loader 的输出里取每个平台的名称与 driver version。
# 输出分两节：平台一节每行 "platform[<序号>] name=<名字>"，设备一节每行 "device[<平台>.<设备>] name=<名字>"，
# 设备各项缩进，driver version 那一行就在设备下面。两节分开放，所以 driver version 要按设备一节里
# "   platform[<序号>]: <n> device(s)" 那一行归属，不能挂在"最后见到的平台头"上。
function Read-OpenClProbePlatforms([string]$Text) {
  $byIndex = [Collections.Generic.Dictionary[int, object]]::new()
  $cur = $null
  foreach ($line in ($Text -split "`r?`n")) {
    if ($line -match '^platform\[(\d+)\] name=(.*)$') {
      $p = [pscustomobject]@{ Index = [int]$Matches[1]; Name = $Matches[2].Trim(); Driver = '' }
      $byIndex[[int]$Matches[1]] = $p
      $cur = $null
      continue
    }
    if ($line -match '^\s+platform\[(\d+)\]:\s*\d+\s+device') {
      $cur = if ($byIndex.ContainsKey([int]$Matches[1])) { $byIndex[[int]$Matches[1]] } else { $null }
      continue
    }
    # 一个平台有多个设备时它们可能报不同的 driver version；只留第一个，选平台只需要一个判据。
    if ($cur -and -not $cur.Driver -and $line -match '^\s+driver version\s+(\S.*)$') {
      $cur.Driver = $Matches[1].Trim()
    }
  }
  $list = [Collections.Generic.List[object]]::new()
  foreach ($k in ($byIndex.Keys | Sort-Object)) { $list.Add($byIndex[$k]) }
  return ,$list
}

# 从平台表里选出被测的那个：driver version 里含 -ExpectDriver 的算匹配。
# 匹配到一个时直接用它。匹配到多个时，同一个 DLL 既已向系统注册、又被 -Icd 指定，加载器会把同一份
# 实现列成两个平台，两行的 driver version 一字不差；这时取第一个，并把看到几个写进 Note。
# driver version 不同则分不清是哪个实现，仍然停下：Error 带匹配数与看到的整张表。
# 返回 Platform、Note（不空时由调用方写一行）与 Error（不空时调用方停下）。
function Select-OpenClPlatform {
  param($Platforms, [string]$ExpectDriver)
  $table = @($Platforms | ForEach-Object { 'platform[{0}] name="{1}" driver="{2}"' -f $_.Index, $_.Name, $_.Driver }) -join '; '
  $hits = @($Platforms | Where-Object { $_.Driver -like "*$ExpectDriver*" })
  if ($hits.Count -eq 1) {
    return [pscustomobject]@{ Platform = $hits[0]; Note = ''; Error = '' }
  }
  if ($hits.Count -eq 0) {
    return [pscustomobject]@{
      Platform = $null; Note = ''
      Error = ("cannot pick platform by driver version: expected one platform whose driver version contains '{0}', got 0; seen: {1}" -f $ExpectDriver, $table)
    }
  }
  $versions = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($h in $hits) { [void]$versions.Add($h.Driver) }
  if ($versions.Count -eq 1) {
    $note = ('platform: {0} platforms match ''{1}'' with the same driver version "{2}"; using platform[{3}] name="{4}"' -f `
        $hits.Count, $ExpectDriver, $hits[0].Driver, $hits[0].Index, $hits[0].Name)
    return [pscustomobject]@{ Platform = $hits[0]; Note = $note; Error = '' }
  }
  return [pscustomobject]@{
    Platform = $null; Note = ''
    Error = ("cannot pick platform by driver version: expected one platform whose driver version contains '{0}', got {1} with {2} different driver versions; seen: {3}" -f `
        $ExpectDriver, $hits.Count, $versions.Count, $table)
  }
}

# 解析一组 CTS 的输出。返回结果行、测试自己打印的行、开跑没结果的测试、总结行与选测试名失败的原因。
# 行首的名字只认字母、数字与下划线：测试名都是这种形式，而 "[...] Skipping test..." 这类句子不是。
function Read-OpenClOutput([string]$Text) {
  $tests = [Collections.Generic.List[object]]::new()
  $inner = [Collections.Generic.List[object]]::new()
  $running = ''
  $summary = ''
  $argError = ''
  $selfSkip = ''
  foreach ($raw in ($Text -split "`r?`n")) {
    $line = $raw.TrimEnd("`r")
    # 不经 harness、自己判扩展不支持后直接从 main 返回的测试程序（test_spir 判 cl_khr_spir）只打这一行，
    # 没有总结行。
    if ($line -match '^\S+ is not supported on this device\. Skipping test\.$') { $selfSkip = $line; continue }
    if ($line -match '^([A-Za-z0-9_]+)\.\.\.$') { $running = $Matches[1]; continue }
    if ($line -match '^([A-Za-z0-9_]+) (passed|FAILED)$') {
      $status = if ($Matches[2] -ceq 'passed') { 'Pass' } else { 'Fail' }
      $r = [pscustomobject]@{ Name = $Matches[1]; Status = $status }
      # 名字等于正在跑的那个，是 harness 打的结果行；否则是测试自己顺手打的一行。
      if ($running -and $Matches[1] -ceq $running) { $tests.Add($r); $running = '' } else { $inner.Add($r) }
      continue
    }
    if ($line -match '^([A-Za-z0-9_]+) test (not supported|currently not implemented)$') {
      $tests.Add([pscustomobject]@{ Name = $Matches[1]; Status = 'NotSupported' })
      if ($running -and $Matches[1] -ceq $running) { $running = '' }
      continue
    }
    if ($line -match '^(PASSED|FAILED|SKIPPED) (?:sub-test|test|\d+ of \d+ tests)\.$') {
      $summary = $Matches[1]
      continue
    }
    if ($line -match "^ERROR: The argument '(.+)' did not match any test names\.$") { $argError = $Matches[1]; continue }
    if ($line -match "^ERROR: Test '(.+)' has already been selected\.$") { $argError = $Matches[1]; continue }
    if ($line -match "^ERROR: Test '(.+)' is missing implementation\.$") { $argError = $Matches[1]; continue }
  }
  return [pscustomobject]@{ Tests = $tests; Inner = $inner; Running = $running; Summary = $summary; ArgError = $argError; SelfSkip = $selfSkip }
}

# 读 CTS 写的 JSON 结果（CL_CONFORMANCE_RESULTS_FILENAME）。键是测试名，值是 pass、fail、skip。
# 不用 ConvertFrom-Json：CTS 把 exe 路径原样写进 "cmd"（testHarness.cpp:133），盘符后的反斜杠不转义，
# 严格按 JSON 解析会报 Bad JSON escape sequence: \c。只认 "results" 块里的 "<名字>": "<取值>"。
# 进程崩溃或被超时杀掉时 CTS 来不及写这个文件，所以"文件在不在"本身也是判据。
function Read-OpenClJson([string]$Path) {
  $map = [Collections.Generic.List[object]]::new()
  if (-not (Test-Path -LiteralPath $Path)) { return ,$map }
  $text = [IO.File]::ReadAllText($Path, $utf8)
  if (-not $text.Trim()) { return ,$map }
  $inResults = $false
  foreach ($raw in ($text -split "`r?`n")) {
    if ($raw -match '^\s*"results"\s*:\s*\{') { $inResults = $true; continue }
    if (-not $inResults) { continue }
    if ($raw -match '^\s*\}') { $inResults = $false; continue }
    if ($raw -match '^\s*"([^"]+)"\s*:\s*"(pass|fail|skip)"') {
      $status = switch ($Matches[2]) { 'pass' { 'Pass' } 'fail' { 'Fail' } default { 'NotSupported' } }
      $map.Add([pscustomobject]@{ Name = $Matches[1]; Status = $status })
    }
  }
  return ,$map
}

# 一组的结果：杀过就是 Timeout；没有总结行说明进程没走完，是 Crash；
# 其余按子测试里最差的那条算，跳过（NotSupported）不算失败。
function Get-OpenClWorst([string[]]$Statuses) {
  $worst = 'Pass'
  foreach ($s in $Statuses) {
    if ($script:OpenClSeverity[$s] -gt $script:OpenClSeverity[$worst]) { $worst = $s }
  }
  return $worst
}

# 跑一组：一个进程、一个超时、三份原始输出（stdout、stderr、JSON）。
function Invoke-OpenClGroup {
  param(
    $Group, [string]$Exe, [string]$Icd, [int]$PlatformIndex, [int]$TimeoutSec,
    [string]$OutDir, [string]$Seq, [string]$SafeName
  )
  $logDir = Join-Path $OutDir 'logs'
  $jsonDir = Join-Path $OutDir 'json'
  $outPath = Join-Path $logDir ($Seq + '-' + $SafeName + '.out')
  $errPath = Join-Path $logDir ($Seq + '-' + $SafeName + '.err')
  $jsonPath = Join-Path $jsonDir ($Seq + '-' + $SafeName + '.json')
  # 同一组重跑时不把新旧两轮的 JSON 接在一起：JSON 是"跑完了"的判据。
  if (Test-Path -LiteralPath $jsonPath) { Remove-Item -LiteralPath $jsonPath -Force }

  $psi = [Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = $Exe
  # 工作目录取 exe 所在目录：CTS 在 exe 旁边找 spirv_bin 等数据，OpenCL.dll 也放在那里。
  $psi.WorkingDirectory = Split-Path -Path $Exe -Parent
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $script:OpenClChildEncoding
  $psi.StandardErrorEncoding = $script:OpenClChildEncoding
  $psi.CreateNoWindow = $true
  foreach ($a in $Group.Args) { [void]$psi.ArgumentList.Add([string]$a) }
  $psi.Environment['OCL_ICD_FILENAMES'] = $Icd
  $psi.Environment['CL_PLATFORM_INDEX'] = "$PlatformIndex"
  $psi.Environment['CL_CONFORMANCE_RESULTS_FILENAME'] = $jsonPath

  $proc = [Diagnostics.Process]::new()
  $proc.StartInfo = $psi
  $start = Get-Date
  if (-not $proc.Start()) { throw "failed to start $Exe" }
  $outTask = $proc.StandardOutput.ReadToEndAsync()
  $errTask = $proc.StandardError.ReadToEndAsync()
  $killed = $false
  if ($TimeoutSec -gt 0) {
    if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
      $killed = $true
      try { $proc.Kill($true) } catch {
      }
      [void]$proc.WaitForExit(30000)
    }
  } else {
    $proc.WaitForExit()
  }
  $seconds = [Math]::Round(((Get-Date) - $start).TotalSeconds, 3)
  $stdout = ''
  $stderr = ''
  try { $stdout = $outTask.GetAwaiter().GetResult() } catch {
  }
  try { $stderr = $errTask.GetAwaiter().GetResult() } catch {
  }
  [IO.File]::WriteAllText($outPath, $stdout, $utf8)
  [IO.File]::WriteAllText($errPath, $stderr, $utf8)
  $exitCode = if ($proc.HasExited) { $proc.ExitCode } else { -1 }
  $proc.Dispose()
  return [pscustomobject]@{
    Stdout = $stdout; Stderr = $stderr; JsonPath = $jsonPath; ExitCode = $exitCode
    Seconds = $seconds; Killed = $killed; OutPath = $outPath; ErrPath = $errPath
  }
}

# 把一组的运行结果折成结果行：先组名一行，再每个子测试一行。
# 子测试没有单独的耗时（CTS 不打印），所以只给组名那一行写秒数。
function ConvertTo-OpenClRows {
  param($Group, $Run)
  $parsed = Read-OpenClOutput $Run.Stdout
  $json = Read-OpenClJson $Run.JsonPath
  $statuses = [Collections.Generic.List[object]]::new()
  $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($j in $json) {
    if ($seen.Add($j.Name)) { $statuses.Add([pscustomobject]@{ Name = $j.Name; Status = $j.Status }) }
  }
  # stdout 的结果行比 JSON 更细：崩溃前打完结果的那些测试只有 stdout 有。
  foreach ($t in $parsed.Tests) {
    $hit = $statuses | Where-Object { $_.Name -ceq $t.Name } | Select-Object -First 1
    if ($hit) { $hit.Status = $t.Status } elseif ($seen.Add($t.Name)) { $statuses.Add($t) }
  }
  # 测试自己打的 "<名字> passed|failed"：mesa 的基线清单里有这种行（例如 Basic@get_global_linear_id），
  # 它不是 harness 的测试名，JSON 里也没有，只从 stdout 取。
  foreach ($t in $parsed.Inner) {
    if ($seen.Add($t.Name)) { $statuses.Add($t) }
  }

  $note = ''
  # JSON 有、stdout 却一条结果行都没有：这一组在初始化阶段就整组失败或整组跳过
  # （testHarness.cpp:178-204 的 suite_did_not_pass_init），此时不给每个测试各写一行。
  $initOnly = ($json.Count -gt 0) -and ($parsed.Tests.Count -eq 0) -and ($parsed.Inner.Count -eq 0)
  if ($Run.Killed) {
    $groupStatus = 'Timeout'
    if ($parsed.Running) {
      Set-OpenClStatus $statuses $seen $parsed.Running 'Timeout'
      $note = "running test: $($parsed.Running)"
    } else {
      $note = 'killed while not inside a test'
    }
  } elseif ((-not $parsed.Summary) -and $parsed.SelfSkip -and (-not $parsed.Running) -and $Run.ExitCode -eq 0) {
    # 测试程序自己判"不支持"后以 0 退出：没有总结行也不是崩溃。退出码不为 0 时仍按下一支记 Crash。
    $groupStatus = 'NotSupported'
    $note = "test program skipped itself (exit 0): $($parsed.SelfSkip)"
  } elseif (-not $parsed.Summary) {
    # 没有总结行说明进程没走完：死在某一条里，或者连初始化都没过。
    $groupStatus = 'Crash'
    $last = @($Run.Stdout -split "`r?`n" | Where-Object { $_.Trim() } | Select-Object -Last 1)
    $tail = if ($last.Count -gt 0) { $last[0].Trim() } else { '' }
    if ($parsed.Running) {
      Set-OpenClStatus $statuses $seen $parsed.Running 'Crash'
      $note = "exit $($Run.ExitCode), no result summary, started test: $($parsed.Running)"
    } else {
      $note = "exit $($Run.ExitCode), no result summary, last line: $tail"
    }
    if ($parsed.ArgError) { $note = "exit $($Run.ExitCode), test name not accepted: $($parsed.ArgError)" }
  } else {
    $groupStatus = Get-OpenClWorst ([string[]]@($statuses | ForEach-Object { $_.Status }))
    if ($statuses.Count -eq 0) { $groupStatus = switch ($parsed.Summary) { 'FAILED' { 'Fail' } 'SKIPPED' { 'NotSupported' } default { 'Pass' } } }
    if ($initOnly) { $note = "suite initialization did not run the tests ($($statuses.Count) tests reported $groupStatus)" }
  }

  $rows = [Collections.Generic.List[object]]::new()
  $rows.Add([pscustomobject]@{ Case = $Group.Name; Status = $groupStatus; Seconds = $Run.Seconds.ToString('0.000', $inv) })
  if (-not $initOnly) {
    foreach ($s in $statuses) {
      $rows.Add([pscustomobject]@{ Case = ('{0}@{1}' -f $Group.Name, $s.Name); Status = $s.Status; Seconds = '' })
    }
  }
  return [pscustomobject]@{ Rows = $rows; Group = $groupStatus; Note = $note; SubTests = $statuses.Count }
}

function Set-OpenClStatus($Statuses, $Seen, [string]$Name, [string]$Status) {
  $hit = $Statuses | Where-Object { $_.Name -ceq $Name } | Select-Object -First 1
  if ($hit) { $hit.Status = $Status } elseif ($Seen.Add($Name)) { $Statuses.Add([pscustomobject]@{ Name = $Name; Status = $Status }) }
}

# 追加结果行。文件头只在新建时写一次；一组写完就落盘，中途停下也留得下已有结果。
function Add-OpenClResultRows($Rows, [string]$Path) {
  if (-not $Rows -or @($Rows).Count -eq 0) { return }
  $new = (-not (Test-Path -LiteralPath $Path)) -or ((Get-Item -LiteralPath $Path).Length -eq 0)
  $sb = [Text.StringBuilder]::new()
  if ($new) { [void]$sb.Append("case,result,seconds`r`n") }
  foreach ($r in $Rows) { [void]$sb.Append(('{0},{1},{2}' -f $r.Case, $r.Status, $r.Seconds)).Append("`r`n") }
  [IO.File]::AppendAllText($Path, $sb.ToString(), $utf8)
}

# 读已有 results.csv 里的组行，供 -Resume 判断哪些组已经跑完。一组跑完才把它的行一次写进去，
# 被打断的那组没有任何行，所以"有组名一行"就是"跑完了"。组行是 case 不含 @ 的行；
# 同一组有多行时（-Append 留下的多轮）取最后一行。读不懂的行不算结果行，带回给调用方报出来。
function Read-OpenClDoneGroups([string]$Path) {
  $groups = [Collections.Generic.Dictionary[string, string]]::new([StringComparer]::Ordinal)
  $bad = [Collections.Generic.List[string]]::new()
  $rows = 0
  if (Test-Path -LiteralPath $Path) {
    $n = 0
    foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
      $n++
      $line = $raw.Trim()
      if (-not $line -or $line.StartsWith('#') -or $line -ceq 'case,result,seconds') { continue }
      # 组名不含逗号（清单按逗号分列），子测试名只有字母、数字与下划线，所以按最后两个逗号分列。
      if ($line -notmatch '^(.+),([A-Za-z]+),([0-9.]*)$' -or -not $script:OpenClSeverity.ContainsKey($Matches[2])) {
        $bad.Add("line ${n}: $line")
        continue
      }
      $rows++
      if (-not $Matches[1].Contains('@')) { $groups[$Matches[1]] = $Matches[2] }
    }
  }
  return [pscustomobject]@{ Groups = $groups; Rows = $rows; Bad = $bad }
}

# run-info.txt 里已记的 ICD sha256。每一轮写一行 "icd        : <路径> (<n> bytes, sha256 <值>)"，
# 续跑追加的段落也有这一行。
function Read-OpenClInfoHashes([string]$Path) {
  $list = [Collections.Generic.List[string]]::new()
  if (-not (Test-Path -LiteralPath $Path)) { return ,$list }
  foreach ($line in [IO.File]::ReadLines($Path, $utf8)) {
    if ($line -match '^icd\s+:.*\bsha256 ([0-9A-Fa-f]{64})\)') { $list.Add($Matches[1].ToLowerInvariant()) }
  }
  return ,$list
}

function Invoke-RunOpenClCts {
  if (-not $CtsDir) { throw '-CtsDir is required (the CTS package directory)' }
  if (-not $Icd) { throw '-Icd is required (full path of the ICD DLL to test)' }
  if (-not $ExpectDriver) { throw '-ExpectDriver is required (the commit id expected in the driver version)' }
  $CtsDir = [IO.Path]::GetFullPath($CtsDir)
  $Icd = [IO.Path]::GetFullPath($Icd)
  if (-not (Test-Path -LiteralPath $CtsDir)) { throw "CTS package directory not found: $CtsDir" }
  if (-not (Test-Path -LiteralPath $Icd)) { throw "ICD DLL not found: $Icd" }
  if (-not $Profile) { $Profile = Join-Path $CtsDir 'opencl_conformance_tests_mesa.csv' }
  $Profile = [IO.Path]::GetFullPath($Profile)
  if (-not (Test-Path -LiteralPath $Profile)) { throw "profile csv not found: $Profile" }
  # 缺省输出目录带时间戳，每次都是新目录，续跑必须指明先前那一轮的目录。
  if ($Resume -and -not $OutDir) { throw '-Resume needs -OutDir (the output directory of the run to resume)' }
  if (-not $OutDir) { $OutDir = Join-Path $CtsDir ('run-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
  $OutDir = [IO.Path]::GetFullPath($OutDir)
  if (-not $ClProbe) {
    foreach ($c in @((Join-Path $CtsDir 'clprobe.exe'), (Join-Path (Split-Path $CtsDir -Parent) 'clprobe.exe'))) {
      if (Test-Path -LiteralPath $c) { $ClProbe = $c; break }
    }
  }
  if (-not $ClProbe) {
    throw 'clprobe.exe not found next to the CTS package (pass -ClProbe; build it with mesa\tests\build-tests.ps1)'
  }
  $ClProbe = [IO.Path]::GetFullPath($ClProbe)
  if (-not (Test-Path -LiteralPath $ClProbe)) { throw "clprobe not found: $ClProbe" }

  $logDir = Join-Path $OutDir 'logs'
  $jsonDir = Join-Path $OutDir 'json'
  New-Item -ItemType Directory -Force $OutDir, $logDir, $jsonDir | Out-Null
  $resultsPath = Join-Path $OutDir 'results.csv'
  $skipPath = Join-Path $OutDir 'skipped.txt'
  $infoPath = Join-Path $OutDir 'run-info.txt'
  $icdHash = (Get-FileHash -LiteralPath $Icd -Algorithm SHA256).Hash.ToLowerInvariant()

  # ---- 续跑：读已完成的组，核对 ICD。放在写任何文件之前，核对不过时输出目录原样不动 ----------------
  # results.csv 不存在或没有结果行时没有可续的，按全新运行处理（重写结果表与 run-info.txt）。
  $doneGroups = [Collections.Generic.Dictionary[string, string]]::new([StringComparer]::Ordinal)
  $resuming = $false
  if ($Resume) {
    $read = Read-OpenClDoneGroups $resultsPath
    foreach ($b in $read.Bad) { Write-OpenClOut ('warn: results.csv {0} (not a result row, ignored)' -f (ConvertTo-OpenClText $b)) }
    $resuming = $read.Rows -gt 0
    $doneGroups = $read.Groups
  }
  if ($resuming) {
    # 两个 DLL 的结果拼进同一张表就分不清哪行是哪个实现跑的，所以 ICD 变了就不续跑。
    $known = Read-OpenClInfoHashes $infoPath
    foreach ($h in $known) {
      if ($h -cne $icdHash) {
        throw ("ICD differs from the run being resumed: run-info.txt records sha256 $h, now $Icd has sha256 $icdHash; " +
          'results of two DLLs must not share one results.csv, use a new -OutDir')
      }
    }
    if ($known.Count -eq 0) { Write-OpenClOut 'warn: run-info.txt records no ICD sha256; cannot check that the finished groups used the same ICD' }
  }

  # ---- 清单：挑出要跑的组，其余写原因 ----------------------------------------------------
  $groups = [Collections.Generic.List[object]]::new()
  $skips = [Collections.Generic.List[string]]::new()
  $filterRe = if ($Filter) { [regex]::new($Filter) } else { $null }
  foreach ($row in (Read-OpenClProfile $Profile)) {
    $reason = ''
    if ($row.DeviceType -and $row.DeviceType -match '^CL_DEVICE_TYPE_\w+$') {
      $reason = "row is for $($row.DeviceType), not for the GPU run"
    } elseif ($row.Name -ceq 'OpenCL-GL Sharing') {
      $reason = 'OpenGL/CL interop group, not built (GL_IS_SUPPORTED=OFF)'
    } elseif ($filterRe -and -not $filterRe.IsMatch($row.Name)) {
      $reason = 'filter'
    } else {
      $exe = Resolve-OpenClExe $CtsDir $row.RelPath
      if (-not $exe) { $reason = "executable missing in package: $($row.RelPath).exe" }
    }
    if ($reason) { $skips.Add(('{0}: {1}' -f $row.Name, $reason)); continue }
    $groups.Add($row)
  }
  foreach ($s in $skips) { Write-OpenClOut "skip: $s" }
  [IO.File]::WriteAllText($skipPath, (($skips -join "`n") + "`n"), $utf8)
  Write-OpenClOut ("profile: {0} ({1} groups to run, {2} skipped)" -f $Profile, $groups.Count, $skips.Count)
  if ($groups.Count -eq 0) { throw "no group to run from $Profile (filter '$Filter', all rows skipped)" }

  # 序号按该组在选出的组里的位置编，已完成的组也占号：续跑时每组拿到与先前那一轮相同的序号，
  # 不会写到已完成组的日志上；被打断的那组用原序号重跑，覆盖它残缺的日志。
  $todo = [Collections.Generic.List[object]]::new()
  $doneCount = 0
  for ($i = 0; $i -lt $groups.Count; $i++) {
    $seqText = '{0:D3}' -f ($i + 1)
    $g = $groups[$i]
    if ($doneGroups.ContainsKey($g.Name)) {
      $doneCount++
      Write-OpenClOut ('done: {0} {1}: {2} (already in results.csv)' -f $seqText, $g.Name, $doneGroups[$g.Name])
      continue
    }
    $todo.Add([pscustomobject]@{ Seq = $seqText; Group = $g })
  }
  if ($resuming) {
    Write-OpenClOut ('resume: {0} of {1} groups already in results.csv, {2} to run' -f $doneCount, $groups.Count, $todo.Count)
  } elseif ($Resume) {
    Write-OpenClOut 'resume: results.csv has no result rows, running as a new run'
  }

  # ---- 选平台：按 driver version 里的提交号 --------------------------------------------------
  $env:OCL_ICD_FILENAMES = $Icd
  $probeOut = @(& $ClProbe '-loader' 2>&1 | ForEach-Object { "$_" })
  $probeCode = $LASTEXITCODE
  $probeText = $probeOut -join "`n"
  [IO.File]::WriteAllText((Join-Path $OutDir 'clprobe-loader.txt'), $probeText, $utf8)
  $platforms = Read-OpenClProbePlatforms $probeText
  if ($platforms.Count -eq 0) {
    # clprobe 自己失败（没载入实现）时列不出平台，根因只在 clprobe-loader.txt 里；
    # 消息带上退出码与三项 TEST 结论，一眼分得出是驱动不认还是加载器没找到。
    $probeTests = @($probeOut | Where-Object { $_ -match '^TEST (load|platforms|devices) ' } | ForEach-Object { $_.Trim() })
    $why = "clprobe exits $probeCode, " + $(if ($probeTests.Count -gt 0) { $probeTests -join ', ' } else { 'no TEST line' })
    throw ("clprobe -loader listed no platform ({0}; icd {1}); output kept in clprobe-loader.txt" -f $why, $Icd)
  }
  $pick = Select-OpenClPlatform $platforms $ExpectDriver
  if ($pick.Error) {
    # 选不出平台时把看到的都写出来：驱动版本对不上、两个不同版本的 rusticl、加载器没认 OCL_ICD_FILENAMES，
    # 这三种情况只能靠这张表分辨。这一段是 stop 条件：不跑测试。
    throw $pick.Error
  }
  if ($pick.Note) { Write-OpenClOut $pick.Note }
  $platform = $pick.Platform
  Write-OpenClOut ('platform: index={0} name="{1}" driver="{2}" (matches {3})' -f $platform.Index, $platform.Name, $platform.Driver, $ExpectDriver)

  $icdItem = Get-Item -LiteralPath $Icd
  $info = @(
    "run        : $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')",
    "host       : $([Environment]::MachineName) $([Environment]::OSVersion.VersionString)",
    "pwsh       : $($PSVersionTable.PSVersion)",
    "cts dir    : $CtsDir",
    "profile    : $Profile",
    "filter     : $(if ($Filter) { $Filter } else { '(none)' })",
    "icd        : $Icd ($($icdItem.Length) bytes, sha256 $icdHash)",
    "platform   : index=$($platform.Index) name=`"$($platform.Name)`" driver=`"$($platform.Driver)`"",
    "clprobe    : $ClProbe",
    "timeout    : $TimeoutSec s per group",
    "groups     : $($groups.Count) to run, $($skips.Count) skipped",
    "serial     : one process per group; the groups in panfrost-g610-single-thread.txt thus run one at a time"
  )
  if ($resuming) {
    # 续跑不重写：上一轮的时间、平台与 ICD 留在前面，本轮空一行另起一段，下次续跑据此核对 sha256。
    $info += "resume     : $doneCount finished groups found in results.csv skipped, $($todo.Count) to run"
    [IO.File]::AppendAllText($infoPath, "`r`n" + ($info -join "`r`n") + "`r`n", $utf8)
  } else {
    [IO.File]::WriteAllText($infoPath, ($info -join "`r`n") + "`r`n", $utf8)
  }

  # 缺省每次运行重写结果表：同一个 case 在两轮里各有一行时，读的人分不清哪行是哪一轮。
  # -Append 与续跑时接在已有结果后面，先写一行 "# run <时间>" 作分隔；文件头只在新建时写。
  # 续跑时所有组都已跑完就什么都不写，免得留下一段空的 run。
  $header = "case,result,seconds`r`n"
  if (-not ($Append -or $resuming)) {
    [IO.File]::WriteAllText($resultsPath, $header, $utf8)
  } elseif ($todo.Count -gt 0) {
    if (-not (Test-Path -LiteralPath $resultsPath) -or (Get-Item -LiteralPath $resultsPath).Length -eq 0) {
      [IO.File]::AppendAllText($resultsPath, $header, $utf8)
    }
    [IO.File]::AppendAllText($resultsPath, ('# run ' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + "`r`n"), $utf8)
  }

  # ---- 逐组运行 ---------------------------------------------------------------------------
  $counts = @{ Pass = 0; Fail = 0; NotSupported = 0; Crash = 0; Timeout = 0 }
  foreach ($t in $todo) {
    $g = $t.Group
    $seqText = $t.Seq
    $exe = Resolve-OpenClExe $CtsDir $g.RelPath
    $run = Invoke-OpenClGroup -Group $g -Exe $exe -Icd $Icd -PlatformIndex $platform.Index `
      -TimeoutSec $TimeoutSec -OutDir $OutDir -Seq $seqText -SafeName (Get-OpenClSafeName $g.Name)
    $res = ConvertTo-OpenClRows -Group $g -Run $run
    Add-OpenClResultRows $res.Rows $resultsPath
    if ($counts.ContainsKey($res.Group)) { $counts[$res.Group] = [int]$counts[$res.Group] + 1 }
    $fails = @($res.Rows | Where-Object { $_.Case -cne $g.Name -and $_.Status -ceq 'Fail' }).Count
    $extra = if ($res.Note) { '; ' + $res.Note } else { '' }
    Write-OpenClOut ('{0} {1}: {2}, {3} sub-tests, {4} failed, {5} s{6}' -f `
        $seqText, $g.Name, $res.Group, $res.SubTests, $fails, $run.Seconds.ToString('0.000', $inv), $extra)
  }

  # ---- 汇总 -------------------------------------------------------------------------------
  $total = $groups.Count
  if ($resuming) {
    # 续跑的 RESULT 统计整份 results.csv：以前跑完的组加本轮的，看 groups= 就知道整遍齐没齐。
    $all = Read-OpenClDoneGroups $resultsPath
    $counts = @{ Pass = 0; Fail = 0; NotSupported = 0; Crash = 0; Timeout = 0 }
    foreach ($s in $all.Groups.Values) { $counts[$s] = [int]$counts[$s] + 1 }
    $total = $all.Groups.Count
  }
  $pass = $counts['Pass']; $fail = $counts['Fail']; $ns = $counts['NotSupported']
  $crash = $counts['Crash']; $timeout = $counts['Timeout']
  Write-OpenClOut ("results: $resultsPath")
  Write-OpenClOut ("logs: $logDir")
  if ($resuming) {
    Write-OpenClOut ('resume: skipped {0} finished groups already in results.csv, ran {1}; RESULT counts every group in results.csv' -f `
        $doneCount, $todo.Count)
  }
  Write-OpenClOut ('RESULT groups={0} pass={1} fail={2} notsupported={3} crash={4} timeout={5} platform="{6}" driver="{7}"' -f `
      $total, $pass, $fail, $ns, $crash, $timeout, $platform.Name, $platform.Driver)
  if ($crash -gt 0 -or $timeout -gt 0) {
    Write-OpenClOut ("RUN-OPENCL-CTS: DONE ($crash crash, $timeout timeout; see logs)")
  } else {
    Write-OpenClOut 'RUN-OPENCL-CTS: DONE'
  }
  return 0
}

# 被 test\test-opencl.ps1 点源时只加载函数，不启动。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    $code = Invoke-RunOpenClCts
    exit $code
  } catch {
    Write-OpenClOut ("RUN-OPENCL-CTS: FAIL ({0})" -f (Get-OpenClErrorText $_))
    exit 1
  }
}
