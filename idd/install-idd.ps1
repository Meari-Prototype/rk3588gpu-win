# install-idd.ps1：开发板（管理员 pwsh）装内置虚拟显示器驱动 rk3588idd。
#   包 = idd\build.ps1 的输出（idd\{rk3588idd.dll, rk3588idd.inf, rk3588idd-ext.inf, rk3588idd.cat,
#   rk3588idd-ext.cat} + install-idd.ps1 / uninstall-idd.ps1 / ccd-topo.ps1 / vmon-config.ps1 / vmon-log.ps1 +
#   rock5t-driver-test.cer + SHA256SUMS）。
#   虚拟显示器是 GPU 设备的软件组件：扩展 INF（rk3588idd-ext.inf）匹配 GPU 设备 ACPI\RKCP3005，
#   由系统的 AddComponent 建一个软件枚举的子设备（硬件 ID SWC\RKCP3005_RK3588IDD），组件驱动 INF
#   （rk3588idd.inf）装在那个子设备上。子设备要父设备已启动才工作。
#   组件设备的实例路径由软件设备枚举器 SWD\DRIVERENUM 分配，形如
#   SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0（开发板实测；花括号里是扩展 INF
#   的 ExtensionId，# 后是 AddComponent 的组件名）。SWC\RKCP3005_RK3588IDD 只是它的硬件 ID，不是实例路径前缀，
#   所以本脚本按硬件 ID 认组件设备（Test-IddComponentDevice）。
#   扩展 INF 装上后组件设备没有出现时，先等 30 秒，再对 GPU 设备的子树 pnputil /scan-devices 后等 30 秒；
#   仍没有就不迁移、保留旧根设备，以退出码 3010 要求重启后重新运行（见第 3 步的注释）。
#   步骤：核对包 → 建日志目录 C:\rock5t\idd\logs（Everyone 授权 Modify，WUDFHost 写日志用）→ 拷 vmon-config.ps1
#   到 C:\rock5t\idd\ → 临时信任测试证书（LocalMachine Root + TrustedPublisher；照 tools\install-gpu.ps1 的
#   Install-DriverPackage，信任窗口覆盖到组件设备装上驱动为止）→ pnputil /add-driver 组件驱动（只进驱动库）→
#   pnputil /add-driver 扩展 INF /install（匹配 GPU 设备，系统建组件设备并装组件驱动）→ 等组件设备
#   Status OK + Class Display + INF = 本包（核不过即失败）→ 迁移（删旧根设备、定组件设备的终态）→ 删证书。
#   组件设备没用上本包（降级、同版本重编）就照 install-gpu.ps1 的做法
#   UpdateDriverForPlugAndPlayDevicesW(INSTALLFLAG_FORCE) 强制绑定；强制绑定会启用停着的设备，绑完再停回去。
#   -DriverOnly：组件设备已在场时只换驱动，不启用、不重启；装完核对类 Display、DriverVersion 等于包、
#   DriverInfPath 等于刚发布的 oemNN.inf、问题码是 22（停用）。设备不在时在信任证书与任何 pnputil 调用之前拒绝，
#   不改动系统。
#   -VirtualMonitor on|off：迁移后组件设备的终态。不给时取旧根设备的状态（旧设备停用 → 组件设备停用），
#   没有旧设备时保持原状。
#   -PrimaryOnly 在设备 OK 后调 ccd-topo.ps1 -Mode idd 把 CCD 切到只留 IDD（缺省按适配器路径自动认 IDD，
#   也可 -IddLuid + -IddTargetId），并留下标记，uninstall-idd.ps1 看到标记先切回扩展。只能在控制台会话（会话 1）
#   里用：SetDisplayConfig 从 ssh（会话 0）回 5，所以不在控制台会话时开头就拒绝、什么都不改。开发板常规
#   做法是不带它装，再经 x8-run1.ps1 在会话 1 运行 ccd-topo.ps1。
#   -DryRun 只打印步骤（拓扑工具只 VALIDATE，不 APPLY）。
#   常驻配置：tools\install-resident.ps1 第 6b 步调本脚本装 / 升级；装完设备还没用上这个包时同样强制绑定。
#   pnputil 回 3010 或强制绑定要求重启时退出码 3010（不自己重启）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-CFG-INST
<#
.SYNOPSIS
  开发板装 rk3588idd（内置虚拟显示器驱动）。-DryRun 打印计划不改系统；-NoSetRenderAdapter 强制对照组。
  -DriverOnly 只把包换到已在场的组件设备上，设备保持停用（新路径上换版本用；降级、同版本重编也强制绑定，
  绑定把设备启用时再停用一次）。设备不在时在任何改动之前拒绝，不信任证书、不调用 pnputil。

.EXAMPLE
  pwsh -NoProfile -File .\install-idd.ps1                  # 实验组（自动选我们的渲染适配器）
  pwsh -NoProfile -File .\install-idd.ps1 -NoSetRenderAdapter   # 对照组（不调 SetRenderAdapter）
  pwsh -NoProfile -File .\install-idd.ps1 -UseSystemBuffer      # 试系统内存帧（缺省走表面路径）
  pwsh -NoProfile -File .\install-idd.ps1 -DriverOnly           # 新路径上换版本，设备不启用、不重启，装完仍停用
  pwsh -NoProfile -File .\install-idd.ps1 -PrimaryOnly   # 只在控制台会话里用（ssh 下开头就拒绝）
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$PackageDir = '',
  [switch]$DryRun,
  [switch]$NoSetRenderAdapter,
  [switch]$UseSystemBuffer,
  [switch]$PrimaryOnly,
  [switch]$DriverOnly,
  [string]$VirtualMonitor = '',     # '' = 按旧设备的状态；'on' / 'off' = 迁移后的终态
  [string]$IddLuid = '',
  [uint32]$IddTargetId = [uint32]::MaxValue,
  [string]$IddRoot = 'C:\rock5t\idd'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$dir = if ($PackageDir) { [IO.Path]::GetFullPath($PackageDir) } else { $PSScriptRoot }
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'
# 组件设备的硬件 ID：扩展 INF 的 ComponentIDs 加 SWC\ 前缀。
$CompHwId = 'SWC\RKCP3005_RK3588IDD'
# 组件设备的父设备（GPU 设备，硬件 ID ACPI\RKCP3005，实例 ACPI\RKCP3005\0）。
$GpuId = 'ACPI\RKCP3005'
$GpuRe = '^ACPI\\RKCP3005\\'
# 按 RK3588IDD 认设备的实例路径：旧根设备 ROOT\DEVGEN\RK3588IDD、旧 SWD\DEVGEN\RK3588IDD，
# 与扩展 INF 建出的组件设备 SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&<实例>。
$IdRe = '^(ROOT|SWD)\\.*RK3588IDD'
if ($VirtualMonitor -and $VirtualMonitor -notin 'on', 'off') { throw "-VirtualMonitor '$VirtualMonitor' must be on or off" }

