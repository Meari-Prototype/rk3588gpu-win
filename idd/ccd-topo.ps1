# ccd-topo.ps1：会话 1（控制台会话）中查询 / 切换 CCD 显示拓扑。
#   query   = 只读：每条活动路径的适配器 LUID、source / target id、输出类型、位置、是否主屏、模式、GDI 名、
#             监视器名、适配器设备路径、是不是 IDD / disp；外加 CCD 数据库当前拓扑和它记着的路径（db path 行）。
#   idd     = 只留 IDD：缺省按适配器设备路径匹配 -IddMatch（RK3588IDD）自动认出唯一一条 IDD 活动路径，
#             Count > 1 时会有多条，这时报错并提示用 -IddLuid + -IddTargetId 指定一条；
#             也可 -IddLuid + -IddTargetId 显式指定；只交这一条路径和它自己的 source / target 模式，source 位置
#             设为 (0,0)（= 主屏）；SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES 先 VALIDATE，
#             再 APPLY | SAVE_TO_DATABASE，然后重查核对"只剩 IDD 且在 (0,0)"。
#             IDD 不在活动路径里（只留 disp 时）：从 QDC_ALL_PATHS 取 IDD 的非活动路径，只交路径、模式下标全标 INVALID
#             （learn：缺的模式由 best mode logic 补）；这一步 VALIDATE 不过就退一步：先 EXTEND 让 IDD 进活动路径，
#             再按活动路径交。
#   extend  = SDC_TOPOLOGY_EXTEND（disp 主屏 + IDD 扩展）。
#   internal = SDC_TOPOLOGY_INTERNAL（只用来在开发板上核对"数据库里 INTERNAL 记录现在是什么"，不当回退用）。
#   拓扑旗标（extend / internal）都是 VALIDATE → APPLY；按 learn，SDC_SAVE_TO_DATABASE 只能和
#   SDC_USE_SUPPLIED_DISPLAY_CONFIG 一起用，所以这两种不带它（APPLY 本身会改数据库"当前"拓扑，开发板实测）。
#   -DryRun：只做到 VALIDATE，APPLY 一次都不调（Invoke-Sdc 里另有一道硬拦）。每一步写日志，返回码原样打出来，
#   进程退出码 = 最后一个返回码（VERIFY / VERIFY-DB 只打行，不改退出码）。
#   -PreferAllPaths（测试用）：目标路径在活动路径里也走 QDC_ALL_PATHS + 只交路径那条分支，PC 上配 -DryRun 核这条分支。
#   SetDisplayConfig 只认控制台会话：从 ssh（会话 0）运行会回 5（ERROR_ACCESS_DENIED）。开发板经 x8-run1.ps1 在会话 1 运行，
#   -Probe 给 pwsh 7 的全路径。只支持 pwsh 7：Windows PowerShell 5.1 按系统 ANSI 代码页读无 BOM 的 UTF-8，
#   中文注释会吃掉换行（PC 上 CP936 实测 8 个解析错）。
#   要点：自动认 IDD、主屏位置 (0,0)、只交 IDD 自己的两个模式、加 SDC_ALLOW_CHANGES、extend
#   去掉 SAVE_TO_DATABASE、查询改用 QDC_ONLY_ACTIVE_PATHS（数据库拓扑另查）、返回码带解释。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-DRV-MON
<#
.SYNOPSIS
  查询或切换 Windows CCD 显示拓扑（rk3588idd）。
.EXAMPLE
  pwsh -NoProfile -ExecutionPolicy Bypass -File .\ccd-topo.ps1 -Mode query
  pwsh -NoProfile -ExecutionPolicy Bypass -File .\ccd-topo.ps1 -Mode idd -DryRun
  pwsh -NoProfile -ExecutionPolicy Bypass -File .\ccd-topo.ps1 -Mode idd
  pwsh -NoProfile -ExecutionPolicy Bypass -File .\ccd-topo.ps1 -Mode idd -IddLuid 00000000:00987712 -IddTargetId 0
  pwsh -NoProfile -ExecutionPolicy Bypass -File .\ccd-topo.ps1 -Mode internal
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [ValidateSet('query', 'idd', 'extend', 'internal')][string]$Mode = 'query',
  [string]$IddLuid = '',
  [uint32]$IddTargetId = [uint32]::MaxValue,
  [string]$IddMatch = 'RK3588IDD',
  [string]$DispMatch = 'RKCP3006',
  [int]$WaitSec = 0,
  [string]$LogPath = '',
  [switch]$PreferAllPaths,
  [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
if (-not $LogPath) { $LogPath = Join-Path $env:TEMP 'rk3588idd-ccd-topo.log' }
$logDir = Split-Path -Parent ([IO.Path]::GetFullPath($LogPath))
if ($logDir) { try { New-Item -ItemType Directory -Force -Path $logDir | Out-Null } catch { } }

# 日志文件写不进（会话 1 的受限令牌对目录没写权限等）不能把切换本身搞挂：只在 stdout 记一次，照样往下走
$script:LogBroken = $false
function Say([string]$Text = '') {
  $line = '[{0}] {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss.fff'), $Text
  [Console]::Out.WriteLine($line)
  if ($script:LogBroken) { return }
  try { [IO.File]::AppendAllText($LogPath, $line + [Environment]::NewLine, $Utf8) }
  catch { $script:LogBroken = $true; [Console]::Out.WriteLine("WARNING: log file not writable ($LogPath): $($_.Exception.Message); stdout only") }
}

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class Rk3588CcdNative
{
    [DllImport("user32.dll")]
    public static extern int GetDisplayConfigBufferSizes(uint flags, out uint numPaths, out uint numModes);

    // currentTopologyId 只在 QDC_DATABASE_CURRENT 时给指针，其余必须 NULL（learn: QueryDisplayConfig）
    [DllImport("user32.dll")]
    public static extern int QueryDisplayConfig(uint flags, ref uint numPaths, IntPtr paths, ref uint numModes, IntPtr modes, IntPtr topologyId);

    [DllImport("user32.dll")]
    public static extern int SetDisplayConfig(uint numPaths, IntPtr paths, uint numModes, IntPtr modes, uint flags);

    [DllImport("user32.dll")]
    public static extern int DisplayConfigGetDeviceInfo(IntPtr requestPacket);

    [DllImport("kernel32.dll")]
    public static extern uint WTSGetActiveConsoleSessionId();
}
'@

