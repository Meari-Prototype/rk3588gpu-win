# vmon-config.ps1：开发板（管理员 pwsh）改内置虚拟显示器的三个值，并等驱动确认生效。
#   驱动每 2 秒重读设备硬件键的 Presence、Count、Mode（WdfDeviceOpenRegistryKey，PLUGPLAY_REGKEY_DEVICE），
#   改值不停用设备、不重启宿主进程。本脚本用 CM_Open_DevNode_Key（CM_REGISTRY_HARDWARE）打开在场设备的同一个
#   硬件键再写值，等驱动日志里出现取值与写入一致的 "VMON config applied" 行，凭它确认生效；等不到就提示加 -Restart。
#   硬件键是设备实例键（HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>）下的 Device Parameters，不是实例键本身：
#   值写在实例键上时驱动读不到，配置不生效、也没有 observed 行。脚本不拼路径，首行 key= 写出所开键的内核路径。
#   旧版本把三个值放在 HKLM\SOFTWARE\RK3588\VirtualMonitor；驱动能写时升级后第一次读到会搬进硬件键，旧值不删，
#   硬件键只能只读打开时每次读都回退旧值。本脚本只写新位置。
#   -Restart 对在场的 RK3588IDD 设备运行 pnputil /restart-device：等于一条命令版的"停用再启用"，
#   虚拟屏会全部消失再出现，只在驱动没有运行时生效（旧版本）时当退路用。
#   -DryRun 不写注册表、不运行 pnputil；没有管理员权限也能运行，所以电脑上自测用它加造的日志。
#   只支持 pwsh 7：Windows PowerShell 5.1 按系统 ANSI 代码页读无 BOM 的 UTF-8，中文注释会吃掉换行。
#   用法、RESULT 行与退出码见 docs/virtual-display/config/runtime-apply/README.md 的"板上脚本"。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-CFG-APPLY-SCR
<#
.SYNOPSIS
  改内置虚拟显示器的 Presence / Count / Mode，等驱动写 VMON config applied 行。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1                              # 只查看
  pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 4
  pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Presence 1 -WaitSec 20
  pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Mode 1280x720@60
  pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Reset
  pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 2 -Restart -DryRun
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [switch]$Show,
  [string]$Presence = '',          # '' = 不写；'0' / '1'
  [string]$Count = '',             # '' = 不写；'1'..'4'
  [string]$Mode = '',              # '' = 不写；<宽>x<高>@<刷新>
  [switch]$Reset,
  [switch]$Restart,
  [int]$WaitSec = 10,
  [switch]$DryRun,
  [switch]$AssumeDisabled,         # 自测用：把设备当成停用（电脑上没有 RK3588IDD 设备，只能这样核 saved 那条）
  [string]$LogDir = 'C:\rock5t\idd\logs'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }

# 三个值在设备的硬件键里。没有设备时 $InstanceId 为空，只读当作"键不在"，写值前已要求设备在场。
$InstanceId = ''
$ValueNames = 'Presence', 'Count', 'Mode'
# 驱动的两行配置日志（格式见 docs/virtual-display/config/runtime-apply/design.md）：脚本等的是第二行，取值从它里面取
$AppliedRe = 'VMON config applied gen=(\d+) presence=(\d+) count=(\d+) mode=(\d+)x(\d+)@(\d+) reported=(\d+)'
$RejectedRe = "Mode raw value '([^']*)' rejected: (.+?)\s*$"

$script:BaseName = ''            # 写入前最新日志的文件名；同名文件只读写入之后追加的部分
$script:BaseLen = 0              # 写入前它的字节数
$script:MinFileTime = $null      # -Restart 之后只看这个时刻以后写过的日志（宿主进程会换一个文件名）

function Say([string]$Text = '') { [Console]::Out.WriteLine($Text) }
function Stop-Rejected([string]$Why) { Say "RESULT: REJECTED ($Why)"; exit 4 }   # 用法错误或校验不过
function Stop-Env([string]$Why) { Say "ERROR: $Why"; exit 2 }                    # 环境问题

