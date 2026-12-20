# d11-opt-regress.ps1：D3D11 可选能力中模块（D11-OPT）的完整回归。
# 在开发板上一次运行完六组：-opt -tile、-rep -fmt -f111、-cs -uav -sm5 -pipe、d3d11probe、
# kmtsmoke -UpdateVa、dwm 与内核日志。全部离屏，不建窗口。判据见
# docs/d3d11/validation/regression/README.md 的"中模块的完整回归"。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  在开发板上运行 D11-OPT 的完整回归：三架构的 -opt -tile 与 -rep -fmt -f111、
  ARM64 的 -cs -uav -sm5 -pipe、d3d11probe 缺省套与 -d3d111、kmtsmoke -UpdateVa、
  dwm 的用户态驱动日志与内核日志。每步 PASS/FAIL/INFO 写日志，退出码 = 失败步数。

.DESCRIPTION
  探针进程设 RK_UMD_FL11=1 与 RK_UMD_ALLOW=fl11probe.exe；d3d11probe 那两步清掉
  RK_UMD_FL11 与 RK_UMD_FL111，按缺省功能等级判。所有探针与 kmtsmoke 都离屏运行，不建窗口。
  第 1～3 组都不允许 SKIP（第 1 组也不再有 opt_vprt_ds 的例外：曲面细分已建成，见
  docs/d3d11/optional/vp-rt-index/board-checks.psd1 的 opt 切片 pass=26 fail=0 skip=0），第 2 组判
  skip=0，第 3 组也要求无 SKIP（比任务单的 fail=0 更严），
  第 4 组按 d3d11probe 的 RESULT 判 fail=0 与 fl。
  第 1 组的 tile_mips 与 WARP 参照侧有关：探针在参照侧平铺档为 0 时记 SKIP。
  本机 x64 WARP 报 TiledResourcesTier=2、tile_mips PASS；板上 WARP 参照侧必须
  报 Tier 1（或更高），否则 tile_mips 记 SKIP 并判该组失败。
  dwm 那份日志取 C:\rock5t\tmp\d3d10umd-<dwm pid>.log，按最后一个 dwm 段落判
  Interface=0x000b0027 与类型 136 的应答行；找不到当前 dwm 进程号的日志时扫
  UmdLogDir 下每个 d3d10umd-*.log 的全文找 dwm 段落头。
  内核日志比较运行前后的 E 行种类，出现新的种类判失败；运行前后按文件的创建
  时间与长度判断是否轮转，轮转时重取基线并只比较轮转后的行（轮转前的 E 行不比较）。

.PARAMETER Package
  驱动包目录（缺省脚本所在目录）。ARM64 探针在包根，x64 / x86 在 probe-x64\ 与 probe-x86\。

.PARAMETER GpuRoot
  板上工作目录（缺省 C:\rock5t\gpu）。工具与内核日志的备用位置、日志目录的缺省父目录。

.PARAMETER ExpectFl
  d3d11probe 缺省套与 -d3d111 期望的功能等级。不给时按板上的两份功能等级关闭文件取当前
  缺省档：C:\rock5t\rk_umd_fl11_off.txt 在时 10_1，C:\rock5t\rk_umd_fl111_off.txt 在时
  11_0（两份都在时前者起作用），都不在时 11_1。

.PARAMETER Fl11probeArm64 / Fl11probeX64 / Fl11probeX86 / D3d11probe / Kmtsmoke
  覆盖工具路径；不给时按 Package 与 GpuRoot 的约定位置查找。

.PARAMETER KernelLog
  内核日志路径（缺省 <GpuRoot>\logs\rk3588gpu-kernel.log）。

.PARAMETER UmdLogDir
  用户态驱动日志目录（缺省 C:\rock5t\tmp）。

.PARAMETER LogDir
  本次回归的日志目录（缺省 <GpuRoot>\logs\d11-opt-regress-<时间>）。

.PARAMETER TimeoutSec
  每次外部程序的超时秒数（缺省 180）。到时间结束它并记 FAIL。