# 实例路径是否虚拟显示器（旧根设备或组件设备；纯函数，单测直接喂实例路径）。
function Test-IddInstancePath([string]$InstanceId) {
  if (-not $InstanceId) { return $false }
  return [bool]($InstanceId -match '^(ROOT|SWD)\\.*RK3588IDD')
}
# 设备是否扩展 INF 建出的组件设备（纯函数，单测直接喂设备对象）。先看硬件 ID：系统给 ComponentIDs 加 SWC\ 前缀
# 作为硬件 ID，旧根设备的硬件 ID 是 Root\RK3588IDD。对象没有 HardwareID（不在场记录可能读不出）时，
# 退回看实例路径是否 SWD\DRIVERENUM\{...}#RK3588IDD&（开发板实测的组件设备实例路径形状），旧根设备都不是这个形状。
function Test-IddComponentDevice($Device) {
  if (-not $Device) { return $false }
  $hw = @(if ($Device.PSObject.Properties['HardwareID']) { $Device.HardwareID | Where-Object { $_ } })
  if ($hw.Count) { return [bool](@($hw | Where-Object { "$_" -ieq 'SWC\RKCP3005_RK3588IDD' }).Count) }
  $id = if ($Device.PSObject.Properties['InstanceId']) { "$($Device.InstanceId)" } else { '' }
  return [bool]($id -match '^SWD\\DRIVERENUM\\\{[0-9A-Fa-f-]+\}#RK3588IDD&')
}
# 在场的组件设备；没有 = $null
function Get-IddComponentDevice {
  Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
    Where-Object { Test-IddComponentDevice $_ } | Select-Object -First 1
}
# 等组件设备出现，最多 $Sec 秒，每 500 毫秒查一次；没有 = $null
function Wait-IddComponentDevice([int]$Sec) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  do { $d = Get-IddComponentDevice; if (-not $d) { Start-Sleep -Milliseconds 500 } } until ($d -or $sw.ElapsedMilliseconds -ge $Sec * 1000)
  return $d
}
# 全部 RK3588IDD 节点（在场与不在场）：实例路径匹配，或硬件 ID 是组件设备。@() 包在调用处：函数返回空数组会被展开成 $null。
function Get-IddDevices { Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match $IdRe -or (Test-IddComponentDevice $_) } }
# 设备当前绑的包（oemNN.inf）；没装驱动 = ''
function Get-IddInf([string]$id) {
  $p = Get-PnpDeviceProperty -InstanceId $id -KeyName 'DEVPKEY_Device_DriverInfPath' -ErrorAction SilentlyContinue
  if ($p -and $p.PSObject.Properties['Data'] -and $p.Data) { "$($p.Data)" } else { '' }
}
# 设备的问题码按 Get-PnpDevice 的 ConfigManagerErrorCode 读（属性是枚举，[int] 是码值）。虚拟显示器停用又未连接时
# DEVPKEY_Device_ProblemCode 为空（开发板实测），只看它会当成启用。
function Get-IddProblem([string]$id) {
  $d = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue
  if (-not $d -or $null -eq $d.ConfigManagerErrorCode) { return $null }
  return [int]$d.ConfigManagerErrorCode
}
# -DriverOnly 的核对（纯函数，单测直接喂开发板的值）：设备已在场、类 Display、版本等于包、INF 等于刚发布的 oemNN.inf、
# 问题码是 22（停用）。$ForcedProblem：强制绑定把设备启用、本脚本又 disable-device 过时，填绑完读到的
# 问题码（读不出写 'unreadable'）；没有再停用时为 $null。Why 写第一个不符合的对象、字段与取值。
function Test-DriverOnlyUpdate([string]$Id, [string]$Class, [string]$Version, [string]$Inf, $Problem, [string]$WantVersion, [string]$WantInf, $ForcedProblem = $null) {
  if (-not $Id) { return [pscustomobject]@{ Ok = $false; Why = '-DriverOnly updates an existing device: no component device (hardware ID SWC\RKCP3005_RK3588IDD) is present' } }
  if ($Class -ne 'Display') { return [pscustomobject]@{ Ok = $false; Why = "device $Id class '$Class', want Display" } }
  if ($Version -ne $WantVersion) { return [pscustomobject]@{ Ok = $false; Why = "device $Id DriverVersion '$Version', want '$WantVersion'" } }
  if ($Inf -ne $WantInf) { return [pscustomobject]@{ Ok = $false; Why = "device $Id DriverInfPath '$Inf', want '$WantInf'" } }
  $ps = if ($null -ne $Problem -and "$Problem") { $Problem } else { 'unreadable' }
  if ($null -ne $ForcedProblem) {
    if ("$Problem" -ne '22') {
      return [pscustomobject]@{ Ok = $false; Why = "device $Id problem $ForcedProblem after the forced binding and problem $ps after disable-device, want 22 (the device must stay disabled)" }
    }
    return [pscustomobject]@{ Ok = $true; Why = "device $Id version $Version, INF ${Inf}: the forced binding enabled it (problem $ForcedProblem), disabled again (problem 22)" }
  }
  if ("$Problem" -ne '22') {
    return [pscustomobject]@{ Ok = $false; Why = "device $Id problem $ps after the update, want 22 (the device must stay disabled)" }
  }
  return [pscustomobject]@{ Ok = $true; Why = "device $Id version $Version, INF $Inf, problem 22: on this package, still disabled" }
}
# 迁移判定（纯函数，单测直接喂设备清单）：旧根设备（ROOT\ 与 SWD\ 下的 RK3588IDD 节点，含不在场记录）全删；
# 组件设备的终态按 -VirtualMonitor，不给时取在场旧设备的状态（停用 → disabled），没有在场旧设备则保持原状（''）。
# 组件设备没有建出时不删旧设备，返回失败原因。设备对象用 InstanceId / Present / ConfigManagerErrorCode 三个属性，
# 有 HardwareID 时按它认组件设备（Test-IddComponentDevice）。
function Get-IddMigrationPlan([object[]]$Devices, [string]$VirtualMonitor = '') {
  $old = [Collections.Generic.List[string]]::new()
  $comp = ''
  foreach ($d in @($Devices)) {
    if (-not $d) { continue }
    $id = if ($d.PSObject.Properties['InstanceId'] -and $d.InstanceId) { "$($d.InstanceId)" } else { '' }
    if (-not $id) { continue }
    if (Test-IddComponentDevice $d) { if (-not $comp) { $comp = $id }; continue }
    if (-not (Test-IddInstancePath $id)) { continue }
    $old.Add($id)
  }
  if (-not $comp) {
    return [pscustomobject]@{ Ok = $false; Remove = @(); Final = ''; Component = ''; Why = 'component device not present (no node with hardware ID SWC\RKCP3005_RK3588IDD: the extension INF did not create it; the older device node is kept)' }
  }
  $final = if ($VirtualMonitor -eq 'on') { 'enabled' } elseif ($VirtualMonitor -eq 'off') { 'disabled' } else { '' }
  if (-not $final -and $old.Count) {
    # 只取在场、且不是组件设备的旧节点：停用的那些决定终态；不在场记录（Present False、问题码 45）不计入。
    $presentOld = @($Devices | Where-Object {
        $_ -and $_.PSObject.Properties['InstanceId'] -and (Test-IddInstancePath "$($_.InstanceId)") -and -not (Test-IddComponentDevice $_) -and
        $_.PSObject.Properties['Present'] -and [bool]$_.Present
      })
    if ($presentOld.Count) {
      $stopped = @($presentOld | Where-Object { -not ($_.PSObject.Properties['ConfigManagerErrorCode'] -and "$($_.ConfigManagerErrorCode)" -eq '22') }).Count -eq 0
      $final = if ($stopped) { 'disabled' } else { 'enabled' }
    }
  }
  return [pscustomobject]@{ Ok = $true; Remove = @($old); Final = $final; Component = $comp; Why = '' }
}
$script:RebootNeeded = $false   # pnputil 3010 / 强制绑定要求重启 → 退出码 3010
$script:Reparked = $false       # -DriverOnly 的强制绑定把设备启用了，本脚本又把它停回 22
$script:CompPending = $false    # 扩展 INF 装上后等不到组件设备：不迁移，退出码 3010 要求重启后重新运行