# 设备硬件键的打开方式。驱动用 WdfDeviceOpenRegistryKey(PLUGPLAY_REGKEY_DEVICE)，用户态取同一个键用
# CM_Open_DevNode_Key(CM_REGISTRY_HARDWARE)（微软文档 driver-isolation 的 "PnP device registry state" 一节把两者列为
# 同一个硬件键的取法，并要求不写死注册表路径）。常量取值见 SDK 的 cfgmgr32.h：CM_LOCATE_DEVNODE_NORMAL 0、
# CM_REGISTRY_HARDWARE 0、RegDisposition_OpenAlways 0、RegDisposition_OpenExisting 1；KEY_READ 0x20019，
# KEY_READ|KEY_WRITE 0x2001F。NtQueryKey 的 KeyNameInformation（3）取所开键的内核路径，只用于把键写进输出。
$HwKeyApi = @'
using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class RkVmonHwKey {
  [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
  static extern uint CM_Locate_DevNodeW(out uint devInst, string deviceId, uint flags);
  [DllImport("cfgmgr32.dll")]
  static extern uint CM_Open_DevNode_Key(uint devInst, uint samDesired, uint hardwareProfile, uint disposition, out IntPtr key, uint flags);
  [DllImport("ntdll.dll")]
  static extern int NtQueryKey(SafeRegistryHandle key, int infoClass, byte[] buffer, int length, out int resultLength);
  public static uint Open(string instanceId, bool writable, out SafeRegistryHandle key) {
    key = null;
    uint devInst;
    uint cr = CM_Locate_DevNodeW(out devInst, instanceId, 0);
    if (cr != 0) return cr;
    IntPtr h;
    cr = CM_Open_DevNode_Key(devInst, writable ? 0x2001Fu : 0x20019u, 0, writable ? 0u : 1u, out h, 0);
    if (cr == 0) key = new SafeRegistryHandle(h, true);
    return cr;
  }
  public static string Name(SafeRegistryHandle key) {
    byte[] buf = new byte[4096];
    int got;
    if (NtQueryKey(key, 3, buf, buf.Length, out got) < 0 || got < 4) return "";
    int len = BitConverter.ToInt32(buf, 0);
    if (len < 0 || len > got - 4) return "";
    return System.Text.Encoding.Unicode.GetString(buf, 4, len);
  }
}
'@
$script:HwKeyError = ''

# CONFIGRET 码的名字（cfgmgr32.h），只列这里会遇到的
function Get-CrName([uint32]$Cr) {
  switch ($Cr) {
    0x0D { 'CR_NO_SUCH_DEVNODE' } 0x1D { 'CR_REGISTRY_ERROR' } 0x2E { 'CR_NO_SUCH_REGISTRY_KEY' } 0x33 { 'CR_ACCESS_DENIED' }
    default { 'CR_0x{0:X8}' -f $Cr }
  }
}

# 打开在场设备的硬件键；只读时键不在返回 $null，可写时不在就建。打不开时返回 $null，原因写进 $script:HwKeyError。
function Open-HwKey([string]$Id, [bool]$Writable) {
  if (-not ('RkVmonHwKey' -as [type])) { Add-Type -TypeDefinition $HwKeyApi }
  $h = $null
  $cr = [RkVmonHwKey]::Open($Id, $Writable, [ref]$h)
  if ($cr -ne 0) {
    $script:HwKeyError = "CM_Open_DevNode_Key CM_REGISTRY_HARDWARE $(if ($Writable) { 'KEY_READ|KEY_WRITE' } else { 'KEY_READ' }) for $Id returned $(Get-CrName $cr) (0x$('{0:X8}' -f $cr))"
    return $null
  }
  return [Microsoft.Win32.RegistryKey]::FromHandle($h)
}

# 首行 key= 的取值：所开硬件键的内核路径；没有设备时 none，键不在或打不开时写原因
function Get-HwKeyText {
  if (-not $InstanceId) { return 'none' }
  $k = Open-HwKey $InstanceId $false
  if (-not $k) { return "none ($script:HwKeyError)" }
  try {
    $n = [RkVmonHwKey]::Name($k.Handle)
    if ($n) { return $n } else { return 'hardware-key (NtQueryKey gave no name)' }
  } finally { $k.Close() }
}

# 写一个值；打不开硬件键时按环境问题退出，写明原因
function Set-HwValue([string]$Name, $Value, [Microsoft.Win32.RegistryValueKind]$Kind) {
  $k = Open-HwKey $InstanceId $true
  if (-not $k) { Stop-Env "cannot open the device hardware key for writing: $script:HwKeyError" }
  try { $k.SetValue($Name, $Value, $Kind) } finally { $k.Close() }
}

# 删一个值；值不在不算错
function Remove-HwValue([string]$Name) {
  $k = Open-HwKey $InstanceId $true
  if (-not $k) { Stop-Env "cannot open the device hardware key for writing: $script:HwKeyError" }
  try { $k.DeleteValue($Name, $false) } finally { $k.Close() }
}

# 三个值的原值与类型。键不在（没有设备或键读不到）时 Key = $false；值不在时留 $null（驱动按缺省）
function Read-Raw {
  $r = @{ Key = $false }
  foreach ($n in $ValueNames) { $r[$n] = $null; $r["$n.Kind"] = '' }
  if (-not $InstanceId) { return $r }
  $k = Open-HwKey $InstanceId $false
  if (-not $k) { return $r }
  try {
    $r.Key = $true
    $names = $k.GetValueNames()
    foreach ($n in $ValueNames) {
      if ($names -contains $n) { $r[$n] = $k.GetValue($n); $r["$n.Kind"] = [string]$k.GetValueKind($n) }
    }
  } finally { $k.Close() }
  return $r
}

# 在场的虚拟显示器设备；没有 = $null。实例路径：旧根设备 ROOT\DEVGEN\RK3588IDD、SWD\DEVGEN\RK3588IDD，
# 组件设备 SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&<实例>（开发板实测的形状）。旧根设备与组件设备同时在场时
# 取组件设备：按硬件 ID SWC\RKCP3005_RK3588IDD 排在前面。
function Get-IddDevice {
  Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
    Where-Object { $_.InstanceId -match '^(ROOT|SWD)\\.*RK3588IDD' } |
    Sort-Object { if ($_.PSObject.Properties['HardwareID'] -and @($_.HardwareID) -contains 'SWC\RKCP3005_RK3588IDD') { 0 } else { 1 } } |
    Select-Object -First 1
}

# 设备状态：enabled / disabled（问题码 22）/ 其它问题码 / 不在场
function Get-DeviceState($Dev) {
  if (-not $Dev) { return 'not present' }
  $p = if ($null -ne $Dev.ConfigManagerErrorCode) { [int]$Dev.ConfigManagerErrorCode } else { -1 }
  if ($p -eq 22) { return 'disabled' }
  if ($Dev.Status -ne 'OK') { return "problem $p" }
  return 'enabled'
}

# 最新的 rk3588idd-<pid>.log。改名出来的 .log.1 不算（它不是最新的）
function Get-LatestLog {
  $f = @(Get-ChildItem -LiteralPath $LogDir -File -ErrorAction SilentlyContinue |
      Where-Object { $_.Name -match '^rk3588idd-\d+\.log$' -and ($null -eq $script:MinFileTime -or $_.LastWriteTime -ge $script:MinFileTime) } |
      Sort-Object LastWriteTime -Descending)
  if ($f.Count -eq 0) { return $null }
  return $f[0]
}

# 按需共享打开日志：驱动用 FILE_SHARE_READ 开着，这里必须也允许写共享，否则打不开
function Read-LogText([string]$Path, [long]$Start) {
  $fs = $null
  try {
    $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    if ($Start -gt 0 -and $Start -le $fs.Length) { [void]$fs.Seek($Start, [IO.SeekOrigin]::Begin) }
    $sr = [IO.StreamReader]::new($fs, [Text.Encoding]::UTF8)
    $text = $sr.ReadToEnd()
    $sr.Dispose()
    return $text
  } catch { return '' } finally { if ($fs) { $fs.Dispose() } }
}

# 写入之后追加的行（写入前那份内容不看：驱动可能早就写过取值相同的行）
function Read-LogTail {
  $f = Get-LatestLog
  if (-not $f) { return @() }
  $start = 0
  if ($script:BaseName -and $f.Name -eq $script:BaseName) { $start = $script:BaseLen }
  $text = Read-LogText $f.FullName $start
  if (-not $text) { return @() }
  return @($text -split "`r?`n" | Where-Object { $_.Trim() })
}

# 日志里最后一行 applied（-Show 用，也用于"值没变、驱动不会写新行"的判断）
function Get-LastApplied {
  $f = Get-LatestLog
  if (-not $f) { return '' }
  $text = Read-LogText $f.FullName 0
  if (-not $text) { return '' }
  $lines = @($text -split "`r?`n" | Where-Object { $_.Trim() })
  for ($i = $lines.Count - 1; $i -ge 0; $i--) { if ($lines[$i] -match 'VMON config applied gen=') { return $lines[$i] } }
  return ''
}

# 日志行 → RESULT 行：去掉时间戳前缀，把 "VMON config " 换成 "RESULT: "
function Get-AppliedResult([string]$Line) {
  $t = $Line -replace '^\s*\d{2}:\d{2}:\d{2}\.\d{3}\s+', ''
  return ($t -replace '^VMON config ', 'RESULT: ')
}

# ---- 参数与校验（写注册表之前做完；不合格退出码 4） ---------------------------------------------------------------
$write = ($Presence -ne '') -or ($Count -ne '') -or $Mode -or $Reset -or $Restart
if ($Show -and $write) { Stop-Rejected '-Show cannot be combined with -Presence / -Count / -Mode / -Reset / -Restart' }
if ($Reset -and (($Presence -ne '') -or ($Count -ne '') -or $Mode)) {
  Stop-Rejected '-Reset cannot be combined with -Presence / -Count / -Mode: it deletes all three'
}
$presenceSet = $false
$pVal = 0
if ($Presence -ne '') {
  if ($Presence -notmatch '^\s*\d+\s*$') { Stop-Rejected "Presence '$Presence' is not a number: give 0 or 1" }
  $pVal = [int]$Presence
  if ($pVal -gt 1) { Stop-Rejected "Presence $pVal out of range 0..1 (0 = report once the device is enabled, 1 = only when nothing is connected to the two HDMI ports and the Type-C DP output)" }
  $presenceSet = $true
}
$countSet = $false
$cVal = 0
if ($Count -ne '') {
  if ($Count -notmatch '^\s*\d+\s*$') { Stop-Rejected "Count '$Count' is not a number: give 1..4" }
  $cVal = [int]$Count
  if ($cVal -lt 1 -or $cVal -gt 4) { Stop-Rejected "Count $cVal out of range 1..4 (MaxMonitorsSupported is 4)" }
  $countSet = $true
}
# 格式与范围按 docs/virtual-display/config/modes/README.md 的"开关"表。像素时钟上限不算：那要看生成出来的
# 详细时序，驱动算得比脚本准；驱动拒绝时脚本把它写的 "Mode raw value ... rejected" 原样打出来
$modeText = ''
if ($Mode) {
  if ($Mode -notmatch '^\s*(\d{1,4})\s*[xX]\s*(\d{1,4})\s*@\s*(\d{1,3})\s*$') {
    Stop-Rejected "Mode '$Mode' is not <width>x<height>@<refresh> (for example 1920x1080@60)"
  }
  $mw = [int]$Matches[1]; $mh = [int]$Matches[2]; $mr = [int]$Matches[3]
  if ($mw -lt 64 -or $mw -gt 4095 -or $mh -lt 64 -or $mh -gt 4095) {
    Stop-Rejected "Mode '$Mode' width and height must be 64..4095 (EDID detailed timing fields), got ${mw}x${mh}"
  }
  if ($mr -lt 10 -or $mr -gt 240) { Stop-Rejected "Mode '$Mode' refresh must be 10..240 Hz, got $mr" }
  $modeText = '{0}x{1}@{2}' -f $mw, $mh, $mr
}
if ($WaitSec -lt 0 -or $WaitSec -gt 600) { Stop-Rejected "WaitSec $WaitSec out of range 0..600" }
if ($AssumeDisabled -and -not $DryRun) { Stop-Rejected '-AssumeDisabled is a self-test switch: it goes with -DryRun' }

# 缺失、错误类型和非法值按驱动缺省归一化。
function Test-RawDefaults([hashtable]$Raw) {
  if ($Raw['Presence.Kind'] -eq 'DWord' -and $null -ne $Raw['Presence'] -and $Raw['Presence'] -eq 0) { return $false }
  if ($Raw['Count.Kind'] -eq 'DWord' -and $Raw['Count'] -ge 2 -and $Raw['Count'] -le 4) { return $false }
  if ($null -eq $Raw['Mode'] -or $Raw['Mode.Kind'] -ne 'String') { return $true }
  # 驱动按首个空字符截断，最多解析 39 个 ASCII 字符。
  $text = ([string]$Raw['Mode']).Split([char]0)[0]
  $text = $text.Substring(0, [Math]::Min($text.Length, 39))
  if ($text -notmatch '\A[ \t]*([0-9]+)[xX]([0-9]+)@([0-9]+)[ \t]*\z') { return $true }
  $w = [double]$Matches[1]; $h = [double]$Matches[2]; $r = [double]$Matches[3]
  if ($w -lt 64 -or $w -gt 4095 -or $h -lt 64 -or $h -gt 4095 -or $r -lt 10 -or $r -gt 240) { return $true }
  if ($w -eq 1920 -and $h -eq 1080 -and $r -eq 60) { return $true }
  # 像素时钟越界也回缺省，公式与 idd_edid.h 一致。
  $sync = if ($h * 4 -eq $w * 3 -or $h * 5 -eq $w * 4) { 4 } else { 5 }
  $minBlank = 3 + $sync + 6
  $period = [Math]::Floor(([Math]::Floor(1000000000 / $r) - 460000) / ($h + $minBlank))
  $blank = [Math]::Max([Math]::Ceiling(460000 / $period), $minBlank)
  return ([Math]::Ceiling(($w + 160) * ($h + $blank) * $r / 10000) -gt 65535)
}

# Reset 必须核对全部缺省值，其它写入只比指定字段。
function Test-Written([int]$P, [int]$C, [string]$M) {
  if ($Reset) { return ($P -eq 1 -and $C -eq 1 -and $M -eq '1920x1080@60') }
  if ($presenceSet -and $P -ne $pVal) { return $false }
  if ($countSet -and $C -ne $cVal) { return $false }
  if ($modeText -and $M -ne $modeText) { return $false }
  return $true
}

function Test-AppliedLine([string]$Line) {
  if ($Line -notmatch $AppliedRe) { return $false }
  $m = '{0}x{1}@{2}' -f [int]$Matches[4], [int]$Matches[5], [int]$Matches[6]
  return (Test-Written ([int]$Matches[2]) ([int]$Matches[3]) $m)
}

$dev = Get-IddDevice
if ($dev) { $InstanceId = $dev.InstanceId }
$raw = Read-Raw
$state = if ($AssumeDisabled) { 'disabled' } else { Get-DeviceState $dev }
Say ("=== vmon-config key={0} device={1} ({2}) logs={3}" -f (Get-HwKeyText), $(if ($dev) { $dev.InstanceId } else { 'none' }), $state, $LogDir)

# ---- 只查看（不给参数时） ----------------------------------------------------------------------------------------
if (-not $write) {
  foreach ($n in $ValueNames) {
    if (-not $raw.Key) { Say ("{0,-8} not set (no key; driver default)" -f $n) }
    elseif ($null -eq $raw[$n]) { Say ("{0,-8} not set (driver default)" -f $n) }
    else { Say ("{0,-8} {1} ({2})" -f $n, $raw[$n], $raw["$n.Kind"]) }
  }
  $last = Get-LastApplied
  if ($last) { Say ("last     {0}" -f $last) } else { Say 'last     no VMON config applied line in the newest log' }
  exit 0
}

# ---- 环境检查（写值时） ------------------------------------------------------------------------------------------
if (-not $DryRun) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin) { Stop-Env 'run as administrator (or add -DryRun): writing the device hardware key needs it' }
  if (-not $dev) { Stop-Env 'no RK3588IDD device present (install it first: C:\rock5t\idd\install-idd.ps1)' }
  if (-not (Test-Path -LiteralPath $LogDir)) { Stop-Env "log dir not found: $LogDir (install-idd.ps1 creates it; or pass -LogDir)" }
}

