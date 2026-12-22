# install-regpeek.ps1：板上（管理员 pwsh）装只读寄存器读取驱动 rk3588regpeek。
#   包 = tools\build-regpeek.ps1 的输出（rk3588regpeek.sys/.inf/.cat + rock5t-driver-test.cer + devgen.exe +
#   install-regpeek.ps1、uninstall-regpeek.ps1、regpeek.ps1 + SHA256SUMS）。
#   步骤照 idd\install-idd.ps1：核对包与 SHA256SUMS → 核对测试签名开关 → 临时信任测试证书（LocalMachine 的 Root
#   与 TrustedPublisher，信任窗口到设备装上驱动为止）→ pnputil /add-driver /install（设备未建时只进驱动库）→
#   devgen /add /bus ROOT 建根设备（硬件 ID Root\RK3588REGPEEK，已有就跳过）→ 新建的设备再 pnputil 一次
#   （devgen 只建节点不装驱动）→ 设备没用上本包就 UpdateDriverForPlugAndPlayDevicesW 强制绑定 → 等设备
#   Status OK 且 INF = 本包的 oem（核不过即失败）→ 删证书。
#   本驱动不依赖 GPU 驱动：GPU 设备停用后设备仍是 OK，读取工具照常可用。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  板上装 rk3588regpeek（只读寄存器读取）。-DryRun 只打印计划、不改系统。

.EXAMPLE
  pwsh -NoProfile -File .\install-regpeek.ps1
  pwsh -NoProfile -File .\install-regpeek.ps1 -DryRun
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
$Utf8 = [Text.UTF8Encoding]::new($false)
$dir = if ($PackageDir) { [IO.Path]::GetFullPath($PackageDir) } else { $PSScriptRoot }
$HwId = 'Root\RK3588REGPEEK'
$InstanceId = 'RK3588REGPEEK'
$IdRe = '^(ROOT|SWD)\\.*RK3588REGPEEK'
$script:RebootNeeded = $false

function Get-RegpeekDevice {
  Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match $IdRe } | Select-Object -First 1
}
# 设备当前绑的包（oemNN.inf）；没装驱动 = ''。
function Get-DeviceInf([string]$Id) {
  $p = Get-PnpDeviceProperty -InstanceId $Id -KeyName 'DEVPKEY_Device_DriverInfPath' -ErrorAction SilentlyContinue
  if ($p -and $p.PSObject.Properties['Data'] -and $p.Data) { "$($p.Data)" } else { '' }
}
function Say([string]$s = '') { [Console]::Out.WriteLine($s) }
# 测试证书的临时信任。install-gpu.ps1、uninstall-gpu.ps1、install-regpeek.ps1 与 idd\install-idd.ps1 各有一份逐字相同的
# 副本（各脚本单独复制到开发板），修改一处时须同时修改其余三处。Add-TestCertTrust 仅加入存储中没有的证书，返回已加入的存储名；
# Remove-TestCertTrust 仅删除这些证书。安装之前已有的证书保持不变：其他驱动可能使用同一张证书签名，用户也可能已自行信任它。
function Add-TestCertTrust($Cert) {
  $added = @()
  try {
    foreach ($s in 'Root', 'TrustedPublisher') {
      $x = [Security.Cryptography.X509Certificates.X509Store]::new($s, 'LocalMachine')
      try {
        $x.Open('ReadWrite')
        if (@($x.Certificates | Where-Object { $_.Thumbprint -eq $Cert.Thumbprint }).Count) { Say "  test certificate already in ${s}: left as it is" }
        else { $x.Add($Cert); $added += $s }
      } finally { $x.Close() }
    }
  } catch { Remove-TestCertTrust $Cert $added; throw }
  return $added
}
function Remove-TestCertTrust($Cert, [string[]]$Added) {
  foreach ($s in $Added) {
    $x = [Security.Cryptography.X509Certificates.X509Store]::new($s, 'LocalMachine')
    try { $x.Open('ReadWrite'); $x.Remove($Cert) } finally { $x.Close() }
    Say "  test certificate removed again from $s"
  }
}
function Invoke-Native([string]$exe, [string[]]$a) {
  Say ("> $exe " + ($a -join ' '))
  $o = & $exe @a 2>&1
  $code = $LASTEXITCODE
  foreach ($l in $o) { Say ("  " + "$l".TrimEnd()) }
  Say "  (exit $code)"
  return $code
}