$logPath = $null
if (-not $DryRun) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin) { throw 'run as administrator (or -DryRun)' }
}
# -PrimaryOnly 要控制台会话（SetDisplayConfig 在别的会话回 5 = ERROR_ACCESS_DENIED，learn: SetDisplayConfig）。
# 在装任何东西之前就判，避免装完才在拓扑这一步失败。
if ($PrimaryOnly) {
  if (($IddLuid -and $IddTargetId -eq [uint32]::MaxValue) -or (-not $IddLuid -and $IddTargetId -ne [uint32]::MaxValue)) {
    throw '-IddLuid and -IddTargetId go together (or give neither: ccd-topo.ps1 auto-detects the IDD path)'
  }
  if (-not $DryRun) {
    Add-Type -Namespace Rk3588Idd -Name Wts -MemberDefinition '[DllImport("kernel32.dll")] public static extern uint WTSGetActiveConsoleSessionId();'
    $mySession = (Get-Process -Id $PID).SessionId
    $consoleSession = [Rk3588Idd.Wts]::WTSGetActiveConsoleSessionId()
    if ($mySession -ne $consoleSession) {
      throw "-PrimaryOnly needs the console session (this is session $mySession, console is $consoleSession; ssh = session 0, SetDisplayConfig would return 5). Nothing changed. Install without -PrimaryOnly, then run ccd-topo.ps1 -Mode idd in session 1 via x8-run1.ps1"
    }
  }
}
function Say([string]$s = '') { [Console]::Out.WriteLine($s); if ($logPath) { [IO.File]::AppendAllText($logPath, $s + "`n", $Utf8) } }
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
foreach ($n in 'idd\rk3588idd.dll', 'idd\rk3588idd.inf', 'idd\rk3588idd-ext.inf', 'idd\rk3588idd.cat', 'idd\rk3588idd-ext.cat',
  'install-idd.ps1', 'uninstall-idd.ps1', 'ccd-topo.ps1', 'vmon-config.ps1', 'vmon-log.ps1', 'rock5t-driver-test.cer', 'SHA256SUMS') {
  if (-not (Test-Path -LiteralPath (Join-Path $dir $n))) { throw "$n missing in $dir (package made by idd\build.ps1)" }
}
$sumsPath = Join-Path $dir 'SHA256SUMS'
$listed = @{}
foreach ($line in Get-Content -LiteralPath $sumsPath) {
  if (-not $line.Trim()) { continue }
  $want, $name = $line.Trim() -split '\s+', 2
  $f = Join-Path $dir $name.TrimStart('*')
  if (-not (Test-Path -LiteralPath $f)) { throw "$name listed in SHA256SUMS but missing" }
  if ((Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLower() -ne $want.ToLower()) { throw "$name hash mismatch" }
  $listed[$name.ToLower()] = $true
}
Say "package ok: $dir ($($listed.Count) files verified)"
if (-not $DryRun) {
  $logDir = Join-Path $IddRoot 'logs'
  New-Item -ItemType Directory -Force $IddRoot | Out-Null
  New-Item -ItemType Directory -Force $logDir | Out-Null
  $logPath = Join-Path $IddRoot "logs\install-$ts.log"
  Say "log: $logPath"
}

# ---- 1. 测试签名开关（开发板必须开） ----------------------------------------------------------------------------------
$ctl = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control' -Name SystemStartOptions -ErrorAction SilentlyContinue
$sso = if ($ctl) { $ctl.SystemStartOptions } else { '' }
Say "SystemStartOptions: $sso"
if ("$sso" -notmatch 'TESTSIGNING' -and -not $DryRun) { throw 'test signing is off (bcdedit /set testsigning on + reboot): the test-signed IDD would not load' }

# ---- 2. 驱动日志目录 + ACL（WUDFHost 运行身份没核实过；按 SID 授 Everyone(S-1-1-0) Modify：
#        覆盖 LocalService 与写受限令牌，也不受组名本地化影响；写不进驱动只走 OutputDebugString） --------
if ($DryRun) {
  Say 'plan: New-Item C:\rock5t\idd\logs + icacls grant *S-1-1-0:(OI)(CI)M   (Everyone；WUDFHost 日志写权限)'
  Say "plan: reset the cross-host record: remove $IddRoot\logs\host_state.txt (and the older host_budget.txt / host_recycle.txt) if present"
  Say "plan: copy vmon-config.ps1 -> $IddRoot\vmon-config.ps1   (change Presence / Count / Mode on the board)"
} else {
  New-Item -ItemType Directory -Force (Join-Path $IddRoot 'logs') | Out-Null
  $code = Invoke-Native 'icacls.exe' @((Join-Path $IddRoot 'logs'), '/grant', '*S-1-1-0:(OI)(CI)M')
  if ($code -ne 0) { Say "WARNING: icacls exit $code (driver may fail to write its log)" }
  # 配置脚本放到固定位置，装上就能用；它不依赖设备驱动包，重新装包覆盖同一份
  $vmonSrc = Join-Path $dir 'vmon-config.ps1'
  $vmonDst = Join-Path $IddRoot 'vmon-config.ps1'
  if ((Test-Path -LiteralPath $vmonDst) -and (Get-FileHash -LiteralPath $vmonSrc).Hash -eq (Get-FileHash -LiteralPath $vmonDst).Hash) {
    Say "vmon-config.ps1 already up to date: $vmonDst"
  } else {
    Copy-Item -LiteralPath $vmonSrc -Destination $vmonDst -Force
    Say "vmon-config.ps1 -> $vmonDst"
  }
  # 跨宿主记录放日志目录（驱动已能写），重装即清零。host_budget.txt 与 host_recycle.txt 是旧版驱动写的两份，
  # 现在合为 host_state.txt；开发板上可能还留着旧文件，一并删除。
  foreach ($name in 'host_state.txt', 'host_budget.txt', 'host_recycle.txt') {
    $f = Join-Path $IddRoot "logs\$name"
    if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force; Say "cross-host record reset: $f removed" }
  }
}
# 迁移的执行：删旧根设备、把组件设备定到终态。只在设备装好之后调用。
function Invoke-IddMigration([string]$Want) {
  $plan = Get-IddMigrationPlan @(Get-IddDevices) $Want
  if (-not $plan.Ok) { throw $plan.Why }
  $comp = $plan.Component
  if (-not $plan.Remove.Count) {
    Say "migration: no older RK3588IDD root device node (component device ${comp})"
  } else {
    foreach ($id in $plan.Remove) {
      $d = @(Get-IddDevices | Where-Object InstanceId -eq $id) | Select-Object -First 1
      $state = if (-not $d) { 'gone' } elseif (-not $d.Present) { 'absent record' } elseif ("$($d.ConfigManagerErrorCode)" -eq '22') { 'disabled' } else { 'enabled' }
      Say "migration: removing the older device node $id ($state)"
      $code = Invoke-Native 'pnputil.exe' @('/remove-device', $id)
      if ($code -in 0, 3010) { Say "migrated from $id ($state)" }
      else { Say "WARNING: pnputil /remove-device $id exit $code (the older node stays; the component device is installed)" }
      if ($code -eq 3010) { $script:RebootNeeded = $true }
    }
  }
  if ($plan.Final) {
    $prob = Get-IddProblem $comp
    if ($plan.Final -eq 'disabled' -and "$prob" -ne '22') {
      $code = Invoke-Native 'pnputil.exe' @('/disable-device', $comp)
      $prob = Get-IddProblem $comp
      if ("$prob" -ne '22') { throw "the component device $comp does not go to problem 22 (disable-device exit $code, problem $(if ($null -ne $prob) { $prob } else { 'unreadable' })); the older state was disabled" }
      Say "component device ${comp}: disabled (problem 22)"
    } elseif ($plan.Final -eq 'enabled' -and "$prob" -eq '22') {
      $code = Invoke-Native 'pnputil.exe' @('/enable-device', $comp)
      $prob = Get-IddProblem $comp
      if ("$prob" -eq '22') { throw "the component device $comp does not enable (enable-device exit $code, still problem 22); the older state was enabled" }
      Say "component device ${comp}: enabled (problem $(if ($null -ne $prob) { $prob } else { 'unreadable' }))"
    } else {
      Say "component device ${comp}: $($plan.Final) already (problem $(if ($null -ne $prob) { $prob } else { 'unreadable' }))"
    }
  } else {
    Say "component device ${comp}: state kept (no -VirtualMonitor and no present older device to take it from)"
  }
}