# ---- 记下写入前的日志位置，再写值 --------------------------------------------------------------------------------
$base = Get-LatestLog
if ($base -and -not $DryRun) { $script:BaseName = $base.Name; $script:BaseLen = $base.Length }   # -DryRun 没写时刻，整份日志都算
if (-not $DryRun) {
  if ($Reset) {
    if ($raw.Key) {
      foreach ($n in $ValueNames) { Remove-HwValue $n }
      Say 'deleted  Presence, Count, Mode (the driver falls back to its defaults)'
    } else {
      Say "note: the device hardware key is absent: nothing to delete"
    }
  } else {
    if ($presenceSet) { Set-HwValue 'Presence' $pVal DWord; Say "set      Presence = $pVal (REG_DWORD)" }
    if ($countSet) { Set-HwValue 'Count' $cVal DWord; Say "set      Count = $cVal (REG_DWORD)" }
    if ($modeText) { Set-HwValue 'Mode' $modeText String; Say "set      Mode = $modeText (REG_SZ)" }
  }
  # 写完从硬件键读回三个值（- 为不在）：开发板判据凭它核对写进去的确实在驱动读的那个键里
  $rb = Read-Raw
  $rbText = { param($n) if ($null -eq $rb[$n]) { '-' } else { "$($rb[$n])" } }
  Say ("readback presence={0} count={1} mode={2}" -f (& $rbText 'Presence'), (& $rbText 'Count'), (& $rbText 'Mode'))
} else {
  if ($Reset) { Say 'DRYRUN: would delete Presence, Count, Mode (the driver would fall back to its defaults)' }
  if ($presenceSet) { Say "DRYRUN: would set Presence = $pVal (REG_DWORD)" }
  if ($countSet) { Say "DRYRUN: would set Count = $cVal (REG_DWORD)" }
  if ($modeText) { Say "DRYRUN: would set Mode = $modeText (REG_SZ)" }
  Say 'DRYRUN: nothing was written; the wait reads the whole newest log (there is no write moment)'
}

