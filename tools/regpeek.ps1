# regpeek.ps1：不依赖 GPU 驱动的只读寄存器读取工具。经符号链接 \\.\RK3588REGPEEK 打开 rk3588regpeek.sys，
#   用一个只读 IOCTL 取一段 32 位寄存器的值。每个字一行；被拒绝时一行 REFUSED 加原因与判定用到的寄存器值。
#   契约在 regpeek/regpeek_ioctl.h：IOCTL 号 0x00222400、REGPEEK_READ_IN 16 字节、REGPEEK_REPLY 436 字节；
#   窗口表与判定表在 regpeek/regpeek_calc.h。本脚本里的数值与之逐项相同（改头文件时同时改这里与 REGPEEK_REPLY_VERSION）。
#   程序输出用英文：经 ssh 传回的中文会成为乱码。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  只读寄存器读取工具（PowerShell 7，管理员；驱动 rk3588regpeek.sys 已安装）。

.DESCRIPTION
  用法：pwsh -NoProfile -File regpeek.ps1 <物理地址> [个数]
    <物理地址>  十进制或 0x 开头的十六进制，4 字节对齐
    [个数]      32 位字的个数，1～64，缺省 1；整段不跨窗口

  窗口（regpeek/regpeek_calc.h）：
    CRU    0xFD7C0000，0x1000 字节
    PMU1   0xFD8D8000，0x400 字节
    HDMI0  0xFDE80000，0x20000 字节（先查不读的偏移与下面的判定表，越过 CMU_STATUS 时再查时钟，全部满足才读）
    HDMI1  0xFDEA0000，0x20000 字节（同一份判定表）
    I2S5   0xFDDF0000，0x1000 字节（HDMI 音频的 I2S5_8CH；读前核对判定表前三项与本控制器的 HCLK 门、HCLK 复位，全部满足才读）
    I2S6   0xFDDF4000，0x1000 字节（HDMI 音频的 I2S6_8CH；同一组判定）
    UDPHY0-PMA 0xFED88000，0x20E0 字节（USB-DP PHY0 的 PMA；读前核对下面的四项，全部满足才读）

  输出：
    每个字一行：0x<地址> 0x<值>（各 8 位十六进制）
    被拒绝时一行：REFUSED <原因> (<寄存器>=0x<值> …)；判定之前就被拒时括号里是请求的地址与个数
  退出码：0 读到；1 被拒绝（原因已写出）；2 用法错误；3 打不开设备、请求失败或回复的布局不符。

  读 HDMI 控制器前的七项判定（任何一项不满足都拒绝，且不读控制器）：
    PMU1_STATUS   PMU1 +0x290 bit18 为 1（PD_VO1 已上电）
    PMU1_IDLE     PMU1 +0x120 bit16 为 0（VO1 总线不在空闲）
    CLKGATE_CON59 CRU +0x8EC bit2、bit4、bit9 为 0（hclk_vo1_root、pclk_vo1_root、hclk_vo1 开）
    CLKGATE_CON60 CRU +0x8F0 bit11 为 0（pclk_hdmitx0 开）
    CLKGATE_CON61 CRU +0x8F4 bit2 为 0（pclk_hdmitx1 开）
    SOFTRST_CON60 CRU +0xAF0 bit11 为 0（第一个控制器 APB 脱离复位）
    SOFTRST_CON61 CRU +0xAF4 bit2 为 0（第二个控制器 APB 脱离复位）

  读 HDMI 控制器的另两条（任何一条不满足都拒绝）：
    整段覆盖不读的偏移 0x040、0x0EC、0x0FC、0x148、0x804、0x82C、0x960 之一
    整段越过 CMU_STATUS（+0xB0）时，CMU_STATUS 的 bit1、bit3、bit5、bit7 为 0（控制器内部各路时钟开）

  读 USB-DP PHY0 的 PMA 前的四项（任何一项不满足都拒绝，且不读 PHY；四项的读数只在驱动调试输出里，
  要看读数时直接读 CRU 的这四个地址）：
    CLKGATE_CON02 CRU +0x808 bit8 为 0（clk_usbdp_phy0_immortal 开）
    CLKGATE_CON72 CRU +0x920 bit2 为 0（pclk_usbdpphy0 开）
    SOFTRST_CON02 CRU +0xA08 bit11 为 0（PCS 的 APB 脱离复位）
    SOFTRST_CON72 CRU +0xB20 bit2 为 0（PMA 的 APB 脱离复位）
#>
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Position = 0)][string]$Address = '',
  [Parameter(Position = 1)][int]$Count = 1,
  [switch]$Help
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$DevicePath = '\\.\RK3588REGPEEK'
$IoctlRead = 0x00222400
$ReplySize = 436
$ReplyVersion = 1
$ResultOk = 0
$MaxWords = 64