# ---- 3. 临时信任证书 → 组件驱动进驱动库 → 扩展 INF 建组件设备 → 迁移 → finally 删证书 ------------------------------
#   信任窗口要盖到组件设备装上驱动为止。子设备要父设备（GPU 设备）已启动才工作。
$inf = Join-Path $dir 'idd\rk3588idd.inf'
$extInf = Join-Path $dir 'idd\rk3588idd-ext.inf'
$wantText = if ($VirtualMonitor) { "target $VirtualMonitor" } elseif ($DriverOnly) { 'target disabled (-DriverOnly keeps the device off)' } else { 'target = the state of the older device, or unchanged for an existing component' }
if ($DryRun) {
  Say 'plan: trust rock5t-driver-test.cer in LocalMachine Root+TrustedPublisher (until the component device is bound and OK)'
  Say "plan: the GPU device ($GpuId, normally ACPI\RKCP3005\0) must be present and OK: the software component works only while its parent is started"
  Say 'plan: pnputil /add-driver idd\rk3588idd.inf   (component driver package into the driver store only)'
  Say 'plan: pnputil /add-driver idd\rk3588idd-ext.inf /install   (the extension matches the GPU device; the system creates the component device, hardware ID SWC\RKCP3005_RK3588IDD, instance SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&..., and installs the component driver; 3010 = a reboot is needed, exit 3010)'
  Say 'plan: wait for the component device (found by hardware ID) up to 30s; none: pnputil /scan-devices /instanceid <GPU device> and wait 30s more; still none: no binding, no migration (the older device stays), exit 3010 (reboot, then run again)'
  if ($DriverOnly) {
    Say 'plan: -DriverOnly: the component device must already be present; no enable, no restart; a device that is not on this package (downgrade / same-version rebuild) is bound by force'
    Say 'plan: the forced binding enables the device: if it is not problem 22 afterwards, pnputil /disable-device <instance> once'
    Say 'plan: check the device is off: class Display, DriverVersion == the package, DriverInfPath == the published oemNN.inf, problem 22 (ConfigManagerErrorCode)'
  } else {
    Say 'plan: find this package in the driver store (oemNN.inf, same INF hash); the device not on it (downgrade / same-version rebuild / still unbound): UpdateDriverForPlugAndPlayDevicesW(SWC\RKCP3005_RK3588IDD, FORCE|NONINTERACTIVE)'
    Say 'plan: pnputil /scan-devices; poll the component device until Status OK + Class Display + DriverInfPath = that oemNN.inf (60s), else FAIL'
  }
  Say "plan: migration: every older RK3588IDD root device node (instance ROOT\... or SWD\... with RK3588IDD, not the component device) -> pnputil /remove-device <instance>; $wantText"
  Say 'plan: untrust the certificate again in the stores this install added it to'
} else {
  $gpu = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match $GpuRe }) | Select-Object -First 1
  if (-not $gpu) { throw "the GPU device ($GpuId) is not present: the virtual monitor is its software component and needs the parent started; nothing changed" }
  if ($gpu.Status -ne 'OK') { throw "the GPU device $($gpu.InstanceId) status '$($gpu.Status)' (problem $(Get-IddProblem $gpu.InstanceId)): the component device needs its parent started; nothing changed" }
  Say "GPU device (parent): $($gpu.InstanceId), status $($gpu.Status)"
  # -DriverOnly 只换已在场设备的驱动。扩展 INF /install 会建出组件设备，所以这一判定必须早于信任证书与任何
  # pnputil 调用：设备不在时直接拒绝，不改动系统。停用的组件设备（问题码 22）仍算在场。
  if ($DriverOnly -and -not (Get-IddComponentDevice)) {
    throw '-DriverOnly updates an existing device: no component device (hardware ID SWC\RKCP3005_RK3588IDD) is present'
  }
  $cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new((Join-Path $dir 'rock5t-driver-test.cer'))
  Say "test certificate $($cert.Subject) $($cert.Thumbprint): trusted only while installing"
  $certAdded = @(Add-TestCertTrust $cert)
  try {
    # 组件驱动先进驱动库：扩展 INF 建出子设备时，系统要能在库里找到它。
    $code = Invoke-Native 'pnputil.exe' @('/add-driver', $inf)
    if ($code -notin 0, 3010, 259) { throw "pnputil /add-driver (component) failed ($code)" }
    if ($code -eq 3010) { $script:RebootNeeded = $true; Say 'pnputil /add-driver (component): 3010 = a reboot is needed to finish (not rebooting)' }
    # 扩展 INF 在 GPU 设备上建组件设备并装组件驱动。
    $code = Invoke-Native 'pnputil.exe' @('/add-driver', $extInf, '/install')
    if ($code -notin 0, 3010, 259) { throw "pnputil /add-driver (extension) failed ($code)" }
    if ($code -eq 3010) { $script:RebootNeeded = $true; Say 'pnputil /add-driver (extension): 3010 = a reboot is needed to finish (not rebooting)' }
    $extPkg = @(Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -like '*\rk3588idd-ext.inf' }) | Select-Object -First 1
    if ($extPkg) { Say "extension package in store: $($extPkg.Driver) $($extPkg.Version)" }
    # 等组件设备出现。系统何时建组件设备：Microsoft 文档只写"For each software component referenced in an
    # extension INF file, the system creates a virtual software-enumerated child device"、扩展 INF 的设置
    # "applied after settings in a base driver package" "during a device installation"
    # [参考: ext-src/ms-wdd-dch/install_using-a-component-inf-file.md]
    # [参考: ext-src/ms-wdd-dch/install_using-an-extension-inf-file.md]，没有写建出的时刻，
    # 也没有写实例路径 SWD\DRIVERENUM 的规则（无参考）。按此推断：组件设备在父设备（GPU 设备）的这次安装完成时建出，
    # pnputil 返回前后可能还在枚举；父设备的安装要求重启（3010）时，要到重启后才有 [推断]。开发板实测：扩展 INF 装完
    # 不到 1 秒，按硬件 ID SWC\RKCP3005_RK3588IDD 调 UpdateDriverForPlugAndPlayDevicesW 强制绑定返回成功；该函数
    # 没有匹配设备时返回失败，由此推断那时组件设备已在场 [推断]；重启后也在场（开发板实测）。
    # 所以先等 30 秒；仍没有就对 GPU 设备的子树重新枚举一次（pnputil /scan-devices /instanceid）再等 30 秒；
    # 仍没有就按"要重启"处理：不强制绑定、不迁移（旧根设备留着，虚拟显示器仍然可用），退出码 3010。
    # 不重启 GPU 设备：它正驱动桌面，重启它会黑屏并打断正在运行的图形程序。
    $dev = Wait-IddComponentDevice 30
    if (-not $dev) {
      Say "no component device (hardware ID $CompHwId) 30s after the extension install: rescanning the GPU device subtree"
      [void](Invoke-Native 'pnputil.exe' @('/scan-devices', '/instanceid', $gpu.InstanceId))
      $dev = Wait-IddComponentDevice 30
    }
    if ($dev) { Say "component device: $($dev.InstanceId) (class '$($dev.Class)')" }
    if (-not $dev -and -not $DriverOnly) {
      $script:CompPending = $true
      $script:RebootNeeded = $true
      Say "no component device (hardware ID $CompHwId) 60s after the extension install and a rescan: not binding, not migrating (the older device node stays); reboot, then run this install again"
    } elseif ($DriverOnly) {
      # 新路径上换版本。设备停着（未连接）时 pnputil 仍能把包换到它上；不启用、不重启、不等 Status OK。
      # 开头已核对设备在场，这里复核扩展安装后仍在。
      if (-not $dev) { throw '-DriverOnly updates an existing device: no component device (hardware ID SWC\RKCP3005_RK3588IDD) is present after the extension install' }
      $infHash = (Get-FileHash -LiteralPath $inf).Hash
      $storePkg = @(Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -like '*\rk3588idd.inf' -and (Get-FileHash -LiteralPath $_.OriginalFileName).Hash -eq $infHash }) | Select-Object -First 1
      if (-not $storePkg) { throw "the package $inf is not in the driver store after pnputil" }
      Say "package in store: $($storePkg.Driver) $($storePkg.Version)"
      # pnputil /add-driver /install 不降级（开发板 2317 -> 2316 回 "Driver package is up-to-date on device"、
      # exit 259）。设备没用上本包（降级 / 同版本重编 / 没绑）就强制绑定。
      $curInf = Get-IddInf $dev.InstanceId
      $forcedProb = $null
      if ($curInf -ne $storePkg.Driver) {
        Say "device $(if ($curInf) { "still uses $curInf" } else { 'has no driver' }): binding it to $($storePkg.Driver) by force (-DriverOnly: not restarted; disabled again if the binding enables it)"
        if (-not ('Rk3588Idd.NewDev' -as [type])) {
          Add-Type -Namespace Rk3588Idd -Name NewDev -MemberDefinition @'
[DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwndParent, string hardwareId, string fullInfPath, uint installFlags, out bool rebootRequired);
'@
        }
        $rb = $false
        # INSTALLFLAG_FORCE (1) | INSTALLFLAG_NONINTERACTIVE (4)：同 tools\install-gpu.ps1 Install-DriverPackage
        if (-not [Rk3588Idd.NewDev]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, $CompHwId, $inf, 0x5, [ref]$rb)) {
          throw "UpdateDriverForPlugAndPlayDevicesW failed: win32 $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
        }
        Say "updated by force (reboot asked: $rb)"
        if ($rb) { $script:RebootNeeded = $true }
        $dev = Get-IddComponentDevice
        if (-not $dev) { throw 'the component device is gone after the forced update' }
        # 强制绑定会启用并启动停着的设备（开发板实测：绑完 status OK、problem 0）。虚拟显示器不是关键设备，
        # 同一状态下 disable-device 能停回 22。再停一次；回不到 22 由下面的核对报出并失败。
        $p1 = Get-IddProblem $dev.InstanceId
        if ("$p1" -ne '22') {
          $forcedProb = if ($null -ne $p1) { "$p1" } else { 'unreadable' }
          Say "device $($dev.InstanceId) problem $forcedProb after the forced binding (enabled): disabling it again"
          $rcOff = Invoke-Native 'pnputil.exe' @('/disable-device', $dev.InstanceId)
          $dev = Get-IddComponentDevice
          if (-not $dev) { throw "the component device is gone after disable-device (exit $rcOff)" }
          $p2 = Get-IddProblem $dev.InstanceId
          if ("$p2" -eq '22') { $script:Reparked = $true; Say 'the forced binding enabled the device: disabled it again (problem 22)' }
          else { Say "disable-device exit ${rcOff}: problem $(if ($null -ne $p2) { $p2 } else { 'unreadable' }), want 22" }
        }
      }
      $verNow = Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction SilentlyContinue
      $verText = if ($verNow -and $verNow.PSObject.Properties['Data']) { "$($verNow.Data)" } else { '' }
      $curInf = Get-IddInf $dev.InstanceId
      $prob = Get-IddProblem $dev.InstanceId
      $chk = Test-DriverOnlyUpdate $dev.InstanceId "$($dev.Class)" $verText $curInf $prob "$($storePkg.Version)" "$($storePkg.Driver)" $forcedProb
      Say ("  device {0}: status {1}, class '{2}', problem {3}, INF '{4}' (want {5}), version {6} (want {7})" -f
           $dev.InstanceId, $dev.Status, $dev.Class, $(if ($null -ne $prob) { $prob } else { 'unreadable' }), $curInf, $storePkg.Driver, $verText, $storePkg.Version)
      Say "  $($chk.Why)"
      if (-not $chk.Ok) { throw $chk.Why }
      if ($script:Reparked) { Say '  the forced binding enabled the device and it is disabled again: it stays off on the new display path (not restarted)' }
      else { Say '  the device was not enabled and not restarted: it stays off on the new display path' }
    } else {
      # 覆盖升级 / 回退；新建设备也走这里。pnputil /install 只在新包"更好"时换，降级或同版本重编不换——
      # 设备没用上本包（含新建后仍没绑上）就强制绑定
      $infHash = (Get-FileHash -LiteralPath $inf).Hash
      $storePkg = @(Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -like '*\rk3588idd.inf' -and (Get-FileHash -LiteralPath $_.OriginalFileName).Hash -eq $infHash }) | Select-Object -First 1
      if (-not $storePkg) { throw "the package $inf is not in the driver store after pnputil" }
      if ($dev) {
        $curInf = Get-IddInf $dev.InstanceId
        Say "package in store: $($storePkg.Driver) $($storePkg.Version); device uses $(if ($curInf) { $curInf } else { '(no driver)' })"
      } else {
        $curInf = ''
        Say "package in store: $($storePkg.Driver) $($storePkg.Version); no component device yet"
      }
      if ($curInf -ne $storePkg.Driver) {
        Say "device $(if ($curInf) { "still uses $curInf" } else { 'has no driver' }): binding it to $($storePkg.Driver) by force (downgrade / same-version rebuild / not bound)"
        if (-not ('Rk3588Idd.NewDev' -as [type])) {
          Add-Type -Namespace Rk3588Idd -Name NewDev -MemberDefinition @'
[DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwndParent, string hardwareId, string fullInfPath, uint installFlags, out bool rebootRequired);
'@
        }
        $rb = $false
        # INSTALLFLAG_FORCE (1) | INSTALLFLAG_NONINTERACTIVE (4)：同 tools\install-gpu.ps1 Install-DriverPackage
        if (-not [Rk3588Idd.NewDev]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, $CompHwId, $inf, 0x5, [ref]$rb)) {
          throw "UpdateDriverForPlugAndPlayDevicesW failed: win32 $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
        }
        Say "updated by force (reboot asked: $rb)"
        if ($rb) { $script:RebootNeeded = $true }
      }
      [void](Invoke-Native 'pnputil.exe' @('/scan-devices'))
      # Get-PnpDevice 对没装驱动的节点也报 Status OK（没有问题码），只看 Status 会放过"没绑上"——一并要 Class 与 INF
      $sw = [Diagnostics.Stopwatch]::StartNew()
      do {
        Start-Sleep -Milliseconds 500
        $dev = Get-IddComponentDevice
        $curInf = if ($dev) { Get-IddInf $dev.InstanceId } else { '' }
        $bound = $dev -and $dev.Status -eq 'OK' -and $dev.Class -eq 'Display' -and $curInf -eq $storePkg.Driver
      } until ($bound -or $sw.ElapsedMilliseconds -ge 60000)
      if (-not $dev) { throw 'the component device is not present after the driver install' }
      $verNow = Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction SilentlyContinue
      Say ("device {0}: status {1}, class '{2}', INF '{3}' (want {4}), version {5}: {6}" -f $dev.InstanceId, $dev.Status, $dev.Class, $curInf, $storePkg.Driver,
           $(if ($verNow -and $verNow.PSObject.Properties['Data']) { $verNow.Data } else { '' }), $(if ($bound) { 'bound to this package' } else { 'NOT bound to this package' }))
      if (-not $bound) {
        if ($script:RebootNeeded) { Say 'WARNING: binding not confirmed, but a reboot is pending: run the install again after the reboot (exit 3010)' }
        else { throw "device $($dev.InstanceId) is not bound to this package after 60s (status $($dev.Status), class '$($dev.Class)', INF '$curInf', want Display / $($storePkg.Driver))" }
      }
    }
    # 迁移：组件设备装好之后删旧根设备，再按旧设备的状态或 -VirtualMonitor 定组件设备的终态。
    # -DriverOnly 的语义是设备保持停用：没给 -VirtualMonitor 时终态取停用，不取旧根设备的状态。
    # 等不到组件设备时不迁移：旧根设备是此时唯一可用的虚拟显示器。
    $migrateWant = if ($VirtualMonitor) { $VirtualMonitor } elseif ($DriverOnly) { 'off' } else { '' }
    if (-not $script:CompPending) { Invoke-IddMigration $migrateWant }
  } finally {
    Remove-TestCertTrust $cert $certAdded
  }
}
# 组件设备还没建出：后面几步都要用它，到此结束。install-resident.ps1 把 3010 记成"要重启"，不记失败。
if ($script:CompPending) {
  Say "REBOOT REQUIRED (exit 3010): the component device (hardware ID $CompHwId) is not created yet; the older device node is kept; reboot (C:\rock5t\tools\rock5t-boot.ps1 -Target windows), then run this install again"
  exit 3010
}