# ---- 设备没运行：只写值，等它启用 --------------------------------------------------------------------------------
$running = ($state -eq 'enabled') -or ($state -eq 'not present' -and $DryRun)
if (-not $running) {
  if ($Restart) { Say 'note: -Restart skipped: the device is not running (the values apply when it is enabled)' }
  # 有问题码与停用都不是"运行中"，但状态不同：措辞分开，避免看日志的人以为设备是停用的
  if ($state -like 'problem *') { Say "RESULT: saved (device not running: $state; applies when it starts)" }
  else { Say 'RESULT: saved (device disabled; applies when enabled)' }
  exit 0
}

# 原值与最新 applied 都确认无变化时免等，Restart 仍须执行。
$same = $Reset -or $presenceSet -or $countSet -or [bool]$modeText
if ($Reset) { $same = Test-RawDefaults $raw }
if ($presenceSet -and -not ($raw['Presence'] -is [int] -and $raw['Presence'] -eq $pVal)) { $same = $false }
if ($countSet -and -not ($raw['Count'] -is [int] -and $raw['Count'] -eq $cVal)) { $same = $false }
if ($modeText -and -not ("$($raw['Mode'])" -eq $modeText)) { $same = $false }
if ($same -and -not $DryRun -and -not $Restart) {
  $last = Get-LastApplied
  if ($last -and (Test-AppliedLine $last)) {
    Say 'INFO: the effective config is unchanged: the driver writes no new applied line'
    Say ((Get-AppliedResult $last) + ' (unchanged)')
    exit 0
  }
}

