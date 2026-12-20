# mira-state.ps1：投屏判定与 Miracast 相关状态的只读汇总（DSP-MIRA-STACK 的读数工具）。
# 用途：开发板判据与排障时一条命令读全判定与状态；输出行含义与判读见
#   docs/display/miracast/inbox-stack/reference.md。电脑上也能跑：没有无线网卡是正常情况，如实写出，退出码仍 0。
# 读什么（六节）：
#   1. netsh wlan show drivers 中含 "Wireless Display" 的行：显卡与 Wi-Fi 两侧的"支持无线显示"判定。
#   2. netsh wlan show wirelesscapabilities 中含 WDI、Direct、P2P、Miracast、Channel Switch 的行：Wi-Fi 一侧的能力。
#   3. Media Foundation 视频编码组件类别（MFT_CATEGORY_VIDEO_ENCODER = {f79eac7d-e545-4387-bdee-d647d7bde42a}
#      [SDK: um/mfapi.h]）下各组件的名称与 MFTFlags：系统能选到哪些编码器。组件可以注册在全局
#      （HKLM\SOFTWARE\Classes\MediaFoundation\Transforms）或按适配器（设备软件键下的 MediaFoundation\Transforms）；
#      两处都读，另写出 HardwareMFT 键的开关值。
#   4. Get-NetConnectionProfile 的名称与网络类别：板上有线网络是否算可信连接（经现有网络投屏的前提）。
#   5. Get-NetAdapter -IncludeHidden 中名称为 WLAN* 的适配器状态。
#   6. 日志名含 Miracast、WFD、WiFiDisplay、WiFi-Direct、Projection、WLAN-AutoConfig 的事件日志与记录数；
#      -EventMinutes <n> 时再导出这些日志最近 n 分钟的事件。
# 只读：不改注册表、不改系统设置、不开关网络。个别查询失败写成 ERROR 行继续读后面的节，不影响退出码。
# 程序输出一律英文：经 ssh 传回的中文会乱码（tools\board 下脚本的共同约定）。
# 用法（开发板或电脑，pwsh 7；经 ssh 也能跑）：
#   pwsh -NoProfile -File mira-state.ps1 [-EventMinutes <分钟>]
# 末行：RESULT INFO sections=6 errors=<n>。只记录不判：INFO 表示一项都没判，相当于 kmtprobe 只读子命令末行的 pass=0、skip≥1；errors 是写出 ERROR 行的节数。
# 退出码：0 = 六节读完（个别 ERROR 行不改退出码）；2 = 用法错误。
# 只支持 pwsh 7：Windows PowerShell 5.1 按 ANSI 代码页读无 BOM 的 UTF-8，中文注释会吃掉换行。
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param([int]$EventMinutes = 0)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$MftCategoryGuid = '{f79eac7d-e545-4387-bdee-d647d7bde42a}'
$MftCategoryBare = 'f79eac7d-e545-4387-bdee-d647d7bde42a'
$MftGlobalRoot   = 'HKLM:\SOFTWARE\Classes\MediaFoundation\Transforms'
$MftClassRoot    = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class'
$HwMftKey        = 'HKLM:\SOFTWARE\Microsoft\Windows Media Foundation\HardwareMFT'
$LogNameWords    = 'Miracast|WFD|WiFiDisplay|WiFi-Direct|Projection|WLAN-AutoConfig'
$CapsWords       = 'WDI|Direct|P2P|Miracast|Channel Switch'