# ---- 3b. 删掉失败注入开关 InjectWarpDeviceFailures ---------------------------------------------------------------
#   这个软件键值只用于在开发板上验证恢复路径（软件适配器上建设备判为失败），测后要删。安装时一律删掉，
#   避免遗留的值让正常使用的宿主换宿主。值不在时不写日志。
if ($DryRun) {
  Say 'plan: remove InjectWarpDeviceFailures from the device software key if present (test-only switch)'
} else {
  $dev = Get-IddComponentDevice
  if ($dev) {
    $p = Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName 'DEVPKEY_Device_Driver' -ErrorAction SilentlyContinue
    $drvKey = if ($p -and $p.PSObject.Properties['Data']) { "$($p.Data)" } else { '' }
    if ($drvKey) {
      $soft = "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$drvKey"
      $old = Get-ItemProperty -Path $soft -Name 'InjectWarpDeviceFailures' -ErrorAction SilentlyContinue
      if ($old) {
        Remove-ItemProperty -Path $soft -Name 'InjectWarpDeviceFailures'
        Say "InjectWarpDeviceFailures=$($old.InjectWarpDeviceFailures) removed from $soft (test-only switch; restart the device for it to take effect)"
      }
    } else {
      Say "InjectWarpDeviceFailures not checked: DEVPKEY_Device_Driver not readable for $($dev.InstanceId)"
    }
  }
}