# ---- -Restart：退路：用一条命令完成"停用再启用" ----------------------------------------------------------------
if ($Restart) {
  if ($DryRun) {
    Say "DRYRUN: would run pnputil /restart-device $(if ($dev) { $dev.InstanceId } else { '<RK3588IDD>' })"
  } else {
    $script:MinFileTime = Get-Date            # 宿主进程换一个 rk3588idd-<pid>.log，只看这之后写过的
    Say "pnputil /restart-device $($dev.InstanceId)"
    & pnputil.exe /restart-device $dev.InstanceId 2>&1 | ForEach-Object { Say "  $_" }
    Say "  (exit $LASTEXITCODE)"
    Start-Sleep -Seconds 2
  }
}

# ---- 等 applied 行（写入时刻之后、取值与写入一致） ----------------------------------------------------------------
$deadline = (Get-Date).AddSeconds($WaitSec)
$lastApplied = ''
while ($true) {
  $hit = ''
  foreach ($l in (Read-LogTail)) {
    if ($modeText -and $l -match $RejectedRe) {
      if ($Matches[1].Trim() -eq $modeText) {
        Say $l                                                                     # 驱动写的原文
        Say "RESULT: REJECTED (driver rejected Mode '$($Matches[1])': $($Matches[2]))"
        exit 1
      }
    }
    if ($l -match $AppliedRe) {
      $lastApplied = $l
      # 后续不匹配也要清掉旧匹配，只认最后一次 applied。
      $hit = if (Test-AppliedLine $l) { $l } else { '' }
    }
  }
  if ($hit) { Say (Get-AppliedResult $hit); exit 0 }
  if ((Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 250
}
if ($lastApplied) { Say "last applied: $lastApplied" }
Say "RESULT: TIMEOUT (no 'VMON config applied' within $WaitSec s; rerun with -Restart)"
exit 1
