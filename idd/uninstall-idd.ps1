# uninstall-idd.ps1：板上（管理员 pwsh）卸 rk3588idd。删虚拟显示器的设备节点（旧根设备 ROOT\ / SWD\ 与
#   扩展 INF 建出的组件设备 SWC\RKCP3005_RK3588IDD），再删驱动库里的两份包（先扩展包、再组件驱动包），
#   最后核对设备与包都不在了。
#   删设备一律用 pnputil /remove-device：组件设备由扩展 INF 建出，旧根设备也是系统里的 PnP 节点，
#   不需要任何外部工具。
#   若 install-idd.ps1 -PrimaryOnly 留下标记（或给了 -RestoreTopology），先用 ccd-topo.ps1 -Mode extend 切回扩展，
#   再删设备。约束：
#   - 切回扩展而不是 INTERNAL：拓扑 APPLY 会改 CCD 数据库里"disp + IDD"这组显示器的当前拓扑，留 INTERNAL
#     的话下次装 IDD 它就不在桌面里、不取帧；扩展指 disp 为主屏、IDD 为扩展屏的拓扑。
#   - 切换失败（含从 ssh 跑回 5 = 不在控制台会话、IDD 已不在时扩展回 31）只记 WARNING、照样删设备：设备一删，
#     Windows 按剩下的显示器（只有 disp）套数据库里的配置（卸下一块显示器后，Windows 自动回到剩下那块屏的配置），
#     卸 IDD 是最后的回退，不能被拓扑这一步挡住。标记在设备删掉后才清。
#   重复跑无害（没有就跳过）。日志目录 C:\rock5t\idd\logs 保留（证据）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-CFG-INST
<#
.SYNOPSIS
  板上卸 rk3588idd（设备 + 两份驱动包；不动 GPU / disp / 证书库）。

.EXAMPLE
  pwsh -NoProfile -File .\uninstall-idd.ps1                 # 包目录 = 脚本所在目录
  pwsh -NoProfile -File .\uninstall-idd.ps1 -PackageDir C:\rock5t\drivers\idd-20261012
  pwsh -NoProfile -File .\uninstall-idd.ps1 -RestoreTopology # 没有标记时也先切回扩展（只在控制台会话里有效）
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$PackageDir = '',
  [switch]$DryRun,
  [switch]$RestoreTopology,
  [string]$IddRoot = 'C:\rock5t\idd'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$dir = if ($PackageDir) { [IO.Path]::GetFullPath($PackageDir) } else { $PSScriptRoot }
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'

if (-not $DryRun) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin) { throw 'run as administrator (or -DryRun)' }
}
$logPath = $null
function Say([string]$s = '') { [Console]::Out.WriteLine($s); if ($logPath) { [IO.File]::AppendAllText($logPath, $s + "`n", $Utf8) } }
function Invoke-Native([string]$exe, [string[]]$a) {
  Say ("> $exe " + ($a -join ' '))
  $o = & $exe @a 2>&1
  $code = $LASTEXITCODE
  foreach ($l in $o) { Say ("  " + "$l".TrimEnd()) }
  Say "  (exit $code)"
  return $code
}

# ---- 0. 先切回扩展（只在 -PrimaryOnly 标记存在或显式要求时；缺省行为不变；失败不挡卸载） ---------------
$topologyTool = Join-Path $dir 'ccd-topo.ps1'
$topologyLog = Join-Path $IddRoot 'logs\ccd-topo.log'
$topologyMarker = Join-Path $IddRoot 'primary-only.marker'
$needRestoreTopology = $RestoreTopology -or (Test-Path -LiteralPath $topologyMarker)
if ($needRestoreTopology) {
  if (-not (Test-Path -LiteralPath $topologyTool)) {
    Say "WARNING: ccd-topo.ps1 missing in $dir; topology not switched (removing the IDD device lets Windows fall back to disp)"
  } elseif ($DryRun) {
    Say "plan: pwsh -NoProfile -ExecutionPolicy Bypass -File $topologyTool -Mode extend -LogPath $topologyLog -DryRun   (failure only warns)"
  } else {
    $code = Invoke-Native 'pwsh.exe' @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $topologyTool, '-Mode', 'extend', '-LogPath', $topologyLog)
    if ($code -eq 0) {
      Say 'topology switched back to EXTEND before IDD removal'
    } else {
      Say "WARNING: ccd-topo.ps1 -Mode extend failed ($code; 5 = not the console session, 31 = IDD already gone); removing the IDD device anyway (Windows falls back to the saved config for disp)"
    }
  }
}