# ---- 4. -NoSetRenderAdapter / -UseSystemBuffer：写软件键 + restart-device ---------------------------------------
#   软件键按 DEVPKEY_Device_Driver 直取，不枚举 Class 子键比 DriverDesc：严格模式下碰到没有 DriverDesc 的
#   Configuration 子键会抛"找不到属性"。重启后 WUDFHost 换 pid，看最新的 rk3588idd-<pid>.log。
#   -UseSystemBuffer 同法写 UseSystemBuffer=1（试系统内存帧；缺省走表面路径）。
$switches = @(if ($NoSetRenderAdapter) { 'NoSetRenderAdapter' }; if ($UseSystemBuffer) { 'UseSystemBuffer' })
if ($switches.Count) {
  if ($DryRun) {
    Say "plan: set $(($switches | ForEach-Object { "$_=1" }) -join ', ') in the device software key (HKLM\...\Control\Class\<DEVPKEY_Device_Driver>)"
    Say 'plan: pnputil /restart-device <instance>'
  } else {
    $dev = Get-IddComponentDevice
    if (-not $dev) { throw "the component device is not present (cannot set $($switches -join ', '))" }
    $p = Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName 'DEVPKEY_Device_Driver' -ErrorAction SilentlyContinue
    $drvKey = if ($p -and $p.PSObject.Properties['Data']) { "$($p.Data)" } else { '' }
    if (-not $drvKey) { throw "DEVPKEY_Device_Driver not readable for $($dev.InstanceId)" }
    $soft = "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$drvKey"
    foreach ($n in $switches) { Set-ItemProperty -Path $soft -Name $n -Value 1 -Type DWord; Say "$n=1 -> $soft" }
    [void](Invoke-Native 'pnputil.exe' @('/restart-device', $dev.InstanceId))
    Start-Sleep -Seconds 3
    $dev = Get-IddComponentDevice
    Say ('device after restart: ' + $(if ($dev) { $dev.Status } else { 'not present' }))
  }
}