# ---- 0. 核对包（-DryRun 也做；不达即停） ----------------------------------------------------------------------------
foreach ($n in 'rk3588regpeek.sys', 'rk3588regpeek.inf', 'rk3588regpeek.cat', 'devgen.exe',
  'uninstall-regpeek.ps1', 'regpeek.ps1', 'rock5t-driver-test.cer', 'SHA256SUMS') {
  if (-not (Test-Path -LiteralPath (Join-Path $dir $n))) { throw "$n missing in $dir (package made by tools\build-regpeek.ps1)" }
}
$listed = @{}
foreach ($line in Get-Content -LiteralPath (Join-Path $dir 'SHA256SUMS')) {
  if (-not $line.Trim()) { continue }
  $want, $name = $line.Trim() -split '\s+', 2
  $file = Join-Path $dir $name.TrimStart('*')
  if (-not (Test-Path -LiteralPath $file)) { throw "$name listed in SHA256SUMS but missing" }
  if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLower() -ne $want.ToLower()) { throw "$name hash mismatch" }
  $listed[$name.ToLower()] = $true
}
Say "package ok: $dir ($($listed.Count) files verified)"

# ---- 1. 管理员与测试签名（板上必须开；测试签名的驱动否则不会加载） ---------------------------------------------------
if (-not $DryRun) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin) { throw 'run as administrator (or -DryRun)' }
}
$ctl = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control' -Name SystemStartOptions -ErrorAction SilentlyContinue
$sso = if ($ctl) { $ctl.SystemStartOptions } else { '' }
Say "SystemStartOptions: $sso"
if ("$sso" -notmatch 'TESTSIGNING' -and -not $DryRun) {
  throw 'test signing is off (bcdedit /set testsigning on + reboot): the test-signed driver would not load'
}

$inf = Join-Path $dir 'rk3588regpeek.inf'
$devgenArgs = @('/add', '/bus', 'ROOT', '/instanceid', $InstanceId, '/hardwareid', $HwId)
if ($DryRun) {
  Say 'plan: trust rock5t-driver-test.cer in LocalMachine Root+TrustedPublisher (until the device is bound and OK)'
  Say 'plan: pnputil /add-driver rk3588regpeek.inf /install   (no device yet: the package only enters the driver store; 3010 = a reboot is needed)'
  Say "plan: no device yet -> devgen $($devgenArgs -join ' '), then pnputil /add-driver rk3588regpeek.inf /install AGAIN (devgen only creates the node)"
  Say "plan: device not on this package (downgrade / same-version rebuild / still unbound) -> UpdateDriverForPlugAndPlayDevicesW($HwId, FORCE|NONINTERACTIVE)"
  Say 'plan: pnputil /scan-devices; poll (ROOT|SWD)\*RK3588REGPEEK* until Status OK + DriverInfPath = that oemNN.inf (60s), else FAIL'
  Say 'plan: untrust the certificate again in the stores this install added it to; the tool opens \\.\RK3588REGPEEK'
  Say 'DRYRUN: nothing was changed'
  exit 0
}

