# umd-mods.ps1：板上只读——列出装了我们 UMD 任一件（rk3588gpu_umd*.dll）的进程、进程 exe 的架构与各件的全路径
#   （核对三件式的装载）。三件式下 dwm 应是 rk3588gpu_umd.dll + rk3588gpu_umd_arm64.dll，x64 仿真进程（Honeyview、x64 probe）
#   应是 rk3588gpu_umd.dll + rk3588gpu_umd_x64.dll；路径不在当前 FileRepository 目录的是旧包钉住的那份（UMD 在放行进程里
#   PIN 自己到进程结束）。appsel-procs.ps1 的 mods= 只认 rk3588gpu_umd.dll 这个名字，看不到两份真 UMD，所以另写本脚本。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D3D-LOAD-FWD
<#
.SYNOPSIS
  pwsh -NoProfile -File C:\rock5t\tmp\umd-mods.ps1 [-Name Honeyview;dwm] [-All]
.DESCRIPTION
  每个进程一行 UMDMODS，下面每件一行 MOD：
    UMDMODS <进程名> pid=<pid> s<会话> exe=<arm64|x64|x86|arm64x|...> umd_files=<N> names=<件名,…>
      MOD <件名> <全路径>
  -Name：只看这些进程（分号隔开，不带 .exe）；给了名字时没装 UMD 的进程也打一行（umd_files=0）。
  -All：不给 -Name 时也列没装 UMD 的进程（缺省只列装了的）。读不了模块表的进程打 modules=unreadable。
  当前注册的 UMD 目录另起一行 REGISTERED <路径>（GPU 软件键 UserModeDriverName 第 1 项），便于对路径。
#>
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Name = '',
  [switch]$All
)
$ErrorActionPreference = 'Continue'

function Get-ExeMachine([string]$Path) {
  try {
    $fs = [IO.File]::OpenRead($Path)
    try {
      $b = [byte[]]::new(4096); [void]$fs.Read($b, 0, $b.Length)
    } finally { $fs.Dispose() }
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    if ($pe -lt 0 -or $pe + 6 -gt $b.Length) { return 'bad_pe' }
    switch ([BitConverter]::ToUInt16($b, $pe + 4)) { 0xAA64 { 'arm64' } 0x8664 { 'x64' } 0x14C { 'x86' } default { 'other' } }
  } catch { 'unreadable' }
}

$gpu = Get-PnpDeviceProperty -InstanceId 'ACPI\RKCP3005\0' -KeyName 'DEVPKEY_Device_Driver' -ErrorAction SilentlyContinue
if ($gpu -and $gpu.PSObject.Properties['Data'] -and $gpu.Data) {
  $it = Get-Item -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$($gpu.Data)" -ErrorAction SilentlyContinue
  if ($it -and ($it.GetValueNames() -contains 'UserModeDriverName')) { 'REGISTERED {0}' -f @($it.GetValue('UserModeDriverName'))[0] }
}
$names = @($Name.Split(';') | ForEach-Object { $_.Trim() -replace '\.exe$', '' } | Where-Object { $_ })
foreach ($p in @(Get-Process | Sort-Object ProcessName, Id)) {
  if ($names.Count -and $names -notcontains $p.ProcessName) { continue }
  $path = $null; try { $path = $p.Path } catch { }
  $exe = if ($path) { Get-ExeMachine $path } else { '?' }
  $mods = $null
  try { $mods = @($p.Modules | Where-Object { $_.ModuleName -like 'rk3588gpu_umd*.dll' }) } catch { }
  if ($null -eq $mods) {
    if ($names.Count -or $All) { 'UMDMODS {0} pid={1} s{2} exe={3} modules=unreadable' -f $p.ProcessName, $p.Id, $p.SessionId, $exe }
    continue
  }
  if (-not $mods.Count -and -not $names.Count -and -not $All) { continue }
  'UMDMODS {0} pid={1} s{2} exe={3} umd_files={4} names={5}' -f $p.ProcessName, $p.Id, $p.SessionId, $exe, $mods.Count, $(if ($mods.Count) { ($mods | ForEach-Object ModuleName) -join ',' } else { '-' })
  foreach ($m in $mods) { '  MOD {0} {1}' -f $m.ModuleName, $m.FileName }
}