# ---- 5. 可选地把 CCD 切到只留 IDD ---------------------------------------------------------------
#   缺省不调用拓扑工具；-PrimaryOnly 成功后写标记，uninstall-idd.ps1 看到标记会先切回扩展。
#   LUID / target 可省（ccd-topo 按适配器路径自动认 IDD）；-WaitSec 30 等 IDD 监视器进 CCD。
if ($PrimaryOnly) {
  $topologyTool = Join-Path $dir 'ccd-topo.ps1'
  $topologyLog = Join-Path $IddRoot 'logs\ccd-topo.log'
  if (-not (Test-Path -LiteralPath $topologyTool)) { throw "ccd-topo.ps1 missing in $dir" }
  $topologyArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $topologyTool, '-Mode', 'idd', '-WaitSec', '30', '-LogPath', $topologyLog)
  if ($IddLuid) { $topologyArgs += @('-IddLuid', $IddLuid, '-IddTargetId', "$IddTargetId") }
  if ($DryRun) {
    Say ("plan: pwsh {0} -DryRun" -f ($topologyArgs -join ' '))
    Say "plan: write primary-only marker $IddRoot\primary-only.marker after topology APPLY"
  } else {
    $code = Invoke-Native 'pwsh.exe' $topologyArgs
    if ($code -ne 0) { throw "ccd-topo.ps1 -Mode idd failed ($code); IDD remains installed and topology marker was not written" }
    $marker = Join-Path $IddRoot 'primary-only.marker'
    [IO.File]::WriteAllText($marker, "PrimaryOnly enabled $(Get-Date -Format o)$([Environment]::NewLine)", $Utf8)
    Say "primary-only topology applied; uninstall will switch back to EXTEND first ($marker)"
  }
}