# ---- 2. 临时信任证书 → 装包 → 建设备 → 绑定 → 等 OK → finally 删证书 -------------------------------------------------
$cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new((Join-Path $dir 'rock5t-driver-test.cer'))
Say "test certificate $($cert.Subject) $($cert.Thumbprint): trusted only while installing"
$certAdded = @(Add-TestCertTrust $cert)
try {
  $code = Invoke-Native 'pnputil.exe' @('/add-driver', $inf, '/install')
  if ($code -notin 0, 3010, 259) { throw "pnputil /add-driver failed ($code)" }
  if ($code -eq 3010) { $script:RebootNeeded = $true; Say 'pnputil /add-driver: 3010 = a reboot is needed to finish (not rebooting)' }

  $dev = Get-RegpeekDevice
  if ($dev) {
    Say "device already present: $($dev.InstanceId) (devgen skipped; pnputil /install updated it)"
  } else {
    $code = Invoke-Native (Join-Path $dir 'devgen.exe') $devgenArgs
    if ($code -ne 0) { throw "devgen /add failed ($code): no $HwId node was created" }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    do { $dev = Get-RegpeekDevice; if (-not $dev) { Start-Sleep -Milliseconds 500 } } until ($dev -or $sw.ElapsedMilliseconds -ge 10000)
    if (-not $dev) { throw "no device node after devgen /add (hardware id $HwId)" }
    Say "device created: $($dev.InstanceId) (class '$($dev.Class)'): installing the driver on it"
    $code = Invoke-Native 'pnputil.exe' @('/add-driver', $inf, '/install')
    if ($code -notin 0, 3010, 259) { throw "pnputil /add-driver (after devgen) failed ($code)" }
    if ($code -eq 3010) { $script:RebootNeeded = $true; Say 'pnputil /add-driver: 3010 = a reboot is needed to finish (not rebooting)' }
  }

  # 找到库里的本包（INF 的哈希相同）；设备没用上它就强制绑定（降级、同版本重编、新建后没绑上）。
  $infHash = (Get-FileHash -LiteralPath $inf).Hash
  $storePkg = @(Get-WindowsDriver -Online | Where-Object {
      $_.OriginalFileName -like '*\rk3588regpeek.inf' -and (Get-FileHash -LiteralPath $_.OriginalFileName).Hash -eq $infHash
    }) | Select-Object -First 1
  if (-not $storePkg) { throw "the package $inf is not in the driver store after pnputil" }
  $curInf = Get-DeviceInf $dev.InstanceId
  Say "package in store: $($storePkg.Driver) $($storePkg.Version); device uses $(if ($curInf) { $curInf } else { '(no driver)' })"
  if ($curInf -ne $storePkg.Driver) {
    Say "device $(if ($curInf) { "still uses $curInf" } else { 'has no driver' }): binding it to $($storePkg.Driver) by force"
    if (-not ('RegpeekNewDev' -as [type])) {
      Add-Type -Namespace '' -Name RegpeekNewDev -MemberDefinition @'
[DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwndParent, string hardwareId, string fullInfPath, uint installFlags, out bool rebootRequired);
'@
    }
    $reboot = $false
    # INSTALLFLAG_FORCE (1) | INSTALLFLAG_NONINTERACTIVE (4)：同 tools\install-gpu.ps1 与 idd\install-idd.ps1
    if (-not [RegpeekNewDev]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, $HwId, $inf, 0x5, [ref]$reboot)) {
      throw "UpdateDriverForPlugAndPlayDevicesW failed: win32 $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
    Say "updated by force (reboot asked: $reboot)"
    if ($reboot) { $script:RebootNeeded = $true }
  }

  [void](Invoke-Native 'pnputil.exe' @('/scan-devices'))
  # 只看 Status 会放过"没绑上"：一并要 INF 等于刚发布的 oem。
  $sw = [Diagnostics.Stopwatch]::StartNew()
  do {
    Start-Sleep -Milliseconds 500
    $dev = Get-RegpeekDevice
    $nowInf = if ($dev) { Get-DeviceInf $dev.InstanceId } else { '' }
    $bound = $dev -and $dev.Status -eq 'OK' -and $nowInf -eq $storePkg.Driver
  } until ($bound -or $sw.ElapsedMilliseconds -ge 60000)
  if (-not $dev) { throw 'RK3588REGPEEK device not present after the driver install' }
  Say ("device {0}: status {1}, class '{2}', INF '{3}' (want {4}): {5}" -f
    $dev.InstanceId, $dev.Status, $dev.Class, $nowInf, $storePkg.Driver,
    $(if ($bound) { 'bound to this package' } else { 'NOT bound to this package' }))
  if (-not $bound) {
    if ($script:RebootNeeded) { Say 'WARNING: binding not confirmed, but a reboot is pending: run the install again after the reboot (exit 3010)' }
    else { throw "device $($dev.InstanceId) is not on this package after 60s (status $($dev.Status), INF '$nowInf', want $($storePkg.Driver))" }
  }
} finally {
  Remove-TestCertTrust $cert $certAdded
}

Say "device ready: $HwId, symbolic link \\.\RK3588REGPEEK"
Say "read: pwsh -NoProfile -File $(Join-Path $dir 'regpeek.ps1') 0xFD7C0530 7"
Say "uninstall: pwsh -NoProfile -File $(Join-Path $dir 'uninstall-regpeek.ps1') -PackageDir '$dir'"
if ($script:RebootNeeded) {
  Say 'REBOOT REQUIRED (exit 3010): pnputil / the forced update asked for a reboot'
  exit 3010
}
exit 0