.PARAMETER WithTess
  曲面细分已通过时给 -cs -uav -sm5 -pipe 这一步加 -tess。

.PARAMETER DryRun
  只打印六步计划与判据，不运行任何程序、不建目录、不写文件，退出码 0。
#>
# 文档：D11-VAL-REG
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Package = $PSScriptRoot,
  [string]$GpuRoot = 'C:\rock5t\gpu',
  [string]$ExpectFl = '',
  [string]$Fl11probeArm64 = '',
  [string]$Fl11probeX64 = '',
  [string]$Fl11probeX86 = '',
  [string]$D3d11probe = '',
  [string]$Kmtsmoke = '',
  [string]$KernelLog = '',
  [string]$UmdLogDir = 'C:\rock5t\tmp',
  [string]$LogDir = '',
  [ValidateRange(10, 3600)][int]$TimeoutSec = 180,
  [switch]$WithTess,
  [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
if (-not $LogDir) { $LogDir = Join-Path $GpuRoot "logs\d11-opt-regress-$stamp" }
if (-not $KernelLog) { $KernelLog = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log' }
# 当前缺省档：两份功能等级关闭文件按用户态驱动的读法取（只看存在且不是目录），
# 退到 10_1 的那份先判；D3D11.1 接口那一步按同一口径核对。DLL 同目录的两份
# 关闭文件这里看不到，板上用到时给 -ExpectFl。
if (-not $ExpectFl) {
  $ExpectFl = if (Test-Path -LiteralPath 'C:\rock5t\rk_umd_fl11_off.txt' -PathType Leaf) { '10_1' } elseif (Test-Path -LiteralPath 'C:\rock5t\rk_umd_fl111_off.txt' -PathType Leaf) { '11_0' } else { '11_1' }
}
$script:Results = [Collections.Generic.List[object]]::new()
$script:Fails = 0
$script:StepNo = 0
$script:SummaryPath = $null

function Say([string]$s = '') {
  [Console]::Out.WriteLine($s); [Console]::Out.Flush()
  if ($script:SummaryPath) { try { [IO.File]::AppendAllText($script:SummaryPath, $s + "`n", $Utf8) } catch { } }
}
# 一步的登记与判定：$Ok 为 $null → INFO；true/false → PASS/FAIL。
function Record([string]$Name, $Ok, [string]$Note = '') {
  $script:StepNo++
  $v = if ($null -eq $Ok) { 'INFO' } elseif ($Ok) { 'PASS' } else { 'FAIL' }
  if ($Ok -eq $false) { $script:Fails++ }
  $script:Results.Add([pscustomobject]@{ No = $script:StepNo; Name = $Name; Result = $v; Note = $Note })
  Say ("  [{0}] {1} — {2}" -f $v, $Name, $Note)
}
function Short([string]$s, [int]$n = 200) { if ($s.Length -le $n) { $s } else { $s.Substring(0, $n) + '…' } }
# 工具查找：先看显式路径，再看包目录，最后看 <GpuRoot>\tools\ 下的同名相对路径。
function Resolve-Tool([string]$Given, [string]$PackageRelative, [string]$GpuRootRelative) {
  if ($Given) { return $Given }
  foreach ($p in @((Join-Path $Package $PackageRelative), (Join-Path (Join-Path $GpuRoot 'tools') $GpuRootRelative))) {
    if ($p -and (Test-Path -LiteralPath $p)) { return $p }
  }
  return ''
}
# 起一个外部程序，逐行打屏并存档；有超时。ClearEnv 先删环境变量，SetEnv 再设。
function Invoke-Exe([string]$Exe, [string[]]$ArgList, [string]$SaveTo, [string[]]$ClearEnv = @(), [hashtable]$SetEnv = @{}) {
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $Utf8
  foreach ($k in $ClearEnv) { [void]$psi.Environment.Remove($k) }
  foreach ($k in $SetEnv.Keys) { $psi.Environment[$k] = [string]$SetEnv[$k] }
  $out = [Collections.Generic.List[string]]::new()
  $p = [Diagnostics.Process]::Start($psi)
  $errTask = $p.StandardError.ReadToEndAsync()
  $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSec)
  $timedOut = $false
  $exitedAt = $null
  $pending = $p.StandardOutput.ReadLineAsync()
  while ($true) {
    if ($pending.Wait(500)) {
      $l = $pending.Result
      if ($null -eq $l) { break }
      $out.Add($l); Say "    | $l"
      $pending = $p.StandardOutput.ReadLineAsync()
      continue
    }
    if ($p.HasExited) {
      # 父进程退了但管道还被（挂住的）子进程占着：再等 5 s 就不等了。
      if ($null -eq $exitedAt) { $exitedAt = [DateTime]::UtcNow } elseif (([DateTime]::UtcNow - $exitedAt).TotalSeconds -ge 5) { break }
    }
    if ([DateTime]::UtcNow -ge $deadline) { $timedOut = $true; break }
  }
  if ($timedOut) {
    Say "    ! $(Split-Path -Leaf $Exe) $($ArgList -join ' ') still running after $TimeoutSec s: terminating it"
    try { $p.Kill($true) } catch { Say "    ! kill failed: $($_.Exception.Message)" }
  }
  [void]$p.WaitForExit(10000)
  $code = if ($p.HasExited) { $p.ExitCode } else { -1 }
  if ($errTask.Wait(1000) -and $errTask.Result) {
    foreach ($l in ($errTask.Result -split "`r?`n")) { if ($l) { $out.Add($l); Say "    ! $l" } }
  }
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, [string[]]$out, $Utf8) }
  return [pscustomobject]@{ Code = $code; Lines = $out.ToArray(); TimedOut = $timedOut }
}
function Get-ResultLine([string[]]$Lines) {
  $res = @($Lines | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  if ($res.Count) { return [string]$res[0] }
  return ''
}
function Get-SkipNames([string[]]$Lines) {
  return @($Lines | Where-Object { $_ -match '^TEST\s+(\S+)\s+SKIP\b' } | ForEach-Object { [regex]::Match($_, '^TEST\s+(\S+)\s+SKIP\b').Groups[1].Value })
}
# 探针判据：RESULT fail=0；WantFl 非空时另判 fl=<WantFl>；RequireSkipZero 时判 skip=0，
# 否则只许 AllowSkip 里的项 SKIP，其余 SKIP 判失败。
function Get-ProbeVerdict([string[]]$Lines, [string]$WantFl, [string[]]$AllowSkip = @(), [switch]$RequireSkipZero) {
  $res = Get-ResultLine $Lines
  if (-not $res) { return [pscustomobject]@{ Ok = $false; Note = 'no RESULT line' } }
  $ok = $res -match 'fail=0'
  if ($WantFl) { $ok = $ok -and ($res -match ('fl=' + [regex]::Escape($WantFl) + '\b')) }
  $skips = @(Get-SkipNames $Lines)
  $unwanted = @($skips | Where-Object { $AllowSkip -notcontains $_ })
  if ($RequireSkipZero) { $ok = $ok -and ($res -match 'skip=0\b') }
  else { $ok = $ok -and ($unwanted.Count -eq 0) }
  $note = "last RESULT: $(Short $res 110)"
  if ($skips.Count) { $note += "; SKIP: $($skips -join ', ')" }
  if ($unwanted.Count) { $note += "; SKIP not allowed: $($unwanted -join ', ')" }
  return [pscustomobject]@{ Ok = [bool]$ok; Note = $note }
}
function Get-D3d11Verdict([string[]]$Lines, [string]$WantFl) {
  $res = Get-ResultLine $Lines
  if (-not $res) { return [pscustomobject]@{ Ok = $false; Note = 'no RESULT line' } }
  $ok = ($res -match 'fail=0') -and ($res -match ('fl=' + [regex]::Escape($WantFl) + '\b'))
  return [pscustomobject]@{ Ok = [bool]$ok; Note = "last RESULT: $(Short $res 110)" }
}
function Get-UpdateVaVerdict([string[]]$Lines) {
  $tests = @($Lines | Where-Object { $_ -match '^TEST updva_\S+\s+PASS\b' })
  $bad = @($Lines | Where-Object { $_ -match '^TEST updva_\S+\s+FAIL\b' })
  $res = Get-ResultLine $Lines
  $ok = ($bad.Count -eq 0) -and ($tests.Count -eq 6) -and ($res -match '^RESULT PASS mode=updateva fails=0')
  $note = "TEST updva_* PASS x$($tests.Count), FAIL x$($bad.Count); last RESULT: $(Short $res 110)"
  if ($bad.Count) { $note += "; first FAIL: $(Short $bad[0] 110)" }
  return [pscustomobject]@{ Ok = [bool]$ok; Note = $note }
}
# 内核日志的 E 行种类：去掉十六进制与十进制数字，避免同一类错误因地址或计数不同算成新种类。
function Get-EKinds([string[]]$Lines) {
  $set = [Collections.Generic.HashSet[string]]::new()
  foreach ($l in $Lines) {
    if ($l -match '\] E (.*)$') {
      $m = $Matches[1]
      $m = $m -replace '0x[0-9a-fA-F]+', '0x#'
      $m = $m -replace '\b\d+\b', '#'
      [void]$set.Add($m)
    }
  }
  return @($set | Sort-Object)
}
# 取日志里最后一个指定进程的段落；没有段落头时返回空。
function Get-LastProcessSection([string[]]$Lines, [string]$ProcessPattern) {
  $start = -1
  for ($i = 0; $i -lt $Lines.Count; $i++) {
    if ($Lines[$i] -match '^=== d3d10umd .* process (.+)$' -and $Matches[1] -match $ProcessPattern) { $start = $i }
  }
  if ($start -lt 0) { return @() }
  $end = $Lines.Count
  for ($j = $start + 1; $j -lt $Lines.Count; $j++) {
    if ($Lines[$j] -match '^=== d3d10umd ') { $end = $j; break }
  }
  return @($Lines[$start..($end - 1)])
}
# dwm 的用户态驱动日志：先按当前 dwm 进程号找，找不到再按段落头的 process dwm 找。
function Get-DwmLogPath {
  $candidates = [Collections.Generic.List[object]]::new()
  foreach ($p in @(Get-Process -Name dwm -ErrorAction SilentlyContinue)) {
    $path = Join-Path $UmdLogDir "d3d10umd-$($p.Id).log"
    if (Test-Path -LiteralPath $path) { $candidates.Add((Get-Item -LiteralPath $path)) }
  }
  if (-not $candidates.Count -and (Test-Path -LiteralPath $UmdLogDir)) {
    foreach ($f in @(Get-ChildItem -LiteralPath $UmdLogDir -Filter 'd3d10umd-*.log' -File -ErrorAction SilentlyContinue)) {
      # 回退时扫整个文件（-List 命中第一处就停），不能只看末尾几十行：dwm 段落头可能更早。
      $hit = Select-String -LiteralPath $f.FullName -Pattern '^=== d3d10umd .* process dwm(\.exe)?$' -List -ErrorAction SilentlyContinue
      if ($hit) { $candidates.Add($f) }
    }
  }
  if ($candidates.Count) { return ($candidates | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName }
  return ''
}

if ($DryRun) {
  Say 'D11 optional-capability regression (dry run)'
  Say "  package: $Package"
  Say "  gpu root: $GpuRoot"
  Say "  log dir: $LogDir"
  Say '  1  fl11probe -opt -tile -fl 11_1 (ARM64, x64, x86) -> RESULT fail=0, fl=11_1, skip=0'
  Say '  2  fl11probe -rep -fmt -f111 -fl 11_1 (ARM64, x64, x86) -> RESULT fail=0, skip=0'
  Say '  3  fl11probe -cs -uav -sm5 -pipe (ARM64) -> RESULT fail=0; add -tess with -WithTess'
  Say "  4  d3d11probe default suite and -d3d111 (ARM64) -> RESULT fail=0, fl=$ExpectFl"
  Say '  5  kmtsmoke-arm64.exe -UpdateVa -> six TEST updva_* PASS, RESULT PASS mode=updateva fails=0'
  Say '  6  dwm UMD log: Interface=0x000b0027 and GetCaps type=136 w0=0x1; kernel log: no new E line kinds'
  Say 'RESULT: DRYRUN'
  exit 0
}

New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$script:SummaryPath = Join-Path $LogDir "d11-opt-regress-$stamp.txt"
Say 'D11 optional-capability regression'
Say "  package: $Package"
Say "  gpu root: $GpuRoot"
Say "  log dir: $LogDir"
Say "  kernel log: $KernelLog"
Say "  expect feature level (d3d11probe): $ExpectFl"

$Fl11Arm = Resolve-Tool $Fl11probeArm64 'fl11probe.exe' 'fl11probe.exe'
$Fl11X64 = Resolve-Tool $Fl11probeX64 'probe-x64\fl11probe.exe' 'probe-x64\fl11probe.exe'
$Fl11X86 = Resolve-Tool $Fl11probeX86 'probe-x86\fl11probe.exe' 'probe-x86\fl11probe.exe'
$D3d11 = Resolve-Tool $D3d11probe 'probe-x86\d3d11probe.exe' 'd3d11probe.exe'
$KmtsmokeExe = Resolve-Tool $Kmtsmoke 'kmtsmoke-arm64.exe' 'kmtsmoke-arm64.exe'
$missing = @()
if (-not $Fl11Arm) { $missing += 'ARM64 fl11probe' }
if (-not $Fl11X64) { $missing += 'x64 fl11probe' }
if (-not $Fl11X86) { $missing += 'x86 fl11probe' }
if (-not $D3d11) { $missing += 'd3d11probe' }
if (-not $KmtsmokeExe) { $missing += 'kmtsmoke-arm64.exe' }
if ($missing.Count) {
  Record 'precheck (tools)' $false "missing: $($missing -join ', ')"
} else {
  Record 'precheck (tools)' $true 'all tools found'
}

# 内核日志的 E 行种类基线：回归运行完再取一次，出现新的种类判失败。运行前后记下
# 文件的创建时间与长度：轮转或截断时旧基线失效，按新文件重取基线（只比较轮转后的行）。
$eBefore = @()
$kernelBefore = $null
if (Test-Path -LiteralPath $KernelLog) {
  $kf = Get-Item -LiteralPath $KernelLog
  $kernelBefore = [pscustomobject]@{
    CreationTimeUtc = $kf.CreationTimeUtc
    Length = $kf.Length
  }
  $eBefore = @(Get-EKinds @(Get-Content -LiteralPath $KernelLog -ErrorAction SilentlyContinue))
}

$probeEnv = @{ RK_UMD_FL11 = '1'; RK_UMD_ALLOW = 'fl11probe.exe' }
$archs = @(
  [pscustomobject]@{ Name = 'ARM64'; Exe = $Fl11Arm },
  [pscustomobject]@{ Name = 'x64'; Exe = $Fl11X64 },
  [pscustomobject]@{ Name = 'x86'; Exe = $Fl11X86 }
)

Say ''
Say '=== 1. fl11probe -opt -tile -fl 11_1 (ARM64, x64, x86)'
foreach ($a in $archs) {
  if (-not $a.Exe) { Record "fl11probe -opt -tile ($($a.Name))" $false 'probe not found'; continue }
  $r = Invoke-Exe $a.Exe @('-opt', '-tile', '-fl', '11_1') (Join-Path $LogDir "fl11probe-opt-tile-$($a.Name).txt") -SetEnv $probeEnv
  # tile_mips 与 WARP 参照侧有关：参照侧平铺档为 0 时探针记 SKIP。本机 x64 WARP 报
  # TiledResourcesTier=2、tile_mips PASS；板上 WARP 参照侧必须报 Tier 1 或更高，否则
  # 这一项 SKIP 会让本组失败。不把 tile_mips 加进允许名单，避免掩盖被测侧 Tier 0。
  # opt_vprt_ds 的 SKIP 例外也已删：曲面细分已建成，依据 docs/d3d11/optional/vp-rt-index/board-checks.psd1
  # 的 opt 切片（三个架构 RESULT pass=26 fail=0 skip=0），本组与第 2、3 组一样要求 skip=0。
  $v = Get-ProbeVerdict $r.Lines '11_1' @() -RequireSkipZero
  $note = if ($r.TimedOut) { "HUNG: killed after $TimeoutSec s" } else { $v.Note }
  Record "fl11probe -opt -tile ($($a.Name))" $(if ($r.TimedOut) { $false } else { $v.Ok }) $note
}

Say ''
Say '=== 2. fl11probe -rep -fmt -f111 -fl 11_1 (ARM64, x64, x86)'
foreach ($a in $archs) {
  if (-not $a.Exe) { Record "fl11probe -rep -fmt -f111 ($($a.Name))" $false 'probe not found'; continue }
  $r = Invoke-Exe $a.Exe @('-rep', '-fmt', '-f111', '-fl', '11_1') (Join-Path $LogDir "fl11probe-rep-fmt-f111-$($a.Name).txt") -SetEnv $probeEnv
  $v = Get-ProbeVerdict $r.Lines '11_1' @() -RequireSkipZero
  $note = if ($r.TimedOut) { "HUNG: killed after $TimeoutSec s" } else { $v.Note }
  Record "fl11probe -rep -fmt -f111 ($($a.Name))" $(if ($r.TimedOut) { $false } else { $v.Ok }) $note
}

Say ''
Say '=== 3. fl11probe -cs -uav -sm5 -pipe (ARM64)'
if (-not $Fl11Arm) {
  Record 'fl11probe -cs -uav -sm5 -pipe (ARM64)' $false 'probe not found'
} else {
  $args3 = @('-cs', '-uav', '-sm5', '-pipe')
  if ($WithTess) { $args3 += '-tess' }
  $r = Invoke-Exe $Fl11Arm $args3 (Join-Path $LogDir 'fl11probe-cs-uav-sm5-pipe.txt') -SetEnv $probeEnv
  # 第 3 组也要求无 SKIP（AllowSkip 为空），比任务单的 fail=0 更严：没跑到的项不算通过。
  $v = Get-ProbeVerdict $r.Lines '' @()
  $note = if ($r.TimedOut) { "HUNG: killed after $TimeoutSec s" } else { $v.Note }
  Record 'fl11probe -cs -uav -sm5 -pipe (ARM64)' $(if ($r.TimedOut) { $false } else { $v.Ok }) $note
}

Say ''
Say '=== 4. d3d11probe default suite and -d3d111 (ARM64)'
if (-not $D3d11) {
  Record 'd3d11probe default suite (ARM64)' $false 'probe not found'
  Record 'd3d11probe -d3d111 (ARM64)' $false 'probe not found'
} else {
  $r = Invoke-Exe $D3d11 @() (Join-Path $LogDir 'd3d11probe-default.txt') -ClearEnv @('RK_UMD_FL11', 'RK_UMD_FL111')
  $v = Get-D3d11Verdict $r.Lines $ExpectFl
  $note = if ($r.TimedOut) { "HUNG: killed after $TimeoutSec s" } else { $v.Note }
  Record 'd3d11probe default suite (ARM64)' $(if ($r.TimedOut) { $false } else { $v.Ok }) $note
  $r = Invoke-Exe $D3d11 @('-d3d111') (Join-Path $LogDir 'd3d11probe-d3d111.txt') -ClearEnv @('RK_UMD_FL11', 'RK_UMD_FL111')
  $v = Get-D3d11Verdict $r.Lines $ExpectFl
  $note = if ($r.TimedOut) { "HUNG: killed after $TimeoutSec s" } else { $v.Note }
  Record 'd3d11probe -d3d111 (ARM64)' $(if ($r.TimedOut) { $false } else { $v.Ok }) $note
}

Say ''
Say '=== 5. kmtsmoke-arm64.exe -UpdateVa'
if (-not $KmtsmokeExe) {
  Record 'kmtsmoke-arm64.exe -UpdateVa' $false 'tool not found'
} else {
  $r = Invoke-Exe $KmtsmokeExe @('-UpdateVa') (Join-Path $LogDir 'kmtsmoke-updateva.txt')
  $v = Get-UpdateVaVerdict $r.Lines
  $note = if ($r.TimedOut) { "HUNG: killed after $TimeoutSec s" } else { $v.Note }
  Record 'kmtsmoke-arm64.exe -UpdateVa' $(if ($r.TimedOut) { $false } else { $v.Ok }) $note
}

Say ''
Say '=== 6. dwm UMD log and kernel log'
$dwmLog = Get-DwmLogPath
if (-not $dwmLog) {
  Record 'dwm UMD log (Interface=0x000b0027, type 136)' $false "no dwm UMD log under $UmdLogDir"
} else {
  $all = @(Get-Content -LiteralPath $dwmLog -ErrorAction SilentlyContinue)
  $sec = @(Get-LastProcessSection $all 'dwm')
  $lines = if ($sec.Count) { $sec } else { $all }
  $iface = @($lines | Where-Object { $_ -match 'Interface=0x000b0027' })
  $caps = @($lines | Where-Object { $_ -match 'GetCaps: D3D11\.1 caps type=136\b' -and $_ -match 'w0=0x1\b' })
  $ok = ($iface.Count -gt 0) -and ($caps.Count -gt 0)
  $note = "log $dwmLog; Interface=0x000b0027 x$($iface.Count); type=136 w0=0x1 x$($caps.Count)"
  if ($iface.Count) { $note += "; first Interface: $(Short $iface[0] 110)" }
  if ($caps.Count) { $note += "; first type 136: $(Short $caps[0] 110)" }
  Record 'dwm UMD log (Interface=0x000b0027, type 136)' $ok $note
}
if (-not (Test-Path -LiteralPath $KernelLog)) {
  Record 'kernel log (no new E line kinds)' $false "kernel log not found: $KernelLog"
} else {
  $kfAfter = Get-Item -LiteralPath $KernelLog
  $rotated = ($null -eq $kernelBefore) -or
             ($kfAfter.CreationTimeUtc -ne $kernelBefore.CreationTimeUtc) -or
             ($kfAfter.Length -lt $kernelBefore.Length)
  $eAfter = @(Get-EKinds @(Get-Content -LiteralPath $KernelLog -ErrorAction SilentlyContinue))
  if ($rotated) {
    # 轮转或截断：旧基线对应的行已经不在这个文件里，重取基线（eAfter 即新基线），
    # 只比较轮转后的行；轮转前写下的 E 行无法比较，在备注里写明。
    $beforeLen = if ($kernelBefore) { "$($kernelBefore.Length) B" } else { 'missing' }
    $note = "log $KernelLog; rotated during the run (creation time or length changed: before $beforeLen, after $($kfAfter.Length) B); baseline re-taken, E kinds before rotation not compared"
    Record 'kernel log (no new E line kinds)' $null $note
  } else {
    $new = @($eAfter | Where-Object { $eBefore -notcontains $_ })
    $ok = ($new.Count -eq 0)
    $note = "log $KernelLog; E kinds before $($eBefore.Count), after $($eAfter.Count)"
    if ($new.Count) { $note += "; new: $($new -join ' | ')" }
    Record 'kernel log (no new E line kinds)' $ok $note
  }
}

Say ''
Say ('  {0,3}  {1,-58} {2,-5}  {3}' -f '#', 'step', 'res', 'notes')
foreach ($x in $script:Results) {
  Say ('  {0,3}  {1,-58} {2,-5}  {3}' -f $x.No, $x.Name, $x.Result, $x.Note)
}
if ($script:Fails -gt 0) {
  Say "RESULT: FAIL ($($script:Fails) failed step(s))"
  exit $script:Fails
}
Say 'RESULT: PASS (0 failed step(s))'
exit 0