# 拒绝原因的名字，顺序与 regpeek/regpeek_ioctl.h 的 REGPEEK_REFUSE_* 相同。
$ReasonNames = @(
  'none',                     # 0
  'input-length',             # 1
  'irql-not-passive',         # 2
  'count-out-of-range',       # 3
  'address-not-aligned',      # 4
  'outside-window',           # 5
  'crosses-window',           # 6
  'map-failed',               # 7
  'pd-vo1-off',               # 8
  'vo1-idle',                 # 9
  'pclk-vo1-root-gated',      # 10
  'pclk-hdmitx0-gated',       # 11
  'pclk-hdmitx1-gated',       # 12
  'hdmitx0-apb-in-reset',     # 13
  'hdmitx1-apb-in-reset',     # 14
  'output-too-small',         # 15（只在驱动调试输出里出现，回复写不下时）
  'hdmi-offset-never-read',   # 16（整段覆盖 HDMI 控制器里不读的偏移；判定表也不读）
  'hdmi-clocks-off',          # 17（CMU_STATUS 有内部时钟关；判定表七项已满足）
  'i2s-hclk-gated',           # 18（I2S 窗口：本控制器的 HCLK 门关）
  'i2s-hclk-in-reset',        # 19（I2S 窗口：本控制器的 HCLK 域在复位中）
  'udphy-clk-gated',          # 20（USB-DP PHY0 的 PMA 窗口：PHY0 的时钟门关）
  'udphy-apb-in-reset'        # 21（USB-DP PHY0 的 PMA 窗口：PHY0 的 APB 在复位中）
)
# 本表照 regpeek/regpeek_calc.h 的 RegpeekReasonName 写名字，码照 regpeek/regpeek_ioctl.h 的 REGPEEK_REFUSE_* 写；
# 增删原因码时三处同时改。

# 判定项的寄存器名，顺序与 regpeek/regpeek_calc.h 的 RegpeekChecks 相同。
$CheckNames = @('PMU1_STATUS', 'PMU1_IDLE', 'CLKGATE_CON59', 'CLKGATE_CON60', 'CLKGATE_CON61',
  'SOFTRST_CON60', 'SOFTRST_CON61')

if ($Help) {
  # 打印脚本开头的注释帮助（.SYNOPSIS、.DESCRIPTION 这些关键字行不打印）。不用 Get-Help：pwsh 7.6 在脚本里
  # 对脚本路径调 Get-Help 会报参数绑定错误（MetadataError），与说明内容无关。
  $text = [IO.File]::ReadAllText($PSCommandPath)
  $start = $text.IndexOf('<#')
  $end = $text.IndexOf('#>')
  if ($start -lt 0 -or $end -le $start) {
    [Console]::Error.WriteLine('ERROR: the comment-based help block is missing from this script')
    exit 3
  }
  $text.Substring($start + 2, $end - $start - 2) -split "`r?`n" |
    Where-Object { $_ -notmatch '^\s*\.[A-Z]+' } |
    ForEach-Object { [Console]::Out.WriteLine($_) }
  exit 0
}
if (-not $Address) {
  [Console]::Error.WriteLine('ERROR: missing physical address; usage: regpeek.ps1 <address> [count] (see -h)')
  exit 2
}

# 地址接受 0x 开头的十六进制或十进制，超出 64 位的写法按用法错误处理。
try {
  if ($Address -match '^0[xX]([0-9A-Fa-f]{1,16})$') {
    $phys = [Convert]::ToUInt64($Matches[1], 16)
  } elseif ($Address -match '^\d{1,20}$') {
    $phys = [uint64]::Parse($Address)
  } else {
    throw "bad address '$Address'"
  }
} catch {
  [Console]::Error.WriteLine("ERROR: bad address '$Address' (decimal or 0x followed by up to 16 hex digits)")
  exit 2
}
if ($Count -lt 1 -or $Count -gt $MaxWords) {
  [Console]::Error.WriteLine("ERROR: count $Count out of range (1..$MaxWords)")
  exit 2
}
if (($phys % 4) -ne 0) {
  [Console]::Error.WriteLine(('ERROR: address 0x{0:X} is not 4-byte aligned' -f $phys))
  exit 2
}
# 七个窗口都在 4 GiB 以下。超过 4 GiB 的地址在这里拒，不发给驱动：回复里的 Address 是 32 位，驱动会截断，
# 拒绝行括号里就不是请求的地址。PowerShell 的 0xFFFFFFFF 按有符号 32 位读成 -1，所以 4 GiB 写成 L 后缀的值。
$PhysicalLimit = [uint64]0x100000000L
if ($phys -ge $PhysicalLimit) {
  [Console]::Out.WriteLine(('REFUSED outside-window (address=0x{0:X} count={1})' -f $phys, $Count))
  exit 1
}

