# wsl-probe.ps1：在 Windows 宿主上运行 WSL 里的 dxgprobe，取回输出并给出结论。
# 为什么在宿主上跑：探针要 dlopen /usr/lib/wsl/lib/libdxcore.so，只能在来宾里执行。
# 为什么解析单独成纯函数：样例可以离线回放，自测不需要 WSL（见 tools\test\test-wsl.ps1）。
# 不装包、不改 WSL 配置、不碰开发板。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\wsl\wsl-probe.ps1 [-Distro <名>] -ProbeDir <目录> [-OutDir <目录>] [-Device] [-ExpectRk3588] [-DryRun] [-Sample <文件>]

.DESCRIPTION
  1. 查 wsl.exe，读 --status 与 -l -v（UTF-16LE），确认发行版在且是 WSL 2。
  2. 把 -ProbeDir 换成 WSL 路径，在发行版里运行 dxgprobe，标准输出与标准错误存到 -OutDir。
  3. ConvertFrom-DxgProbeOutput 解析探针输出，打 FAIL 行与末行 RESULT。
  -DryRun 只列命令；-Sample 只解析一份已存的输出，不碰 WSL。
  退出码：0 通过；1 判据不满足或探针退出码非 0；2 环境问题（没有 wsl.exe、发行版不在或不是 WSL 2、找不到探针）。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 不写时用 WSL 的缺省发行版
  [string]$Distro = '',
  # 放着 dxgprobe 的 Windows 目录。可以直接放 dxgprobe，也可以放 <架构>\dxgprobe
  [string]$ProbeDir = '',
  [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) 'wsl-probe'),
  [switch]$Device,
  # 要求探针报出本 GPU，并且带 Paravirtualized、驱动库目录在
  [switch]$ExpectRk3588,
  [switch]$DryRun,
  # 只解析这个文件里已存的探针输出
  [string]$Sample = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# WSL 2 的来宾与宿主同架构，按宿主架构选 <ProbeDir>\<架构>\dxgprobe。
function Get-HostArch {
  $arch = $env:PROCESSOR_ARCHITEW6432
  if (-not $arch) { $arch = $env:PROCESSOR_ARCHITECTURE }
  switch ($arch) {
    'AMD64' { return 'x86_64' }
    'ARM64' { return 'aarch64' }
    default { return '' }
  }
}

# 先找 -ProbeDir 下直接放的 dxgprobe（板上用法），再找 <架构>\dxgprobe（电脑上的构建产物）。
function Resolve-ProbePath([string]$Root, [string]$Arch) {
  $direct = Join-Path $Root 'dxgprobe'
  if (Test-Path -LiteralPath $direct -PathType Leaf) { return $direct }
  $archs = if ($Arch) { @($Arch) } else { @('x86_64', 'aarch64') }
  foreach ($a in $archs) {
    $p = Join-Path (Join-Path $Root $a) 'dxgprobe'
    if (Test-Path -LiteralPath $p -PathType Leaf) { return $p }
  }
  return $null
}

