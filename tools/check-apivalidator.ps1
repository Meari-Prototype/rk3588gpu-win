# check-apivalidator.ps1：对驱动包里的全部用户态 DLL 运行 ApiValidator，按例外表判定这些 DLL 是否是 Windows Driver。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
  用法：pwsh -NoProfile -File tools\check-apivalidator.ps1 -Package <驱动包目录> [-LogDir <目录>] [-WdkRoot <WDK 包根>]
    -LogDir 缺省是 <包>\logs。包目录是只读的现成包时，显式给一个可写的目录。
    收集 <包>\wddm\ 与 <包>\idd\（含子目录）下的全部 DLL，按 PE 头的机器类型分组（ARM64、x64、x86），
    每组调用一次 apivalidator.exe。输出里的错误、IsApiSetImplemented 提示与每份文件的结论逐行解析。
    例外表里的错误（文件名正则与 API 都对上）放过并在日志里写理由；其余错误判失败。
    IsApiSetImplemented 提示照 WDK 的 MSBuild 口径不判失败，按文件计数。
  退出码：0 = 通过，1 = 失败（含工具出错、清单缺失、包内出现无法判读的机器类型）。
  日志：
    <LogDir>\apivalidator-<架构>.txt  该架构一次调用的命令行与工具输出的原文
    <LogDir>\apivalidator.txt         逐文件行、放过的理由、失败原因与末行
  末行：APIVALIDATOR PASS files=<n> excepted=<n> apiset=<n>
        APIVALIDATOR FAIL files=<n> failed=<n> (<第一份失败的文件>: <第一条原因>)
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory = $true)][string]$Package,
  [string]$LogDir,
  # 缺省是 NuGet 包根下的 x64 WDK 包；工具在 c\bin\<版本>\x64\，清单在 c\build\<版本>\universalDDIs\<架构>\。
  # NuGet 包根与 tools\build.ps1 同一取法：优先读环境变量 RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages。
  [string]$WdkRoot = (Join-Path $(if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\if_re\packages')) }) 'Microsoft.Windows.WDK.x64.10.0.26100.6584')
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
$out = [Collections.Generic.List[string]]::new()

# 收集表：包内用户态 DLL 的位置。别的子目录出现用户态 DLL 时在此加一行（目录名、是否递归）。
# 包内没有的目录跳过：只计算变体的安装不带 idd\，这样的包仍有 wddm\。
$CollectDirs = @(
  @{ Dir = 'wddm'; Recurse = $false },   # D3D 与 D3D12 用户态驱动、ARM64X 垫片、Vulkan 与 OpenGL 实体、OpenCL 四件
  @{ Dir = 'idd';  Recurse = $true }     # 虚拟显示器驱动，在 idd\idd\rk3588idd.dll
)

function Get-PeMachine([byte[]]$Head) {
  # 读 PE 头的机器类型：e_lfanew 在 0x3C，PE 签名之后 2 字节。成功时返回 [int]，头不够长或越界时返回错误文本。
  # 返回文本而不是抛出异常，调用方按 [int] 与 [string] 区分两种情况。
  if ($null -eq $Head) { return 'no header bytes' }
  if ($Head.Length -lt 0x40) { return "header is $($Head.Length) bytes, shorter than the DOS header (64)" }
  $lfanew = [BitConverter]::ToInt32($Head, 0x3C)
  if ($lfanew -lt 0 -or ($lfanew + 6) -gt $Head.Length) { return "e_lfanew $lfanew is outside the $($Head.Length)-byte header" }
  if ($Head[$lfanew] -ne 0x50 -or $Head[$lfanew + 1] -ne 0x45 -or $Head[$lfanew + 2] -ne 0 -or $Head[$lfanew + 3] -ne 0) {
    return "no PE signature at e_lfanew $lfanew"
  }
  return [int][BitConverter]::ToUInt16($Head, $lfanew + 4)
}

function Format-ApiArgValue([string]$Value) {
  # 参数值里有空白时加引号：apivalidator 把 `-BinaryPath:` 之后的整段当作一个值，含空格的路径不加引号会被拆开。
  if ($Value -match '\s') { return '"' + $Value + '"' }
  return $Value
}

function Get-ApiValidatorArgs([string]$Arch, [string[]]$Files, $Xml) {
  # 返回一次调用的参数。$Xml 按架构给出清单路径（Supported、ModuleWhitelist 两项）。
  # ARM64 另给 ARM64EC 视图的两个清单：ARM64X 文件的 x64 视图按 x64 清单核对，与 WDK 的 MSBuild 一致。
  $a = @(
    '-BinaryPath:' + (Format-ApiArgValue ($Files -join ';'))
    '-SupportedApiXmlFiles:' + (Format-ApiArgValue $Xml[$Arch].Supported)
    '-ModuleWhiteListXmlFiles:' + (Format-ApiArgValue $Xml[$Arch].ModuleWhitelist)
  )
  if ($Arch -eq 'arm64') {
    $a += '-Arm64ecSupportedApiXmlFiles:' + (Format-ApiArgValue $Xml['x64'].Supported)
    $a += '-Arm64ecModuleWhiteListXmlFiles:' + (Format-ApiArgValue $Xml['x64'].ModuleWhitelist)
  }
  return $a
}

function ConvertFrom-ApiValidatorOutput([string[]]$Lines) {
  # 解析 apivalidator 的输出，返回按文件名（小写）索引的有序表。每份文件的项：
  #   Name（工具写的文件名）、Errors（API 列表）、Apiset（@{Api; Set} 列表）、Verdict（'Universal'、'NOT Universal' 或 $null）。
  # 认的行：`Error: <文件> has unsupported API call to "<dll>!<API>"`、
  #         `<文件> has a dependency on '<dll>!<API>' but is missing: IsApiSetImplemented("<集>")`、
  #         `Binary located at "<路径>" is (NOT) Universal`、摘要里的 `"<路径>" is (NOT) Universal`。
  # 其余行（调用提示、ARM64X 两条腿的提示、说明文字）忽略，工具版本变了也不会解析错。
  $files = [ordered]@{}
  foreach ($line in @($Lines)) {
    if ($null -eq $line) { continue }
    $name = $null
    $api = $null
    $set = $null
    $verdict = $null
    $kind = $null
    if ($line -match '^\s*(?:ApiValidation:\s*)?Error:\s+(.+?)\s+has unsupported API call to "([^"]+)"\s*$') {
      $name = [IO.Path]::GetFileName($Matches[1]); $api = $Matches[2]; $kind = 'error'
    } elseif ($line -match '^\s*(?:ApiValidation:\s*)?(\S+?)\s+has a dependency on ''([^'']+)'' but is missing: IsApiSetImplemented\("([^"]+)"\)') {
      $name = [IO.Path]::GetFileName($Matches[1]); $api = $Matches[2]; $set = $Matches[3]; $kind = 'apiset'
    } elseif ($line -match '^\s*(?:ApiValidation:\s*)?Binary located at "([^"]+)" is (NOT Universal|Universal)\s*$') {
      $name = [IO.Path]::GetFileName($Matches[1]); $verdict = $Matches[2]; $kind = 'verdict'
    } elseif ($line -match '^\s*"([^"]+)" is (NOT Universal|Universal)\s*$') {
      $name = [IO.Path]::GetFileName($Matches[1]); $verdict = $Matches[2]; $kind = 'verdict'
    } else {
      continue
    }
    $key = $name.ToLowerInvariant()
    if (-not $files.Contains($key)) {
      $files[$key] = [pscustomobject]@{
        Name    = $name
        Errors  = [Collections.Generic.List[string]]::new()
        Apiset  = [Collections.Generic.List[object]]::new()
        Verdict = $null
      }
    }
    $entry = $files[$key]
    switch ($kind) {
      'error'   { $entry.Errors.Add($api) }
      'apiset'  { $entry.Apiset.Add([pscustomobject]@{ Api = $api; Set = $set }) }
      'verdict' { $entry.Verdict = $verdict }
    }
  }
  return $files
}

function Test-ApiValidatorException([string]$File, [string]$Api) {
  # 例外表：文件名正则、API、理由。三项都对上时返回理由（非空字符串），否则返回 $null。
  # 例外按文件绑定，不用 apivalidator 的 -ExclusionList：那个参数按 API 全局排除，会把别的文件的同一调用一起放过。
  $table = @(
    @{ FilePattern = '^RusticlOpenCL_(arm64|x64|x86)\.dll$'
       Api         = 'bcryptprimitives.dll!ProcessPrng'
       Reason      = 'Rust standard library random source: ProcessPrng is a published BCryptPrimitives.dll function, and this project does not patch rusticl or the Rust standard library' }
  )
  foreach ($row in $table) {
    if ($File -match $row.FilePattern -and $Api -eq $row.Api) { return $row.Reason }
  }
  return $null
}

function Get-ApiValidatorVerdict($Parsed, [string[]]$Files, [int]$ExitCode = 0) {
  # 对一次调用的解析结果逐份判定。返回 @{ Ok; Rows; Failed }，每份一行（Name、Errors、Excepted、Apiset、Verdict、Ok、Reasons）。
  # 判失败的情况：例外表以外的错误、输出里没有这份文件的结论行、工具退出码不是 0 或 -1（工具出错）。
  # Apiset 提示不判失败：WDK 的 MSBuild 只在加 -StrictCompliance 时才把提示当错误，本脚本不加。
  $rows = [Collections.Generic.List[object]]::new()
  $failed = [Collections.Generic.List[object]]::new()
  foreach ($f in $Files) {
    $name = [IO.Path]::GetFileName($f)
    $row = [pscustomobject]@{
      Name        = $name
      Errors      = 0
      Excepted    = 0
      Apiset      = 0
      Verdict     = $null
      Ok          = $true
      Reasons     = [Collections.Generic.List[string]]::new()
      ExceptNotes = [Collections.Generic.List[string]]::new()
    }
    if ($ExitCode -ne 0 -and $ExitCode -ne -1) {
      $row.Ok = $false
      $row.Reasons.Add("tool error: apivalidator exit $ExitCode")
    } else {
      $entry = $Parsed[$name.ToLowerInvariant()]
      if ($null -eq $entry) {
        $row.Ok = $false
        $row.Reasons.Add('no output for this file (tool error)')
      } else {
        $row.Apiset = $entry.Apiset.Count
        $row.Verdict = $entry.Verdict
        foreach ($api in $entry.Errors) {
          $row.Errors++
          $why = Test-ApiValidatorException $name $api
          if ($why) {
            $row.Excepted++
            $row.ExceptNotes.Add("$api ($why)")
          } else {
            $row.Ok = $false
            $row.Reasons.Add("unsupported API call to `"$api`"")
          }
        }
        if ($null -eq $entry.Verdict) {
          $row.Ok = $false
          $row.Reasons.Add('no verdict line (Universal / NOT Universal) for this file (tool error)')
        }
      }
    }
    $rows.Add($row)
    if (-not $row.Ok) { $failed.Add($row) }
  }
  return [pscustomobject]@{ Ok = ($failed.Count -eq 0); Rows = $rows; Failed = $failed }
}

function Get-WdkApiTool($Root) {
  # 在 WDK 包根里找 apivalidator.exe 与三份架构的清单。用一个版本目录名（工具与清单在同一版本下）。
  # 返回 @{ Version; Tool; Xml }；包根不对时返回 $null，调用方报告路径。
  $binRoot = Join-Path $Root 'c\bin'
  if (-not (Test-Path -LiteralPath $binRoot)) { return $null }
  $version = $null
  foreach ($d in @(Get-ChildItem -LiteralPath $binRoot -Directory | Sort-Object Name -Descending)) {
    if (Test-Path -LiteralPath (Join-Path $d.FullName 'x64\apivalidator.exe')) { $version = $d.Name; break }
  }
  if (-not $version) { return $null }
  $ddi = Join-Path $Root "c\build\$version\universalDDIs"
  $xml = @{}
  foreach ($arch in @('arm64', 'x64', 'x86')) {
    $xml[$arch] = @{
      Supported       = Join-Path $ddi "$arch\UniversalDDIs.xml"
      ModuleWhitelist = Join-Path $ddi "$arch\ModuleWhiteList.xml"
    }
  }
  return [pscustomobject]@{ Version = $version; Tool = (Join-Path $Root "c\bin\$version\x64\apivalidator.exe"); Xml = $xml }
}

function Write-SummaryLine([string]$Line) {
  [Console]::WriteLine($Line)
  $script:out.Add($Line)
}

function Stop-WithFail([string]$Reason) {
  # 工具、清单或包本身有错：没有逐份的判定可写，末行仍按 FAIL 格式输出，构建脚本只需看末行与退出码。
  $summary = $script:summaryLog
  $script:out.Add("APIVALIDATOR FAIL files=0 failed=1 (apivalidator: $Reason)")
  [Console]::WriteLine($script:out[$script:out.Count - 1])
  if ($script:logReady) { [IO.File]::WriteAllLines($summary, [string[]]$script:out, $utf8) }
  exit 1
}

$Package = [IO.Path]::GetFullPath($Package)
if (-not $LogDir) { $LogDir = Join-Path $Package 'logs' }
$LogDir = [IO.Path]::GetFullPath($LogDir)
$script:logReady = $false
$script:summaryLog = Join-Path $LogDir 'apivalidator.txt'
if (-not (Test-Path -LiteralPath $Package -PathType Container)) {
  Stop-WithFail "package directory not found: $Package"
}
New-Item -ItemType Directory -Force $LogDir | Out-Null
$script:logReady = $true

$wdk = Get-WdkApiTool $WdkRoot
if ($null -eq $wdk) {
  Stop-WithFail "apivalidator.exe not found under the WDK root '$WdkRoot' (want c\bin\<version>\x64\apivalidator.exe)"
}
if (-not (Test-Path -LiteralPath $wdk.Tool)) { Stop-WithFail "tool not found: $($wdk.Tool)" }
foreach ($arch in @('arm64', 'x64', 'x86')) {
  foreach ($k in @('Supported', 'ModuleWhitelist')) {
    $p = $wdk.Xml[$arch][$k]
    if (-not (Test-Path -LiteralPath $p)) { Stop-WithFail "API list not found: $p" }
  }
}

# 收集 DLL 并按机器类型分组。机器类型从 PE 头读，不按文件名判断：垫片与实体的名字相近，改名后仍按实际内容分组。
$byArch = @{ arm64 = [Collections.Generic.List[string]]::new(); x64 = [Collections.Generic.List[string]]::new(); x86 = [Collections.Generic.List[string]]::new() }
$collected = [Collections.Generic.List[string]]::new()
foreach ($c in $CollectDirs) {
  $dir = Join-Path $Package $c.Dir
  if (-not (Test-Path -LiteralPath $dir -PathType Container)) { continue }
  $found = @(Get-ChildItem -LiteralPath $dir -Filter '*.dll' -File -Recurse:$c.Recurse | Sort-Object FullName)
  foreach ($f in $found) {
    $head = $null
    $fs = [IO.File]::OpenRead($f.FullName)
    try {
      $buf = [byte[]]::new(4096)
      $read = $fs.Read($buf, 0, 4096)
      $head = if ($read -eq 4096) { $buf } elseif ($read -gt 0) { $buf[0..($read - 1)] } else { [byte[]]@() }
    } finally {
      $fs.Dispose()
    }
    $machine = Get-PeMachine $head
    if ($machine -isnot [int]) { Stop-WithFail "cannot read the PE machine type of $($f.FullName): $machine" }
    $arch = switch ($machine) {
      0xAA64 { 'arm64' }
      0x8664 { 'x64' }
      0x14C { 'x86' }
      default {
        Stop-WithFail ('unsupported machine 0x{0:X} in {1}' -f $machine, $f.FullName)
      }
    }
    $byArch[$arch].Add($f.FullName)
    $collected.Add($f.FullName)
  }
}
if (-not $collected.Count) { Stop-WithFail "no DLL found in $Package (looked in: $(($CollectDirs | ForEach-Object { $_.Dir }) -join ', '))" }

$out.Add("package: $Package")
$out.Add("wdk: $($wdk.Version) ($($wdk.Tool))")
$out.Add("files: arm64=$($byArch['arm64'].Count) x64=$($byArch['x64'].Count) x86=$($byArch['x86'].Count)")
Write-SummaryLine "APIVALIDATOR: $($collected.Count) DLL(s), arm64=$($byArch['arm64'].Count) x64=$($byArch['x64'].Count) x86=$($byArch['x86'].Count)"

# 三个架构各一次调用，同时启动：各次调用的输入文件与清单互不相同，互不依赖，串行时总耗时是三次之和。
# 每次调用的输出各自收齐后再按 arm64、x64、x86 的固定次序解析与打印，日志与结果行的内容、次序同串行时一样。
$batches = @(foreach ($arch in @('arm64', 'x64', 'x86')) {
    if ($byArch[$arch].Count) {
      [pscustomobject]@{ Arch = $arch; Tool = $wdk.Tool
        Argv = [string[]](Get-ApiValidatorArgs $arch ([string[]]$byArch[$arch].ToArray()) $wdk.Xml) }
    }
  })
$runs = @{}
$batches | ForEach-Object -ThrottleLimit 3 -Parallel {
  $argv = $_.Argv
  $raw = @(& $_.Tool @argv 2>&1 | ForEach-Object { "$_" })
  [pscustomobject]@{ Arch = $_.Arch; Argv = $argv; Raw = $raw; Code = $LASTEXITCODE }
} | ForEach-Object { $runs[$_.Arch] = $_ }

$total = 0
$excepted = 0
$apiset = 0
$failedRows = [Collections.Generic.List[object]]::new()
foreach ($arch in @('arm64', 'x64', 'x86')) {
  $files = $byArch[$arch]
  if (-not $files.Count) { continue }
  if (-not $runs.ContainsKey($arch)) { Stop-WithFail "the $arch batch returned no result" }
  $argv = $runs[$arch].Argv
  $raw = @($runs[$arch].Raw)
  $code = $runs[$arch].Code
  $archLog = Join-Path $LogDir "apivalidator-$arch.txt"
  $head = @("# command: `"$($wdk.Tool)`" " + ($argv -join ' '), "# exit: $code")
  [IO.File]::WriteAllLines($archLog, [string[]]($head + $raw), $utf8)
  Write-SummaryLine "APIVALIDATOR: $arch batch exit $code, tool output in $archLog"

  $parsed = ConvertFrom-ApiValidatorOutput $raw
  $verdict = Get-ApiValidatorVerdict $parsed ([string[]]$files.ToArray()) $code
  foreach ($row in $verdict.Rows) {
    $total++
    $excepted += $row.Excepted
    $apiset += $row.Apiset
    $tag = if ($row.Ok) { 'ok' } else { 'FAIL' }
    Write-SummaryLine ("APIVAL {0} {1} errors={2} excepted={3} apiset={4} {5}" -f $row.Name, $arch, $row.Errors, $row.Excepted, $row.Apiset, $tag)
    foreach ($n in $row.ExceptNotes) { $out.Add("  excepted: $($row.Name) $n") }
    if (-not $row.Ok) {
      foreach ($r in $row.Reasons) { Write-SummaryLine "  $($row.Name): $r" }
      $failedRows.Add($row)
    }
  }
}

if ($failedRows.Count) {
  $first = $failedRows[0]
  Write-SummaryLine ("APIVALIDATOR FAIL files={0} failed={1} ({2}: {3})" -f $total, $failedRows.Count, $first.Name, $first.Reasons[0])
  [IO.File]::WriteAllLines($script:summaryLog, [string[]]$out, $utf8)
  exit 1
}
Write-SummaryLine ("APIVALIDATOR PASS files={0} excepted={1} apiset={2}" -f $total, $excepted, $apiset)
[IO.File]::WriteAllLines($script:summaryLog, [string[]]$out, $utf8)
exit 0