# ---- 1. 删设备（全部 RK3588IDD 节点：旧根设备与组件设备，在场与不在场） ---------------------------------
#   匹配旧根设备（实例路径以 ROOT\ 或 SWD\ 开头、含 RK3588IDD）与 SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...（扩展 INF 建出的
#   组件设备，开发板实测的形状；SWC\RKCP3005_RK3588IDD 是它的硬件 ID，不是实例路径前缀）。不加 -PresentOnly：
#   重启后留下、当前不在场的节点也一并删掉。
$IdRe = '^(ROOT|SWD)\\.*RK3588IDD'
function Get-IddDevices { Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match $IdRe } }
$devs = @(Get-IddDevices)   # @() 包在调用处：函数返回空数组会被展开成 $null，严格模式下取 .Count 会抛
if (-not $devs.Count) { Say 'no RK3588IDD device node (nothing to remove)' }
foreach ($dev in $devs) {
  Say "device node: $($dev.InstanceId) status $($dev.Status) present $($dev.Present)"
  if ($DryRun) { Say "plan: pnputil /remove-device $($dev.InstanceId)"; continue }
  $code = Invoke-Native 'pnputil.exe' @('/remove-device', $dev.InstanceId)
  if ($code -notin 0, 3010) { Say "WARNING: pnputil /remove-device exit $code ($($dev.InstanceId))" }
}

# ---- 2. 删驱动库里的 oem 包（先扩展包，再组件驱动包） ---------------------------------------------------------------
if ($DryRun) {
  Say 'plan: Get-WindowsDriver -Online | rk3588idd-ext.inf -> pnputil /delete-driver <oemXX.inf> /uninstall /force   (extension package first)'
  Say 'plan: Get-WindowsDriver -Online | rk3588idd.inf -> pnputil /delete-driver <oemXX.inf> /uninstall /force   (Get-WindowsDriver needs an administrator, DryRun does not query)'
} else {
  foreach ($pattern in '*\rk3588idd-ext.inf', '*\rk3588idd.inf') {
    $pkgs = @(Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -like $pattern })
    if (-not $pkgs.Count) { Say "no $($pattern.TrimStart('*')) package in the driver store (already clean)"; continue }
    foreach ($p in $pkgs) {
      Say "store package: $($p.Driver) $($p.Version) ($($p.OriginalFileName))"
      $code = Invoke-Native 'pnputil.exe' @('/delete-driver', $p.Driver, '/uninstall', '/force')
      if ($code -notin 0, 259, 3010) { throw "pnputil /delete-driver $($p.Driver) failed ($code)" }
    }
  }
}

# ---- 3. 核对 ------------------------------------------------------------------------------------------------------
if ($DryRun) {
  Say 'plan: verify no RK3588IDD device node and no rk3588idd / rk3588idd-ext oem package remain'
  Say "plan: remove the cross-host record $IddRoot\logs\host_state.txt (and the older host_budget.txt / host_recycle.txt) if present (other logs kept)"
  exit 0
}
$logDir = Join-Path $IddRoot 'logs'
if (Test-Path -LiteralPath $logDir) { $logPath = Join-Path $logDir "uninstall-$ts.log"; Say "log: $logPath" }
$devs = @(Get-IddDevices)
$left = @(Get-WindowsDriver -Online -ErrorAction SilentlyContinue | Where-Object { $_.OriginalFileName -like '*\rk3588idd.inf' -or $_.OriginalFileName -like '*\rk3588idd-ext.inf' })
if ($devs.Count) { Say "WARNING: device node(s) still there: $(($devs | ForEach-Object { "$($_.InstanceId) ($($_.Status))" }) -join ', ')" } else { Say 'device gone' }
if (-not $devs.Count -and (Test-Path -LiteralPath $topologyMarker)) { Remove-Item -LiteralPath $topologyMarker -Force; Say "primary-only marker removed: $topologyMarker" }
if ($left.Count) { Say "WARNING: store still has $($left.Count) rk3588idd package(s): $(($left | ForEach-Object Driver) -join ', ')" } else { Say 'driver store clean' }
# 跨宿主记录 host_state.txt；host_budget.txt 与 host_recycle.txt 是旧版驱动写的两份，开发板上可能还留着
foreach ($name in 'host_state.txt', 'host_budget.txt', 'host_recycle.txt') {
  $f = Join-Path $logDir $name
  if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force; Say "cross-host record removed: $f" }
}
Say "driver logs kept: $logDir"
exit 0