# 起一个 wsl.exe，按指定编码解出标准输出与标准错误。
# wsl.exe 自己的文字（--status、-l -v、错误信息）是 UTF-16LE；来宾里程序的输出是 UTF-8。
function Invoke-WslText {
  param(
    [string[]]$Arguments,
    [ValidateSet('utf16', 'utf8')][string]$Encoding
  )
  $psi = [Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = 'wsl.exe'
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  foreach ($a in $Arguments) { $psi.ArgumentList.Add($a) }
  $p = [Diagnostics.Process]::Start($psi)
  $outBuf = [IO.MemoryStream]::new()
  $errBuf = [IO.MemoryStream]::new()
  $tOut = $p.StandardOutput.BaseStream.CopyToAsync($outBuf)
  $tErr = $p.StandardError.BaseStream.CopyToAsync($errBuf)
  $p.WaitForExit()
  [void]$tOut.GetAwaiter().GetResult()
  [void]$tErr.GetAwaiter().GetResult()
  $outBytes = $outBuf.ToArray()
  $errBytes = $errBuf.ToArray()

  if ($Encoding -eq 'utf16') {
    $out = [Text.Encoding]::Unicode.GetString($outBytes)
    $err = [Text.Encoding]::Unicode.GetString($errBytes)
  } else {
    $out = [Text.UTF8Encoding]::new($false, $false).GetString($outBytes)
    $err = [Text.UTF8Encoding]::new($false, $false).GetString($errBytes)
    # 来宾里的程序写 UTF-8；wsl.exe 自己的错误信息仍可能是 UTF-16LE，解成 UTF-8 会留下 NUL。
    if ($out.IndexOf([char]0) -ge 0) { $out = [Text.Encoding]::Unicode.GetString($outBytes) }
    if ($err.IndexOf([char]0) -ge 0) { $err = [Text.Encoding]::Unicode.GetString($errBytes) }
  }
  return [pscustomobject]@{
    Exit = $p.ExitCode
    Out  = $out
    Err  = $err
  }
}

# `wsl.exe -l -v` 的表：名字里可能有空格，按两列以上的空白切。表头不是数据行。
function ConvertFrom-WslDistroList([string[]]$Lines) {
  $list = [System.Collections.Generic.List[object]]::new()
  foreach ($line in $Lines) {
    $m = [regex]::Match($line, '^\s*(\*)?\s*(.+?)\s{2,}(\S+)\s+(\d+)\s*$')
    if (-not $m.Success) { continue }
    $list.Add([pscustomobject]@{
      Name    = $m.Groups[2].Value.Trim()
      State   = $m.Groups[3].Value
      Version = [int]$m.Groups[4].Value
      Default = $m.Groups[1].Success
    })
  }
  return @($list)
}

# --status 的标签会随系统语言变，只取行末的版本号（1 或 2）。
function Get-WslStatusDefaultVersion([string]$Text) {
  foreach ($line in ($Text -split "\r?\n")) {
    $m = [regex]::Match($line, ':\s*([12])\s*$')
    if ($m.Success) { return [int]$m.Groups[1].Value }
  }
  return 0
}

# 纯函数：输入探针输出的行，回汇总。探针的每行格式见 reference.md 的"探针输出行"。
# -ProbeExit 给了就用进程退出码，否则用 RESULT 行里的 exit；两者都没有时为 -1。
function ConvertFrom-DxgProbeOutput {
  [CmdletBinding()]
  param(
    [AllowNull()][AllowEmptyCollection()][string[]]$Lines = @(),
    [Nullable[int]]$ProbeExit = $null
  )
  $result = @{}
  $dxg = 0
  $listedCount = -1
  $byIndex = @{}
  $adapters = [System.Collections.Generic.List[object]]::new()

  # 适配器的各行不全（某项查询失败时可能没有 LUID 行），缺的按序号补一个空对象。
  function Get-Adapter([int]$Index) {
    if (-not $byIndex.ContainsKey($Index)) {
      $a = [pscustomobject]@{
        Index              = $Index
        Luid               = ''
        LuidHigh           = [uint32]0
        LuidLow            = [uint32]0
        Sources            = 0
        TypeValue          = [uint32]0
        TypeBits           = @()
        Paravirt           = $false
        Render             = $false
        Rk3588             = 0
        DriverStorePresent = $null
        DriverStoreFrom    = ''
        DriverStoreVia     = ''
      }
      $byIndex[$Index] = $a
      $adapters.Add($a)
    }
    return $byIndex[$Index]
  }

  foreach ($raw in $Lines) {
    if ($null -eq $raw) { continue }
    $line = ([string]$raw).TrimEnd([char]13, [char]10)

    if ($line -match '^PROBE dxg=/dev/dxg (present|absent)$') {
      $dxg = if ($Matches[1] -eq 'present') { 1 } else { 0 }
    } elseif ($line -match '^ADAPTERS count=(\d+)$') {
      $listedCount = [int]$Matches[1]
    } elseif ($line -match '^ADAPTER (\d+) LUID=(0x[0-9A-Fa-f]+):(0x[0-9A-Fa-f]+) sources=(\d+)$') {
      $a = Get-Adapter ([int]$Matches[1])
      $a.Luid = "$($Matches[2]):$($Matches[3])"
      $a.LuidHigh = [Convert]::ToUInt32($Matches[2].Substring(2), 16)
      $a.LuidLow = [Convert]::ToUInt32($Matches[3].Substring(2), 16)
      $a.Sources = [int]$Matches[4]
    } elseif ($line -match '^ADAPTER (\d+) (?:LUID=\S+ )?ADAPTERTYPE nt=0x[0-9A-Fa-f]+(?: value=0x([0-9A-Fa-f]+) bits=(\S+))?$') {
      $a = Get-Adapter ([int]$Matches[1])
      # 查询失败的行没有 value 与 bits，保留默认值（类型位全是 0）。
      if ($Matches.ContainsKey(2) -and $Matches.ContainsKey(3)) {
        $a.TypeValue = [Convert]::ToUInt32($Matches[2], 16)
        $bits = @()
        if ($Matches[3] -ne '-') { $bits = @($Matches[3] -split ',') }
        $a.TypeBits = $bits
        $a.Paravirt = $bits -contains 'Paravirtualized'
        $a.Render = $bits -contains 'RenderSupported'
      }
    } elseif ($line -match '^ADAPTER (\d+) (?:LUID=\S+ )?DRIVERSTOREDIR present=([01]) from=(\S+) via="(.*)"$') {
      $a = Get-Adapter ([int]$Matches[1])
      $a.DriverStorePresent = [int]$Matches[2]
      $a.DriverStoreFrom = $Matches[3]
      $a.DriverStoreVia = $Matches[4]
    } elseif ($line -match '^ADAPTER (\d+) (?:LUID=\S+ )?RK3588 match=([01])$') {
      $a = Get-Adapter ([int]$Matches[1])
      $a.Rk3588 = [int]$Matches[2]
    } elseif ($line -match '^RESULT (.+)$') {
      $fields = $Matches[1]
      foreach ($pair in ($fields -split ' ')) {
        if ($pair -match '^([a-z0-9_]+)=(-?\d+)$') {
          $key = $Matches[1]
          $result[$key] = [int]$Matches[2]
        }
      }
    }
  }

  $sorted = @($adapters | Sort-Object Index)
  $count = if ($listedCount -ge 0) { $listedCount } else { $sorted.Count }
  if ($result.ContainsKey('adapters')) { $count = $result['adapters'] }
  $rkCount = @($sorted | Where-Object { $_.Rk3588 -eq 1 }).Count
  if ($result.ContainsKey('rk3588')) { $rkCount = $result['rk3588'] }
  if ($result.ContainsKey('dxg')) { $dxg = $result['dxg'] }
  $lib = if ($result.ContainsKey('libdxcore')) { $result['libdxcore'] } else { 0 }
  $exit = -1
  if ($result.ContainsKey('exit')) { $exit = $result['exit'] }
  if ($null -ne $ProbeExit) { $exit = [int]$ProbeExit }

  $pv = @($sorted | Where-Object { $_.Rk3588 -eq 1 }) | Select-Object -First 1
  $paravirt = if ($null -ne $pv -and $pv.Paravirt) { 1 } else { 0 }
  $driverStore = 'n/a'
  if ($null -ne $pv) {
    if ($null -ne $pv.DriverStorePresent -and $pv.DriverStorePresent -eq 1) { $driverStore = 'ok' } else { $driverStore = 'missing' }
  }

  return [pscustomobject]@{
    Dxg            = $dxg
    LibDxcore      = $lib
    AdapterCount   = $count
    Rk3588Count    = $rkCount
    ProbeExit      = $exit
    HasResult      = $result.ContainsKey('exit')
    Adapters       = $sorted
    Rk3588Adapter  = $pv
    Paravirt       = $paravirt
    DriverStore    = $driverStore
  }
}

function Write-ProbeResultLine {
  param(
    [string]$WslState, [string]$DistroName, [int]$Dxg, [int]$Adapters,
    [int]$Rk3588, [int]$Paravirt, [string]$DriverStore, [int]$ProbeExit, [int]$Code
  )
  [Console]::WriteLine("RESULT wsl=$WslState distro=$DistroName dxg=$Dxg adapters=$Adapters rk3588=$Rk3588 paravirt=$Paravirt driverstore=$DriverStore probe_exit=$ProbeExit exit=$Code")
}

# 打判据的 FAIL 行与末行 RESULT，返回脚本退出码。
function Write-ProbeVerdict {
  param(
    [Parameter(Mandatory = $true)]$Summary,
    [bool]$ExpectRk3588 = $false,
    [string]$WslState = 'present',
    [string]$DistroName = '-'
  )
  $code = 0
  if ($Summary.ProbeExit -ne 0) {
    [Console]::WriteLine("FAIL probe exit=$($Summary.ProbeExit)")
    $code = 1
  }
  if ($ExpectRk3588) {
    # 以解析到的适配器为准：RESULT 行的计数与适配器行不一致时也不越界。
    $a = $Summary.Rk3588Adapter
    if ($null -eq $a) {
      [Console]::WriteLine("FAIL rk3588 missing adapters=$($Summary.AdapterCount)")
      $code = 1
    } else {
      if ($Summary.Paravirt -ne 1) {
        [Console]::WriteLine("FAIL paravirt missing adapter=$($a.Index) LUID=$($a.Luid) value=0x$('{0:X8}' -f $a.TypeValue)")
        $code = 1
      }
      if ($Summary.DriverStore -ne 'ok') {
        $present = if ($null -eq $a.DriverStorePresent) { 'n/a' } else { $a.DriverStorePresent }
        [Console]::WriteLine("FAIL driverstore missing adapter=$($a.Index) LUID=$($a.Luid) present=$present from=$($a.DriverStoreFrom) via=`"$($a.DriverStoreVia)`"")
        $code = 1
      }
    }
  }
  Write-ProbeResultLine -WslState $WslState -DistroName $DistroName -Dxg $Summary.Dxg `
    -Adapters $Summary.AdapterCount -Rk3588 $Summary.Rk3588Count -Paravirt $Summary.Paravirt `
    -DriverStore $Summary.DriverStore -ProbeExit $Summary.ProbeExit -Code $code
  return $code
}

$arch = Get-HostArch

if ($DryRun) {
  $d = if ($Distro) { $Distro } else { '<default>' }
  $pd = if ($ProbeDir) { [IO.Path]::GetFullPath($ProbeDir) } else { '<ProbeDir>' }
  # 与实跑用同一套解析：只在本地文件系统上找，不碰 WSL。
  $found = if ($ProbeDir) { Resolve-ProbePath -Root $pd -Arch $arch } else { $null }
  $plannedProbe = if ($found) { $found } elseif ($arch) { Join-Path $pd "$arch\dxgprobe" } else { Join-Path $pd '<arch>\dxgprobe' }
  $deviceArg = if ($Device) { ' -device' } else { '' }
  [Console]::WriteLine('CMD wsl.exe --status')
  [Console]::WriteLine('CMD wsl.exe -l -v')
  [Console]::WriteLine("CMD wsl.exe -d $d --exec wslpath -a -u $plannedProbe")
  [Console]::WriteLine("CMD wsl.exe -d $d --exec $plannedProbe$deviceArg")
  [Console]::WriteLine('DONE wsl-probe dry-run')
  exit 0
}

if ($Sample) {
  $samplePath = [IO.Path]::GetFullPath($Sample)
  if (-not (Test-Path -LiteralPath $samplePath -PathType Leaf)) {
    [Console]::WriteLine("FAIL sample=$samplePath reason=not-found")
    Write-ProbeResultLine -WslState 'sample' -DistroName '-' -Dxg 0 -Adapters 0 -Rk3588 0 -Paravirt 0 `
      -DriverStore 'n/a' -ProbeExit -1 -Code 2
    exit 2
  }
  $sampleLines = @([IO.File]::ReadAllLines($samplePath))
  $summary = ConvertFrom-DxgProbeOutput -Lines $sampleLines
  [Console]::WriteLine("PROBE sample=$samplePath lines=$($sampleLines.Count)")
  exit (Write-ProbeVerdict -Summary $summary -ExpectRk3588:$ExpectRk3588 -WslState 'sample' -DistroName '-')
}

if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
  [Console]::WriteLine('FAIL wsl.exe not found')
  Write-ProbeResultLine -WslState 'absent' -DistroName '-' -Dxg 0 -Adapters 0 -Rk3588 0 -Paravirt 0 `
    -DriverStore 'n/a' -ProbeExit -1 -Code 2
  exit 2
}
[Console]::WriteLine("PROBE wsl=present path=$((Get-Command wsl.exe).Source)")

$status = Invoke-WslText -Arguments @('--status') -Encoding 'utf16'
$list = Invoke-WslText -Arguments @('-l', '-v') -Encoding 'utf16'
$distros = @(ConvertFrom-WslDistroList -Lines @($list.Out -split "\r?\n"))
$defaultRow = @($distros | Where-Object { $_.Default }) | Select-Object -First 1
$defaultName = if ($null -ne $defaultRow) { $defaultRow.Name } else { '-' }
$defaultVersion = Get-WslStatusDefaultVersion -Text $status.Out
if ($defaultVersion -eq 0 -and $null -ne $defaultRow) { $defaultVersion = $defaultRow.Version }
[Console]::WriteLine("PROBE wsl-status default_distro=$defaultName default_version=$defaultVersion")

if ($list.Exit -ne 0) {
  [Console]::WriteLine('PROBE wsl-list distro=- state=- version=- default=0')
  [Console]::WriteLine("FAIL wsl-list exit=$($list.Exit)")
  Write-ProbeResultLine -WslState 'present' -DistroName '-' -Dxg 0 -Adapters 0 -Rk3588 0 -Paravirt 0 `
    -DriverStore 'n/a' -ProbeExit -1 -Code 2
  exit 2
}

$want = if ($Distro) { $Distro } else { $defaultName }
$selected = @($distros | Where-Object { $_.Name -eq $want }) | Select-Object -First 1
if ($null -eq $selected) {
  [Console]::WriteLine("PROBE wsl-list distro=$want state=- version=- default=0")
  [Console]::WriteLine("FAIL distro=$want reason=not-found")
  Write-ProbeResultLine -WslState 'present' -DistroName $want -Dxg 0 -Adapters 0 -Rk3588 0 -Paravirt 0 `
    -DriverStore 'n/a' -ProbeExit -1 -Code 2
  exit 2
}
$isDefault = if ($selected.Default) { 1 } else { 0 }
[Console]::WriteLine("PROBE wsl-list distro=$($selected.Name) state=$($selected.State) version=$($selected.Version) default=$isDefault")
if ($selected.Version -ne 2) {
  [Console]::WriteLine("FAIL distro=$($selected.Name) version=$($selected.Version) reason=not-wsl2")
  Write-ProbeResultLine -WslState 'present' -DistroName $selected.Name -Dxg 0 -Adapters 0 -Rk3588 0 -Paravirt 0 `
    -DriverStore 'n/a' -ProbeExit -1 -Code 2
  exit 2
}

if (-not $ProbeDir) {
  [Console]::WriteLine('FAIL probe reason=probe-dir-not-given')
  Write-ProbeResultLine -WslState 'present' -DistroName $selected.Name -Dxg 0 -Adapters 0 -Rk3588 0 -Paravirt 0 `
    -DriverStore 'n/a' -ProbeExit -1 -Code 2
  exit 2
}
$probeWin = Resolve-ProbePath -Root ([IO.Path]::GetFullPath($ProbeDir)) -Arch $arch
if ($null -eq $probeWin) {
  [Console]::WriteLine("FAIL probe dir=$([IO.Path]::GetFullPath($ProbeDir)) arch=$arch reason=not-found")
  Write-ProbeResultLine -WslState 'present' -DistroName $selected.Name -Dxg 0 -Adapters 0 -Rk3588 0 -Paravirt 0 `
    -DriverStore 'n/a' -ProbeExit -1 -Code 2
  exit 2
}
[Console]::WriteLine("PROBE probe arch=$arch path=$probeWin")

$conv = Invoke-WslText -Arguments @('-d', $selected.Name, '--exec', 'wslpath', '-a', '-u', $probeWin) -Encoding 'utf8'
$wslProbe = $conv.Out.Trim()
if ($conv.Exit -ne 0 -or -not $wslProbe) {
  [Console]::WriteLine("FAIL wslpath path=$probeWin exit=$($conv.Exit)")
  Write-ProbeResultLine -WslState 'present' -DistroName $selected.Name -Dxg 0 -Adapters 0 -Rk3588 0 -Paravirt 0 `
    -DriverStore 'n/a' -ProbeExit -1 -Code 2
  exit 2
}
[Console]::WriteLine("PROBE probe-wsl path=$wslProbe")

$runArgs = @('-d', $selected.Name, '--exec', $wslProbe)
if ($Device) { $runArgs += '-device' }
$run = Invoke-WslText -Arguments $runArgs -Encoding 'utf8'

$fullOut = [IO.Path]::GetFullPath($OutDir)
New-Item -ItemType Directory -Force -Path $fullOut | Out-Null
$stdoutFile = Join-Path $fullOut 'probe-stdout.txt'
$stderrFile = Join-Path $fullOut 'probe-stderr.txt'
[IO.File]::WriteAllText($stdoutFile, $run.Out, [Text.UTF8Encoding]::new($false))
[IO.File]::WriteAllText($stderrFile, $run.Err, [Text.UTF8Encoding]::new($false))
$deviceFlag = if ($Device) { 1 } else { 0 }
[Console]::WriteLine("PROBE run exit=$($run.Exit) device=$deviceFlag stdout=$stdoutFile stderr=$stderrFile")

$runLines = @($run.Out -split "\r?\n")
$summary = ConvertFrom-DxgProbeOutput -Lines $runLines -ProbeExit $run.Exit
exit (Write-ProbeVerdict -Summary $summary -ExpectRk3588:$ExpectRk3588 -WslState 'present' -DistroName $selected.Name)
