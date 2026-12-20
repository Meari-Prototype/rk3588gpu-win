# usbcdiag.ps1：连接器驱动 rk3588usbc.sys 的诊断工具。按设备接口找到设备，用 DeviceIoControl 取状态、日志、
#   轨迹、FUSB302 快照与组合 PHY0 的读数并解码。
#   契约在 usbc/usbc_ioctl.h：设备接口 GUID、五个 IOCTL 号、USBC_STATE、USBC_LOG_REPLY、USBC_TRACE_REPLY、
#   USBC_FUSB_SNAPSHOT 与 USBC_PHY_SNAPSHOT 的布局。本脚本里的数值与之逐项相同（改头文件时同时改这里，并把
#   USBC_STATE_VERSION 加 1）。
#   程序输出用英文：经 ssh 传回的中文会成为乱码。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  rk3588usbc 的诊断工具（PowerShell 7，管理员）。

.DESCRIPTION
  用法：pwsh -NoProfile -File usbcdiag.ps1 <命令> [-Tail <n>]
    state      取状态：驱动版本、资源分类结果、I2C 目标是否已打开、FUSB302 的 DEVICE_ID、插入与方向检测的状态、
               组合 PHY0 的探测结果、最近一次接入的结论、计数器
    log        取日志：序号、距驱动加载的毫秒数、重复计数、文本（缺省全部，-Tail <n> 只打印最后 n 行）
    trace      取轨迹：序号、毫秒时间、类别与字段（不去重，回绕覆盖最旧的项）
    fusb       取 FUSB302 快照：22 个寄存器的原值与七个寄存器的解码
    phy        取组合 PHY0 的读数：17 个寄存器的原值、解码结果与没有读的块
    help       打印本说明
  退出码：0 成功；1 设备未找到或请求失败；2 用法错误。

  设备接口 GUID 与 IOCTL 号来自 usbc/usbc_ioctl.h：
    GUID {5D0D4A3C-3F1E-4B2A-9C7D-6E1A2B3C4D5E}
    USBC_IOCTL_GET_STATE 0x00222000（出参 USBC_STATE，604 字节）
    USBC_IOCTL_GET_LOG   0x00222004（出参 USBC_LOG_REPLY，5520 字节）
    USBC_IOCTL_GET_FUSB  0x00222008（出参 USBC_FUSB_SNAPSHOT，172 字节）
    USBC_IOCTL_GET_PHY   0x0022200C（出参 USBC_PHY_SNAPSHOT，172 字节）
    USBC_IOCTL_GET_TRACE 0x00222010（出参 USBC_TRACE_REPLY，8208 字节）
#>
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Position = 0)][string]$Command = 'help',
  [int]$Tail = 0
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$DeviceInterfaceGuid = [guid]'5D0D4A3C-3F1E-4B2A-9C7D-6E1A2B3C4D5E'
$IoctlGetState = 0x00222000
$IoctlGetLog = 0x00222004
$IoctlGetFusb = 0x00222008
$IoctlGetPhy = 0x0022200C
$IoctlGetTrace = 0x00222010
$StateSize = 604              # 151 个 4 字节字段
$LogLineSize = 172            # Seq、Ms、Repeat 三个 4 字节字段 + 160 字节文本
$LogRingLines = 32
$LogReplySize = 16 + $LogRingLines * $LogLineSize
$TraceEntrySize = 32          # Seq、Ms、Kind、A、B、C、D、Reserved 八个 4 字节字段
$TraceRingEntries = 256
$TraceSize = 16 + $TraceRingEntries * $TraceEntrySize
$FusbSize = 172               # 快照的头部 40 字节 + 原值 22 字节与 2 字节保留 + 解码 27 个 4 字节字段
$FusbRegisterCount = 22
$PhySize = 172                # 头部 24 字节 + 原值 17 个 4 字节字段 + 解码位 4 字节 + 解码 19 个 4 字节字段
$PhyRegisterCount = 17

# 快照里的寄存器，按地址顺序（与 usbc_calc.h 的 UsbcFusbRegisterAt 一致）：先 0x01～0x0F，再 0x3C～0x42。
# 0x05、0x0D 在 Linux 的寄存器定义里没有名字，只列原值。0x43 是 FIFO 口，快照不含。
$FusbRegisters = @(
  @{ Reg = 0x01; Name = 'DEVICE_ID' }, @{ Reg = 0x02; Name = 'SWITCHES0' }, @{ Reg = 0x03; Name = 'SWITCHES1' },
  @{ Reg = 0x04; Name = 'MEASURE' }, @{ Reg = 0x05; Name = 'reserved' }, @{ Reg = 0x06; Name = 'CONTROL0' },
  @{ Reg = 0x07; Name = 'CONTROL1' }, @{ Reg = 0x08; Name = 'CONTROL2' }, @{ Reg = 0x09; Name = 'CONTROL3' },
  @{ Reg = 0x0A; Name = 'MASK' }, @{ Reg = 0x0B; Name = 'POWER' }, @{ Reg = 0x0C; Name = 'RESET' },
  @{ Reg = 0x0D; Name = 'reserved' }, @{ Reg = 0x0E; Name = 'MASKA' }, @{ Reg = 0x0F; Name = 'MASKB' },
  @{ Reg = 0x3C; Name = 'STATUS0A' }, @{ Reg = 0x3D; Name = 'STATUS1A' }, @{ Reg = 0x3E; Name = 'INTERRUPTA' },
  @{ Reg = 0x3F; Name = 'INTERRUPTB' }, @{ Reg = 0x40; Name = 'STATUS0' }, @{ Reg = 0x41; Name = 'STATUS1' },
  @{ Reg = 0x42; Name = 'INTERRUPT' }
)