# 常量取自 wingdi.h（WDK 10.0.26100.0 um\wingdi.h 中 QDC_*、SDC_*、DISPLAYCONFIG_PATH_* 与 DISPLAYCONFIG_MODE_INFO_TYPE 的定义）
$QDC_ALL_PATHS = [uint32]0x00000001
$QDC_ONLY_ACTIVE_PATHS = [uint32]0x00000002
$QDC_DATABASE_CURRENT = [uint32]0x00000004
$DISPLAYCONFIG_PATH_ACTIVE = [uint32]0x00000001
$DISPLAYCONFIG_PATH_MODE_IDX_INVALID = [uint32]::MaxValue
$MODE_TYPE_SOURCE = [uint32]1
$MODE_TYPE_TARGET = [uint32]2
$SDC_TOPOLOGY_INTERNAL = [uint32]0x00000001
$SDC_TOPOLOGY_EXTEND = [uint32]0x00000004
$SDC_USE_SUPPLIED_DISPLAY_CONFIG = [uint32]0x00000020
$SDC_VALIDATE = [uint32]0x00000040
$SDC_APPLY = [uint32]0x00000080
$SDC_SAVE_TO_DATABASE = [uint32]0x00000200
$SDC_ALLOW_CHANGES = [uint32]0x00000400
$GET_SOURCE_NAME = 1; $GET_TARGET_NAME = 2; $GET_ADAPTER_NAME = 4
# 结构大小 / 偏移（wingdi.h 中 DISPLAYCONFIG_PATH_INFO、DISPLAYCONFIG_MODE_INFO 与 DISPLAYCONFIG_DEVICE_INFO_* 的定义）：PATH_INFO 72 B（source 0..19、target 20..67（targetAvailable @60）、flags 68）；
# MODE_INFO 64 B（infoType 0、id 4、adapterId 8、union 16：source width 16 / height 20 / position 28,32；
# target activeSize 40,44）；DEVICE_INFO_HEADER 20 B；SOURCE_DEVICE_NAME 84 B（GDI 名 @20，32 字）；
# TARGET_DEVICE_NAME 420 B（友好名 @36，64 字；monitorDevicePath @164，128 字）；ADAPTER_NAME 276 B（路径 @20，128 字）。
$PATH_BYTES = 72
$MODE_BYTES = 64
# 虚拟显示器的固定 ContainerId，4 个（连接器号 0～3）。必须与 idd/rk3588idd.cpp 的
# kMonitorContainerIds 逐位相同；驱动改这里也要改。末字节 0x50 + 台号，所以台号也能从 ContainerId 认出来。
$IddContainers = @{
  'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a50' = 'connector-0'
  'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a51' = 'connector-1'
  'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a52' = 'connector-2'
  'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a53' = 'connector-3'
}

function Get-U32([byte[]]$B, [int]$Off) { return [BitConverter]::ToUInt32($B, $Off) }
function Get-I32([byte[]]$B, [int]$Off) { return [BitConverter]::ToInt32($B, $Off) }
function Set-U32([byte[]]$B, [int]$Off, [uint32]$V) { [Array]::Copy([BitConverter]::GetBytes($V), 0, $B, $Off, 4) }
function Format-Luid([uint32]$Low, [uint32]$High) { return ('{0:X8}:{1:X8}' -f $High, $Low) }

function Normalize-Luid([string]$Value) {
  if ($Value -notmatch '^\s*([0-9a-fA-F]+):([0-9a-fA-F]+)\s*$') { throw "bad LUID '$Value' (expected HIGH:LOW in hexadecimal, as query prints it)" }
  return Format-Luid ([Convert]::ToUInt32($Matches[2], 16)) ([Convert]::ToUInt32($Matches[1], 16))
}

function Get-TopologyName([uint32]$Value) {
  switch ($Value) {
    1 { return 'INTERNAL' }
    2 { return 'CLONE' }
    4 { return 'EXTEND' }
    8 { return 'EXTERNAL' }
    default { return ('0x{0:X8}' -f $Value) }
  }
}