if (-not ('RegpeekNative' -as [type])) {
  Add-Type -Namespace '' -Name RegpeekNative -MemberDefinition @'
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern IntPtr CreateFileW(string FileName, uint DesiredAccess, uint ShareMode,
  IntPtr SecurityAttributes, uint CreationDisposition, uint FlagsAndAttributes, IntPtr TemplateFile);

[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool DeviceIoControl(IntPtr hDevice, uint IoControlCode, byte[] InBuffer, uint InBufferSize,
  byte[] OutBuffer, uint OutBufferSize, out uint BytesReturned, IntPtr Overlapped);

[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool CloseHandle(IntPtr Handle);
'@
}

# 打开设备。失败时写出原因：2 = 设备不在（驱动没装或没启动），5 = 不是管理员，32 = 设备被别的进程占着。
# 0xC0000000 是 GENERIC_READ | GENERIC_WRITE；PowerShell 的 0x 字面量按有符号 32 位读，高位那一段写成 L 后缀。
$DesiredAccess = ([uint32]0x80000000L) -bor ([uint32]0x40000000)
$handle = [RegpeekNative]::CreateFileW($DevicePath, $DesiredAccess, 3, [IntPtr]::Zero, 3, 0x80, [IntPtr]::Zero)
if ($handle -eq [IntPtr]::new(-1)) {
  $code = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
  # 系统给出的消息文本按系统语言本地化，这里只写 win32 码与英文提示。
  $hint = switch ($code) {
    2 { 'the rk3588regpeek device is not present: install the package with install-regpeek.ps1' }
    5 { 'access denied: run as administrator (the device accepts SYSTEM and Administrators only)' }
    32 { 'the device is in use by another process' }
    default { 'see the win32 code' }
  }
  [Console]::Error.WriteLine("ERROR: cannot open $DevicePath (win32 $code; $hint)")
  exit 3
}

try {
  # 入参：地址 8 字节、个数 4 字节、保留 4 字节。出参按 REGPEEK_REPLY 的布局逐字段解码。
  $in = [byte[]]::new(16)
  [BitConverter]::GetBytes([uint64]$phys).CopyTo($in, 0)
  [BitConverter]::GetBytes([uint32]$Count).CopyTo($in, 8)
  $outBuffer = [byte[]]::new($ReplySize)
  $returned = [uint32]0
  $ok = [RegpeekNative]::DeviceIoControl($handle, $IoctlRead, $in, 16, $outBuffer, $ReplySize, [ref]$returned, [IntPtr]::Zero)
  if (-not $ok) {
    $code = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
    [Console]::Error.WriteLine("ERROR: DeviceIoControl 0x$('{0:X8}' -f $IoctlRead) failed (win32 $code; reply buffer $ReplySize bytes)")
    exit 3
  }
} finally {
  [void][RegpeekNative]::CloseHandle($handle)
}

$size = [BitConverter]::ToUInt32($outBuffer, 0)
$version = [BitConverter]::ToUInt32($outBuffer, 4)
$result = [BitConverter]::ToUInt32($outBuffer, 8)
$reason = [BitConverter]::ToUInt32($outBuffer, 12)
$replyAddress = [BitConverter]::ToUInt32($outBuffer, 16)
$replyCount = [BitConverter]::ToUInt32($outBuffer, 20)
$readCount = [BitConverter]::ToUInt32($outBuffer, 24)
$checkCount = [BitConverter]::ToUInt32($outBuffer, 28)
# 偏移 32 与 36 是驱动累计的请求数与拒绝数，排障时读回复原文用，工具不打印。

if ($returned -ne $ReplySize -or $size -ne $ReplySize -or $version -ne $ReplyVersion) {
  [Console]::Error.WriteLine("ERROR: reply layout mismatch (returned $returned, size $size, version $version; want $ReplySize / $ReplyVersion)")
  exit 3
}

if ($result -eq $ResultOk) {
  if ($readCount -ne $replyCount) {
    [Console]::Error.WriteLine("ERROR: driver returned $readCount words, requested $replyCount")
    exit 3
  }
  for ($i = 0; $i -lt $readCount; $i++) {
    $value = [BitConverter]::ToUInt32($outBuffer, 180 + 4 * $i)
    [Console]::Out.WriteLine(('0x{0:X8} 0x{1:X8}' -f ($replyAddress + 4 * $i), $value))
  }
  exit 0
}

# 拒绝：原因码换成名字；判定用到的寄存器取回复里的 Checks（CheckCount 项）。
$reasonName = if ($reason -lt $ReasonNames.Count) { $ReasonNames[$reason] } else { "reason-$reason" }
$pairs = [Collections.Generic.List[string]]::new()
for ($i = 0; $i -lt $checkCount -and $i -lt $CheckNames.Count; $i++) {
  $value = [BitConverter]::ToUInt32($outBuffer, 40 + 20 * $i + 8)
  $pairs.Add(('{0}=0x{1:X8}' -f $CheckNames[$i], $value))
}
if ($pairs.Count -eq 0) {
  $pairs.Add(('address=0x{0:X} count={1}' -f $phys, $Count))
}
[Console]::Out.WriteLine(('REFUSED {0} ({1})' -f $reasonName, ($pairs -join ' ')))
exit 1