# 组合 PHY0 的 17 个寄存器，按 usbc/usbc_ioctl.h 的 USBC_PHY_RAW_* 下标排列。地址是块基址加偏移：
# CRU 0xFD7C0000、PMU1 0xFD8D8000、PHY 本体 0xFED80000（PMA 在 +0x8000）、USBDPPHY GRF 0xFD5C8000、
# USB GRF 0xFD5AC000、VO0 GRF 0xFD5A6000。
$PhyRegisters = @(
  @{ Address = 0xFD7C0808; Name = 'CRU_GATE_CON02' }, @{ Address = 0xFD7C0920; Name = 'CRU_GATE_CON72' },
  @{ Address = 0xFD7C0A08; Name = 'CRU_SOFTRST_CON02' }, @{ Address = 0xFD7C0B20; Name = 'CRU_SOFTRST_CON72' },
  @{ Address = 0xFD7C08DC; Name = 'CRU_GATE_CON55' }, @{ Address = 0xFD8D8290; Name = 'PMU1_STATUS' },
  @{ Address = 0xFED88288; Name = 'PMA_LANE_MUX' }, @{ Address = 0xFED8828C; Name = 'PMA_DP_LINK' },
  @{ Address = 0xFED882D0; Name = 'PMA_SSC_EN' }, @{ Address = 0xFED88350; Name = 'PMA_LCPLL_DONE' },
  @{ Address = 0xFED88354; Name = 'PMA_ROPLL_DONE' }, @{ Address = 0xFED8838C; Name = 'PMA_DP_RSTN' },
  @{ Address = 0xFED88B84; Name = 'PMA_CDR_LN0' }, @{ Address = 0xFED89B84; Name = 'PMA_CDR_LN2' },
  @{ Address = 0xFD5C8004; Name = 'USBDPPHY_GRF04' }, @{ Address = 0xFD5AC01C; Name = 'USB_GRF1C' },
  @{ Address = 0xFD5A6000; Name = 'VO0_GRF00' }
)

# 解码字段的取值名称，按数值取下标。数值的来历见 docs/external/rk3588-usbdp-phy/README.md 与
# docs/usbc-dp/typec/usbdp-phy/design.md 的 DPA-TC-PHY-PROBE 一节。
$PhyModeNames = @('none', 'usbdp2', 'dp4')                    # USBC_PHY_MODE_*
$PhyDirectionNames = @('normal', 'flip', 'unknown')           # USBC_PHY_FLIP_*
$PhySuperSpeedNames = @('closed', 'open', 'other')            # USBC_PHY_SS_*
$PhyRateNames = @('rbr', 'hbr', 'hbr2', 'hbr3')               # PMA_DP_LINK 的速率档

# 解码字段的取值名称，按数值取下标。数值的来历见 docs/external/fusb302/README.md 的"寄存器"与"CC 检测"两节。
$HostCurNames = @('undefined', 'default', '1.5A', '3.0A')      # CONTROL0.HOST_CUR
$ModeNames = @('undefined', 'drp', 'ufp', 'dfp')              # CONTROL2.MODE
$BcLevelNames = @('open', 'default', '1.5A', '3.0A')          # STATUS0.BC_LVL
$TogSsNames = @('polling', 'source-cc1', 'source-cc2', 'undefined-3', 'undefined-4',
  'sink-cc1', 'sink-cc2', 'audio')                            # STATUS1A.TOGSS
$CcDirectionNames = @('none', 'cc1', 'cc2')                   # USBC_STATE.CcDirection
$SourceCcNames = @('open', 'ra', 'rd', 'reserved')           # CC_STATUS 的一根 CC，本端出 Rp
$SinkCcNames = @('open', 'rp-default', 'rp-1.5A', 'rp-3.0A') # CC_STATUS 的一根 CC，本端出 Rd
$RoleCcNames = @('ra', 'rp', 'rd', 'open')                   # ROLE_CONTROL 的一根 CC
$OrientationNames = @('none', 'normal', 'flip')              # USBC_ORIENTATION_*（usbc/usbc_dpif.h）
$PinAssignmentNames = @('none', 'A', 'B', 'C', 'D', 'E', 'F') # USBC_PIN_ASSIGNMENT_*
$PhyStepNames = @('none', 'map', 'clock-gate', 'lcpll', 'ropll', 'vo0-grf', 'pin-assignment')  # USBC_PHY_STEP_*
$ConnectStepNames = @('none', 'phy orientation failed', 'dp configure failed', 'dp alt mode not entered',
  'detached before the conclusion')                           # USBC_CONNECT_STEP_*
# 轨迹环的类别与字段名，按 USBC_TRACE_KIND_* 的顺序取下标。
$TraceKindNames = @('none', 'request', 'alert', 'tx', 'tx-result', 'rx', 'cc', 'switch', 'alt')
$TraceResultNames = @('none', 'success', 'failed', 'discarded')                 # USBC_TRACE_TX_*
$TraceSwitchNames = @('none', '5v', 'vconn', 'vbus-detect', 'sink')             # USBC_TRACE_SWITCH_*
$TraceAltNames = @('none', 'entered', 'exited', 'configured', 'hpd', 'display-out')  # USBC_TRACE_ALT_*
$TraceSeqNames = @('sop', 'sop-prime', 'sop-double-prime', 'hard-reset', 'cable-reset')  # 发送的起始序列

# 取数组里的名称；下标越界时给出数值，不让脚本因为一个没见过的取值而停下。
function Get-Name([string[]]$Names, [uint32]$Index) {
  if ($Index -lt $Names.Count) { return $Names[$Index] }
  return "value-$Index"
}

$NativeDllVer = '1.0.35005.27791'
if (-not ('UsbcDiagNative' -as [type])) {
  $dllLoaded = $false
  $dllReason = 'absent'
  $dllName = 'usbcdiag.native.dll'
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
        if ('UsbcDiagNative' -as [type]) { $dllLoaded = $true; break }
        $dllReason = 'missing_type'
      } else {
        $dllReason = $gotVer
      }
    } catch {
      $dllReason = 'unreadable'
    }
  }
  if (-not $dllLoaded) {
    [Console]::Error.WriteLine(('ENV usbcdiag case=preload obj=assembly field=version want={0} got={1} ctx="dll={2},fallback=inline"' -f $NativeDllVer, $dllReason, $dllName))
    Add-Type -Namespace '' -Name UsbcDiagNative -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)]
public struct SP_DEVICE_INTERFACE_DATA {
  public int cbSize;
  public Guid InterfaceClassGuid;
  public int Flags;
  public IntPtr Reserved;
}

[DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern IntPtr SetupDiGetClassDevsW(ref Guid ClassGuid, IntPtr Enumerator, IntPtr hwndParent, int Flags);

[DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool SetupDiEnumDeviceInterfaces(IntPtr DeviceInfoSet, IntPtr DeviceInfoData,
  ref Guid InterfaceClassGuid, int MemberIndex, ref SP_DEVICE_INTERFACE_DATA DeviceInterfaceData);

[DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool SetupDiGetDeviceInterfaceDetailW(IntPtr DeviceInfoSet,
  ref SP_DEVICE_INTERFACE_DATA DeviceInterfaceData, IntPtr DeviceInterfaceDetailData,
  int DeviceInterfaceDetailDataSize, out int RequiredSize, IntPtr DeviceInfoData);

[DllImport("setupapi.dll", SetLastError = true)]
public static extern bool SetupDiDestroyDeviceInfoList(IntPtr DeviceInfoSet);

[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern IntPtr CreateFileW(string FileName, uint DesiredAccess, uint ShareMode,
  IntPtr SecurityAttributes, uint CreationDisposition, uint FlagsAndAttributes, IntPtr TemplateFile);

[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool DeviceIoControl(IntPtr Device, uint IoControlCode, byte[] InBuffer, int InSize,
  byte[] OutBuffer, int OutSize, out int BytesReturned, IntPtr Overlapped);

[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool CloseHandle(IntPtr Handle);
'@
  }
}

function Get-UsbcDevicePath {
  $flags = 0x12   # DIGCF_PRESENT | DIGCF_DEVICEINTERFACE
  $set = [UsbcDiagNative]::SetupDiGetClassDevsW([ref]$DeviceInterfaceGuid, [IntPtr]::Zero, [IntPtr]::Zero, $flags)
  if ($set -eq [IntPtr]::new(-1)) {
    throw "SetupDiGetClassDevs failed (Win32 error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))"
  }
  try {
    $template = [UsbcDiagNative+SP_DEVICE_INTERFACE_DATA]::new()
    $structSize = [Runtime.InteropServices.Marshal]::SizeOf($template)
    $index = 0
    while ($true) {
      $found = [UsbcDiagNative+SP_DEVICE_INTERFACE_DATA]::new()
      $found.cbSize = $structSize
      if (-not [UsbcDiagNative]::SetupDiEnumDeviceInterfaces($set, [IntPtr]::Zero, [ref]$DeviceInterfaceGuid, $index, [ref]$found)) {
        return $null   # ERROR_NO_MORE_ITEMS：这条接口没有设备
      }
      $index++
      $buffer = [Runtime.InteropServices.Marshal]::AllocHGlobal(2048)
      try {
        $size = 0
        [void][UsbcDiagNative]::SetupDiGetDeviceInterfaceDetailW($set, [ref]$found, [IntPtr]::Zero, 0, [ref]$size, [IntPtr]::Zero)
        # cbSize 由结构决定：x64 是 8，x86 是 6（4 字节 cbSize 加 2 字节路径首字符）
        $cbSize = if ([IntPtr]::Size -eq 8) { 8 } else { 6 }
        [Runtime.InteropServices.Marshal]::WriteInt32($buffer, $cbSize)
        if ([UsbcDiagNative]::SetupDiGetDeviceInterfaceDetailW($set, [ref]$found, $buffer, 2048, [ref]$size, [IntPtr]::Zero)) {
          return [Runtime.InteropServices.Marshal]::PtrToStringUni([IntPtr]::Add($buffer, 4))
        }
      } finally {
        [Runtime.InteropServices.Marshal]::FreeHGlobal($buffer)
      }
    }
  } finally {
    [void][UsbcDiagNative]::SetupDiDestroyDeviceInfoList($set)
  }
}

# 打开设备接口。GENERIC_READ | GENERIC_WRITE 要写 u 后缀：0xC0000000 在 PowerShell 7 里是 Int32 的
# -1073741824，绑定到 CreateFileW 的 uint 参数时转换失败。失败时抛错，带上 Win32 错误码与路径。
function Open-UsbcDevice([string]$Path) {
  $handle = [UsbcDiagNative]::CreateFileW($Path, 0xC0000000u, 3, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
  if ($handle -eq [IntPtr]::new(-1)) {
    throw "CreateFile failed (Win32 error $([Runtime.InteropServices.Marshal]::GetLastWin32Error())): $Path"
  }
  return $handle
}

function Invoke-UsbcIoctl([string]$Path, [uint32]$Code, [int]$OutSize) {
  $handle = Open-UsbcDevice $Path
  try {
    $out = [byte[]]::new($OutSize)
    $returned = 0
    if (-not [UsbcDiagNative]::DeviceIoControl($handle, $Code, $null, 0, $out, $OutSize, [ref]$returned, [IntPtr]::Zero)) {
      throw "DeviceIoControl 0x$('{0:X8}' -f $Code) failed (Win32 error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))"
    }
    return $out
  } finally {
    [void][UsbcDiagNative]::CloseHandle($handle)
  }
}

function Format-Version([uint32]$Packed) {
  return '{0}.{1}.{2}.{3}' -f (($Packed -shr 24) -band 0xFF), (($Packed -shr 16) -band 0xFF), (($Packed -shr 8) -band 0xFF), ($Packed -band 0xFF)
}

function Show-State([byte[]]$Data) {
  $size = [BitConverter]::ToUInt32($Data, 0)
  $version = [BitConverter]::ToUInt32($Data, 4)
  $driverVersion = Format-Version ([BitConverter]::ToUInt32($Data, 8))
  $deviceState = [BitConverter]::ToUInt32($Data, 12)
  $resourcesOk = [BitConverter]::ToUInt32($Data, 16)
  $missing = [BitConverter]::ToUInt32($Data, 20)
  $counts = @{
    'i2c' = [BitConverter]::ToUInt32($Data, 24); 'gpio-int' = [BitConverter]::ToUInt32($Data, 28)
    'gpio-io' = [BitConverter]::ToUInt32($Data, 32); 'memory' = [BitConverter]::ToUInt32($Data, 36)
    'other' = [BitConverter]::ToUInt32($Data, 40)
  }
  $spbOpen = [BitConverter]::ToUInt32($Data, 44)
  $spbAttempts = [BitConverter]::ToUInt32($Data, 48)
  $spbFailures = [BitConverter]::ToUInt32($Data, 52)
  $spbLast = [BitConverter]::ToUInt32($Data, 56)
  $diag = [BitConverter]::ToUInt32($Data, 60)
  $lines = [BitConverter]::ToUInt32($Data, 64)
  $repeated = [BitConverter]::ToUInt32($Data, 68)
  $dropped = [BitConverter]::ToUInt32($Data, 72)
  $ring = [BitConverter]::ToUInt32($Data, 76)
  $fusbId = [BitConverter]::ToUInt32($Data, 88)
  $fusbIdOk = [BitConverter]::ToUInt32($Data, 92)
  $fusbSnapshots = [BitConverter]::ToUInt32($Data, 96)
  $fusbFailures = [BitConverter]::ToUInt32($Data, 100)
  $fusbSwallowed = [BitConverter]::ToUInt32($Data, 104)
  $ccPolling = [BitConverter]::ToUInt32($Data, 108)
  $ccAttached = [BitConverter]::ToUInt32($Data, 112)
  $ccDirection = [BitConverter]::ToUInt32($Data, 116)
  $ccAttachCount = [BitConverter]::ToUInt32($Data, 128)
  $ccDetachCount = [BitConverter]::ToUInt32($Data, 132)
  $ccInterrupts = [BitConverter]::ToUInt32($Data, 144)
  $ccUnhandled = [BitConverter]::ToUInt32($Data, 148)
  $ccFailures = [BitConverter]::ToUInt32($Data, 152)
  $ccPollRestarts = [BitConverter]::ToUInt32($Data, 156)
  $ccAudio = [BitConverter]::ToUInt32($Data, 160)
  $ccLastStatus = [BitConverter]::ToUInt32($Data, 164)
  $ccLastReg = [BitConverter]::ToUInt32($Data, 168)
  $ccLastTogSs = [BitConverter]::ToUInt32($Data, 172)
  $ccLastInterruptA = [BitConverter]::ToUInt32($Data, 176)
  $ccLastInterrupt = [BitConverter]::ToUInt32($Data, 180)
  $ccLastStatus0 = [BitConverter]::ToUInt32($Data, 184)
  $phyMapped = [BitConverter]::ToUInt32($Data, 188)
  $phyProbes = [BitConverter]::ToUInt32($Data, 192)
  $phyMapFailures = [BitConverter]::ToUInt32($Data, 196)
  $phySkippedPma = [BitConverter]::ToUInt32($Data, 200)
  $phySkippedVo0 = [BitConverter]::ToUInt32($Data, 204)
  $phyReuse = [BitConverter]::ToUInt32($Data, 208)
  $phyMode = [BitConverter]::ToUInt32($Data, 212)
  $phyDirection = [BitConverter]::ToUInt32($Data, 216)
  $phyDpLanes = [BitConverter]::ToUInt32($Data, 220)
  $phyLcpll = [BitConverter]::ToUInt32($Data, 224)
  $phyRopll = [BitConverter]::ToUInt32($Data, 228)
  $phySuperSpeed = [BitConverter]::ToUInt32($Data, 232)

  if ($size -ne $StateSize) { Write-Output "warning: driver reported $size bytes, this tool expects $StateSize" }
  Write-Output ('version: driver {0} (state v{1})' -f $driverVersion, $version)
  Write-Output ('state: {0}, resources {1}' -f $(if ($deviceState -eq 1) { 'started' } else { 'stopped' }),
    $(if ($resourcesOk -eq 1) { 'ok' } else { 'missing' }))
  Write-Output ('resources: i2c={0} gpio-int={1} gpio-io={2} memory={3} other={4}' -f
    $counts['i2c'], $counts['gpio-int'], $counts['gpio-io'], $counts['memory'], $counts['other'])
  $names = @()
  if ($missing -band 0x01) { $names += 'i2c' }
  if ($missing -band 0x02) { $names += 'gpio-int' }
  if ($missing -band 0x04) { $names += 'gpio-io' }
  if ($missing -band 0x08) { $names += 'memory' }
  Write-Output ('missing: {0}' -f $(if ($names.Count -eq 0) { 'none' } else { $names -join ',' }))
  Write-Output ('spb: {0} (attempts={1} failures={2} last=0x{3:X8})' -f
    $(if ($spbOpen -eq 1) { 'open' } else { 'closed' }), $spbAttempts, $spbFailures, $spbLast)
  Write-Output ('counters: diag={0} log={1} repeated={2} dropped={3} ring={4} trace={5} trace-dropped={6}' -f
    $diag, $lines, $repeated, $dropped, $ring, [BitConverter]::ToUInt32($Data, 532), [BitConverter]::ToUInt32($Data, 536))
  Write-Output ('fusb: device id 0x{0:X2} ({1}), snapshots={2} read-failures={3} alerts-swallowed={4}' -f
    $fusbId, $(if ($fusbIdOk -eq 1) { 'ok' } elseif ($fusbSnapshots -eq 0) { 'not read' } else { 'not ok' }),
    $fusbSnapshots, $fusbFailures, $fusbSwallowed)
  # 偏移 236 起是端口控制器接口的映射、GPIO、组合 PHY 的切换与交替模式，各 4 字节，按 usbc_ioctl.h 的顺序。
  $u = { param([int]$Offset) [BitConverter]::ToUInt32($Data, $Offset) }
  $tcpcCcStatus = & $u 272
  $presentRp = & $u 276

  # CC：是否在硬件轮询、有没有对端与通信用的 CC，再按 CC_STATUS 列两根 CC 的状态。
  $ccNames = if (($tcpcCcStatus -band 0x10) -ne 0) { $SinkCcNames } else { $SourceCcNames }
  $attached = if ($ccAttached -eq 1) {
    'attached as {0} on {1}' -f $(if ($presentRp -eq 1) { 'source' } else { 'sink' }), (Get-Name $CcDirectionNames $ccDirection)
  } else { 'not attached' }
  Write-Output ('cc: {0}, {1}' -f $(if ($ccPolling -eq 1) { 'polling' } else { 'not polling' }), $attached)
  Write-Output ('cc status: 0x{0:X2} (cc1 {1}, cc2 {2}, presenting {3}{4})' -f $tcpcCcStatus,
    $ccNames[$tcpcCcStatus -band 3], $ccNames[($tcpcCcStatus -shr 2) -band 3],
    $(if (($tcpcCcStatus -band 0x10) -ne 0) { 'rd' } else { 'rp' }),
    $(if (($tcpcCcStatus -band 0x20) -ne 0) { ', looking for connection' } else { '' }))
  Write-Output ('cc counters: interrupts={0} attach={1} detach={2} poll-restarts={3} audio={4} unhandled={5} failures={6}' -f
    $ccInterrupts, $ccAttachCount, $ccDetachCount, $ccPollRestarts, $ccAudio, $ccUnhandled, $ccFailures)
  Write-Output ('cc last: togss={0} ({1}) interrupta=0x{2:X2} interrupt=0x{3:X2} status0=0x{4:X2} fail-reg=0x{5:X2} fail-status=0x{6:X8}' -f
    $ccLastTogSs, $TogSsNames[$ccLastTogSs], $ccLastInterruptA, $ccLastInterrupt, $ccLastStatus0,
    $ccLastReg, $ccLastStatus)
  # 组合 PHY0 的只读探测：映射是否建立、探测与跳过的次数，再列最近一次解出的模式、方向与两个 PLL。
  Write-Output ('phy: mapped {0}, probes={1} map-failures={2} skipped-pma={3} skipped-vo0={4} reuse-firmware={5}' -f
    $(if ($phyMapped -eq 1) { 'yes' } else { 'no' }), $phyProbes, $phyMapFailures, $phySkippedPma, $phySkippedVo0,
    $phyReuse)
  Write-Output ('phy last: mode={0} direction={1} dp-lanes={2} lcpll={3} ropll={4} superspeed={5}' -f
    $PhyModeNames[$phyMode], $PhyDirectionNames[$phyDirection], $phyDpLanes,
    $(if ($phyLcpll -eq 1) { 'locked' } else { 'unlocked' }),
    $(if ($phyRopll -eq 1) { 'locked' } else { 'unlocked' }), $PhySuperSpeedNames[$phySuperSpeed])

  # 端口控制器：是否已交给 UcmTcpciCx 运行，系统最近写入的控制寄存器，电源状态，请求与 PD 的计数。
  $role = & $u 248
  Write-Output ('tcpc: created {0}, started {1}, chip ready {2}' -f (& $u 236), (& $u 240), (& $u 244))
  Write-Output ('tcpc control: role=0x{0:X2} (cc1 {1}, cc2 {2}, rp {3}, drp {4}) tcpc=0x{5:X2} power=0x{6:X2} header=0x{7:X2} rx-detect=0x{8:X2} std-output=0x{9:X2}' -f
    $role, $RoleCcNames[$role -band 3], $RoleCcNames[($role -shr 2) -band 3], (($role -shr 4) -band 3),
    (($role -shr 6) -band 1), (& $u 252), (& $u 256), (& $u 260), (& $u 264), (& $u 268))
  Write-Output ('tcpc power: vbus-detect={0} sourcing={1} sinking={2} vconn={3}' -f (& $u 280), (& $u 284), (& $u 288), (& $u 292))
  Write-Output ('tcpc counters: requests={0} rejected={1} alerts={2} vbus-refused={3} faults={4} last-ioctl=0x{5:X8}' -f
    (& $u 296), (& $u 300), (& $u 304), (& $u 332), (& $u 336), (& $u 340))
  Write-Output ('pd: rx={0} tx-ok={1} tx-failed={2} tx-discarded={3} hard-reset-rx={4} hard-reset-tx={5} last interruptb=0x{6:X2} status1=0x{7:X2}' -f
    (& $u 308), (& $u 312), (& $u 316), (& $u 320), (& $u 324), (& $u 328), (& $u 344), (& $u 348))
  # 发送结果按起始序列分开计：SOP、SOP'、SOP''、硬复位、线缆复位，各为成功/失败。总次数在上一行的 tx-ok、tx-failed。
  Write-Output ('pd tx: sop={0}/{1} sop-prime={2}/{3} sop-double-prime={4}/{5} hard-reset={6}/{7} cable-reset={8}/{9} (ok/failed)' -f
    (& $u 492), (& $u 496), (& $u 500), (& $u 504), (& $u 508), (& $u 512), (& $u 516), (& $u 520), (& $u 524), (& $u 528))
  # 5V 开关与 SBU 偏置。
  Write-Output ('gpio: vbus-5v {0}, sbu-bias {1}, failures={2} last=0x{3:X8}; 5v {4}, sbu1={5} sbu2={6}' -f
    $(if ((& $u 352) -eq 1) { 'open' } else { 'closed' }), $(if ((& $u 356) -eq 1) { 'open' } else { 'closed' }),
    (& $u 360), (& $u 364), $(if ((& $u 368) -eq 1) { 'on' } else { 'off' }), (& $u 372), (& $u 376))
  # 组合 PHY 的切换：驱动认定的当前映射、重新初始化的计数、DP 侧与最近一次失败。
  Write-Output ('phy now: mode={0} direction={1} dp-lanes={2} superspeed-port {3} cdr {4}' -f
    (Get-Name $PhyModeNames (& $u 380)), (Get-Name $PhyDirectionNames (& $u 384)), (& $u 388),
    $(if ((& $u 404) -eq 1) { 'closed by driver' } else { 'open' }), $(if ((& $u 408) -eq 1) { 'locked' } else { 'unlocked' }))
  Write-Output ('phy counters: reinits={0} retries={1} failures={2}' -f (& $u 392), (& $u 396), (& $u 400))
  Write-Output ('phy dp: powered={0} rate={1} lanes={2} hpd={3} vo0-grf-pending={4}' -f
    (& $u 412), (Get-Name $PhyRateNames (& $u 416)), (& $u 420), (& $u 424), (& $u 428))
  Write-Output ('phy failure: {0} (step {1}, value 0x{2:X8})' -f $(if ((& $u 432) -eq 1) { 'yes' } else { 'no' }),
    (Get-Name $PhyStepNames (& $u 436)), (& $u 440))
  # 交替模式与给 GPU 内核驱动的接口。
  Write-Output ('alt: attached={0} orientation={1} dp-entered={2} dp-configured={3} pin-assignment={4} dp-lanes={5} display-out={6}' -f
    (& $u 444), (Get-Name $OrientationNames (& $u 448)), (& $u 452), (& $u 456), (Get-Name $PinAssignmentNames (& $u 460)),
    (& $u 464), (& $u 480))
  Write-Output ('alt hpd: {0} (changes={1} irq-hpd={2}); subscribers={3} events={4}' -f
    $(if ((& $u 468) -eq 1) { 'high' } else { 'low' }), (& $u 472), (& $u 476), (& $u 484), (& $u 488))

  # 最近一次接入的结论：与驱动日志里的结论行同一组字段（usbc_ioctl.h 偏移 540 起）。
  # 跟踪中的接入还没有结论，这里读出的是上一次的；计数为 0 时还没有写过。
  $connectOutcome = & $u 540
  if ($connectOutcome -eq 0) {
    Write-Output 'connect: no conclusion yet'
  } else {
    $ccName = Get-Name $CcDirectionNames (& $u 548)
    $orientation = Get-Name $OrientationNames (& $u 552)
    $pd = if ((& $u 572) -eq 1) { 'pd {0} mV {1} mA' -f (& $u 564), (& $u 568) } else { 'pd none' }
    $pin = Get-Name $PinAssignmentNames (& $u 580)
    $dpEntered = if ((& $u 576) -eq 1) { 'entered' } else { 'not entered' }
    if ($connectOutcome -eq 1) {
      Write-Output ('connect: ready in {0} ms ({1}, orientation {2}, {3}, dp pin assignment {4}, {5} lanes)' -f
        (& $u 560), $ccName, $orientation, $pd, $pin, (& $u 584))
    } else {
      $step = & $u 544
      $stepText = Get-Name $ConnectStepNames $step
      $reading = if ($step -eq 1) {
        ', step {0}, value 0x{1:X8}' -f (Get-Name $PhyStepNames (& $u 588)), (& $u 592)
      } elseif ($step -eq 2) {
        ', pin assignment {0}, {1} lanes' -f $pin, (& $u 584)
      } else { '' }
      Write-Output ('connect: not ready: {0} ({1}, orientation {2}, {3}, dp {4}{5}, {6} ms)' -f
        $stepText, $ccName, $orientation, $pd, $dpEntered, $reading, (& $u 560))
    }
  }
  Write-Output ('connect counters: conclusions={0}, last at {1} ms' -f (& $u 600), (& $u 596))
}

function Show-Fusb([byte[]]$Data) {
  $size = [BitConverter]::ToUInt32($Data, 0)
  $version = [BitConverter]::ToUInt32($Data, 4)
  $regCount = [BitConverter]::ToUInt32($Data, 8)
  $readCount = [BitConverter]::ToUInt32($Data, 12)
  $failCount = [BitConverter]::ToUInt32($Data, 16)
  $lastStatus = [BitConverter]::ToUInt32($Data, 20)
  $lastReg = [BitConverter]::ToUInt32($Data, 24)
  $validMask = [BitConverter]::ToUInt32($Data, 28)
  $clearedMask = [BitConverter]::ToUInt32($Data, 32)
  $decodedMask = [BitConverter]::ToUInt32($Data, 36)

  if ($size -ne $FusbSize) { Write-Output "warning: driver reported $size bytes, this tool expects $FusbSize" }
  if ($regCount -gt $FusbRegisterCount) { $regCount = $FusbRegisterCount }
  Write-Output ('fusb: snapshot v{0}, {1} registers, {2} read, {3} failed' -f
    $version, $regCount, $readCount, $failCount)

  # 原值：地址顺序，未读到的写 not read；读后清零的三个寄存器加注（快照读它们时芯片里的位随之清掉）。
  for ($i = 0; $i -lt $regCount; $i++) {
    $reg = $FusbRegisters[$i].Reg
    $name = $FusbRegisters[$i].Name
    $note = if ($clearedMask -band (1 -shl $i)) { '  (read clears)' } else { '' }
    if ($validMask -band (1 -shl $i)) {
      Write-Output ('raw: 0x{0:X2} {1,-11} 0x{2:X2}{3}' -f $reg, $name, $Data[40 + $i], $note)
    } else {
      Write-Output ('raw: 0x{0:X2} {1,-11} not read{2}' -f $reg, $name, $note)
    }
  }
  if ($failCount -gt 0) {
    Write-Output ('failed: first reg 0x{0:X2}, status 0x{1:X8}' -f $lastReg, $lastStatus)
  }

  # 解码：七组字段，各组的偏移与 usbc_ioctl.h 的 USBC_FUSB_DECODED 相同。DecodedMask 中无位的一组没读到。
  Write-Output 'decoded:'
  $id = [BitConverter]::ToUInt32($Data, 64)
  $idVersion = [BitConverter]::ToUInt32($Data, 68)
  $idOk = [BitConverter]::ToUInt32($Data, 72)
  $cc1Pu = [BitConverter]::ToUInt32($Data, 76); $cc2Pu = [BitConverter]::ToUInt32($Data, 80)
  $vconnCc1 = [BitConverter]::ToUInt32($Data, 84); $vconnCc2 = [BitConverter]::ToUInt32($Data, 88)
  $measCc1 = [BitConverter]::ToUInt32($Data, 92); $measCc2 = [BitConverter]::ToUInt32($Data, 96)
  $cc1Pd = [BitConverter]::ToUInt32($Data, 100); $cc2Pd = [BitConverter]::ToUInt32($Data, 104)
  $powerRole = [BitConverter]::ToUInt32($Data, 108); $specRev = [BitConverter]::ToUInt32($Data, 112)
  $dataRole = [BitConverter]::ToUInt32($Data, 116); $autoGcrc = [BitConverter]::ToUInt32($Data, 120)
  $txCc1 = [BitConverter]::ToUInt32($Data, 124); $txCc2 = [BitConverter]::ToUInt32($Data, 128)
  $hostCur = [BitConverter]::ToUInt32($Data, 132); $intMask = [BitConverter]::ToUInt32($Data, 136)
  $txFlush = [BitConverter]::ToUInt32($Data, 140); $txStart = [BitConverter]::ToUInt32($Data, 144)
  $mode = [BitConverter]::ToUInt32($Data, 148); $toggle = [BitConverter]::ToUInt32($Data, 152)
  $bcLevel = [BitConverter]::ToUInt32($Data, 156); $comp = [BitConverter]::ToUInt32($Data, 160)
  $vbusOk = [BitConverter]::ToUInt32($Data, 164); $togSs = [BitConverter]::ToUInt32($Data, 168)

  if ($decodedMask -band 0x01) {
    Write-Output ('  0x01 DEVICE_ID  version={0} id=0x{1:X2} {2}' -f $idVersion, $id,
      $(if ($idOk -eq 1) { 'ok' } else { 'high nibble is not 8' }))
  } else { Write-Output '  0x01 DEVICE_ID  not read' }
  if ($decodedMask -band 0x02) {
    Write-Output ('  0x02 SWITCHES0  cc1-pu={0} cc2-pu={1} vconn-cc1={2} vconn-cc2={3} meas-cc1={4} meas-cc2={5} cc1-pd={6} cc2-pd={7}' -f
      $cc1Pu, $cc2Pu, $vconnCc1, $vconnCc2, $measCc1, $measCc2, $cc1Pd, $cc2Pd)
  } else { Write-Output '  0x02 SWITCHES0  not read' }
  if ($decodedMask -band 0x04) {
    Write-Output ('  0x03 SWITCHES1  powerrole={0} specrev={1} datarole={2} auto-gcrc={3} tx-cc1={4} tx-cc2={5}' -f
      $powerRole, $specRev, $dataRole, $autoGcrc, $txCc1, $txCc2)
  } else { Write-Output '  0x03 SWITCHES1  not read' }
  if ($decodedMask -band 0x08) {
    Write-Output ('  0x06 CONTROL0   host-cur={0} int-mask={1} tx-flush={2} tx-start={3}' -f
      $HostCurNames[$hostCur], $intMask, $txFlush, $txStart)
  } else { Write-Output '  0x06 CONTROL0   not read' }
  if ($decodedMask -band 0x10) {
    Write-Output ('  0x08 CONTROL2   mode={0} toggle={1}' -f $ModeNames[$mode], $toggle)
  } else { Write-Output '  0x08 CONTROL2   not read' }
  if ($decodedMask -band 0x40) {
    Write-Output ('  0x3D STATUS1A   togss={0} ({1})' -f $togSs, $TogSsNames[$togSs])
  } else { Write-Output '  0x3D STATUS1A   not read' }
  if ($decodedMask -band 0x20) {
    Write-Output ('  0x40 STATUS0    bc-lvl={0} comp={1} vbus-ok={2}' -f
      $BcLevelNames[$bcLevel], $comp, $vbusOk)
  } else { Write-Output '  0x40 STATUS0    not read' }
}

function Show-Phy([byte[]]$Data) {
  $size = [BitConverter]::ToUInt32($Data, 0)
  $version = [BitConverter]::ToUInt32($Data, 4)
  $readCount = [BitConverter]::ToUInt32($Data, 8)
  $skippedMask = [BitConverter]::ToUInt32($Data, 12)
  $validMask = [BitConverter]::ToUInt32($Data, 16)
  $mapped = [BitConverter]::ToUInt32($Data, 20)
  $decodedMask = [BitConverter]::ToUInt32($Data, 92)

  if ($size -ne $PhySize) { Write-Output "warning: driver reported $size bytes, this tool expects $PhySize" }
  Write-Output ('phy: snapshot v{0}, {1} registers, {2} read, mapped {3}' -f
    $version, $PhyRegisterCount, $readCount, $(if ($mapped -eq 1) { 'yes' } else { 'no' }))

  # 原值：地址顺序，没读到的写 not read。
  for ($i = 0; $i -lt $PhyRegisterCount; $i++) {
    $address = $PhyRegisters[$i].Address
    $name = $PhyRegisters[$i].Name
    if ($validMask -band (1 -shl $i)) {
      Write-Output ('raw: 0x{0:X8} {1,-18} 0x{2:X8}' -f $address, $name, [BitConverter]::ToUInt32($Data, 24 + 4 * $i))
    } else {
      Write-Output ('raw: 0x{0:X8} {1,-18} not read' -f $address, $name)
    }
  }

  # 没有读的块与原因；原因原文在日志里，含当时的读数。
  $reasons = @()
  if ($skippedMask -band 0x01) { $reasons += 'blocks not mapped' }
  if ($skippedMask -band 0x02) { $reasons += 'pma clock gate closed' }
  if ($skippedMask -band 0x04) { $reasons += 'pma apb reset asserted' }
  if ($skippedMask -band 0x08) { $reasons += 'pd_vo0 off' }
  if ($skippedMask -band 0x10) { $reasons += 'vo0 grf clock gate closed' }
  Write-Output ('skipped: {0}' -f $(if ($reasons.Count -eq 0) { 'none' } else { $reasons -join ', ' }))

  if ($decodedMask -eq 0) {
    Write-Output 'decoded: none (nothing was read)'
    return
  }
  $mode = [BitConverter]::ToUInt32($Data, 96)
  $direction = [BitConverter]::ToUInt32($Data, 100)
  $dpLanes = [BitConverter]::ToUInt32($Data, 104)
  $laneMux = [BitConverter]::ToUInt32($Data, 108)
  $dpTx = [BitConverter]::ToUInt32($Data, 112)
  $rate = [BitConverter]::ToUInt32($Data, 116)
  $laneSwap = [BitConverter]::ToUInt32($Data, 120)
  $lcpll = [BitConverter]::ToUInt32($Data, 124)
  $ropll = [BitConverter]::ToUInt32($Data, 128)
  $dpReset = [BitConverter]::ToUInt32($Data, 132)
  $cdr0 = [BitConverter]::ToUInt32($Data, 136)
  $cdr2 = [BitConverter]::ToUInt32($Data, 140)
  $lowPwrn = [BitConverter]::ToUInt32($Data, 144)
  $rxLfps = [BitConverter]::ToUInt32($Data, 148)
  $superSpeed = [BitConverter]::ToUInt32($Data, 152)
  $voLane = [BitConverter]::ToUInt32($Data, 156)
  $voAux = [BitConverter]::ToUInt32($Data, 160)
  $voHpd = [BitConverter]::ToUInt32($Data, 164)
  $reuse = [BitConverter]::ToUInt32($Data, 168)

  Write-Output ('  mode={0} direction={1} dp-lanes={2} lane-mux=0x{3:X2} dp-tx=0x{4:X2}' -f
    $PhyModeNames[$mode], $PhyDirectionNames[$direction], $dpLanes, $laneMux, $dpTx)
  Write-Output ('  rate={0} lane-swap={1} lcpll={2} ropll={3} dp-reset={4} cdr-lane0={5} cdr-lane2={6}' -f
    $PhyRateNames[$rate], $laneSwap, $(if ($lcpll -eq 1) { 'locked' } else { 'unlocked' }),
    $(if ($ropll -eq 1) { 'locked' } else { 'unlocked' }), $(if ($dpReset -eq 1) { 'released' } else { 'held' }),
    $cdr0, $cdr2)
  Write-Output ('  low-pwrn={0} rx-lfps={1} superspeed={2}' -f $lowPwrn, $rxLfps, $PhySuperSpeedNames[$superSpeed])
  Write-Output ('  vo0: lane-select=0x{0:X2} aux-inverted={1} hpd={2}' -f $voLane, $voAux, $voHpd)
  Write-Output ('  reuse-firmware: {0}' -f $(if ($reuse -eq 1) { 'yes' } else { 'no' }))
}

function Show-Log([byte[]]$Data) {
  $size = [BitConverter]::ToUInt32($Data, 0)
  $count = [BitConverter]::ToUInt32($Data, 4)
  $dropped = [BitConverter]::ToUInt32($Data, 8)
  if ($size -ne $LogReplySize) { Write-Output "warning: driver reported $size bytes, this tool expects $LogReplySize" }
  if ($count -gt $LogRingLines) { $count = $LogRingLines }
  $first = 0
  if ($Tail -gt 0 -and $count -gt $Tail) { $first = $count - $Tail }
  for ($i = $first; $i -lt $count; $i++) {
    $offset = 16 + $i * $LogLineSize
    $seq = [BitConverter]::ToUInt32($Data, $offset)
    $ms = [BitConverter]::ToUInt32($Data, $offset + 4)
    $repeat = [BitConverter]::ToUInt32($Data, $offset + 8)
    $text = [Text.Encoding]::ASCII.GetString($Data, $offset + 12, 160).TrimEnd([char]0)
    $suffix = if ($repeat -gt 0) { " (+$repeat)" } else { '' }
    Write-Output ('#{0} {1}ms{2}  {3}' -f $seq, $ms, $suffix, $text)
  }
  if ($dropped -gt 0) { Write-Output "dropped: $dropped line(s) overwritten in the ring" }
}

function Show-Trace([byte[]]$Data) {
  $size = [BitConverter]::ToUInt32($Data, 0)
  $version = [BitConverter]::ToUInt32($Data, 4)
  $count = [BitConverter]::ToUInt32($Data, 8)
  $dropped = [BitConverter]::ToUInt32($Data, 12)
  if ($size -ne $TraceSize) { Write-Output "warning: driver reported $size bytes, this tool expects $TraceSize" }
  if ($count -gt $TraceRingEntries) { $count = $TraceRingEntries }
  $first = 0
  if ($Tail -gt 0 -and $count -gt $Tail) { $first = $count - $Tail }
  for ($i = $first; $i -lt $count; $i++) {
    $offset = 16 + $i * $TraceEntrySize
    $seq = [BitConverter]::ToUInt32($Data, $offset)
    $ms = [BitConverter]::ToUInt32($Data, $offset + 4)
    $kind = [BitConverter]::ToUInt32($Data, $offset + 8)
    $a = [BitConverter]::ToUInt32($Data, $offset + 12)
    $b = [BitConverter]::ToUInt32($Data, $offset + 16)
    $c = [BitConverter]::ToUInt32($Data, $offset + 20)
    $d = [BitConverter]::ToUInt32($Data, $offset + 24)
    $kindName = Get-Name $TraceKindNames $kind
    $fields = switch ($kind) {
      1 { 'ioctl=0x{0:X8} detail={1} value=0x{2:X} status=0x{3:X8}' -f $a, $b, $c, $d }
      2 { 'type={0} value=0x{1:X2} frame={2} header=0x{3:X4}' -f $a, $b, $c, $d }
      3 { 'seq={0}({1}) header=0x{2:X4} retries={3} bytes={4}' -f $a, (Get-Name $TraceSeqNames $a), $b, $c, $d }
      4 { 'result={0} seq={1}({2}) header=0x{3:X4} retries={4}' -f (Get-Name $TraceResultNames $a), $b,
          (Get-Name $TraceSeqNames $b), $c, $d }
      5 { 'frame={0} header=0x{1:X4} bytes={2}' -f $a, $b, $c }
      6 { 'before=0x{0:X2} after=0x{1:X2} flags=0x{2:X}' -f $a, $b, $c }
      7 { 'item={0} before={1} after={2}' -f (Get-Name $TraceSwitchNames $a), $b, $c }
      8 { 'event={0} a={1} b={2}' -f (Get-Name $TraceAltNames $a), $b, $c }
      default { 'a=0x{0:X} b=0x{1:X} c=0x{2:X} d=0x{3:X}' -f $a, $b, $c, $d }
    }
    Write-Output ('#{0} {1}ms  {2} {3}' -f $seq, $ms, $kindName, $fields)
  }
  if ($dropped -gt 0) { Write-Output "dropped: $dropped item(s) overwritten in the ring" }
}

# ---- 主流程 ----------------------------------------------------------------------------------------------------------------
switch ($Command.ToLowerInvariant()) {
  'state' {
    $path = Get-UsbcDevicePath
    if (-not $path) { Write-Output 'device not found: ACPI\RKCP3007 (is the connector driver installed and started?)'; exit 1 }
    Write-Output "device: $path"
    Show-State (Invoke-UsbcIoctl $path $IoctlGetState $StateSize)
    exit 0
  }
  'log' {
    $path = Get-UsbcDevicePath
    if (-not $path) { Write-Output 'device not found: ACPI\RKCP3007 (is the connector driver installed and started?)'; exit 1 }
    Show-Log (Invoke-UsbcIoctl $path $IoctlGetLog $LogReplySize)
    exit 0
  }
  'trace' {
    $path = Get-UsbcDevicePath
    if (-not $path) { Write-Output 'device not found: ACPI\RKCP3007 (is the connector driver installed and started?)'; exit 1 }
    Show-Trace (Invoke-UsbcIoctl $path $IoctlGetTrace $TraceSize)
    exit 0
  }
  'fusb' {
    $path = Get-UsbcDevicePath
    if (-not $path) { Write-Output 'device not found: ACPI\RKCP3007 (is the connector driver installed and started?)'; exit 1 }
    Write-Output "device: $path"
    Show-Fusb (Invoke-UsbcIoctl $path $IoctlGetFusb $FusbSize)
    exit 0
  }
  'phy' {
    $path = Get-UsbcDevicePath
    if (-not $path) { Write-Output 'device not found: ACPI\RKCP3007 (is the connector driver installed and started?)'; exit 1 }
    Write-Output "device: $path"
    Show-Phy (Invoke-UsbcIoctl $path $IoctlGetPhy $PhySize)
    exit 0
  }
  'help' {
    Write-Output 'usage: usbcdiag.ps1 <command> [-Tail <n>]'
    Write-Output '  state   driver version, resource classification, SPB target state, FUSB302 device id, PHY probe, the last connect conclusion, counters'
    Write-Output '  log     log ring: sequence, milliseconds, repeat count, text (-Tail <n>: last n lines)'
    Write-Output '  trace   trace ring: sequence, milliseconds, kind and fields (-Tail <n>: last n items)'
    Write-Output '  fusb    FUSB302 snapshot: raw values of 22 registers and the decoded fields of seven of them'
    Write-Output '  phy     PHY0 probe: raw values of 17 registers, the decoded fields, and the blocks that were not read'
    Write-Output '  help    this text'
    exit 0
  }
  default {
    Write-Output "unknown command: $Command (use state, log, trace, fusb, phy or help)"
    exit 2
  }
}