function Say([string]$s = '') { Write-Host $s }
function YesNo([bool]$b) { if ($b) { 'yes' } else { 'no' } }
$Script:SectionErrors = 0
function Say-Error([string]$Section, [string]$Why) {
  $Script:SectionErrors++
  Say ('ERROR: {0}: {1}' -f $Section, $Why)
}
# 每节一个 try/catch：一节失败只写一行 ERROR（含异常信息），后面的节照读。
function Invoke-Section([string]$Name, [scriptblock]$Body) {
  try {
    & $Body
  } catch {
    Say-Error $Name ('{0} (at line {1})' -f $_.Exception.Message, $_.InvocationInfo.ScriptLineNumber)
  }
}
# StrictMode 下安全地读对象属性：属性不存在时给 $null，不让整个脚本停（注册表值、日志对象都用它）。
function Get-PropSafe([object]$Obj, [string]$Name) {
  if ($null -eq $Obj) { return $null }
  $p = $Obj.PSObject.Properties[$Name]
  if ($null -eq $p) { return $null }
  return $p.Value
}
# MFTFlags 的低 6 位按 MFT_ENUM_FLAG 的位名展开 [SDK: um/mfapi.h]；未注册时没有这个值。
function Get-MftFlagText([object]$Flags) {
  if ($null -eq $Flags) { return 'value not registered' }
  $names = [Collections.Generic.List[string]]::new()
  foreach ($f in @(@('SYNCMFT', 1), @('ASYNCMFT', 2), @('HARDWARE', 4), @('FIELDOFUSE', 8), @('LOCALMFT', 16), @('TRANSCODE_ONLY', 32))) {
    if (([int]$Flags) -band $f[1]) { $names.Add($f[0]) }
  }
  if ($names.Count -eq 0) { return 'no known bit set' }
  return ($names -join '+')
}
function Get-NetCategoryName([int]$C) {
  switch ($C) {
    0 { return 'public' }
    1 { return 'private' }
    2 { return 'domain authenticated' }
    default { return 'unknown' }
  }
}
# netsh 的输出按行收成字符串数组（stderr 一并收进来，rc 单独记）。
# 控制台代码页非 65001 的系统（中文 Windows）上，netsh 经管道输出的本地化文本按缺省代码页解出来是乱码，
# 且"Wireless Display"判定行是中文，节 1 的筛选词匹配不上；把解码强制成 UTF-8 后 netsh 输出英文原文
# （电脑实测：中文 Windows 上两节都得到英文行）。改不了代码页（没有控制台句柄）时按原样收。
function Read-Netsh([string[]]$NetshArgs) {
  $prev = [Console]::OutputEncoding
  $set  = $false
  try {
    [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
    $set = $true
  } catch { }
  try {
    $out = @(& netsh @NetshArgs 2>&1 | ForEach-Object { "$_" })
  } finally {
    if ($set) { [Console]::OutputEncoding = $prev }
  }
  return [pscustomobject]@{ Rc = $LASTEXITCODE; Lines = $out }
}

# ---- 主流程开头：参数与机器信息 ------------------------------------------------------------------------------------------
if ($EventMinutes -lt 0 -or $EventMinutes -gt 10080) {
  Say 'ERROR: usage: -EventMinutes accepts 0 (list the logs only, the default) or 1..10080 minutes'
  exit 2
}
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
Say ('mira-state: read-only Miracast and wireless-display status on {0} at {1} (admin={2}, eventMinutes={3})' -f
     $env:COMPUTERNAME, (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), (YesNo $admin), $EventMinutes)

# ---- 节 1：netsh wlan show drivers 的"Wireless Display"行 -------------------------------------------------------------
Invoke-Section 'netsh wlan show drivers' {
  Say '-- netsh wlan show drivers: lines containing "Wireless Display" --'
  $r = Read-Netsh @('wlan', 'show', 'drivers')
  $hits = @($r.Lines | Where-Object { $_ -match 'Wireless Display' })
  if ($hits.Count -gt 0) {
    foreach ($h in $hits) { Say ('  ' + $h.Trim()) }
    return
  }
  if ($r.Rc -ne 0 -or @($r.Lines | Where-Object { $_ -match 'no wireless interface' }).Count -gt 0) {
    Say ('  no wireless interface on this system (netsh rc={0}): {1}' -f $r.Rc, (($r.Lines | ForEach-Object { $_.Trim() }) -join ' | '))
    Say '  the board has no Wi-Fi NIC until the Wi-Fi driver is installed; the graphics-side verdict alone comes from kmtprobe miracast'
    return
  }
  Say '  the command succeeded but printed no "Wireless Display" line (a netsh in another language prints it in the OS language)'
}

# ---- 节 2：netsh wlan show wirelesscapabilities 的相关行 --------------------------------------------------------------
Invoke-Section 'netsh wlan show wirelesscapabilities' {
  Say '-- netsh wlan show wirelesscapabilities: lines containing WDI / Direct / P2P / Miracast / Channel Switch --'
  $r = Read-Netsh @('wlan', 'show', 'wirelesscapabilities')
  $hits = @($r.Lines | Where-Object { $_ -match $CapsWords })
  if ($hits.Count -gt 0) {
    foreach ($h in $hits) { Say ('  ' + $h.Trim()) }
    return
  }
  if ($r.Rc -ne 0 -or @($r.Lines | Where-Object { $_ -match 'no wireless interface' }).Count -gt 0) {
    Say ('  no wireless interface on this system (netsh rc={0}): {1}' -f $r.Rc, (($r.Lines | ForEach-Object { $_.Trim() }) -join ' | '))
    return
  }
  Say '  the command succeeded but no line matched the words above'
}

# ---- 节 3：视频编码组件 ------------------------------------------------------------------------------------------------
# 组件注册在两类位置，两处都读：全局（HKLM\SOFTWARE\Classes\MediaFoundation\Transforms）与按适配器
# （设备软件键下的 MediaFoundation\Transforms）。本驱动的安装包只写按适配器这一处。
# 组件键的缺省值是名称，MFTFlags 是数值；类别键下逐个子键是 CLSID，类别键名不带花括号。
function Get-RegDefaultValue([string]$KeyPath) {
  $k = Get-Item -LiteralPath $KeyPath -ErrorAction Stop
  return $k.GetValue('')
}
# 读一个注册位置，逐组件写两行：来源与 CLSID、名称与 MFTFlags。个别组件读失败写 ERROR 行后继续下一个。
function Show-MftScope([string]$TransformsRoot, [string]$ScopeText) {
  $cat = Join-Path $TransformsRoot ('Categories\' + $MftCategoryBare)
  $clsids = @()
  if (Test-Path -LiteralPath $cat) { $clsids = @(Get-ChildItem -LiteralPath $cat -ErrorAction SilentlyContinue) }
  Say ('  scope={0} component(s)={1}' -f $ScopeText, $clsids.Count)
  if ($clsids.Count -eq 0) {
    Say '    none: no component under this category key'
    return
  }
  foreach ($k in $clsids) {
    $comp = Join-Path $TransformsRoot $k.PSChildName
    try {
      $name  = Get-RegDefaultValue $comp
      $props = Get-ItemProperty -LiteralPath $comp -ErrorAction Stop
      $flags = Get-PropSafe $props 'MFTFlags'
    } catch {
      Say-Error 'video encoder MFTs' ('{0}: {1}' -f $comp, $_.Exception.Message)
      continue
    }
    Say ('    mft {0} scope={1}' -f $k.PSChildName, $ScopeText)
    Say ('      name="{0}" mftflags={1} ({2})' -f $(if ($null -ne $name) { [string]$name } else { '' }),
         $(if ($null -ne $flags) { $flags } else { 'n/a' }), (Get-MftFlagText $flags))
  }
}
Invoke-Section 'video encoder MFTs' {
  Say ('-- Media Foundation video encoder MFT category {0}: global and per-adapter registrations --' -f $MftCategoryGuid)
  Show-MftScope $MftGlobalRoot 'global'
  # 按适配器：每个显示类设备的驱动软件键（形如 {4d36e968-…}\0001）下各有一份注册。
  foreach ($dev in @(Get-PnpDevice -Class Display -ErrorAction SilentlyContinue)) {
    $label = '"{0}"' -f $dev.FriendlyName
    try {
      $key = (Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName DEVPKEY_Device_Driver -ErrorAction Stop).Data
    } catch {
      Say-Error 'video encoder MFTs' ('{0}: {1}' -f $label, $_.Exception.Message)
      continue
    }
    if ([string]::IsNullOrWhiteSpace($key)) {
      Say-Error 'video encoder MFTs' ('{0}: the device has no driver key (DEVPKEY_Device_Driver is empty)' -f $label)
      continue
    }
    try {
      Show-MftScope (Join-Path $MftClassRoot ($key + '\MediaFoundation\Transforms')) ('{0} key={1}' -f $label, $key)
    } catch {
      Say-Error 'video encoder MFTs' ('{0} key={1}: {2}' -f $label, $key, $_.Exception.Message)
    }
  }
  # 硬件编码组件的全局开关：键不在时系统按全部关闭处理。
  $present = Test-Path -LiteralPath $HwMftKey
  Say ('  HardwareMFT present={0} key={1}' -f (YesNo $present), $HwMftKey)
  if ($present) {
    $hwProps = Get-ItemProperty -LiteralPath $HwMftKey -ErrorAction SilentlyContinue
    foreach ($v in @('EnableEncoders', 'EnableDecoders', 'EnableVideoProcessors')) {
      $val = Get-PropSafe $hwProps $v
      Say ('    {0}={1}' -f $v, $(if ($null -ne $val) { $val } else { 'absent' }))
    }
  }
}

# ---- 节 4：网络连接档案的名称与类别 ------------------------------------------------------------------------------------
Invoke-Section 'net connection profiles' {
  Say '-- Get-NetConnectionProfile: name and category --'
  $profiles = @(Get-NetConnectionProfile -ErrorAction Stop)
  if ($profiles.Count -eq 0) {
    Say '  none (no connected network)'
    return
  }
  foreach ($p in $profiles) {
    Say ('  profile name="{0}" category={1} ({2})' -f $p.Name, $p.NetworkCategory, (Get-NetCategoryName ([int]$p.NetworkCategory)))
  }
}

# ---- 节 5：WLAN* 适配器的状态 ------------------------------------------------------------------------------------------
Invoke-Section 'WLAN adapters' {
  Say '-- Get-NetAdapter -IncludeHidden: adapters named WLAN* --'
  $ad = @(Get-NetAdapter -IncludeHidden -ErrorAction Stop | Where-Object { $_.Name -like 'WLAN*' })
  if ($ad.Count -eq 0) {
    Say '  none (no adapter named WLAN*: expected on the board until the Wi-Fi driver is installed)'
    return
  }
  foreach ($a in $ad) {
    Say ('  adapter name={0} status={1} description="{2}" ifIndex={3}' -f $a.Name, $a.Status, $a.InterfaceDescription, $a.ifIndex)
  }
}

# ---- 节 6：Miracast 相关事件日志 ----------------------------------------------------------------------------------------
function Export-LogEvents([string]$LogName, [datetime]$Since) {
  try {
    $events = @(Get-WinEvent -FilterHashtable @{ LogName = $LogName; StartTime = $Since } -ErrorAction Stop)
  } catch {
    Say ('  -- {0}: 0 event(s) in the window or unreadable: {1}' -f $LogName, $_.Exception.Message.Trim())
    return
  }
  Say ('  -- {0}: {1} event(s) since {2:yyyy-MM-dd HH:mm:ss} --' -f $LogName, $events.Count, $Since)
  foreach ($e in $events) {
    $msg = if ($null -ne $e.Message) { ($e.Message -split "`r?`n")[0] } else { '' }
    if ($msg.Length -gt 200) { $msg = $msg.Substring(0, 200) + '...' }
    Say ('  event {0:yyyy-MM-dd HH:mm:ss} id={1} level={2} {3}: {4}' -f $e.TimeCreated, $e.Id, $e.LevelDisplayName, $e.ProviderName, $msg)
  }
}
Invoke-Section 'event logs' {
  Say '-- event logs whose name contains Miracast / WFD / WiFiDisplay / WiFi-Direct / Projection / WLAN-AutoConfig --'
  $logs = @(Get-WinEvent -ListLog * -ErrorAction SilentlyContinue | Where-Object { $_.LogName -match $LogNameWords })
  if ($logs.Count -eq 0) {
    Say '  none found'
    return
  }
  foreach ($l in $logs) {
    $records = Get-PropSafe $l 'RecordCount'
    $enabled = Get-PropSafe $l 'IsLogEnabled'
    Say ('  log {0} records={1} enabled={2}' -f $l.LogName,
         $(if ($null -ne $records) { $records } else { 'n/a' }),
         $(if ($null -ne $enabled) { YesNo ([bool]$enabled) } else { 'n/a' }))
  }
  if ($EventMinutes -gt 0) {
    $since = (Get-Date).AddMinutes(-$EventMinutes)
    foreach ($l in $logs) { Export-LogEvents $l.LogName $since }
  }
}

# ---- 收尾 ---------------------------------------------------------------------------------------------------------------
Say ('RESULT INFO sections=6 errors={0}' -f $Script:SectionErrors)
exit 0