Say "component device: $CompHwId (software component of the GPU device $GpuId; the parent must be started)"
Say "driver log: $IddRoot\logs\rk3588idd-<pid>.log  (watch ADAPTER_ENUM / SET_RENDER_ADAPTER / ASSIGN_SWAPCHAIN lines)"
if ($DryRun) { Say 'DRYRUN: nothing was changed'; exit 0 }
if ($DriverOnly) {
  if ($script:Reparked) { Say 'driver-only update done: the forced binding enabled the device, it was disabled again (it stays off)' }
  else { Say 'driver-only update done: the device was not enabled and not restarted (it stays off)' }
  if ($script:RebootNeeded) { Say 'REBOOT REQUIRED (exit 3010): pnputil asked for a reboot; C:\rock5t\tools\rock5t-boot.ps1 -Target windows'; exit 3010 }
  exit 0
}
Say 'install done. 观察要点：'
Say '  SET_RENDER_ADAPTER gpu luid=... (adapter init)     = 实验组选中我们的 LUID'
Say '  SET_RENDER_ADAPTER not called: no ... visible to DXGI = 对照组（MCDM 是 ComputeOnly，DXGI 不枚举）'
Say '  ASSIGN_SWAPCHAIN RenderAdapterLuid=...             = dxgkrnl 实际配的渲染适配器（对照 kmtprobe enum）'
Say '  ACQUIRE_PATH / ACQUIRE first / FIRST_FRAME / FRAMES = 取帧路径、首次取帧返回值与流量'
Say '  RENDER_FALLBACK_WARP / RECOVER_RECYCLE / RECOVER_GIVEUP = 失败恢复：改 WARP / 报严重错误换宿主 / 换宿主名额用完'
Say "uninstall: pwsh -NoProfile -File $(Join-Path $dir 'uninstall-idd.ps1') -PackageDir '$dir'"
if ($script:RebootNeeded) { Say 'REBOOT REQUIRED (exit 3010): pnputil / the forced update asked for a reboot; C:\rock5t\tools\rock5t-boot.ps1 -Target windows'; exit 3010 }
exit 0
