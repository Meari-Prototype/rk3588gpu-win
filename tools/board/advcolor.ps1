# advcolor.ps1：逐目标读 Windows 的高级颜色（HDR / WCG）状态；给 -Set 或 -Wcg 时改指定目标的高级颜色设置。
#   不给 -Set 与 -Wcg 时只读：只调 QueryDisplayConfig 与 DisplayConfigGetDeviceInfo，不调
#   DisplayConfigSetDeviceInfo、不调 SetDisplayConfig、不写注册表，不改任何显示设置，输出逐字不变。
#   给 -Set 或 -Wcg 时调 DisplayConfigSetDeviceInfo 改设置，只在开发板上使用：
#     -Set on|off -Target N：先用 SET_HDR_STATE（类型 16），系统回"不支持"时改用 SET_ADVANCED_COLOR_STATE（类型 10）；
#     -Wcg on|off -Target N：用 SET_WCG_STATE（类型 17）；-Set 与 -Wcg 互斥，都要给 -Target。
#   每个目标读两份：
#     DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO（类型 9）：advancedColorSupported、advancedColorEnabled、
#       wideColorEnforced、advancedColorForceDisabled、colorEncoding、bitsPerColorChannel；
#     Windows 11 另读 DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2（类型 15）：
#       highDynamicRangeSupported、highDynamicRangeUserEnabled、wideColorSupported、wideColorUserEnabled、
#       advancedColorActive、advancedColorLimitedByPolicy、activeColorMode。
#   用途：核对驱动报 HdrARGB10ScanoutSupport 之后系统是否认这台显示器支持高级颜色 / HDR。脚本不判对错，读数由人工判读。
#   结构大小与偏移按 SDK 的 wingdi.h：DEVICE_INFO_HEADER 20 字节，
#   DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO 32 字节（能力位 @20、colorEncoding @24、bitsPerColorChannel @28），
#   DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 36 字节（另加 activeColorMode @32）；
#   三个 SET 结构（类型 10、16、17）都是 24 字节：头 20 字节加一个 UINT32，bit0 是开关值。
#   输出全英文，每行一个字段；末行 RESULT。
#   用法（管理员 pwsh 7；经 ssh 也能运行，ssh 落在会话 0 时按会话 0 的显示配置读）：
#     pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1
#     pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1 -h
#     pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1 -Set on -Target 1
#     pwsh -NoProfile -File C:\rock5t\tmp\advcolor.ps1 -Wcg off -Target 1
#   退出码：0 = 全部读到或 SET 成功；1 = GetDisplayConfigBufferSizes 或 QueryDisplayConfig 失败；2 = 没有目标；
#     3 = 有目标的 DisplayConfigGetDeviceInfo 读失败（rc 写在那一行）；4 = 用法错误；5 = SET 请求失败。
#   只支持 pwsh 7：Windows PowerShell 5.1 按 ANSI 代码页读无 BOM 的 UTF-8，中文注释会吃掉换行。
# 文档：TST-HLP-SCRPT
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param(
  [Alias('h')][switch]$Help,
  [string]$Set,
  [string]$Wcg,
  [string]$Target = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 走宿主输出、不进管道：函数要返回一个对象，日志行混进返回值会把判断搞乱（照 display-mode.ps1）。
function Say([string]$s = '') { Write-Host $s }
function YesNo([bool]$b) { if ($b) { 'yes' } else { 'no' } }

if ($Help) {
  Say 'advcolor.ps1: read the advanced color state of every display target; optionally set HDR or WCG'
  Say ''
  Say '  QueryDisplayConfig lists the paths; DisplayConfigGetDeviceInfo type 9 (GET_ADVANCED_COLOR_INFO) reads'
  Say '  advancedColorSupported, advancedColorEnabled, wideColorEnforced, advancedColorForceDisabled, colorEncoding'
  Say '  and bitsPerColorChannel for each target. On Windows 11 it also reads type 15 (GET_ADVANCED_COLOR_INFO_2):'
  Say '  advancedColorSupported, advancedColorActive, advancedColorLimitedByPolicy, highDynamicRangeSupported,'
  Say '  highDynamicRangeUserEnabled, wideColorSupported, wideColorUserEnabled, colorEncoding,'
  Say '  bitsPerColorChannel and activeColorMode.'
  Say ''
  Say '  Without -Set and -Wcg the run is READ-ONLY: it changes no display setting, never calls'
  Say '  DisplayConfigSetDeviceInfo, never calls SetDisplayConfig and never writes the registry.'
  Say ''
  Say '  -Set on|off -Target N: set HDR. Windows 11 first tries SET_HDR_STATE (type 16); when the system'
  Say '    reports it is not supported, it falls back to SET_ADVANCED_COLOR_STATE (type 10).'
  Say '  -Wcg on|off -Target N: set WCG with SET_WCG_STATE (type 17).'
  Say '  -Set and -Wcg are mutually exclusive; either one needs -Target. After the set the script reads'
  Say '  that target again and prints its reading lines. -Set and -Wcg CHANGE DISPLAY SETTINGS: board only.'
  Say ''
  Say '  usage: pwsh -NoProfile -File advcolor.ps1 [-h] [-Set on|off -Target N] [-Wcg on|off -Target N]'
  Say '  exit codes: 0 all targets read or set ok; 1 the display config query failed; 2 no target;'
  Say '              3 a target read failed; 4 usage error; 5 the set request failed (rc is on its line)'
  exit 0
}

# ---- CCD 接口：导入三个查询调用与一个设置调用；设置调用只在 -Set/-Wcg 时走到 ----------------------------------------
$NativeDllVer = '1.0.12947.15455'
if (-not ('RkAdvColorNative' -as [type])) {
  $dllLoaded = $false
  $dllReason = 'absent'
  $dllName = 'advcolor.native.dll'
  $dllCandidates = @(if (-not [string]::IsNullOrEmpty($env:GPUWIN_BOARD_TOOLS_DIR)) {
    Join-Path $env:GPUWIN_BOARD_TOOLS_DIR $dllName
  } elseif ($PSScriptRoot) {
    Join-Path $PSScriptRoot $dllName
    Join-Path $PSScriptRoot "lib\$dllName"
  })
  foreach ($cand in $dllCandidates) {
    if (-not (Test-Path -LiteralPath $cand -PathType Leaf)) { continue }
    try {
      $gotVer = [System.Reflection.AssemblyName]::GetAssemblyName($cand).Version.ToString()
      if ($gotVer -eq $NativeDllVer) {
        $null = [System.Reflection.Assembly]::LoadFrom($cand)
        if ('RkAdvColorNative' -as [type]) { $dllLoaded = $true; break }
        $dllReason = 'missing_type'
      } else {
        $dllReason = $gotVer
      }
    } catch {
      $dllReason = 'unreadable'
    }
  }
  if (-not $dllLoaded) {
    [Console]::Error.WriteLine(('ENV advcolor case=preload obj=assembly field=version want={0} got={1} ctx="dll={2},fallback=inline"' -f $NativeDllVer, $dllReason, $dllName))
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class RkAdvColorNative
{
    [DllImport("user32.dll")]
    public static extern int GetDisplayConfigBufferSizes(uint flags, out uint numPaths, out uint numModes);

    [DllImport("user32.dll")]
    public static extern int QueryDisplayConfig(uint flags, ref uint numPaths, IntPtr paths, ref uint numModes, IntPtr modes, IntPtr topologyId);

    [DllImport("user32.dll")]
    public static extern int DisplayConfigGetDeviceInfo(IntPtr requestPacket);

    [DllImport("user32.dll")]
    public static extern int DisplayConfigSetDeviceInfo(IntPtr requestPacket);
}
'@
  }
}

$QDC_ALL_PATHS = [uint32]0x00000001
$PATH_BYTES = 72                       # DISPLAYCONFIG_PATH_INFO
$MODE_BYTES = 64                       # DISPLAYCONFIG_MODE_INFO
$DEVICE_INFO_GET_TARGET_NAME = [uint32]2
$DEVICE_INFO_GET_ADVANCED_COLOR_INFO = [uint32]9
$DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2 = [uint32]15
$TARGET_NAME_BYTES = 420                # DISPLAYCONFIG_TARGET_DEVICE_NAME
$COLOR_INFO_BYTES = 32                  # DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO
$COLOR_INFO2_BYTES = 36                 # DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2
$SET_STATE_BYTES = 24                   # DISPLAYCONFIG_SET_{ADVANCED_COLOR,HDR,WCG}_STATE：头 20 字节 + 一个 UINT32

function Set-U32([byte[]]$B, [int]$Off, [uint32]$V) { [Array]::Copy([BitConverter]::GetBytes($V), 0, $B, $Off, 4) }
function Get-U32([byte[]]$B, [int]$Off) { return [BitConverter]::ToUInt32($B, $Off) }
function Format-Luid([byte[]]$L) { return ('{0:X8}:{1:X8}' -f (Get-U32 $L 4), (Get-U32 $L 0)) }

# ---- 设置动作：参数判定、回退、请求包与输出行写成纯函数，便于主机单测逐项核对 ----

# on|off 解成 SET 结构 bit0 的取值；大小写不敏感，别的值回 -1，由调用方写成用法错误。
function Resolve-AdvColorSwitch([string]$Value) {
  if ($null -eq $Value) { return -1 }
  switch ($Value.ToLowerInvariant()) {
    'on'  { return 1 }
    'off' { return 0 }
    default { return -1 }
  }
}

# 把 -Set、-Wcg 与 -Target 归成一次动作。Kind 取 read（只读）、hdr、wcg、error。
# -Set 与 -Wcg 互斥：同时给是两个互相冲突的写设置，直接拒绝，不猜哪一个优先。
# 只给 -Target 不给 -Set/-Wcg 时仍是 read，与起点逐字相同。
function Resolve-AdvColorAction([string]$Set, [string]$Wcg, [long]$T) {
  # 类型号按 wingdi.h 的 DISPLAYCONFIG_DEVICE_INFO_TYPE：16 = SET_HDR_STATE、17 = SET_WCG_STATE。
  # 这两个值写在函数内而非常量区：单测把本函数单独抽出执行，文件级变量抽不过去，取不到就成了 0。
  $DEVICE_INFO_SET_HDR_STATE = [uint32]16
  $DEVICE_INFO_SET_WCG_STATE = [uint32]17
  $hasSet = -not [string]::IsNullOrEmpty($Set)
  $hasWcg = -not [string]::IsNullOrEmpty($Wcg)
  if ($hasSet -and $hasWcg) {
    return [pscustomobject]@{ Kind = 'error'; Enable = 0; Type = [uint32]0; Error = 'SET and WCG are mutually exclusive' }
  }
  if (-not $hasSet -and -not $hasWcg) {
    return [pscustomobject]@{ Kind = 'read'; Enable = 0; Type = [uint32]0; Error = '' }
  }
  $value = if ($hasSet) { $Set } else { $Wcg }
  $enable = Resolve-AdvColorSwitch $value
  if ($enable -lt 0) {
    return [pscustomobject]@{ Kind = 'error'; Enable = 0; Type = [uint32]0; Error = 'the switch value must be on or off' }
  }
  if ($T -lt 0) {
    return [pscustomobject]@{ Kind = 'error'; Enable = 0; Type = [uint32]0; Error = 'Target is required with Set or Wcg' }
  }
  $kind = if ($hasSet) { 'hdr' } else { 'wcg' }
  $type = if ($hasSet) { $DEVICE_INFO_SET_HDR_STATE } else { $DEVICE_INFO_SET_WCG_STATE }
  return [pscustomobject]@{ Kind = $kind; Enable = $enable; Type = $type; Error = '' }
}

# 类型 16 是 Windows 11 24H2 起的 SET_HDR_STATE；系统回这几个"不支持"的 Win32 码时改发类型 10
# （SET_ADVANCED_COLOR_STATE）。码值：1 ERROR_INVALID_FUNCTION、50 ERROR_NOT_SUPPORTED、
# 87 ERROR_INVALID_PARAMETER [SDK: um/winerror.h]。别的非 0 码是真实失败，照实报，不回退；0 是成功，也不回退。
# 类型 10 与 Resolve-AdvColorAction 里的 16/17 同样写在函数内，原因见该函数。
function Select-AdvColorHdrFallback([int]$Rc) {
  $DEVICE_INFO_SET_ADVANCED_COLOR_STATE = [uint32]10
  if ($Rc -eq 1 -or $Rc -eq 50 -or $Rc -eq 87) { return $DEVICE_INFO_SET_ADVANCED_COLOR_STATE }
  return [uint32]0
}

# 造一份 24 字节的 SET 请求：头 20 字节（类型、长度、适配器 LUID、目标号）加一个 UINT32 开关值。
# LUID 必须够 8 字节；短了 [Array]::Copy 会抛，由调用方当用法错误，不越界读别的内存。
function New-AdvColorSetPacket([byte[]]$Luid, [uint32]$TargetId, [uint32]$Type, [int]$Enable) {
  $b = New-Object byte[] 24
  Set-U32 $b 0 $Type
  Set-U32 $b 4 ([uint32]24)
  [Array]::Copy($Luid, 0, $b, 8, 8)
  Set-U32 $b 16 $TargetId
  Set-U32 $b 20 ([uint32]$Enable)
  return ,$b
}

# 每发一次 SET 打一行；-Set 与 -Wcg 都用这一行，口径相同（类型、目标、返回码）。
function Format-AdvColorSetLine([uint32]$Type, [uint32]$TargetId, [int]$Rc) {
  return ('SET type={0} target={1} rc={2}' -f $Type, $TargetId, $Rc)
}

# 一份 DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO 的能力字 → 六个字段。位序照 wingdi.h：
# bit0 supported、bit1 enabled、bit2 wideColorEnforced、bit3 advancedColorForceDisabled，其余保留。
function Get-AdvColorInfo1([byte[]]$Buf) {
  if ($null -eq $Buf -or $Buf.Length -lt 32) { throw 'GET_ADVANCED_COLOR_INFO needs 32 bytes' }
  $v = Get-U32 $Buf 20
  return [pscustomobject]@{
    AdvancedColorSupported       = [bool]($v -band 0x1)
    AdvancedColorEnabled         = [bool]($v -band 0x2)
    WideColorEnforced            = [bool]($v -band 0x4)
    AdvancedColorForceDisabled   = [bool]($v -band 0x8)
    ColorEncoding                = [int](Get-U32 $Buf 24)
    BitsPerColorChannel          = [int](Get-U32 $Buf 28)
  }
}

# 一份 DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 的能力字 → 十个字段。位序照 wingdi.h：
# bit0 supported、bit1 active、bit2 保留、bit3 limitedByPolicy、bit4 HDR supported、bit5 HDR user enabled、
# bit6 wide color supported、bit7 wide color user enabled，其余保留。
function Get-AdvColorInfo2([byte[]]$Buf) {
  if ($null -eq $Buf -or $Buf.Length -lt 36) { throw 'GET_ADVANCED_COLOR_INFO_2 needs 36 bytes' }
  $v = Get-U32 $Buf 20
  return [pscustomobject]@{
    AdvancedColorSupported         = [bool]($v -band 0x01)
    AdvancedColorActive            = [bool]($v -band 0x02)
    AdvancedColorLimitedByPolicy   = [bool]($v -band 0x08)
    HighDynamicRangeSupported      = [bool]($v -band 0x10)
    HighDynamicRangeUserEnabled    = [bool]($v -band 0x20)
    WideColorSupported             = [bool]($v -band 0x40)
    WideColorUserEnabled           = [bool]($v -band 0x80)
    ColorEncoding                  = [int](Get-U32 $Buf 24)
    BitsPerColorChannel            = [int](Get-U32 $Buf 28)
    ActiveColorMode                = [int](Get-U32 $Buf 32)
  }
}

# DISPLAYCONFIG_COLOR_ENCODING 的名字（wingdi.h）。
function Get-AdvColorEncodingName([int]$Value) {
  switch ($Value) {
    0 { return 'RGB' }
    1 { return 'YCBCR444' }
    2 { return 'YCBCR422' }
    3 { return 'YCBCR420' }
    4 { return 'INTENSITY' }
    default { return ('UNKNOWN(0x{0:X})' -f $Value) }
  }
}

# DISPLAYCONFIG_ADVANCED_COLOR_MODE 的名字（wingdi.h）：0 SDR、1 WCG、2 HDR。
function Get-AdvColorModeName([int]$Value) {
  switch ($Value) {
    0 { return 'SDR' }
    1 { return 'WCG' }
    2 { return 'HDR' }
    default { return ('UNKNOWN(0x{0:X})' -f $Value) }
  }
}

function Format-AdvColorInfo1($I) {
  $text = 'supported={0} enabled={1} wideColorEnforced={2} forceDisabled={3} colorEncoding={4}({5}) bitsPerColorChannel={6}'
  return ($text -f [int]$I.AdvancedColorSupported, [int]$I.AdvancedColorEnabled, [int]$I.WideColorEnforced,
    [int]$I.AdvancedColorForceDisabled, (Get-AdvColorEncodingName $I.ColorEncoding), $I.ColorEncoding,
    $I.BitsPerColorChannel)
}

function Format-AdvColorInfo2($I) {
  $text = 'supported={0} active={1} limitedByPolicy={2} hdrSupported={3} hdrUserEnabled={4} wideColorSupported={5}' +
    ' wideColorUserEnabled={6} colorEncoding={7}({8}) bitsPerColorChannel={9} activeColorMode={10}({11})'
  return ($text -f [int]$I.AdvancedColorSupported, [int]$I.AdvancedColorActive, [int]$I.AdvancedColorLimitedByPolicy,
    [int]$I.HighDynamicRangeSupported, [int]$I.HighDynamicRangeUserEnabled, [int]$I.WideColorSupported,
    [int]$I.WideColorUserEnabled, (Get-AdvColorEncodingName $I.ColorEncoding), $I.ColorEncoding,
    $I.BitsPerColorChannel, (Get-AdvColorModeName $I.ActiveColorMode), $I.ActiveColorMode)
}

# 发一次 DisplayConfigGetDeviceInfo：给目标（LUID 8 字节 + 目标号）与类型，返回 rc 与写回的结构。
function Invoke-AdvColorRequest([byte[]]$Luid, [uint32]$TargetId, [uint32]$Type, [int]$Size) {
  $buf = [Runtime.InteropServices.Marshal]::AllocHGlobal($Size)
  try {
    $req = New-Object byte[] $Size
    Set-U32 $req 0 $Type
    Set-U32 $req 4 ([uint32]$Size)
    [Array]::Copy($Luid, 0, $req, 8, 8)
    Set-U32 $req 16 $TargetId
    [Runtime.InteropServices.Marshal]::Copy($req, 0, $buf, $Size)
    $rc = [RkAdvColorNative]::DisplayConfigGetDeviceInfo($buf)
    $out = New-Object byte[] $Size
    if ($rc -eq 0) { [Runtime.InteropServices.Marshal]::Copy($buf, $out, 0, $Size) }
    return [pscustomobject]@{ Rc = [int]$rc; Buf = $out }
  } finally {
    [Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
  }
}

# 发一次 DisplayConfigSetDeviceInfo：把 SET 请求包交给系统，返回 Win32 返回码。
function Invoke-AdvColorSet([byte[]]$Luid, [uint32]$TargetId, [uint32]$Type, [int]$Enable) {
  $buf = [Runtime.InteropServices.Marshal]::AllocHGlobal($SET_STATE_BYTES)
  try {
    $req = New-AdvColorSetPacket $Luid $TargetId $Type $Enable
    [Runtime.InteropServices.Marshal]::Copy($req, 0, $buf, $SET_STATE_BYTES)
    return [RkAdvColorNative]::DisplayConfigSetDeviceInfo($buf)
  } finally {
    [Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
  }
}

# 目标名（DISPLAYCONFIG_TARGET_DEVICE_NAME 的 monitorFriendlyDeviceName）：64 个 WCHAR，从结构偏移 36 起。
# 按 UTF-16 整段解出 128 字节再在第一个 NUL 处截断；逐个字节当 char 会把字节对拆开，非 ASCII 名字会截成首字母。
function Get-TargetNameText([byte[]]$Buf) {
  if ($null -eq $Buf -or $Buf.Length -lt 164) { throw 'GET_TARGET_NAME needs 128 bytes of name at offset 36' }
  $s = [Text.Encoding]::Unicode.GetString($Buf, 36, 128)
  return $s.Split([char]0)[0]
}

# 目标的显示器友好名（只用于辨认，读不到时写 "-"）。
function Get-TargetName([byte[]]$Luid, [uint32]$TargetId) {
  $r = Invoke-AdvColorRequest $Luid $TargetId $DEVICE_INFO_GET_TARGET_NAME $TARGET_NAME_BYTES
  if ($r.Rc -ne 0) { return '-' }
  return Get-TargetNameText $r.Buf
}

# -Target 收字符串再解析：写成 [uint32] 时 PowerShell 的参数绑定会先打一条中文转换错误并 exit 1，
# 与其余用法错误的 ERROR 行、exit 4 不一致。空串表示没给，由 Resolve 报"缺 Target"。
$targetId = -1
if (-not [string]::IsNullOrEmpty($Target)) {
  [uint32]$parsed = 0
  if (-not [uint32]::TryParse($Target, [ref]$parsed)) {
    Say ('ERROR: Target must be a whole number from 0 to 4294967295, got "{0}"' -f $Target)
    Say 'RESULT usage_error=1'
    exit 4
  }
  $targetId = [long]$parsed
}

# 解析这次的动作。用法错误在碰显示配置之前退出，写一行 ERROR 与 RESULT。
$action = Resolve-AdvColorAction $Set $Wcg $targetId
if ($action.Kind -eq 'error') {
  Say ('ERROR: {0}' -f $action.Error)
  Say 'RESULT usage_error=1'
  exit 4
}
if ($action.Kind -eq 'read') {
  Say 'advcolor: read-only; no SET_ADVANCED_COLOR_STATE, no SetDisplayConfig, no registry write'
} else {
  Say 'advcolor: -Set/-Wcg changes the advanced color setting; board only'
}
$session = [Diagnostics.Process]::GetCurrentProcess().SessionId
$isWin11 = [Environment]::OSVersion.Version.Build -ge 22000
Say ('session {0} windows_11={1}' -f $session, (YesNo $isWin11))

# ---- 列出目标（按 LUID + 目标号去重；同一目标多条路径时只留一条，active 取或） ----
$np = [uint32]0
$nm = [uint32]0
$rc = [RkAdvColorNative]::GetDisplayConfigBufferSizes($QDC_ALL_PATHS, [ref]$np, [ref]$nm)
if ($rc -ne 0) {
  Say ('ERROR: GetDisplayConfigBufferSizes rc={0}' -f $rc)
  Say ('RESULT targets=0 color1_ok=0 color2_ok=0 failed=0 rc={0}' -f $rc)
  exit 1
}
$pp = [Runtime.InteropServices.Marshal]::AllocHGlobal([int]([Math]::Max(1, $np) * $PATH_BYTES))
$pm = [Runtime.InteropServices.Marshal]::AllocHGlobal([int]([Math]::Max(1, $nm) * $MODE_BYTES))
try {
  $rc = [RkAdvColorNative]::QueryDisplayConfig($QDC_ALL_PATHS, [ref]$np, $pp, [ref]$nm, $pm, [IntPtr]::Zero)
  if ($rc -ne 0) {
    Say ('ERROR: QueryDisplayConfig rc={0}' -f $rc)
    Say ('RESULT targets=0 color1_ok=0 color2_ok=0 failed=0 rc={0}' -f $rc)
    exit 1
  }
  $paths = New-Object byte[] ([int]$np * $PATH_BYTES)
  if ($np -gt 0) { [Runtime.InteropServices.Marshal]::Copy($pp, $paths, 0, [int]$np * $PATH_BYTES) }
} finally {
  [Runtime.InteropServices.Marshal]::FreeHGlobal($pp)
  [Runtime.InteropServices.Marshal]::FreeHGlobal($pm)
}

$order = [Collections.Generic.List[string]]::new()
$byKey = @{}
for ($i = 0; $i -lt [int]$np; $i++) {
  $off = $i * $PATH_BYTES
  # targetAvailable 在路径偏移 60：QDC_ALL_PATHS 也列出每个不存在的目标，只读可用或活动的目标。
  $avail = (Get-U32 $paths ($off + 60)) -ne 0
  $active = ((Get-U32 $paths ($off + 68)) -band 0x1) -ne 0
  if (-not $avail -and -not $active) { continue }
  $luid = New-Object byte[] 8
  [Array]::Copy($paths, $off + 20, $luid, 0, 8)
  $tid = Get-U32 $paths ($off + 28)
  $key = ('{0}/{1}' -f (Format-Luid $luid), $tid)
  if ($byKey.ContainsKey($key)) {
    $t = $byKey[$key]
    $t.Active = $t.Active -or $active
    $t.Available = $t.Available -or $avail
    continue
  }
  $t = [pscustomobject]@{ Key = $key; Luid = $luid; TargetId = $tid; Active = $active; Available = $avail }
  $byKey[$key] = $t
  $order.Add($key)
}
if ($order.Count -eq 0) {
  Say 'ERROR: no display target is listed in this session (run it in the console session)'
  Say 'RESULT targets=0 color1_ok=0 color2_ok=0 failed=0'
  exit 2
}

if ($action.Kind -ne 'read') {
  # 按目标号在已列出的目标里找；找不到就是用法错误，不向系统发 SET。
  $hit = $null
  foreach ($key in $order) {
    if ($byKey[$key].TargetId -eq $targetId) { $hit = $byKey[$key]; break }
  }
  if ($null -eq $hit) {
    Say ('ERROR: target {0} is not listed in this session' -f $targetId)
    Say ('RESULT set=0 target={0} rc=none' -f $targetId)
    exit 4
  }
  # 发 SET：每发一次打一行，类型、目标、返回码都由同一个函数格式化。
  # $setType 是这一次实际生效的类型：回退时取 10，末行 RESULT 要报它，不能仍报最初的 16。
  $setType = $action.Type
  $rc = Invoke-AdvColorSet $hit.Luid $hit.TargetId $setType $action.Enable
  Say (Format-AdvColorSetLine $setType $hit.TargetId $rc)
  $fallback = if ($action.Kind -eq 'hdr') { Select-AdvColorHdrFallback $rc } else { [uint32]0 }
  if ($fallback -ne 0) {
    $setType = $fallback
    $rc = Invoke-AdvColorSet $hit.Luid $hit.TargetId $setType $action.Enable
    Say (Format-AdvColorSetLine $setType $hit.TargetId $rc)
  }
  # SET 之后再读一遍该目标，打与只读路径同格式的读数行。
  $hitName = Get-TargetName $hit.Luid $hit.TargetId
  Say ('target {0}: adapter={1} active={2} available={3} monitor="{4}"' -f $hit.TargetId, (Format-Luid $hit.Luid),
    (YesNo $hit.Active), (YesNo $hit.Available), $hitName)
  $readFail = 0
  $r = Invoke-AdvColorRequest $hit.Luid $hit.TargetId $DEVICE_INFO_GET_ADVANCED_COLOR_INFO $COLOR_INFO_BYTES
  if ($r.Rc -ne 0) {
    $readFail++
    Say ('  color1: size {0} rc={1}' -f $COLOR_INFO_BYTES, $r.Rc)
  } else {
    Say ('  color1: size {0} {1}' -f $COLOR_INFO_BYTES, (Format-AdvColorInfo1 (Get-AdvColorInfo1 $r.Buf)))
  }
  if ($isWin11) {
    $r = Invoke-AdvColorRequest $hit.Luid $hit.TargetId $DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2 $COLOR_INFO2_BYTES
    if ($r.Rc -ne 0) {
      $readFail++
      Say ('  color2: size {0} rc={1}' -f $COLOR_INFO2_BYTES, $r.Rc)
    } else {
      Say ('  color2: size {0} {1}' -f $COLOR_INFO2_BYTES, (Format-AdvColorInfo2 (Get-AdvColorInfo2 $r.Buf)))
    }
  }
  Say ('RESULT set=1 kind={0} type={1} target={2} rc={3} read_failed={4}' -f $action.Kind, $setType, $hit.TargetId, $rc, $readFail)
  if ($rc -ne 0) { exit 5 }
  if ($readFail -ne 0) { exit 3 }
  exit 0
}
$color1Ok = 0
$color2Ok = 0
$failed = 0
foreach ($key in $order) {
  $t = $byKey[$key]
  $name = Get-TargetName $t.Luid $t.TargetId
  Say ('target {0}: adapter={1} active={2} available={3} monitor="{4}"' -f $t.TargetId, (Format-Luid $t.Luid),
    (YesNo $t.Active), (YesNo $t.Available), $name)
  $r = Invoke-AdvColorRequest $t.Luid $t.TargetId $DEVICE_INFO_GET_ADVANCED_COLOR_INFO $COLOR_INFO_BYTES
  if ($r.Rc -ne 0) {
    $failed++
    Say ('  color1: size {0} rc={1}' -f $COLOR_INFO_BYTES, $r.Rc)
  } else {
    $color1Ok++
    Say ('  color1: size {0} {1}' -f $COLOR_INFO_BYTES, (Format-AdvColorInfo1 (Get-AdvColorInfo1 $r.Buf)))
  }
  if (-not $isWin11) {
    Say '  color2: not attempted (GET_ADVANCED_COLOR_INFO_2 needs Windows 11)'
    continue
  }
  $r = Invoke-AdvColorRequest $t.Luid $t.TargetId $DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2 $COLOR_INFO2_BYTES
  if ($r.Rc -ne 0) {
    $failed++
    Say ('  color2: size {0} rc={1}' -f $COLOR_INFO2_BYTES, $r.Rc)
  } else {
    $color2Ok++
    Say ('  color2: size {0} {1}' -f $COLOR_INFO2_BYTES, (Format-AdvColorInfo2 (Get-AdvColorInfo2 $r.Buf)))
  }
}
Say ('RESULT targets={0} color1_ok={1} color2_ok={2} failed={3}' -f $order.Count, $color1Ok, $color2Ok, $failed)
if ($failed -ne 0) { exit 3 }
exit 0