function Get-OutputTechnologyName([uint32]$Value) {
  $names = @{
    ([uint32]0) = 'HD15'; ([uint32]1) = 'SVIDEO'; ([uint32]2) = 'COMPOSITE'; ([uint32]3) = 'COMPONENT'; ([uint32]4) = 'DVI'
    ([uint32]5) = 'HDMI'; ([uint32]6) = 'LVDS'; ([uint32]8) = 'D_JPN'; ([uint32]9) = 'SDI'; ([uint32]10) = 'DISPLAYPORT_EXTERNAL'
    ([uint32]11) = 'DISPLAYPORT_EMBEDDED'; ([uint32]12) = 'UDI_EXTERNAL'; ([uint32]13) = 'UDI_EMBEDDED'; ([uint32]14) = 'SDTV'
    ([uint32]15) = 'MIRACAST'; ([uint32]16) = 'INDIRECT_WIRED'; ([uint32]17) = 'INDIRECT_VIRTUAL'
    ([uint32]::MaxValue) = 'OTHER'; ([Convert]::ToUInt32('80000000', 16)) = 'INTERNAL'
  }
  if ($names.ContainsKey($Value)) { return $names[$Value] }
  return ('0x{0:X8}' -f $Value)
}

# ---- 核对 IDD 显示器的 ContainerId ----------------------------------------------------------------------------
# monitorPath 是设备接口符号链接（\\?\DISPLAY#Default_Monitor#1&...#{e6f07b5f-...}）；转成设备实例 ID（DISPLAY\...#...）后
# 查 DEVPKEY_Device_ContainerId。驱动的 IDDCX_MONITOR_INFO::MonitorContainerId 就是那个固定 GUID。
function Get-MonitorInstanceId([string]$MonitorPath) {
  if (-not $MonitorPath) { return '' }
  $p = $MonitorPath
  if ($p.StartsWith('\\?\')) { $p = $p.Substring(4) }
  $i = $p.IndexOf('#{')
  if ($i -ge 0) { $p = $p.Substring(0, $i) }
  return ($p -replace '#', '\')
}

# 查不到（没有 PnP 模块、实例不在、属性读不出）时返回 ''，query 行写 unavailable。
function Get-MonitorContainerId([string]$MonitorPath) {
  $instance = Get-MonitorInstanceId $MonitorPath
  if (-not $instance) { return '' }
  try {
    $prop = Get-PnpDeviceProperty -InstanceId $instance -KeyName 'DEVPKEY_Device_ContainerId' -ErrorAction Stop
    if (-not $prop) { return '' }
    $text = ([string]$prop.Data).Trim([char[]]@('{', '}'))
    $g = [guid]::Empty
    if ([guid]::TryParse($text, [ref]$g)) { return $g.ToString('D') }
  } catch { }
  return ''
}

# -Mode query 专用：打出每条活动 IDD 路径的 target / monitorPath / ContainerId，供人工核对驱动报的显示器。
# 驱动最多报 4 台，按 ContainerId 认出是第几台，打印 connector-<n>（认不出写 unknown）。
function Write-IddIdentity([object]$Snap) {
  $n = 0
  foreach ($p in @($Snap.Records | Where-Object { $_.Active -and $_.IsIdd })) {
    $n++
    $cid = Get-MonitorContainerId $p.MonitorPath
    $role = if ($cid -and $IddContainers.ContainsKey($cid)) { $IddContainers[$cid] } else { 'unknown' }
    Say ('idd identity[{0}] adapter={1} source={2} target={3} position=({4},{5}) monitorPath={6} container={7} connector={8}' -f
      $n, $p.AdapterLuid, $p.SourceId, $p.TargetId, $p.PositionX, $p.PositionY, $p.MonitorPath,
      $(if ($cid) { $cid } else { 'unavailable' }), $role)
  }
  if ($n -eq 0) { Say 'idd identity: no active IDD path' }
}

# SetDisplayConfig / QueryDisplayConfig 返回码（learn: SetDisplayConfig、QueryDisplayConfig 的 Return value 表）
function Get-RcText([int]$Rc) {
  switch ($Rc) {
    0 { return 'ERROR_SUCCESS' }
    5 { return "ERROR_ACCESS_DENIED: not the console session (this process is session $script:SessionId, console is $script:ConsoleSession); run it in session 1 via x8-run1.ps1" }
    31 { return 'ERROR_GEN_FAILURE' }
    50 { return 'ERROR_NOT_SUPPORTED (no WDDM display driver)' }
    87 { return 'ERROR_INVALID_PARAMETER (flags / arrays rejected)' }
    122 { return 'ERROR_INSUFFICIENT_BUFFER (config changed between size query and query)' }
    1610 { return 'ERROR_BAD_CONFIGURATION (no workable source / target mode)' }
    default { return 'see winerror.h' }
  }
}

# DisplayConfigGetDeviceInfo：头里的 adapterId 从路径原始字节 $LuidOff 处拷 8 字节；返回 $StrOff 起 $Chars 个 WCHAR（截到 NUL）
function Get-DeviceInfoText([byte[]]$PathBytes, [int]$LuidOff, [uint32]$Id, [int]$Type, [int]$Size, [int]$StrOff, [int]$Chars) {
  $buf = [Runtime.InteropServices.Marshal]::AllocHGlobal($Size)
  try {
    $req = New-Object byte[] $Size
    Set-U32 $req 0 ([uint32]$Type)
    Set-U32 $req 4 ([uint32]$Size)
    [Array]::Copy($PathBytes, $LuidOff, $req, 8, 8)
    Set-U32 $req 16 $Id
    [Runtime.InteropServices.Marshal]::Copy($req, 0, $buf, $Size)
    $rc = [Rk3588CcdNative]::DisplayConfigGetDeviceInfo($buf)
    if ($rc -ne 0) { return "(DisplayConfigGetDeviceInfo type $Type rc=$rc)" }
    $s = [Runtime.InteropServices.Marshal]::PtrToStringUni([IntPtr]::Add($buf, $StrOff), $Chars)
    return $s.Split([char]0)[0]
  } finally {
    [Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
  }
}

function Get-PathRecords([byte[]]$PathBytes, [byte[]]$ModeBytes, [uint32]$PathCount, [uint32]$ModeCount) {
  $records = [Collections.Generic.List[object]]::new()
  for ($i = 0; $i -lt $PathCount; $i++) {
    $o = $i * $PATH_BYTES
    $one = New-Object byte[] $PATH_BYTES
    [Array]::Copy($PathBytes, $o, $one, 0, $PATH_BYTES)
    $srcIdx = Get-U32 $one 12
    $tgtIdx = Get-U32 $one 32
    $srcValid = $false; $w = 0; $h = 0; $x = 0; $y = 0
    if ($srcIdx -lt $ModeCount -and (Get-U32 $ModeBytes ($srcIdx * $MODE_BYTES)) -eq $MODE_TYPE_SOURCE) {
      $m = $srcIdx * $MODE_BYTES
      $srcValid = $true; $w = Get-U32 $ModeBytes ($m + 16); $h = Get-U32 $ModeBytes ($m + 20)
      $x = Get-I32 $ModeBytes ($m + 28); $y = Get-I32 $ModeBytes ($m + 32)
    }
    $tgtValid = $false; $tw = 0; $th = 0
    if ($tgtIdx -lt $ModeCount -and (Get-U32 $ModeBytes ($tgtIdx * $MODE_BYTES)) -eq $MODE_TYPE_TARGET) {
      $m = $tgtIdx * $MODE_BYTES
      $tgtValid = $true; $tw = Get-U32 $ModeBytes ($m + 40); $th = Get-U32 $ModeBytes ($m + 44)
    }
    $num = Get-U32 $one 48
    $den = Get-U32 $one 52
    $sourceId = Get-U32 $one 8
    $targetId = Get-U32 $one 28
    $adapterPath = Get-DeviceInfoText $one 20 0 $GET_ADAPTER_NAME 276 20 128
    $records.Add([pscustomobject]@{
      Index = $i
      Raw = $one
      Active = ((Get-U32 $one 68) -band $DISPLAYCONFIG_PATH_ACTIVE) -ne 0
      TargetAvailable = (Get-U32 $one 60) -ne 0
      SourceLuid = Format-Luid (Get-U32 $one 0) (Get-U32 $one 4)
      AdapterLuid = Format-Luid (Get-U32 $one 20) (Get-U32 $one 24)
      SourceId = $sourceId
      TargetId = $targetId
      SourceModeIdx = $srcIdx
      TargetModeIdx = $tgtIdx
      OutputTechnology = Get-OutputTechnologyName (Get-U32 $one 36)
      SourceModeValid = $srcValid; Width = $w; Height = $h; PositionX = $x; PositionY = $y
      Primary = $srcValid -and $x -eq 0 -and $y -eq 0
      TargetModeValid = $tgtValid; TargetWidth = $tw; TargetHeight = $th
      Refresh = $(if ($den) { '{0:N3}' -f ($num / $den) } else { 'n/a' })
      GdiName = Get-DeviceInfoText $one 0 $sourceId $GET_SOURCE_NAME 84 20 32
      MonitorName = Get-DeviceInfoText $one 20 $targetId $GET_TARGET_NAME 420 36 64
      MonitorPath = Get-DeviceInfoText $one 20 $targetId $GET_TARGET_NAME 420 164 128
      AdapterPath = $adapterPath
      IsIdd = [bool]($IddMatch -and $adapterPath -match $IddMatch)
      IsDisp = [bool]($DispMatch -and $adapterPath -match $DispMatch)
    })
  }
  return , $records.ToArray()
}

# 拍一份快照：原始路径 / 模式字节拷进托管数组后立即释放非托管内存。Result != 0 时 Records 为空。
function Get-Snapshot([uint32]$Flags) {
  $rc = 0
  for ($try = 0; $try -lt 3; $try++) {
    $np = [uint32]0
    $nm = [uint32]0
    $rc = [Rk3588CcdNative]::GetDisplayConfigBufferSizes($Flags, [ref]$np, [ref]$nm)
    if ($rc -ne 0) { break }
    $pp = [Runtime.InteropServices.Marshal]::AllocHGlobal([int]([Math]::Max(1, [int]$np) * $PATH_BYTES))
    $pm = [Runtime.InteropServices.Marshal]::AllocHGlobal([int]([Math]::Max(1, [int]$nm) * $MODE_BYTES))
    $pt = [IntPtr]::Zero
    if ($Flags -band $QDC_DATABASE_CURRENT) { $pt = [Runtime.InteropServices.Marshal]::AllocHGlobal(4) }
    try {
      $rc = [Rk3588CcdNative]::QueryDisplayConfig($Flags, [ref]$np, $pp, [ref]$nm, $pm, $pt)
      if ($rc -eq 122) { continue }
      if ($rc -ne 0) { break }
      $pb = New-Object byte[] ([int]$np * $PATH_BYTES)
      $mb = New-Object byte[] ([int]$nm * $MODE_BYTES)
      if ($pb.Length) { [Runtime.InteropServices.Marshal]::Copy($pp, $pb, 0, $pb.Length) }
      if ($mb.Length) { [Runtime.InteropServices.Marshal]::Copy($pm, $mb, 0, $mb.Length) }
      $topo = [uint32]0
      if ($pt -ne [IntPtr]::Zero) { $topo = [BitConverter]::ToUInt32([BitConverter]::GetBytes([Runtime.InteropServices.Marshal]::ReadInt32($pt)), 0) }
      return [pscustomobject]@{
        Result = 0; PathCount = $np; ModeCount = $nm; PathBytes = $pb; ModeBytes = $mb; TopologyId = $topo
        Records = (Get-PathRecords $pb $mb $np $nm); Db = $null
      }
    } finally {
      [Runtime.InteropServices.Marshal]::FreeHGlobal($pp)
      [Runtime.InteropServices.Marshal]::FreeHGlobal($pm)
      if ($pt -ne [IntPtr]::Zero) { [Runtime.InteropServices.Marshal]::FreeHGlobal($pt) }
    }
  }
  return [pscustomobject]@{ Result = $rc; PathCount = 0; ModeCount = 0; PathBytes = $null; ModeBytes = $null; TopologyId = 0; Records = @(); Db = $null }
}

function Write-Snapshot([object]$Snap) {
  Say ('active paths={0} modes={1}' -f $Snap.PathCount, $Snap.ModeCount)
  foreach ($p in $Snap.Records) {
    $mode = if ($p.SourceModeValid) { '{0}x{1}' -f $p.Width, $p.Height } else { 'n/a' }
    $tmode = if ($p.TargetModeValid) { '{0}x{1}' -f $p.TargetWidth, $p.TargetHeight } else { 'n/a' }
    Say ('path[{0}] active={1} adapter={2} source={3} target={4} output={5} position=({6},{7}) primary={8} mode={9}@{10}Hz targetMode={11} gdi={12} idd={13} disp={14}' -f
      $p.Index, $p.Active, $p.AdapterLuid, $p.SourceId, $p.TargetId, $p.OutputTechnology, $p.PositionX, $p.PositionY, $p.Primary,
      $mode, $p.Refresh, $tmode, $p.GdiName, $p.IsIdd, $p.IsDisp)
    Say ('path[{0}]   monitor="{1}" monitorPath={2}' -f $p.Index, $p.MonitorName, $p.MonitorPath)
    Say ('path[{0}]   adapterPath={1}' -f $p.Index, $p.AdapterPath)
  }
}

# 一行简写（数据库路径、QDC_ALL_PATHS 候选用）
function Format-PathShort([object]$P) {
  $pos = if ($P.SourceModeValid) { '({0},{1})' -f $P.PositionX, $P.PositionY } else { 'n/a' }
  return ('path[{0}] active={1} available={2} adapter={3} source={4} target={5} output={6} position={7} idd={8} disp={9}' -f
    $P.Index, $P.Active, $P.TargetAvailable, $P.AdapterLuid, $P.SourceId, $P.TargetId, $P.OutputTechnology, $pos, $P.IsIdd, $P.IsDisp)
}

# 当前活动路径（QDC_ONLY_ACTIVE_PATHS）+ 数据库当前拓扑和它记着的路径（QDC_DATABASE_CURRENT：learn 说返回的是
# "CCD 数据库里为当前连着的显示器定义的活动路径"）；返回活动快照，数据库快照挂在 .Db 上
function Get-ActiveConfig([switch]$Quiet) {
  $snap = Get-Snapshot $QDC_ONLY_ACTIVE_PATHS
  if ($snap.Result -ne 0) { Say ('QueryDisplayConfig(ONLY_ACTIVE_PATHS) rc={0} ({1})' -f $snap.Result, (Get-RcText $snap.Result)); return $snap }
  $db = Get-Snapshot $QDC_DATABASE_CURRENT
  $snap.Db = $db
  $dbText = if ($db.Result -eq 0) { Get-TopologyName $db.TopologyId } else { "rc=$($db.Result)" }
  if (-not $Quiet) {
    Say "dbTopology=$dbText"
    if ($db.Result -eq 0) { foreach ($p in $db.Records) { Say ('db ' + (Format-PathShort $p)) } }
    Write-Snapshot $snap
  }
  return $snap
}

# 在快照里挑 IDD 路径。缺省只挑 Active 的；-AllPaths（快照来自 QDC_ALL_PATHS）挑 targetAvailable 的，
# 每个 (适配器, target) 只留数组里最靠前的一条（learn：路径按优先级排，非活动路径排在活动路径之后）。
function Select-IddPaths([object]$Snap, [switch]$AllPaths) {
  $recs = @($Snap.Records | Where-Object { if ($AllPaths) { $_.TargetAvailable } else { $_.Active } })
  if ($IddLuid -or $IddTargetId -ne [uint32]::MaxValue) {
    if (-not $IddLuid -or $IddTargetId -eq [uint32]::MaxValue) { throw '-IddLuid and -IddTargetId go together (or give neither to auto-detect by -IddMatch)' }
    $wanted = Normalize-Luid $IddLuid
    $how = "explicit adapter=$wanted target=$IddTargetId"
    $cand = @($recs | Where-Object { $_.AdapterLuid -eq $wanted -and $_.TargetId -eq $IddTargetId })
  } else {
    if (-not $IddMatch) { throw 'auto-detect needs -IddMatch (adapter device path regex), or give -IddLuid and -IddTargetId' }
    $how = "auto adapterPath -match '$IddMatch'"
    $cand = @($recs | Where-Object { $_.IsIdd })
  }
  if ($AllPaths) {
    $seen = @{}
    $first = [Collections.Generic.List[object]]::new()
    foreach ($c in $cand) {
      $key = '{0}/{1}' -f $c.AdapterLuid, $c.TargetId
      if (-not $seen.ContainsKey($key)) { $seen[$key] = $true; $first.Add($c) }
    }
    $cand = $first.ToArray()
    $how += '; QDC_ALL_PATHS, target available, first path per target'
  }
  return [pscustomobject]@{ How = $how; Candidates = $cand }
}

# 唯一一个调 SetDisplayConfig 的地方：-DryRun 下带 APPLY 的调用直接抛（VALIDATE 之后各处已经 return，这里是第二道闸）
function Invoke-Sdc([uint32]$NumPaths, [IntPtr]$Paths, [uint32]$NumModes, [IntPtr]$Modes, [uint32]$Flags) {
  if ($DryRun -and ($Flags -band $SDC_APPLY)) { throw ('internal error: SetDisplayConfig APPLY (flags=0x{0:X}) under -DryRun' -f $Flags) }
  return [Rk3588CcdNative]::SetDisplayConfig($NumPaths, $Paths, $NumModes, $Modes, $Flags)
}

# 交一条活动路径 + 它自己的 source / target 模式：source 位置设为 (0,0)（learn DISPLAYCONFIG_SOURCE_MODE：(0,0) 的 source 就是主屏），
# 路径里的模式下标改指新数组（source → 0，target → 1；没有 target 模式就标 INVALID，让系统按最佳模式补）
function New-ActiveSupply([object]$Snap, [object]$P) {
  if (-not $P.SourceModeValid) { Say 'selected path has no source mode in the query; cannot place it at (0,0)'; return $null }
  $path = [byte[]]$P.Raw.Clone()
  $modes = [Collections.Generic.List[byte[]]]::new()
  $src = New-Object byte[] $MODE_BYTES
  [Array]::Copy($Snap.ModeBytes, [int]($P.SourceModeIdx * $MODE_BYTES), $src, 0, $MODE_BYTES)
  Set-U32 $src 28 0
  Set-U32 $src 32 0
  $modes.Add($src)
  Set-U32 $path 12 0
  if ($P.TargetModeValid) {
    $tgt = New-Object byte[] $MODE_BYTES
    [Array]::Copy($Snap.ModeBytes, [int]($P.TargetModeIdx * $MODE_BYTES), $tgt, 0, $MODE_BYTES)
    $modes.Add($tgt)
    Set-U32 $path 32 1
  } else {
    Set-U32 $path 32 $DISPLAYCONFIG_PATH_MODE_IDX_INVALID
  }
  Set-U32 $path 68 ((Get-U32 $path 68) -bor $DISPLAYCONFIG_PATH_ACTIVE)
  $text = 'supplied: 1 path (source {0} -> mode[0] {1}x{2} at (0,0), was ({3},{4}); target {5} -> {6}), {7} mode(s)' -f
    $P.SourceId, $P.Width, $P.Height, $P.PositionX, $P.PositionY, $P.TargetId,
    $(if ($P.TargetModeValid) { 'mode[1] {0}x{1}' -f $P.TargetWidth, $P.TargetHeight } else { 'mode INVALID' }), $modes.Count
  return [pscustomobject]@{ Path = $path; Modes = $modes; Text = $text }
}

# 只交路径（QDC_ALL_PATHS 里的非活动路径）：source / target 模式下标都标 INVALID、不交模式数组，标 ACTIVE。
# learn SetDisplayConfig Remarks：下标为 INVALID 表示没给这个模式，缺的由 best mode logic 补；同样的路径数据带
# SDC_USE_SUPPLIED_DISPLAY_CONFIG 时用 best mode logic 生成模式（SDC_TOPOLOGY_SUPPLIED 那段）。
function New-PathOnlySupply([object]$P) {
  $path = [byte[]]$P.Raw.Clone()
  Set-U32 $path 12 $DISPLAYCONFIG_PATH_MODE_IDX_INVALID
  Set-U32 $path 32 $DISPLAYCONFIG_PATH_MODE_IDX_INVALID
  Set-U32 $path 68 $DISPLAYCONFIG_PATH_ACTIVE
  $text = 'supplied: 1 path only (adapter {0} source {1} -> target {2}, was active={3}), 0 modes (source / target mode INVALID -> best mode logic)' -f
    $P.AdapterLuid, $P.SourceId, $P.TargetId, $P.Active
  return [pscustomobject]@{ Path = $path; Modes = [Collections.Generic.List[byte[]]]::new(); Text = $text }
}

# SUPPLIED | ALLOW_CHANGES：先 VALIDATE；-DryRun 到此为止；再 APPLY | SAVE_TO_DATABASE（= 0x6A0，开发板实测 rc=0）。
# 返回 @{ Validate; Apply }（Apply 没调时为 $null）
function Invoke-Supplied([object]$Supply) {
  Say $Supply.Text
  # Path 是 byte[]：直接传，别用 @($x) 展开——那会把字节拆成 72 个元素（展开后开发板报 "Copy" 的参数 4 越界）。
  $n = $Supply.Modes.Count
  $pathPtr = [Runtime.InteropServices.Marshal]::AllocHGlobal($PATH_BYTES)
  $modePtr = if ($n) { [Runtime.InteropServices.Marshal]::AllocHGlobal($MODE_BYTES * $n) } else { [IntPtr]::Zero }
  try {
    [Runtime.InteropServices.Marshal]::Copy($Supply.Path, 0, $pathPtr, $PATH_BYTES)
    for ($i = 0; $i -lt $n; $i++) { [Runtime.InteropServices.Marshal]::Copy($Supply.Modes[$i], 0, [IntPtr]::Add($modePtr, $i * $MODE_BYTES), $MODE_BYTES) }
    $base = $SDC_USE_SUPPLIED_DISPLAY_CONFIG -bor $SDC_ALLOW_CHANGES
    $rcV = Invoke-Sdc 1 $pathPtr ([uint32]$n) $modePtr ($base -bor $SDC_VALIDATE)
    Say ('SetDisplayConfig(SUPPLIED|ALLOW_CHANGES|VALIDATE flags=0x{0:X}) rc={1} ({2})' -f ($base -bor $SDC_VALIDATE), $rcV, (Get-RcText $rcV))
    if ($rcV -ne 0) { return [pscustomobject]@{ Validate = [int]$rcV; Apply = $null } }
    if ($DryRun) { Say 'DRYRUN: VALIDATE succeeded; APPLY was not called'; return [pscustomobject]@{ Validate = 0; Apply = $null } }
    $applyFlags = $base -bor $SDC_APPLY -bor $SDC_SAVE_TO_DATABASE
    $rcA = Invoke-Sdc 1 $pathPtr ([uint32]$n) $modePtr $applyFlags
    Say ('SetDisplayConfig(SUPPLIED|ALLOW_CHANGES|APPLY|SAVE_TO_DATABASE flags=0x{0:X}) rc={1} ({2})' -f $applyFlags, $rcA, (Get-RcText $rcA))
    return [pscustomobject]@{ Validate = 0; Apply = [int]$rcA }
  } finally {
    [Runtime.InteropServices.Marshal]::FreeHGlobal($pathPtr)
    if ($modePtr -ne [IntPtr]::Zero) { [Runtime.InteropServices.Marshal]::FreeHGlobal($modePtr) }
  }
}

# 只留 IDD 一条路径并放在 (0,0) 当主屏、存库。
#   1. 目标在活动路径里（-WaitSec 内等它出现）：交它自己的路径 + 两个模式（0x460 / 0x6A0，开发板实测 rc=0）。
#   2. 不在（只留 disp 时）：QDC_ALL_PATHS 里取它的非活动路径，只交路径（模式全 INVALID）。
#   3. 2 的 VALIDATE 不过：EXTEND（两块都进活动路径），再走 1。-DryRun 时 EXTEND 也只 VALIDATE，后面那步不验。
# 之后 1.5 s 重查：VERIFY = 活动路径只剩 IDD 且在 (0,0)；VERIFY-DB = 数据库"当前"记录也只剩 IDD
# （learn QDC_DATABASE_CURRENT：数据库里为当前连着的显示器定义的活动路径；这组显示器下次出现时 Windows 按它点亮，开发板实测装 IDD 时即如此）。
function Apply-Only {
  $label = 'IDD'
  $deadline = (Get-Date).AddSeconds([Math]::Max(0, $WaitSec))
  $p = $null
  while ($true) {
    $snap = Get-ActiveConfig
    if ($snap.Result -ne 0) { return [int]$snap.Result }
    $sel = Select-IddPaths $snap
    if ($sel.Candidates.Count -eq 1) { $p = $sel.Candidates[0]; break }
    Say ('{0} path selection ({1}): expected exactly one active path, got {2}' -f $label, $sel.How, $sel.Candidates.Count)
    if ($sel.Candidates.Count -gt 1) {
      Say ('hint: several IDD monitors are active (Count > 1); -Mode query prints each one as connector-<n>, pick one with -IddLuid + -IddTargetId')
      return 2
    }
    if ((Get-Date) -ge $deadline) { break }
    Start-Sleep -Seconds 1
  }
  $r = $null
  if ($p -and -not $PreferAllPaths) {
    Say ('{0} selected ({1}): path[{2}] adapter={3} source={4} target={5} output={6} position=({7},{8}) gdi={9}' -f
      $label, $sel.How, $p.Index, $p.AdapterLuid, $p.SourceId, $p.TargetId, $p.OutputTechnology, $p.PositionX, $p.PositionY, $p.GdiName)
    $sup = New-ActiveSupply $snap $p
    if (-not $sup) { return 3 }
    $r = Invoke-Supplied $sup
    if ($r.Validate -ne 0) { return $r.Validate }
  } else {
    if ($p) { Say "-PreferAllPaths: the $label path is active but taking the QDC_ALL_PATHS path-only branch (test)" }
    else { Say "$label not in the active paths: looking it up in QDC_ALL_PATHS, supplying the path only" }
    $all = Get-Snapshot $QDC_ALL_PATHS
    if ($all.Result -ne 0) { Say ('QueryDisplayConfig(ALL_PATHS) rc={0} ({1})' -f $all.Result, (Get-RcText $all.Result)); return [int]$all.Result }
    $sel = Select-IddPaths $all -AllPaths
    Say ('QDC_ALL_PATHS: paths={0} modes={1}; {2} candidate(s) ({3})' -f $all.PathCount, $all.ModeCount, $sel.Candidates.Count, $sel.How)
    foreach ($c in $sel.Candidates) { Say ('candidate ' + (Format-PathShort $c)) }
    if ($sel.Candidates.Count -ne 1) {
      Say 'hint: no single available IDD target (installed? device started? or give -IddLuid + -IddTargetId from -Mode query)'
      return 2
    }
    $p = $sel.Candidates[0]
    $r = Invoke-Supplied (New-PathOnlySupply $p)
    if ($r.Validate -ne 0) {
      Say ("path-only VALIDATE rc={0}; fallback: EXTEND (puts both screens in the active paths), then supply the $label path from the active paths" -f $r.Validate)
      $rcE = Apply-Topology 'EXTEND' $SDC_TOPOLOGY_EXTEND
      if ($rcE -ne 0) { return $rcE }
      if ($DryRun) { Say "DRYRUN: after EXTEND the $label path would be supplied from the active paths (not validated here: needs the EXTEND APPLY first)"; return 0 }
      $snap = Get-ActiveConfig -Quiet
      if ($snap.Result -ne 0) { return [int]$snap.Result }
      $sel = Select-IddPaths $snap
      if ($sel.Candidates.Count -ne 1) { Say ('{0} path selection after EXTEND ({1}): expected exactly one active path, got {2}' -f $label, $sel.How, $sel.Candidates.Count); return 2 }
      $p = $sel.Candidates[0]
      $sup = New-ActiveSupply $snap $p
      if (-not $sup) { return 3 }
      $r = Invoke-Supplied $sup
      if ($r.Validate -ne 0) { return $r.Validate }
    }
  }
  if ($DryRun) { return 0 }
  if ($r.Apply -ne 0) { return $r.Apply }
  Start-Sleep -Milliseconds 1500
  Say '--- after APPLY'
  $after = Get-ActiveConfig
  $act = @($after.Records | Where-Object { $_.Active })
  if ($act.Count -eq 1 -and $act[0].AdapterLuid -eq $p.AdapterLuid -and $act[0].TargetId -eq $p.TargetId -and $act[0].Primary) {
    Say ('VERIFY ok: only the {0} path is active, primary at (0,0), gdi={1}' -f $label, $act[0].GdiName)
  } else {
    Say ('VERIFY MISMATCH: active paths={0}; expected only adapter={1} target={2} at (0,0)' -f $act.Count, $p.AdapterLuid, $p.TargetId)
  }
  $db = $after.Db
  if ($db -and $db.Result -eq 0) {
    $dbp = @($db.Records)
    $topo = Get-TopologyName $db.TopologyId
    if ($dbp.Count -eq 1 -and $dbp[0].AdapterLuid -eq $p.AdapterLuid -and $dbp[0].TargetId -eq $p.TargetId) {
      Say ('VERIFY-DB ok: database current for this display set = {0} with only the {1} path (Windows re-applies it when the same set shows up again)' -f $topo, $label)
    } else {
      Say ('VERIFY-DB MISMATCH: database current = {0} with {1} path(s); expected only adapter={2} target={3}' -f $topo, $dbp.Count, $p.AdapterLuid, $p.TargetId)
    }
  } else {
    Say 'VERIFY-DB skipped: QueryDisplayConfig(DATABASE_CURRENT) failed'
  }
  return $r.Apply
}

function Apply-Topology([string]$Name, [uint32]$TopologyFlag) {
  Say "--- before $Name"
  [void](Get-ActiveConfig)
  $rcV = Invoke-Sdc 0 ([IntPtr]::Zero) 0 ([IntPtr]::Zero) ($TopologyFlag -bor $SDC_VALIDATE)
  Say ('SetDisplayConfig({0}|VALIDATE) rc={1} ({2})' -f $Name, $rcV, (Get-RcText $rcV))
  if ($rcV -ne 0) { return [int]$rcV }
  if ($DryRun) { Say 'DRYRUN: VALIDATE succeeded; APPLY was not called'; return 0 }
  $rcA = Invoke-Sdc 0 ([IntPtr]::Zero) 0 ([IntPtr]::Zero) ($TopologyFlag -bor $SDC_APPLY)
  Say ('SetDisplayConfig({0}|APPLY) rc={1} ({2})' -f $Name, $rcA, (Get-RcText $rcA))
  if ($rcA -eq 0) {
    Start-Sleep -Milliseconds 1500
    Say "--- after $Name"
    [void](Get-ActiveConfig)
  }
  return [int]$rcA
}

$script:SessionId = (Get-Process -Id $PID).SessionId
$script:ConsoleSession = [Rk3588CcdNative]::WTSGetActiveConsoleSessionId()
$exitCode = 0
try {
  Say ('=== ccd-topo mode={0} dryrun={1} session={2} console={3} user={4} ps={5}' -f $Mode, [bool]$DryRun, $script:SessionId,
    $script:ConsoleSession, [Environment]::UserName, $PSVersionTable.PSVersion)
  Say "log=$LogPath"
  if ($Mode -ne 'query' -and $script:SessionId -ne $script:ConsoleSession) {
    Say 'WARNING: not the console session; SetDisplayConfig will return 5 (run in session 1 via x8-run1.ps1)'
  }
  switch ($Mode) {
    'query' { $s = Get-ActiveConfig; Write-IddIdentity $s; $exitCode = [int]$s.Result }
    'idd' { $exitCode = Apply-Only }
    'extend' { $exitCode = Apply-Topology 'EXTEND' $SDC_TOPOLOGY_EXTEND }
    'internal' { $exitCode = Apply-Topology 'INTERNAL' $SDC_TOPOLOGY_INTERNAL }
  }
  Say "=== done rc=$exitCode"
} catch {
  Say "ERROR: $($_.Exception.Message) (line $($_.InvocationInfo.ScriptLineNumber))"
  $exitCode = 1
}
exit $exitCode
