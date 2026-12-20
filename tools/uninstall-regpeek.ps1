# uninstall-regpeek.ps1：板上（管理员 pwsh）卸只读寄存器读取驱动 rk3588regpeek。删 RK3588REGPEEK 根设备：
#   在场节点 devgen /remove（devgen 只能删自己建的设备，失败再用 pnputil /remove-device），不在场节点直接
#   pnputil /remove-device → 找到驱动库里的 rk3588regpeek oem 包并 pnputil /delete-driver /uninstall /force →
#   核对设备与包都不在了。重复运行无害（没有就跳过）。不做与 GPU 驱动有关的事。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  板上卸 rk3588regpeek（设备 + 驱动包；不动 GPU / 显示驱动与证书库）。

.EXAMPLE
  pwsh -NoProfile -File .\uninstall-regpeek.ps1
  pwsh -NoProfile -File .\uninstall-regpeek.ps1 -DryRun
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$PackageDir = '',
  [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$dir = if ($PackageDir) { [IO.Path]::GetFullPath($PackageDir) } else { $PSScriptRoot }
$IdRe = '^(ROOT|SWD)\\.*RK3588REGPEEK'
$devgen = Join-Path $dir 'devgen.exe'
function Say([string]$s = '') { [Console]::Out.WriteLine($s) }
function Invoke-Native([string]$exe, [string[]]$a) {
  Say ("> $exe " + ($a -join ' '))
  $o = & $exe @a 2>&1
  $code = $LASTEXITCODE
  foreach ($l in $o) { Say ("  " + "$l".TrimEnd()) }
  Say "  (exit $code)"
  return $code
}
function Get-RegpeekDevices { Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match $IdRe } }

if (-not $DryRun) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin) { throw 'run as administrator (or -DryRun)' }
}
if (-not (Test-Path -LiteralPath $devgen)) {
  Say "WARNING: $devgen not found; device removal needs it (devgen only removes devices it created)"
}

# ---- 1. 删设备 -------------------------------------------------------------------------------------------------------
$devs = @(Get-RegpeekDevices)   # @() 包在调用处：函数返回空数组会被展开成 $null，严格模式下取 .Count 会抛
if (-not $devs.Count) { Say 'no RK3588REGPEEK device node (nothing to remove)' }
foreach ($dev in $devs) {
  Say "device node: $($dev.InstanceId) status $($dev.Status) present $($dev.Present)"
  if (-not $dev.Present) {
    if ($DryRun) { Say "plan: skip devgen (not present); pnputil /remove-device $($dev.InstanceId)"; continue }
    Say 'device node not present: using pnputil /remove-device directly'
    $code = Invoke-Native 'pnputil.exe' @('/remove-device', $dev.InstanceId)
    if ($code -notin 0, 3010) { Say "WARNING: pnputil /remove-device exit $code" }
    continue
  }
  if ($DryRun) { Say "plan: devgen /remove $($dev.InstanceId)  (fallback: pnputil /remove-device)"; continue }
  $code = -1
  if (Test-Path -LiteralPath $devgen) { $code = Invoke-Native $devgen @('/remove', $dev.InstanceId) }
  if ($code -ne 0) {
    Say "devgen /remove did not succeed ($code); trying pnputil /remove-device"
    $code = Invoke-Native 'pnputil.exe' @('/remove-device', $dev.InstanceId)
    if ($code -notin 0, 3010) { Say "WARNING: pnputil /remove-device exit $code" }
  }
}

# ---- 2. 删驱动库里的 oem 包 ------------------------------------------------------------------------------------------
if ($DryRun) {
  Say 'plan: Get-WindowsDriver -Online | rk3588regpeek.inf -> pnputil /delete-driver <oemXX.inf> /uninstall /force   (Get-WindowsDriver needs administrator; not asked in DryRun)'
} else {
  $pkgs = @(Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -like '*\rk3588regpeek.inf' })
  if (-not $pkgs.Count) {
    Say 'no rk3588regpeek package in the driver store (already clean)'
  } else {
    foreach ($p in $pkgs) {
      Say "store package: $($p.Driver) $($p.Version) ($($p.OriginalFileName))"
      $code = Invoke-Native 'pnputil.exe' @('/delete-driver', $p.Driver, '/uninstall', '/force')
      if ($code -notin 0, 259, 3010) { throw "pnputil /delete-driver $($p.Driver) failed ($code)" }
    }
  }
}

# ---- 3. 核对 ---------------------------------------------------------------------------------------------------------
if ($DryRun) {
  Say 'plan: verify no Root\RK3588REGPEEK device and no rk3588regpeek oem package remain'
  Say 'DRYRUN: nothing was changed'
  exit 0
}
$devs = @(Get-RegpeekDevices)
$left = @(Get-WindowsDriver -Online -ErrorAction SilentlyContinue | Where-Object { $_.OriginalFileName -like '*\rk3588regpeek.inf' })
if ($devs.Count) { Say "WARNING: device node(s) still there: $(($devs | ForEach-Object { "$($_.InstanceId) ($($_.Status))" }) -join ', ')" } else { Say 'device gone' }
if ($left.Count) { Say "WARNING: store still has $($left.Count) rk3588regpeek package(s): $(($left | ForEach-Object Driver) -join ', ')" } else { Say 'driver store clean' }
exit 0
