# uninstall-gpu.ps1：板上管理员运行：完整卸载本项目的驱动包、设备、服务与旧位置的文件，清掉 Vulkan、OpenCL、
#   OpenGL、MFT 与虚拟显示器配置键的注册，并把我们的 System32\ACPITABL.DAT 挪出 System32（重启生效）。
#   只按清单删：驱动包由 Get-UninstallPackagePlan 按 Provider Name 判（补丁版 pl330dma 按签名者判），
#   服务是 $OurServiceNames 里的名字，旧位置的文件由 Get-UninstallFilePlan 判（没有服务的 ImagePath 指向时删），
#   MFT 的键从驱动库里的 INF 的 *_DelReg 节读（Get-InfDelRegKeys），并上脚本内的表，ICD 的值由 Test-OurIcdPath 判。
#   清单之外的对象只写一行报告（LEFT / FOREIGN / KEPT），不动。
#   旧显示路径已退役：没有 -Variant disp（只删 rk3588disp 包的那种卸法）。
# 文档：INS-SET
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  完整卸载本项目的驱动包、设备、服务与旧位置的文件，撤 Vulkan 与 OpenCL 注册，移走测试 ACPI 表；
  -DriverOnly 不动 ACPI 表，-SsdtOnly 只动 ACPI 表，-Rollback 回退到 KMDF 留档包。没有 -Variant disp。

.DESCRIPTION
   pwsh -NoProfile -File C:\rock5t\gpu\tools\uninstall-gpu.ps1 [-DriverOnly | -SsdtOnly] [-Rollback [-RollbackPackage <dir>]] [-Force] [-DryRun]

  缺省（完整卸载，按下面的次序）：
  0. Vulkan ICD（-SsdtOnly 时跳过）：<GpuRoot>\vulkan\install-vulkan.ps1 在就先 -Uninstall（删
     HKLM\SOFTWARE\Khronos\Vulkan\Drivers 的注册表值与 <GpuRoot>\vulkan\ 的文件）；失败只记 WARN，不影响驱动包卸载。
     再对两个视图的 HKLM\SOFTWARE[\WOW6432Node]\Khronos\Vulkan\Drivers 逐个值判：值名的文件名匹配
     ^panfrost_icd.*\.json$、且路径在 <GpuRoot>、C:\rock5t\ 或驱动库的 rk3588 包目录下，就删。删完值后键里既没有
     别的值也没有子键时连键一起删，再逐级向上删同样为空的 Vulkan、Khronos 两级，不越过 Khronos 一级；
     还有别的厂商的值或子键时键留着，并写一行留着的原因。
     只计算变体装的 OpenCL 注册也在这里撤：对两个视图的 Khronos\OpenCL\Vendors 逐个值判，值名的文件名匹配
     ^RusticlOpenCL(_x86)?\.dll$、路径规则同上就删；再删 <GpuRoot>\opencl\ 里的四件与目录，以及两个视图里为空的
     Khronos\OpenCL。失败只记 WARN（DLL 被 OpenCL 程序占用时）。
  1. 设备：删包之前，删实例路径匹配 ^(ROOT|SWD)\\.*RK3588IDD 的节点（在场与不在场）。ACPI 设备不删：
     表挪走、重启后不再出现。
  2. 驱动包：pnputil /enum-drivers 的清单里，Provider Name 是 "ROCK5T local" 的全部包，加上 Original Name 是
     pl330dma.inf 且签名者是本项目测试证书的那些包（社区版的签名者不同，留着，设备退回社区版；驱动库里没有
     别的签名者的 pl330dma 时留下版本最高的一个补丁版，免得三个 DMA 控制器没有驱动）。删除次序：
     虚拟显示器的扩展包、虚拟显示器驱动包、输入音频、采集、GPU、usbc、regpeek、补丁版 pl330dma、其余。
     每个包 pnputil /delete-driver <oemN.inf> /uninstall /force；3010 计入重启，其它非 0 记 WARN 并继续下一个包。
     包没删掉时脚本以退出码 1 结束，日志写出每个失败的包与退出码。
  2b. 注册（-SsdtOnly 与 -Rollback 时跳过）：MFT 的键、OpenGL 的子键、虚拟显示器的配置键。
     MFT 的键在删包之前从驱动库里的 GPU INF 读出，并上脚本内的表（带 MFT 的包的 INF 不含删除节；读不到 INF 时
     只用脚本内的表，日志写明原因），删包之后逐键删，
     三处：适配器软件键下、HKLM\SOFTWARE\Classes 下（64 位与 32 位视图由键名里的 WOW6432Node 区分）。叶键在前，
     键不在就跳过；子键还在时不递归，写 LEFT 与子键名。另删测试 MFT（hmftprobe register 写的）的八个键，两个视图。
     OpenGL：两个视图的 OpenGLDrivers 下，DLL 值的文件名匹配 ^libgallium_wgl(_x86)?\.dll$ 且路径属于本项目的子键。
     虚拟显示器：HKLM\SOFTWARE\RK3588\VirtualMonitor 整个键，删后 SOFTWARE\RK3588 为空时一并删。
  3. 服务：删包之后逐个查下面的名字，服务键还在、且没有在场设备的 DEVPKEY_Device_Service 是它时 sc.exe delete；
     还有在场设备用它时留着并写出设备实例。软件键与服务键在删包后可能由系统删除、也可能留着，两种都按"在不在"处理。
  4. 旧位置的文件：C:\Windows\System32\drivers\rk3588gpu\（旧固件目录）、C:\Windows\System32\drivers\UMDF\rk3588idd.dll、
     C:\Windows\System32\drivers\rk3588*.sys：没有服务的 ImagePath 指向它们时删除（目录整个删）。有时留着并写出服务名。
     rk3588nvme.sys 由 rk3588nvme 服务用着，留着。
  5. 证书兜底：安装脚本在 finally 里删掉测试证书；安装中途蓝屏或断电时证书会留下。按指纹核对
     Cert:\LocalMachine\Root 与 Cert:\LocalMachine\TrustedPublisher，有就删（通常是 0 张）。不按主题删，不动其他证书。
  6. SSDT（-DriverOnly 时跳过；-Rollback 时也跳过——回退只换驱动）：System32\ACPITABL.DAT 的 OEM ID/Table ID 是
     "RKCP  "/"RKGPU   "（我们的表）时，挪到 C:\rock5t\gpu\backup\ACPITABL.DAT.removed-<时间>（挪而不删）。不是我们的表就拒绝
     （-Force 才挪）。表要**重启后**才真正卸下：C:\rock5t\tools\rock5t-boot.ps1 -Target windows。
  7. 残留报告：逐类再查。清单内没删掉的写 LEFT <对象> (<原因>)；清单外、名字带 rk3588、panfrost、Rusticl 或
     libgallium 的全局值与键写 FOREIGN <对象> (not created by this project: kept)；设计里列出的不删项写 KEPT。
     -DryRun 也打印这一段（在计划之前，没有执行删除，所以没有 LEFT）。
  -Rollback（首选的"回退到 KMDF 版"）：临时信任测试证书 → pnputil /add-driver <留档包>\rk3588gpu.inf /install
    → UpdateDriverForPlugAndPlayDevicesW 强制把设备绑回 KMDF 包 → 删证书 → pnputil /restart-device、等 OK；
    设备确认跑在 KMDF 包上之后，只删wddm/mcdm 包（设备类 Display / ComputeAccelerator 的 rk3588gpu*.inf），KMDF 包留着。
    回退没成功就什么包都不删（报错退出），留给人工（安全模式里 pnputil /delete-driver …、或 Armbian 下 recover.sh）。
    -Rollback 不动设备、服务、旧文件与证书；Vulkan 与 OpenCL 的撤销照常。
  -DryRun：走与真实运行相同的清单函数，先打印残留报告、再打印计划（每个要删的对象一行，留着的一行带原因），
    不删任何东西、不要求重启，末行 DRYRUN: <n> object(s) would be removed。真实运行按上面的次序执行，
    以残留报告收尾。

  SYSTEM 蜂巢备份和日志都保留。输出写到 C:\rock5t\gpu\logs\uninstall-<时间>.log。退出码 0 = 成功。
  Windows 开不了机时用 Armbian 的 recover.sh（remove-ssdt / disable-driver），不用本脚本。

.PARAMETER DriverOnly
  只做驱动包、设备、服务与旧文件：不动 ACPI 表。
.PARAMETER SsdtOnly
  只挪走 ACPITABL.DAT（换 SSDT 版本时：本脚本 -SsdtOnly，再 install-gpu.ps1，重启一次）。
.PARAMETER Rollback
  先把设备切回 KMDF 留档包，再只删 wddm/mcdm 包；不动设备、服务、旧文件与 SSDT。
.PARAMETER RollbackPackage
  KMDF 留档包目录（平铺 rk3588gpu.sys/.inf/.cat，有 SHA256SUMS 就核对）；缺省值见 param 段。
.PARAMETER Force
  System32\ACPITABL.DAT 不是我们的表也挪走（只挪不删）。
.PARAMETER DryRun
  先打印残留报告、再打印计划：不删任何东西、不要求重启。
.PARAMETER GpuRoot
  板上工作目录，缺省 C:\rock5t\gpu。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [switch]$DriverOnly,
  [switch]$SsdtOnly,
  [switch]$Rollback,
  [string]$RollbackPackage = 'C:\rock5t\drivers\rk3588gpu\0.0.1008.1840',
  [switch]$Force,
  [switch]$DryRun,
  [string]$GpuRoot = 'C:\rock5t\gpu'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'
$InstanceId = 'ACPI\RKCP3005\0'
$HardwareId = 'ACPI\RKCP3005'
# 本项目的两张测试证书：日常开发包一张、发布包一张。签名者名是证书主题的 CN（pnputil 的 Signer Name 就是它）。
# 自行打包的计算机使用自己的证书，运行时另加上包内与 <GpuRoot> 下的证书文件。
$OurCerts = @(
  [pscustomobject]@{ Signer = 'ROCK5T local driver test'; Thumbprint = 'F5E82C7B4C29ECB77BAC1DE6DDBE4A6FBB3DDC7C' }
  [pscustomobject]@{ Signer = 'rk3588gpu-win release test'; Thumbprint = '5A3832B8CA1D8585AB52742B1AD5B3102E5ECC26' }
)
# 服务的清单：设计总述第 5 条的名字（rk3588gpuc 是只计算变体的服务），加上开发板读数的判读里本项目留下的
# rk3588disp（旧显示骨架包的服务）与 rk3588tsadc（温度传感器的服务）。rk3588nvme 是社区 NVMe 驱动包的服务，
# Pl330DMA 归社区 pl330dma 包（包留着），两者都不在本项目的清单里。
$OurServiceNames = @('rk3588gpu', 'rk3588gpuc', 'rk3588hdmirx', 'rk3588hdmirxaud', 'rk3588usbc', 'rk3588regpeek', 'rk3588disp', 'rk3588tsadc')
# 注册的清单（"设计判断"第 1 条的表）：位置固定，判据由下面的纯函数给。
# 适配器软件键：显示类的类键加设备自己的子键号；子键号在运行时由 DEVPKEY_Device_Driver 读出。
$DisplayClassKey = 'SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}'
$KhronosVulkanKeys = @('SOFTWARE\Khronos\Vulkan\Drivers', 'SOFTWARE\WOW6432Node\Khronos\Vulkan\Drivers')
$KhronosOpenClKeys = @('SOFTWARE\Khronos\OpenCL\Vendors', 'SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors')
$OpenGlDriverKeys = @('SOFTWARE\Microsoft\Windows NT\CurrentVersion\OpenGLDrivers', 'SOFTWARE\WOW6432Node\Microsoft\Windows NT\CurrentVersion\OpenGLDrivers')
$VmonKey = 'SOFTWARE\RK3588\VirtualMonitor'
$VulkanIcdPattern = '^panfrost_icd.*\.json$'
$OpenClDllPattern = '^RusticlOpenCL(_x86)?\.dll$'
$OpenGlDllPattern = '^libgallium_wgl(_x86)?\.dll$'
if ($DriverOnly -and $SsdtOnly) { throw '-DriverOnly and -SsdtOnly exclude each other' }
if ($Rollback -and $SsdtOnly) { throw '-Rollback and -SsdtOnly exclude each other' }
# 先查管理员，再建目录（非管理员运行时不留任何东西）
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { throw 'run as administrator' }
foreach ($d in 'logs', 'backup') { New-Item -ItemType Directory -Force (Join-Path $GpuRoot $d) | Out-Null }
$logPath = Join-Path $GpuRoot "logs\uninstall-$ts.log"
function Say([string]$s = '') { [Console]::Out.WriteLine($s); [Console]::Out.Flush(); [IO.File]::AppendAllText($logPath, $s + "`n", $Utf8) }
function Invoke-Native([string]$exe, [string[]]$a) {
  Say ("> $exe " + ($a -join ' '))
  $o = & $exe @a 2>&1
  $code = $LASTEXITCODE
  foreach ($l in $o) { Say ("  " + "$l".TrimEnd()) }
  Say "  (exit $code)"
  return $code
}
function Get-GpuDevice { Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object InstanceId -eq $InstanceId }
# 属性不存在时（如设备的驱动刚被删、回到无驱动态）Get-PnpDeviceProperty 返回 Type=Empty 的对象，
# 它没有 Data 成员——StrictMode 3 下直接 .Data 抛"找不到属性 Data"（开发板实测：uninstall -Variant disp）
function Get-DevProp([string]$key) { $p = Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName $key -ErrorAction SilentlyContinue; if ($p -and $p.PSObject.Properties['Data']) { $p.Data } else { $null } }
# 任意设备的属性（StrictMode 3 下同样要判 Data 成员）
function Get-DeviceProperty([string]$id, [string]$key) { $p = Get-PnpDeviceProperty -InstanceId $id -KeyName $key -ErrorAction SilentlyContinue; if ($p -and $p.PSObject.Properties['Data']) { $p.Data } else { $null } }
# 驱动库里的 rk3588gpu 包（两个 INF 名都算；变体靠 ClassName 区分：System = KMDF，Display = WDDM，ComputeAccelerator = MCDM）
function Get-GpuPackages { @(Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -like '*\rk3588gpu*.inf' }) }
function Test-KmdfInf([string]$inf) { (Test-Path -LiteralPath $inf) -and [bool](Select-String -LiteralPath $inf -Pattern '^\s*\[[^\]]*\.Wdf\]' -Quiet) }

# ---- 卸载清单的纯函数（不读注册表、不调用工具，单测直接喂文本与对象） ----

# pnputil /enum-drivers 的原文 -> 包对象，字段取输出的六个英文行（Published、Original、Provider、Class、
# Version、Signer）。一条记录从 "Published Name:" 开始到空行结束；"Microsoft PnP Utility" 一类的抬头跳过。
# 仅识别英文字段名：上面把控制台输出编码设成 UTF-8 之后，pnputil 在中文系统上也按英文输出（开发板实测）；
# 其他语言的系统未核实。"Signer Name: (none)" 按空签名者处理。
function ConvertFrom-PnputilEnumDrivers([string[]]$Lines) {
  $out = [Collections.Generic.List[object]]::new()
  $cur = $null
  foreach ($line in @($Lines)) {
    if ($null -eq $line) { continue }
    $t = "$line".Trim()
    if ($t -match '^Published Name:\s*(.*)$') {
      if ($null -ne $cur) { $out.Add([pscustomobject]$cur) }
      $cur = [ordered]@{ Published = $Matches[1].Trim(); Original = ''; Provider = ''; Class = ''; Version = ''; Signer = '' }
      continue
    }
    if ($null -eq $cur) { continue }
    if ($t -eq '') { $out.Add([pscustomobject]$cur); $cur = $null; continue }
    if ($t -match '^Original Name:\s*(.*)$') { $cur.Original = $Matches[1].Trim() }
    elseif ($t -match '^Provider Name:\s*(.*)$') { $cur.Provider = $Matches[1].Trim() }
    elseif ($t -match '^Class Name:\s*(.*)$') { $cur.Class = $Matches[1].Trim() }
    elseif ($t -match '^Driver Version:\s*(.*)$') { $cur.Version = $Matches[1].Trim() }
    elseif ($t -match '^Signer Name:\s*(.*)$') { $cur.Signer = $Matches[1].Trim() }
  }
  if ($null -ne $cur) { $out.Add([pscustomobject]$cur) }
  return $out.ToArray()
}
# 清单里的一项：六个字段加原因与删除次序（只用于删除表）。
function New-PackagePlanEntry($Driver, [string]$Reason, [int]$Rank = -1, [int]$Order = 0) {
  return [pscustomobject]@{
    Rank = $Rank; Order = $Order; Reason = $Reason
    Published = "$($Driver.Published)"; Original = "$($Driver.Original)"; Provider = "$($Driver.Provider)"
    Class = "$($Driver.Class)"; Version = "$($Driver.Version)"; Signer = "$($Driver.Signer)"
  }
}
# 要删的包与留着的包。归属按 Provider Name：本项目的 INF 都写 Provider = "ROCK5T local"，
# 以后新加的驱动包自动覆盖；pl330dma 的 Provider 是 CoolStar，按签名者区分：签名者等于本项目测试证书的删（补丁版），
# 其余留（社区版，设备退回它）。签名者为空的 pl330dma 也留，原因写 signer unknown。
# 留着表里没有任何 pl330dma（驱动库里只有补丁版）时，补丁版全删会让三个 DMA 控制器（ACPI\ARMH0330\*）没有驱动：
# 依赖 \_SB.DMA2 的输入音频节点与 I2S 节点随之不枚举，耳机的社区音频驱动也取不到 DMA（开发板实测）。
# 这时把版本号最高的一个补丁版移到留着表（同版本取先读到的），原因写明；其余补丁版照删。
# 删除次序（Rank）：0 虚拟显示器扩展包、1 虚拟显示器驱动包、2 输入音频、3 采集、4 GPU、5 usbc、6 regpeek、
# 7 补丁版 pl330dma、8 其余 ROCK5T local 的包；同一 Rank 按读入次序。
function Get-UninstallPackagePlan($Drivers, [string[]]$OurSigners) {
  $rank = @{
    'rk3588idd-ext.inf'  = 0
    'rk3588idd.inf'      = 1
    'rk3588hdmirxaud.inf' = 2
    'rk3588hdmirx.inf'   = 3
    'rk3588usbc.inf'     = 5
    'rk3588regpeek.inf'  = 6
    'pl330dma.inf'       = 7
  }
  $remove = [Collections.Generic.List[object]]::new()
  $keep = [Collections.Generic.List[object]]::new()
  $order = 0
  foreach ($d in @($Drivers)) {
    if (-not $d) { continue }
    $order++
    $name = @("$($d.Original)" -split '\\')[-1]
    $signer = "$($d.Signer)".Trim()
    if ($signer -eq '(none)') { $signer = '' }
    if ("$($d.Provider)".Trim() -ieq 'ROCK5T local') {
      $r = 8
      if ($rank.ContainsKey($name.ToLower())) { $r = [int]$rank[$name.ToLower()] }
      elseif ($name -imatch '^rk3588gpu.*\.inf$' -and @('Display', 'ComputeAccelerator', 'System') -icontains "$($d.Class)") { $r = 4 }
      $remove.Add((New-PackagePlanEntry $d "project package (provider 'ROCK5T local')" $r $order))
      continue
    }
    if ($name -ieq 'pl330dma.inf') {
      if (-not $signer) { $keep.Add((New-PackagePlanEntry $d 'signer unknown')); continue }
      if ($signer -iin $OurSigners) { $remove.Add((New-PackagePlanEntry $d "patched pl330dma (signer '$signer')" 7 $order)) }
      else { $keep.Add((New-PackagePlanEntry $d "third-party package (signer $signer)")) }
      continue
    }
    $keep.Add((New-PackagePlanEntry $d "not this project (provider '$($d.Provider)')"))
  }
  $isPl330 = { param($e) (@("$($e.Original)" -split '\\')[-1]) -ieq 'pl330dma.inf' }
  $patched = @($remove | Where-Object { & $isPl330 $_ })
  $last = $null
  if ($patched.Count -and -not @($keep | Where-Object { & $isPl330 $_ }).Count) {
    $lastVer = $null
    foreach ($p in $patched) {
      $v = $null
      if (-not [version]::TryParse((@("$($p.Version)".Trim() -split '\s+')[-1]), [ref]$v)) { $v = [version]'0.0' }
      if ($null -eq $last -or $v -gt $lastVer) { $last = $p; $lastVer = $v }
    }
    $keep.Add((New-PackagePlanEntry $last "last pl330dma in the driver store (no community package to fall back to): kept so the DMA controllers keep a driver"))
  }
  $sorted = @($remove.ToArray() | Where-Object { -not [object]::ReferenceEquals($_, $last) } | Sort-Object Rank, Order)
  return [pscustomobject]@{ Remove = $sorted; Keep = $keep.ToArray() }
}
# 证书的计划。驱动库中保留的包（$KeptPackages，驱动包计划的 Keep）仍使用同一签名者时，保留证书：该证书可能是为这些包信任的。
function Get-UninstallCertPlan($Found, $KeptPackages) {
  foreach ($c in @($Found)) {
    if (-not $c) { continue }
    $cn = if ("$($c.Subject)" -match 'CN=([^,]+)') { $Matches[1].Trim() } else { '' }
    $users = @($KeptPackages | Where-Object { $_ -and $cn -and "$($_.Signer)".Trim() -ieq $cn } | ForEach-Object { "$($_.Published) $($_.Original)" })
    [pscustomobject]@{
      Store = $c.Store; Thumbprint = $c.Thumbprint; Subject = $c.Subject
      Action = $(if ($users.Count) { 'keep' } else { 'remove' })
      Reason = $(if ($users.Count) { "signs $($users.Count) driver package(s) that stay: $($users -join ', ')" } else { '' })
    }
  }
}
# 虚拟显示器的设备节点：旧根设备（ROOT\DEVGEN\RK3588IDD、SWD\DEVGEN\RK3588IDD）与扩展 INF 建出的组件设备
# （SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&<实例>，开发板实测的形状；SWC\RKCP3005_RK3588IDD 是它的硬件 ID，
# 不是实例路径前缀），在场与不在场都算。
function Test-IddDeviceNode([AllowNull()][string]$InstanceId) {
  if (-not $InstanceId) { return $false }
  return [bool]($InstanceId -match '^(ROOT|SWD)\\.*RK3588IDD')
}
# 服务的判定：服务键在、且没有在场设备用它 -> 删；还有在场设备用它 -> 留并写出设备实例；键不在 -> 不提。
# $KeyExists：名字 -> 键在不在；$DeviceUses：每项 Service / InstanceId / Present。
function Get-UninstallServicePlan([string[]]$Names, $KeyExists, $DeviceUses) {
  $out = [Collections.Generic.List[object]]::new()
  foreach ($n in @($Names)) {
    $exists = $false
    if ($KeyExists -and $KeyExists.ContainsKey($n)) { $exists = [bool]$KeyExists[$n] }
    if (-not $exists) { $out.Add([pscustomobject]@{ Name = $n; Action = 'absent'; Reason = 'service key not present'; Devices = @() }); continue }
    $users = @(@($DeviceUses) | Where-Object { $_ -and $_.Present -and "$($_.Service)" -ieq $n } | ForEach-Object { "$($_.InstanceId)" })
    if ($users.Count) { $out.Add([pscustomobject]@{ Name = $n; Action = 'keep'; Reason = 'used by a present device'; Devices = $users }) }
    else { $out.Add([pscustomobject]@{ Name = $n; Action = 'delete'; Reason = 'no present device uses it'; Devices = @() }) }
  }
  return $out.ToArray()
}
# 服务键的 ImagePath 换成绝对路径：\??\ 前缀去掉，\SystemRoot\ 与 System32\ 两种前缀换成 %windir%，
# 其余原样（已是绝对路径时由 GetFullPath 规范化）。取不到或没有这一项时返回 $null。
function ConvertTo-ServiceImagePath([AllowNull()][string]$ImagePath) {
  if (-not $ImagePath) { return $null }
  $p = "$ImagePath".Trim().Trim('"')
  if ($p -match '^\\\?\?\\') { $p = $p.Substring(4) }
  $p = [Environment]::ExpandEnvironmentVariables($p)
  if ($p -match '^(?i)\\?systemroot\\') { $p = Join-Path $env:windir ($p -replace '^(?i)\\?systemroot\\', '') }
  elseif ($p -match '^(?i)\\?system32\\') { $p = Join-Path $env:windir ('System32\' + ($p -replace '^(?i)\\?system32\\', '')) }
  try { return [IO.Path]::GetFullPath($p) } catch { return $p }
}
# 旧位置的文件：没有服务的 ImagePath 指向它时删；有的留下并写出服务与 ImagePath。
# 目录按"有没有 ImagePath 指向目录下的文件"判，判为删时整个目录删（目录里的文件都是旧包的）。
# $Items：Path、Kind（file / dir）、Detail（目录里的文件名，只用于报告）；$ServiceImages：Service 与 ImagePath。
function Get-UninstallFilePlan($Items, $ServiceImages) {
  $images = [Collections.Generic.List[object]]::new()
  foreach ($s in @($ServiceImages)) {
    if (-not $s) { continue }
    $full = ConvertTo-ServiceImagePath $s.ImagePath
    if ($full) { $images.Add([pscustomobject]@{ Service = "$($s.Service)"; ImagePath = "$($s.ImagePath)"; Full = $full }) }
  }
  $out = [Collections.Generic.List[object]]::new()
  foreach ($it in @($Items)) {
    if (-not $it) { continue }
    $path = "$($it.Path)"
    $full = ConvertTo-ServiceImagePath $path
    $users = @()
    if ("$($it.Kind)" -eq 'dir') {
      $pref = $full.TrimEnd('\') + '\'
      $users = @($images | Where-Object { $_.Full.StartsWith($pref, 'OrdinalIgnoreCase') })
    } else {
      $users = @($images | Where-Object { $_.Full -ieq $full })
    }
    if ($users.Count) {
      $names = @($users | ForEach-Object { "$($_.Service) (ImagePath $($_.ImagePath))" })
      $out.Add([pscustomobject]@{ Path = $path; Kind = "$($it.Kind)"; Action = 'keep'; Reason = 'used by service ' + ($names -join ', '); Detail = @($it.Detail) })
    } else {
      $out.Add([pscustomobject]@{ Path = $path; Kind = "$($it.Kind)"; Action = 'delete'; Reason = 'no service ImagePath points to it'; Detail = @($it.Detail) })
    }
  }
  return $out.ToArray()
}
# ---- 注册的清理：MFT 的删除节、全局键映射、ICD 的判定、残留报告的行（纯函数，单测直接喂文本与路径） ----

# INF 文本 -> 删除节里的 HKR 键（第二列，去掉首尾空白），按出现次序，重复的只出一次。
# 取节名以 _DelReg 结尾的节，不论有没有被引用（-WithHmft 的包里 [Gpu_Device.NT] 没有 DelReg 行，节仍在文件里）。
# 以 _Service_DelReg 结尾的节不算：那种节里的 HKR 是服务键，由服务一步处理；把它当成适配器软件键或
# HKLM\SOFTWARE\Classes 下的键会落到本项目没有写过的位置（[Gpu_Service_DelReg] 的 Parameters\FirmwarePath 即此）。
# 行内分号之后是注释；不以 HKR 开头的行（AddReg 风格的改写、空行）跳过。
function Get-InfDelRegKeys([string[]]$InfLines) {
  $out = [Collections.Generic.List[string]]::new()
  $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
  $inSection = $false
  foreach ($line in @($InfLines)) {
    if ($null -eq $line) { continue }
    $t = "$line".Trim()
    if ($t -match '^\[([^\]]+)\]$') {
      $sec = $Matches[1].Trim()
      $inSection = ($sec -match '_DelReg$') -and ($sec -notmatch '_Service_DelReg$')
      continue
    }
    if (-not $inSection) { continue }
    if ($t -eq '' -or $t.StartsWith(';')) { continue }
    $body = ($t -split ';', 2)[0].Trim()
    if (-not $body) { continue }
    $parts = @($body -split ',')
    if ($parts.Count -lt 2) { continue }
    if ($parts[0].Trim() -ine 'HKR') { continue }
    $key = $parts[1].Trim()
    if (-not $key) { continue }
    if ($seen.Add($key)) { $out.Add($key) }
  }
  return $out.ToArray()
}
# 删除节的 HKR 键 -> 全局键（HKLM 下）：去掉开头的 Classes\，前面加 SOFTWARE\Classes\。
# INF 的 HKR 在设备安装段里是适配器软件键，而 COM 类与 MFT 的全局位置在 HKLM\SOFTWARE\Classes 下
# （MediaFoundation 那一支不带 Classes\ 前缀）。六个键的期望由单测核对。
function ConvertTo-GlobalClassesKey([string]$Key) {
  $k = "$Key".Trim()
  if ($k -imatch '^Classes\\') { $k = $k.Substring(8) }
  return "SOFTWARE\Classes\$k"
}
# 一个删除节的键 -> 要删的键（每项 Kind 与 HKLM 下的子键）。software 由调用方补上适配器软件键的前缀。
# 键名里明写 WOW6432Node 的属于 32 位视图，不另造 64 位的键；其余属于 64 位视图（32 位一套由 INF 自己的
# WOW6432Node 行给出）。叶键在前由本脚本的表给出：INF 的删除节只列父键（SetupAPI 一行删掉整棵子树），这里
# 逐键、非递归，所以表里每个 COM 类键的 InprocServer32 单列一行、排在父键之前。
function Get-DelRegTargets([string]$Key) {
  $k = "$Key".Trim().TrimEnd('\')
  $out = [Collections.Generic.List[object]]::new()
  if (-not $k) { return $out.ToArray() }
  $out.Add([pscustomobject]@{ Kind = 'software'; Sub = $k })
  if ($k -imatch '(^|\\)WOW6432Node($|\\)') { $out.Add([pscustomobject]@{ Kind = 'classes32'; Sub = (ConvertTo-GlobalClassesKey $k) }) }
  else { $out.Add([pscustomobject]@{ Kind = 'classes64'; Sub = (ConvertTo-GlobalClassesKey $k) }) }
  return $out.ToArray()
}
# 测试 MFT 的键：mesa\tests\hmftprobe 的 hmftprobe register 写 HKCR（64 位与 WOW6432Node 各一套），与驱动包无关。
# 类别 f79eac7d-e545-4387-bdee-d647d7bde42a 是 MFT_CATEGORY_VIDEO_ENCODER。叶键在前。
function Get-TestMftKeys {
  $clsid = '{6F4FCA6B-708A-4957-B07B-B3C4C3ED3070}'
  $lower = '6f4fca6b-708a-4957-b07b-b3c4c3ed3070'
  $category = 'MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a'
  return @(
    "CLSID\$clsid\InprocServer32",
    "CLSID\$clsid",
    "MediaFoundation\Transforms\$lower",
    "$category\$lower",
    "WOW6432Node\CLSID\$clsid\InprocServer32",
    "WOW6432Node\CLSID\$clsid",
    "WOW6432Node\MediaFoundation\Transforms\$lower",
    "WOW6432Node\$category\$lower"
  )
}
# 脚本内的表：编码 MFT 的删除节（driver\rk3588gpu.inf 的 [Hmft_Device_DelReg]）与 MJPEG 解码 MFT 的键；MJPEG 的键
# 只在卸载脚本的内置表里，基础 INF 没有 [Mjpgdec_Device_DelReg] 该节。驱动库里的 INF 读出的键总要并上这张表：
# tools\build.ps1 给带 MFT 的包改写 INF 时把不再引用的删除节整节删去（留着时 infverif 报未引用的节），装着这种包的
# 板上，INF 里读不到 MFT 的键，而 MFT 的注册恰恰在。
# 与 INF 的差别只有一处：INF 一行删父键即由 SetupAPI 删掉整棵子树（见 driver\rk3588gpu.inf 该节注释与板上读数），
# 而 Remove-LocalMachineKey 逐键、非递归（见到子键就写 LEFT），所以每个 COM 类键在父键之前多列它的 InprocServer32，
# 两个视图各一份。单测把 INF 的 COM 类键展开成"子键在前、父键在后"之后与这张表逐个相同，改了那份 INF 的删除节时
# 这里要跟着改。
function Get-MinimalDelRegKeys {
  return @(
    'MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\8994db7c-288a-4c62-a136-a3c3c2a208a8',
    'MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5',
    'MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8',
    'MediaFoundation\Transforms\e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5',
    'Classes\CLSID\{8994DB7C-288A-4C62-A136-A3C3C2A208A8}\InprocServer32',
    'Classes\CLSID\{8994DB7C-288A-4C62-A136-A3C3C2A208A8}',
    'Classes\CLSID\{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}\InprocServer32',
    'Classes\CLSID\{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}',
    'Classes\WOW6432Node\CLSID\{8994DB7C-288A-4C62-A136-A3C3C2A208A8}\InprocServer32',
    'Classes\WOW6432Node\CLSID\{8994DB7C-288A-4C62-A136-A3C3C2A208A8}',
    'Classes\WOW6432Node\CLSID\{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}\InprocServer32',
    'Classes\WOW6432Node\CLSID\{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}',
    'MediaFoundation\Transforms\Categories\d6c02d4b-6833-45b4-971a-05a4b04bab91\830a10cd-3452-5e08-8d94-ece6b4b9323c',
    'MediaFoundation\Transforms\830a10cd-3452-5e08-8d94-ece6b4b9323c',
    'Classes\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}\InprocServer32',
    'Classes\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}',
    'Classes\WOW6432Node\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}\InprocServer32',
    'Classes\WOW6432Node\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}'
  )
}
# 本项目的 ICD 值：值名是文件的全路径。文件名匹配 $NamePattern，且路径在 <GpuRoot> 下、C:\rock5t\ 下，
# 或在驱动库的 rk3588 包目录（...\DriverStore\FileRepository\rk3588...）下。其余一律不动（别的厂商的 ICD）。
function Test-OurIcdPath([AllowNull()][string]$ValueName, [string]$NamePattern, [string]$GpuRoot) {
  if (-not $ValueName) { return $false }
  $name = "$ValueName".Trim().TrimEnd('\')
  $leaf = @($name -split '\\')[-1]
  if ($leaf -notmatch $NamePattern) { return $false }
  $roots = @()
  if ($GpuRoot) { $roots += $GpuRoot.TrimEnd('\') }
  $roots += 'C:\rock5t'
  foreach ($r in $roots) { if ($name.StartsWith($r + '\', 'OrdinalIgnoreCase')) { return $true } }
  return [bool]($name -match '^(?i)[A-Z]:\\Windows\\System32\\DriverStore\\FileRepository\\rk3588')
}
# 一批值名里属于本项目的（按 Test-OurIcdPath），保留原次序。
function Get-OurIcdValues([AllowNull()][string[]]$ValueNames, [string]$NamePattern, [string]$GpuRoot) {
  $out = [Collections.Generic.List[string]]::new()
  foreach ($n in @(if ($null -ne $ValueNames) { $ValueNames })) {
    if (Test-OurIcdPath $n $NamePattern $GpuRoot) { $out.Add("$n") }
  }
  return $out.ToArray()
}
# 名字里带本项目关键字：只用于残留报告（清单外的条目只报告不动）。
function Test-ProjectName([AllowNull()][string]$Name) {
  if (-not $Name) { return $false }
  return [bool]("$Name" -imatch 'rk3588|panfrost|Rusticl|libgallium')
}
# 残留报告的行（纯函数）：LEFT 是清单内没删掉的对象与原因；FOREIGN 是清单外、名字像本项目的对象；
# KEPT 是设计里列出的不删项。-DryRun 没有执行删除，所以不写 LEFT（没有删除失败可言）。
function Format-ResidualReport {
  param([AllowNull()][object[]]$Left = @(), [AllowNull()][object[]]$Foreign = @(), [AllowNull()][string[]]$Kept = @(), [switch]$DryRun)
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add('=== residual report')
  if ($DryRun) { $lines.Add('  LEFT lines need a real run: a dry run deletes nothing') }
  else { foreach ($l in @(if ($null -ne $Left) { $Left })) { $lines.Add("LEFT $($l.Object) ($($l.Reason))") } }
  foreach ($f in @(if ($null -ne $Foreign) { $Foreign })) { $lines.Add("FOREIGN $($f.Object) (not created by this project: kept)") }
  foreach ($k in @(if ($null -ne $Kept) { $Kept })) { $lines.Add("KEPT $k") }
  return $lines.ToArray()
}

# 每类一行汇总的计数：删掉的个数、留着的原因与个数、告警的原因与个数。
function New-UninstallTally { return [pscustomobject]@{ Removed = 0; Kept = [ordered]@{}; Warns = [ordered]@{} } }
function Add-TallyKept($Tally, [string]$Reason) {
  if ($Tally.Kept.Contains($Reason)) { $Tally.Kept[$Reason] = [int]$Tally.Kept[$Reason] + 1 } else { $Tally.Kept[$Reason] = 1 }
}
function Add-TallyWarn($Tally, [string]$Object, [string]$Reason) {
  if ($Tally.Warns.Contains($Reason)) { $Tally.Warns[$Reason][1] = [int]$Tally.Warns[$Reason][1] + 1 }
  else { $Tally.Warns[$Reason] = @($Object, 1); Say "  WARNING: ${Object}: $Reason" }
}
function Write-ClassSummary([string]$Name, $Tally) {
  $keptN = 0; $keptParts = @()
  foreach ($k in $Tally.Kept.Keys) { $keptN += [int]$Tally.Kept[$k]; $keptParts += "$([int]$Tally.Kept[$k]) $k" }
  $warnN = 0
  foreach ($k in $Tally.Warns.Keys) { $warnN += [int]$Tally.Warns[$k][1] }
  $verb = if ($DryRun) { 'would be removed' } else { 'removed' }
  Say ("{0} : {1} {2}, {3} kept{4}, {5} WARN" -f $Name, $Tally.Removed, $verb, $keptN, $(if ($keptParts.Count) { ' (' + ($keptParts -join '; ') + ')' } else { '' }), $warnN)
}
# 计划行（实际运行在删除之前打印；-DryRun 在残留报告之后打印，末行才是 DRYRUN 的总数）：每个要删的对象一行，留着的对象一行带原因。
# 只做排版，不读状态；输入就是上面几个纯函数的结果。
function Format-UninstallPlan {
  param(
    $PackagePlan, $DevicePlan, $ServicePlan, $FilePlan, $CertPlan, $SsdtPlan,
    [AllowEmptyString()][string]$VulkanPlan = '',
    [AllowEmptyString()][string]$OpenClPlan = '',
    $RegistryPlan,
    [switch]$DryRun
  )
  $lines = [Collections.Generic.List[string]]::new()
  $n = 0
  if ($VulkanPlan) {
    $lines.Add('=== vulkan ICD (PanVK)')
    $lines.Add("plan: $VulkanPlan")
    $n++
  }
  if ($OpenClPlan) {
    $lines.Add('=== opencl khronos (compute-only variant)')
    $lines.Add("plan: $OpenClPlan")
    $n++
  }
  if ($null -ne $PackagePlan) {
    $lines.Add('=== driver packages')
    foreach ($e in @($PackagePlan.Keep)) { $lines.Add("keep: $($e.Published) $($e.Original) $($e.Version) ($($e.Reason))") }
    foreach ($e in @($PackagePlan.Remove)) {
      $lines.Add("plan: pnputil /delete-driver $($e.Published) /uninstall /force   ($($e.Original) $($e.Version); $($e.Reason))")
      $n++
    }
  }
  if ($null -ne $DevicePlan) {
    $lines.Add('=== device nodes')
    $nodes = @($DevicePlan)
    if (-not $nodes.Count) { $lines.Add('  none') }
    foreach ($d in $nodes) {
      $lines.Add("plan: pnputil /remove-device $($d.InstanceId)   (status $($d.Status), class $($d.Class), present $($d.Present))")
      $n++
    }
  }
  if ($null -ne $ServicePlan) {
    $lines.Add('=== services')
    $any = $false
    foreach ($s in @($ServicePlan)) {
      if ($s.Action -eq 'absent') { continue }
      $any = $true
      if ($s.Action -eq 'keep') { $lines.Add("keep: $($s.Name) ($($s.Reason): $($s.Devices -join ', '))") }
      else { $lines.Add("plan: sc.exe delete $($s.Name)   ($($s.Reason))"); $n++ }
    }
    if (-not $any) { $lines.Add('  none') }
  }
  if ($null -ne $FilePlan) {
    $lines.Add('=== old files')
    $any = $false
    foreach ($f in @($FilePlan)) {
      $any = $true
      if ($f.Action -eq 'keep') { $lines.Add("keep: $($f.Path) ($($f.Reason))") }
      else {
        $extra = if ($f.Kind -eq 'dir' -and @($f.Detail).Count) { "; recursive: $(@($f.Detail) -join ', ')" } else { '' }
        $lines.Add("plan: remove $($f.Path)$extra ($($f.Reason))")
        $n++
      }
    }
    if (-not $any) { $lines.Add('  none') }
  }
  if ($null -ne $CertPlan) {
    $lines.Add('=== test certificate')
    $any = $false
    foreach ($c in @($CertPlan)) {
      $any = $true
      if ($c.Action -eq 'keep') { $lines.Add("keep: certificate $($c.Thumbprint) in Cert:\LocalMachine\$($c.Store) ($($c.Subject); $($c.Reason))"); continue }
      $lines.Add("plan: remove certificate $($c.Thumbprint) from Cert:\LocalMachine\$($c.Store) ($($c.Subject))")
      $n++
    }
    if (-not $any) { $lines.Add('  none in Root or TrustedPublisher') }
  }
  if ($null -ne $RegistryPlan) {
    $lines.Add('=== registry (MFT, OpenGL, virtual monitor)')
    $any = $false
    foreach ($r in @($RegistryPlan)) {
      $any = $true
      $lines.Add("plan: remove HKLM\$($r.Sub)   ($($r.Source))")
      $n++
    }
    if (-not $any) { $lines.Add('  none') }
  }
  if ($null -ne $SsdtPlan) {
    $lines.Add('=== SSDT (System32\ACPITABL.DAT)')
    if ($SsdtPlan.Action -eq 'move') { $lines.Add("plan: move $($SsdtPlan.Path) to $($SsdtPlan.Destination)   ($($SsdtPlan.Reason))"); $n++ }
    else { $lines.Add("  $($SsdtPlan.Reason)") }
  }
  if ($DryRun) { $lines.Add("DRYRUN: $n object(s) would be removed") }
  return $lines.ToArray()
}

# 只计算变体的 OpenCL 注册。四件与两把 Khronos 全局键都由纯函数算出（不读注册表，单测直接喂它）。
# 值名是 DLL 的绝对路径；两把键对应 64 位与 32 位加载器——加载器用 RegOpenKeyExA 打开全局键、不带 KEY_WOW64_32KEY，
# 32 位进程被 WOW64 重定向到 WOW6432Node [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows.c:194；docs/compute/opencl-reg/icd/design.md]。
function Get-OpenClKhronosPlan([string]$Dir) {
  return [pscustomobject]@{
    Dir   = $Dir
    Files = @('RusticlOpenCL.dll', 'RusticlOpenCL_arm64.dll', 'RusticlOpenCL_x64.dll', 'RusticlOpenCL_x86.dll')
    Keys  = @(
      [pscustomobject]@{ Sub = 'SOFTWARE\Khronos\OpenCL\Vendors'; File = 'RusticlOpenCL.dll'; Value = (Join-Path $Dir 'RusticlOpenCL.dll') }
      [pscustomobject]@{ Sub = 'SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors'; File = 'RusticlOpenCL_x86.dll'; Value = (Join-Path $Dir 'RusticlOpenCL_x86.dll') }
    )
  }
}
# 删掉本项目写的那个值之后，判这把 Khronos 键要不要一起删（纯函数，不读注册表，单测直接输入剩下的清单）。
# Removed = 自己的值确实删掉了；Values/Subkeys = 删完之后这把键里剩下的值名与子键名。
# 剩下空键（没别的值也没子键）就删键并写一行；还有别的厂商的值或子键就只删自己的、键留着并写出留着的原因；删值没成功就不动键。
# 与 install-gpu.ps1 的同名函数逐字相同（两个脚本分别拷到板上）。开发板实测：装只计算变体之前两把键都不在；切回普通变体、删完本项目的值后两把键各剩 0 个值。
function Get-KhronosKeyCleanup {
  param([bool]$Removed, [AllowNull()][string[]]$Values, [AllowNull()][string[]]$Subkeys)
  if (-not $Removed) { return [pscustomobject]@{ Delete = $false; Note = 'the value was not removed: the key is left untouched' } }
  # $null 按空清单算：@($null) 是一个元素的数组，会把空键误判成"还有别的值"。空串照算一项（键的默认值）
  $v = @(if ($null -ne $Values) { $Values })
  $s = @(if ($null -ne $Subkeys) { $Subkeys })
  if ($v.Count -eq 0 -and $s.Count -eq 0) { return [pscustomobject]@{ Delete = $true; Note = 'no other value or subkey left' } }
  $left = @()
  if ($v.Count) { $left += "value(s): $($v -join '; ')" }
  if ($s.Count) { $left += "subkey(s): $($s -join '; ')" }
  return [pscustomobject]@{ Delete = $false; Note = "kept for other entries ($($left -join ', '))" }
}
# 删掉 Vendors 键之后要逐级判空的上级键，由近及远：从 Vendors 的父键起，到 Khronos 一级为止（含）。
# 写值时 CreateSubKey 会把缺少的 Khronos、Khronos\OpenCL 一并建出，撤销时这两级为空就一起删。
# 不越过 Khronos 一级：SOFTWARE 与 WOW6432Node 是系统的键。键名里没有 Khronos 一级时返回空清单。
# 纯函数，不读注册表；与 install-gpu.ps1 的同名函数逐字相同。
function Get-KhronosParentKeys([string]$Sub) {
  $parts = @($Sub -split '\\')
  $top = -1
  for ($i = 0; $i -lt $parts.Count; $i++) { if ($parts[$i] -ieq 'Khronos') { $top = $i; break } }
  if ($top -lt 0) { return @() }
  $keys = @()
  for ($i = $parts.Count - 2; $i -ge $top; $i--) { $keys += ($parts[0..$i] -join '\') }
  return $keys
}
# 打开 HKLM 的一个子键，固定 64 位视图（WOW6432Node 在键名里明写，不靠 Registry32 视图的重定向）。
# $Mode：read 只读 / write 可删（不建空键）/ create 写值（建键）。键不在时 read 与 write 返回 $null
function Open-LocalMachineKey([string]$Sub, [string]$Mode) {
  $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry64)
  try {
    if ($Mode -eq 'create') { return $base.CreateSubKey($Sub, $true) }
    return $base.OpenSubKey($Sub, ($Mode -eq 'write'))
  } finally { $base.Dispose() }
}
# HKLM 下一个键在不在（只读）。
function Test-LocalMachineKey([string]$Sub) {
  $k = Open-LocalMachineKey $Sub 'read'
  if (-not $k) { return $false }
  $k.Dispose()
  return $true
}
# HKLM 下一个键的值（只读）。键或值不在时返回 $null。
function Get-LocalMachineValue([string]$Sub, [string]$Name) {
  $k = Open-LocalMachineKey $Sub 'read'
  if (-not $k) { return $null }
  try { return $k.GetValue($Name, $null) } finally { $k.Dispose() }
}
# HKLM 下一个键：$null 表示不在，$true 表示既没有值也没有子键，$false 表示还有内容。
function Test-LocalMachineKeyEmpty([string]$Sub) {
  $k = Open-LocalMachineKey $Sub 'read'
  if (-not $k) { return $null }
  try { return ((@($k.GetValueNames()).Count -eq 0) -and (@($k.GetSubKeyNames()).Count -eq 0)) } finally { $k.Dispose() }
}
# 删 HKLM 下的一个键（不递归）。返回 removed / absent，或子键还在时的原因：子键不是本项目的，不能连带删。
function Remove-LocalMachineKey([string]$Sub) {
  $k = Open-LocalMachineKey $Sub 'read'
  if (-not $k) { return 'absent' }
  try { $subs = @($k.GetSubKeyNames()) } finally { $k.Dispose() }
  if ($subs.Count) { return "has subkeys: $($subs -join ', ')" }
  $pk = Open-LocalMachineKey (Split-Path -Path $Sub -Parent) 'write'
  if (-not $pk) { return 'parent key not present' }
  try { $pk.DeleteSubKey((Split-Path -Path $Sub -Leaf), $false); return 'removed' } finally { $pk.Dispose() }
}
# 值删完之后键为空时连键一起删，再按 Get-KhronosParentKeys 的顺序向上删同样为空的上一级（到 Khronos 一级为止）；
# 判空用 Get-KhronosKeyCleanup，遇到不空的一级就停并写出留着的原因（剩下的值名与子键名，便于认出是哪家厂商）。
# 打开与删除抛出异常（ACL、拒绝访问）时记一条 WARN 与一项失败并返回，同一原因只写第一次；卸载继续走后面的步骤。
function Remove-KhronosKeyIfEmpty([string]$Sub) {
  try { $k = Open-LocalMachineKey $Sub 'read' }
  catch { Add-RegistryFailure "HKLM\$Sub" $_.Exception.Message $regTally; return }
  if (-not $k) { return }
  try { $names = @($k.GetValueNames()); $subs = @($k.GetSubKeyNames()) } finally { $k.Dispose() }
  if ($names.Count -or $subs.Count) {
    $dec = Get-KhronosKeyCleanup $true $names $subs
    Say "  HKLM\$Sub kept: $($dec.Note)"
    return
  }
  try {
    $pk = Open-LocalMachineKey (Split-Path -Path $Sub -Parent) 'write'
    if (-not $pk) { return }
    try { $pk.DeleteSubKey((Split-Path -Path $Sub -Leaf), $false); Say "  removed empty HKLM\$Sub" } finally { $pk.Dispose() }
  } catch { Add-RegistryFailure "HKLM\$Sub" $_.Exception.Message $regTally; return }
  foreach ($up in (Get-KhronosParentKeys $Sub)) {
    try { $uk = Open-LocalMachineKey $up 'read' }
    catch { Add-RegistryFailure "HKLM\$up" $_.Exception.Message $regTally; return }
    if (-not $uk) { return }
    try { $udec = Get-KhronosKeyCleanup $true @($uk.GetValueNames()) @($uk.GetSubKeyNames()) } finally { $uk.Dispose() }
    if (-not $udec.Delete) { Say "  HKLM\$up kept: $($udec.Note)"; return }
    try {
      $pp = Open-LocalMachineKey (Split-Path -Path $up -Parent) 'write'
      if (-not $pp) { return }
      try { $pp.DeleteSubKey((Split-Path -Path $up -Leaf), $false); Say "  removed empty HKLM\$up ($($udec.Note))" } finally { $pp.Dispose() }
    } catch { Add-RegistryFailure "HKLM\$up" $_.Exception.Message $regTally; return }
  }
}
# 残留报告的 FOREIGN 项：键与值里名字带本项目关键字、但不是本项目位置的条目（只报告，不删）。
# 只在 Khronos 与 SOFTWARE\RK3588 下递归，返回 Kind（value / key）、Sub（HKLM 下的键）与 Name。
function Get-ForeignEntries([string]$Sub) {
  $out = [Collections.Generic.List[object]]::new()
  $k = Open-LocalMachineKey $Sub 'read'
  if (-not $k) { return $out.ToArray() }
  try {
    foreach ($v in @($k.GetValueNames())) {
      if ((Test-ProjectName $v) -and -not (Test-OurIcdPath $v $VulkanIcdPattern $GpuRoot) -and -not (Test-OurIcdPath $v $OpenClDllPattern $GpuRoot) -and -not (Test-OurIcdPath $v $OpenGlDllPattern $GpuRoot)) {
        $out.Add([pscustomobject]@{ Kind = 'value'; Sub = $Sub; Name = "$v" })
      }
    }
    foreach ($s in @($k.GetSubKeyNames())) {
      if (Test-ProjectName $s) { $out.Add([pscustomobject]@{ Kind = 'key'; Sub = "$Sub\$s"; Name = "$s" }) }
      foreach ($e in @(Get-ForeignEntries "$Sub\$s")) { $out.Add($e) }
    }
  } finally { $k.Dispose() }
  return $out.ToArray()
}
# 残留报告（最后一段）：LEFT 取自删除失败的清单（带原因）；FOREIGN 与 KEPT 现场读。只读，不删任何东西。
function Invoke-ResidualReport($Failures, [switch]$DryRun) {
  $left = @(foreach ($f in @($Failures)) {
    $s = "$f"; $i = $s.IndexOf(': ')
    if ($i -gt 0) { [pscustomobject]@{ Object = $s.Substring(0, $i); Reason = $s.Substring($i + 2) } }
    else { [pscustomobject]@{ Object = $s; Reason = 'removal failed' } }
  })
  $foreign = [Collections.Generic.List[object]]::new()
  foreach ($sub in @('SOFTWARE\Khronos', 'SOFTWARE\WOW6432Node\Khronos', 'SOFTWARE\RK3588')) {
    foreach ($e in @(Get-ForeignEntries $sub)) {
      if ($e.Kind -eq 'value') { $foreign.Add([pscustomobject]@{ Object = "HKLM\$($e.Sub) '$($e.Name)'" }) }
      else { $foreign.Add([pscustomobject]@{ Object = "HKLM\$($e.Sub)" }) }
    }
  }
  foreach ($sub in $OpenGlDriverKeys) {
    $k = Open-LocalMachineKey $sub 'read'
    if (-not $k) { continue }
    try { $names = @($k.GetSubKeyNames()) } finally { $k.Dispose() }
    foreach ($n in $names) {
      $dll = Get-LocalMachineValue "$sub\$n" 'DLL'
      if ($dll -and (Test-ProjectName $dll) -and -not (Test-OurIcdPath $dll $OpenGlDllPattern $GpuRoot)) {
        $foreign.Add([pscustomobject]@{ Object = "HKLM\$sub\$n 'DLL' = '$dll'" })
      }
    }
  }
  $kept = @(
    'C:\rock5t\ (logs, backups, the rollback and archive packages)'
    "HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\DisableAutoAcpiPostDeivce = $($script:acpiValue) (display-path setting, no recoverable original)"
    'testsigning (test-signing stays on: turning it off stops every test-signed driver, including the network adapter)'
    'certificates other than the project test certificates, and those a kept driver package is signed with'
    'Hyper-V guest copies (the guest has its own system)'
  )
  foreach ($l in (Format-ResidualReport -Left $left -Foreign $foreign.ToArray() -Kept $kept -DryRun:$DryRun)) { Say $l }
}
function Wait-GpuDeviceOk([int]$ms = 60000) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  do { $d = Get-GpuDevice; if ($d -and $d.Status -eq 'OK') { return $d }; Start-Sleep -Milliseconds 500 } until ($sw.ElapsedMilliseconds -ge $ms)
  return (Get-GpuDevice)
}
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
# 把设备强制绑回留档 KMDF 包（install-gpu.ps1 的 Install-DriverPackage 同一序列）；返回驱动库里的包对象
function Install-KmdfArchive([string]$pkg) {
  $inf = Join-Path $pkg 'rk3588gpu.inf'
  if (-not (Test-KmdfInf $inf)) { throw "no KMDF rk3588gpu.inf in $pkg" }
  $sums = Join-Path $pkg 'SHA256SUMS'
  if (Test-Path -LiteralPath $sums) {
    foreach ($line in Get-Content -LiteralPath $sums) {
      if (-not $line.Trim()) { continue }
      $want, $name = $line.Trim() -split '\s+', 2
      $name = $name.TrimStart('*')
      if ($name -notmatch '^rk3588gpu\.(sys|inf|cat)$' -and $name -ne 'rock5t-driver-test.cer') { continue }
      if ((Get-FileHash -LiteralPath (Join-Path $pkg $name) -Algorithm SHA256).Hash.ToLower() -ne $want.ToLower()) { throw "$name hash mismatch in $pkg" }
      Say "  ok  $name"
    }
  }
  $infHash = (Get-FileHash -LiteralPath $inf).Hash
  $cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new((Join-Path $pkg 'rock5t-driver-test.cer'))
  $certAdded = @(Add-TestCertTrust $cert)
  try {
    $code = Invoke-Native 'pnputil.exe' @('/add-driver', $inf, '/install')
    if ($code -notin 0, 3010, 259) { throw "pnputil /add-driver failed ($code)" }
    if ($code -eq 3010) { $script:needReboot = $true }
    $pkgObj = Get-GpuPackages | Where-Object { (Get-FileHash -LiteralPath $_.OriginalFileName).Hash -eq $infHash } | Select-Object -First 1
    if (-not $pkgObj) { throw 'the KMDF archive package is not in the driver store after pnputil' }
    if ((Get-DevProp 'DEVPKEY_Device_DriverInfPath') -ne $pkgObj.Driver) {
      if (-not ('Rk3588Gpu.NewDev' -as [type])) {
        Add-Type -Namespace Rk3588Gpu -Name NewDev -MemberDefinition @'
[DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwndParent, string hardwareId, string fullInfPath, uint installFlags, out bool rebootRequired);
'@
      }
      $rb = $false
      # INSTALLFLAG_FORCE (1) | INSTALLFLAG_NONINTERACTIVE (4)
      if (-not [Rk3588Gpu.NewDev]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, $HardwareId, $inf, 0x5, [ref]$rb)) {
        throw "UpdateDriverForPlugAndPlayDevicesW failed: win32 $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
      }
      Say "  device bound to $($pkgObj.Driver) by force (reboot asked: $rb)"
      if ($rb) { $script:needReboot = $true }
    }
  } finally {
    Remove-TestCertTrust $cert $certAdded
  }
  return $pkgObj
}
# 读一张证书存储里指定指纹的证书（只读）。存储打不开或没有这张时返回 $null。
function Get-StoreCertificate([string]$Store, [string]$Thumbprint) {
  $x = [Security.Cryptography.X509Certificates.X509Store]::new($Store, 'LocalMachine')
  try { $x.Open('ReadOnly') }
  catch { Say "  WARNING: cannot read Cert:\LocalMachine\$Store ($($_.Exception.Message))"; return $null }
  try {
    $found = @($x.Certificates | Where-Object { $_.Thumbprint -eq $Thumbprint })
    if ($found.Count) { return $found[0] }
    return $null
  } finally { $x.Close() }
}
# SSDT 一段的执行（-SsdtOnly 与完整卸载共用）：move 时挪到备份目录并计入重启，absent 只写一行。
function Invoke-SsdtMove($Plan, $Tally) {
  Say '=== SSDT (System32\ACPITABL.DAT)'
  if ($Plan.Action -ne 'move') { Say ("  {0}" -f $Plan.Reason); return }
  Say ("  {0}" -f $Plan.Detail)
  Say ("  remove: {0} -> {1} ({2})" -f $Plan.Path, $Plan.Destination, $Plan.Reason)
  try { Move-Item -LiteralPath $Plan.Path -Destination $Plan.Destination -ErrorAction Stop; $Tally.Removed++; $script:needReboot = $true }
  catch { Add-TallyWarn $Tally $Plan.Path "move failed: $($_.Exception.Message)"; Add-Failure $Plan.Path "move failed: $($_.Exception.Message)" }
}
# 在场设备的 Service 属性（DEVPKEY_Device_Service）：判断服务还有没有在场设备用它。
function Get-PresentDeviceServices {
  $out = [Collections.Generic.List[object]]::new()
  foreach ($d in @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue)) {
    $s = Get-DeviceProperty $d.InstanceId 'DEVPKEY_Device_Service'
    if ($s) { $out.Add([pscustomobject]@{ Service = "$s"; InstanceId = "$($d.InstanceId)"; Present = $true }) }
  }
  return $out.ToArray()
}
# 每个服务的 ImagePath（服务键里的原始写法）：判断旧位置的文件还有没有服务在用。
function Get-ServiceImagePaths {
  $out = [Collections.Generic.List[object]]::new()
  foreach ($k in @(Get-ChildItem -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services' -ErrorAction SilentlyContinue)) {
    $item = Get-ItemProperty -LiteralPath $k.PSPath -Name 'ImagePath' -ErrorAction SilentlyContinue
    if ($item -and $item.PSObject.Properties['ImagePath']) {
      $v = "$($item.ImagePath)"
      if ($v) { $out.Add([pscustomobject]@{ Service = "$($k.PSChildName)"; ImagePath = $v }) }
    }
  }
  return $out.ToArray()
}
# SSDT 的计划：表不在 -> absent；是我们的表（或不看归属且 -Force）-> move；不是我们的表 -> 拒绝（写出对象与取值）。
function Get-SsdtPlan([string]$Path, [string]$Destination, [bool]$ForceMove) {
  if (-not (Test-Path -LiteralPath $Path)) { return [pscustomobject]@{ Action = 'absent'; Path = $Path; Destination = $Destination; Reason = 'not present'; Detail = '' } }
  $b = [IO.File]::ReadAllBytes($Path)
  $oem = if ($b.Length -ge 36) { [Text.Encoding]::ASCII.GetString($b, 10, 6) } else { '' }
  $tid = if ($b.Length -ge 36) { [Text.Encoding]::ASCII.GetString($b, 16, 8) } else { '' }
  $ours = ($b.Length -ge 36) -and ([Text.Encoding]::ASCII.GetString($b, 0, 4) -eq 'SSDT') -and $oem -eq 'RKCP  ' -and $tid -eq 'RKGPU   '
  $detail = ("{0} bytes, OEM '{1}' table '{2}', sha256 {3}" -f $b.Length, $oem, $tid, (Get-FileHash -LiteralPath $Path).Hash.ToLower())
  if (-not $ours -and -not $ForceMove) { throw "System32\ACPITABL.DAT is not the gpu-win table ($detail): left alone (-Force moves it anyway)" }
  $why = if ($ours) { 'the gpu-win table' } else { 'not the gpu-win table, moved because of -Force' }
  return [pscustomobject]@{ Action = 'move'; Path = $Path; Destination = $Destination; Reason = $why; Detail = $detail }
}

Say "uninstall-gpu $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz') on $([Environment]::MachineName)$(if ($Rollback) { " (rollback to $RollbackPackage)" })$(if ($DryRun) { ' (dry run)' })"
Say "log: $logPath"
$needReboot = $false
$script:failures = [Collections.Generic.List[string]]::new()
function Add-Failure([string]$Object, [string]$Reason) { $script:failures.Add("${Object}: $Reason") }
# 注册键的打开或删除抛出异常（ACL、拒绝访问）时记一条 WARN 与一项失败，同一原因只写第一次、之后只计数，
# 卸载继续走后面的服务、旧文件与 SSDT，汇总与残留报告照常写出。
function Add-RegistryFailure([string]$Object, [string]$Reason, $Tally) {
  $msg = "delete failed: $Reason"
  $first = -not $Tally.Warns.Contains($msg)
  Add-TallyWarn $Tally $Object $msg
  if ($first) { Add-Failure $Object $msg }
}
# 每类的计数在 Vulkan 与 OpenCL 一段之前建好：注册键的清理在删包之前就执行，异常要计进 registry 一行。
$devTally = New-UninstallTally
$pkgTally = New-UninstallTally
$svcTally = New-UninstallTally
$fileTally = New-UninstallTally
$certTally = New-UninstallTally
$ssdtTally = New-UninstallTally
$regTally = New-UninstallTally

# -Rollback 与 -DryRun 一起给：回退要装包与强绑设备，演练只打印这一步的计划。
if ($Rollback -and $DryRun) {
  Say '=== rollback to the KMDF archive'
  Say "plan: pnputil /add-driver $RollbackPackage\rk3588gpu.inf /install, bind $HardwareId by force, restart $InstanceId and wait for OK"
  Say 'plan: delete only the stage-2 packages (class Display / ComputeAccelerator, rk3588gpu*.inf)'
  Say 'DRYRUN: 1 object(s) would be removed'
  exit 0
}

# ---- 只计算变体的 OpenCL 计划（-SsdtOnly 时不动） ----
$cl = Get-OpenClKhronosPlan (Join-Path $GpuRoot 'opencl')
$vulkanPlan = ''
$openClPlan = ''
$vkTargets = @()
$clTargets = @()
$glTargets = @()
$regTargets = @()
$delRegKeys = @()
$softKey = ''
$acpiValue = 'absent'

# ---- 读状态（只读）：驱动库、设备、服务、旧文件、证书、SSDT、注册 ----
Say '=== state'
$drivers = @()
$certs = [Collections.Generic.List[object]]::new()
foreach ($c in $OurCerts) { $certs.Add($c) }
foreach ($cerPath in (Join-Path $PSScriptRoot 'rock5t-driver-test.cer'), (Join-Path $PSScriptRoot 'idd\rock5t-driver-test.cer'), (Join-Path $GpuRoot 'tools\rock5t-driver-test.cer'), (Join-Path $GpuRoot 'rock5t-driver-test.cer')) {
  if (-not (Test-Path -LiteralPath $cerPath)) { continue }
  try {
    $certFile = [Security.Cryptography.X509Certificates.X509Certificate2]::new($cerPath)
    $cn = if ($certFile.Subject -match 'CN=([^,]+)') { $Matches[1].Trim() } else { '' }
    if ($cn -and $certFile.Thumbprint -notin @($certs | ForEach-Object { $_.Thumbprint })) { $certs.Add([pscustomobject]@{ Signer = $cn; Thumbprint = $certFile.Thumbprint }) }
    $certFile.Dispose()
  } catch { Say "  WARNING: cannot read $cerPath ($($_.Exception.Message))" }
}
$ourSigners = @($certs | ForEach-Object { $_.Signer } | Select-Object -Unique)
foreach ($c in $certs) { Say "  project test certificate: '$($c.Signer)' $($c.Thumbprint)" }
if (-not $SsdtOnly) {
  $raw = @(& pnputil.exe /enum-drivers 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  if ($code) { throw "pnputil /enum-drivers failed ($code)" }
  $rawPath = Join-Path $GpuRoot "logs\enum-drivers-$ts.txt"
  [IO.File]::WriteAllLines($rawPath, [string[]]$raw, $Utf8)
  $drivers = @(ConvertFrom-PnputilEnumDrivers $raw)
  Say "  pnputil /enum-drivers: $($drivers.Count) package(s); raw text: $rawPath"
}
$devices = @()
$serviceKeyExists = @{}
$deviceServices = @()
$serviceImages = @()
$oldItems = @()
$certFound = @()
$certPlan = @()
if (-not $SsdtOnly -and -not $Rollback) {
  $devices = @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { Test-IddDeviceNode $_.InstanceId })
  foreach ($n in $OurServiceNames) { $serviceKeyExists[$n] = [bool](Test-Path -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Services\$n") }
  $deviceServices = @(Get-PresentDeviceServices)
  $serviceImages = @(Get-ServiceImagePaths)
  $oldDir = Join-Path $env:windir 'System32\drivers\rk3588gpu'
  if (Test-Path -LiteralPath $oldDir) { $oldItems += [pscustomobject]@{ Path = $oldDir; Kind = 'dir'; Detail = @(Get-ChildItem -LiteralPath $oldDir -Force -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }) } }
  $iddDll = Join-Path $env:windir 'System32\drivers\UMDF\rk3588idd.dll'
  if (Test-Path -LiteralPath $iddDll) { $oldItems += [pscustomobject]@{ Path = $iddDll; Kind = 'file'; Detail = @() } }
  foreach ($f in @(Get-ChildItem -LiteralPath (Join-Path $env:windir 'System32\drivers') -Filter 'rk3588*.sys' -File -ErrorAction SilentlyContinue)) {
    $oldItems += [pscustomobject]@{ Path = $f.FullName; Kind = 'file'; Detail = @() }
  }
  foreach ($our in $certs) {
    foreach ($s in 'Root', 'TrustedPublisher') {
      $c = Get-StoreCertificate $s $our.Thumbprint
      if ($c) { $certFound += [pscustomobject]@{ Store = $s; Thumbprint = $our.Thumbprint; Subject = $c.Subject }; $c.Dispose() }
    }
  }
  Say ("  {0} virtual-display device node(s), {1} service name(s), {2} present device(s) with a service, {3} service ImagePath(s), {4} old file(s), {5} test certificate(s)" -f $devices.Count, $OurServiceNames.Count, $deviceServices.Count, $serviceImages.Count, $oldItems.Count, $certFound.Count)
}

# 注册的读数（只读）：两个视图的 Vulkan、OpenCL 值，OpenGL 的子键，显示路径的设置值。
# 值的判定只看值名（文件全路径）：文件名匹配本项目的产物名，且路径在本项目的位置（Test-OurIcdPath）。
if (-not $SsdtOnly) {
  foreach ($sub in $KhronosVulkanKeys) {
    $k = Open-LocalMachineKey $sub 'read'
    if (-not $k) { continue }
    try { $names = @($k.GetValueNames()) } finally { $k.Dispose() }
    foreach ($n in (Get-OurIcdValues $names $VulkanIcdPattern $GpuRoot)) { $vkTargets += [pscustomobject]@{ Sub = $sub; Value = $n } }
  }
  foreach ($sub in $KhronosOpenClKeys) {
    $k = Open-LocalMachineKey $sub 'read'
    if (-not $k) { continue }
    try { $names = @($k.GetValueNames()) } finally { $k.Dispose() }
    foreach ($n in (Get-OurIcdValues $names $OpenClDllPattern $GpuRoot)) { $clTargets += [pscustomobject]@{ Sub = $sub; Value = $n } }
  }
  foreach ($sub in $OpenGlDriverKeys) {
    $k = Open-LocalMachineKey $sub 'read'
    if (-not $k) { continue }
    try { $names = @($k.GetSubKeyNames()) } finally { $k.Dispose() }
    foreach ($n in $names) {
      $dll = Get-LocalMachineValue "$sub\$n" 'DLL'
      if ($dll -and (Test-OurIcdPath $dll $OpenGlDllPattern $GpuRoot)) { $glTargets += [pscustomobject]@{ Sub = "$sub\$n"; Value = "$dll" } }
    }
  }
  Say ("  registry: {0} Vulkan ICD value(s), {1} OpenCL value(s), {2} OpenGL driver key(s) of this project" -f $vkTargets.Count, $clTargets.Count, $glTargets.Count)
  if ($vkTargets.Count -or (Test-Path -LiteralPath (Join-Path $GpuRoot 'vulkan\install-vulkan.ps1'))) {
    $vkParts = @()
    if (Test-Path -LiteralPath (Join-Path $GpuRoot 'vulkan\install-vulkan.ps1')) { $vkParts += "pwsh -NoProfile -File $(Join-Path $GpuRoot 'vulkan\install-vulkan.ps1') -Uninstall" }
    foreach ($t in $vkTargets) { $vkParts += "delete HKLM\$($t.Sub) '$($t.Value)'" }
    $vulkanPlan = $vkParts -join '; '
  }
  $openClPlan = "delete the Khronos\OpenCL values of this project in both views, the empty Khronos\OpenCL keys and the four files in $($cl.Dir)"
}
$acpiValue = Get-LocalMachineValue 'SYSTEM\CurrentControlSet\Control\GraphicsDrivers' 'DisableAutoAcpiPostDeivce'
if ($null -eq $acpiValue) { $acpiValue = 'absent' }
if (-not $SsdtOnly -and -not $Rollback) {
  $softKey = "$(Get-DevProp 'DEVPKEY_Device_Driver')".Trim().TrimStart('\')
  # MFT 的删除节在删包之前读出：删完包那份 INF 就不在驱动库里了。驱动库里的 GPU 包在 FileRepository 下的
  # 目录名是 <INF 名>_arm64_<哈希>，与 Get-WindowsDriver 的 OriginalFileName 是同一份文件（开发板读数）。
  $infDirs = @(Get-ChildItem -LiteralPath (Join-Path $env:windir 'System32\DriverStore\FileRepository') -Directory -Filter 'rk3588gpu*.inf_*' -ErrorAction SilentlyContinue)
  $infFiles = @()
  foreach ($d in $infDirs) { $infFiles += @(Get-ChildItem -LiteralPath $d.FullName -Filter 'rk3588gpu*.inf' -File -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }) }
  if ($infFiles.Count) {
    $keys = [Collections.Generic.List[string]]::new()
    foreach ($f in $infFiles) {
      foreach ($kk in (Get-InfDelRegKeys ([IO.File]::ReadAllLines($f)))) { if (-not $keys.Contains($kk)) { $keys.Add($kk) } }
    }
    $fromInf = $keys.Count
    # 带 MFT 的包的 INF 不含删除节：并上脚本内的表，键按出现的先后去重（不分大小写，与 Get-InfDelRegKeys 相同）
    foreach ($kk in @(Get-MinimalDelRegKeys)) { if (@($keys | Where-Object { $_ -ieq $kk }).Count -eq 0) { $keys.Add($kk) } }
    $delRegKeys = $keys.ToArray()
    Say "  MFT delete sections: $fromInf key(s) read from $($infFiles -join ', '), $($delRegKeys.Count - $fromInf) more from the built-in table"
  } else {
    $delRegKeys = @(Get-MinimalDelRegKeys)
    Say "  WARNING: no rk3588gpu*.inf under DriverStore\FileRepository: using the built-in table of $($delRegKeys.Count) MFT key(s)"
  }
  Say "  adapter software key: $(if ($softKey) { "HKLM\$DisplayClassKey\$softKey" } else { 'not present (no GPU device)' })"
}

# ---- 计划（纯函数）与打印 ----
$pkgPlan = $null; $svcPlan = $null; $filePlan = $null; $ssdtPlan = $null
if (-not $SsdtOnly -and -not $Rollback) {
  $pkgPlan = Get-UninstallPackagePlan $drivers $ourSigners
  $certPlan = @(Get-UninstallCertPlan $certFound $pkgPlan.Keep)
  $svcPlan = Get-UninstallServicePlan $OurServiceNames $serviceKeyExists $deviceServices
  $filePlan = Get-UninstallFilePlan $oldItems $serviceImages
  # 注册的计划：只列现在就在的键。MFT 的键在删包之后可能随适配器软件键一起消失，执行时按"在不在"处理。
  $reg = [Collections.Generic.List[object]]::new()
  foreach ($kk in @($delRegKeys) + @(Get-TestMftKeys)) {
    $src = if (@($delRegKeys) -contains $kk) { "MFT key '$kk'" } else { "test MFT key '$kk'" }
    foreach ($t in @(Get-DelRegTargets $kk)) {
      $sub = $t.Sub
      if ($t.Kind -eq 'software') {
        if (-not $softKey) { continue }
        $sub = "$DisplayClassKey\$softKey\$($t.Sub)"
      }
      if (Test-LocalMachineKey $sub) {
        if (-not @($reg | Where-Object { $_.Sub -ieq $sub }).Count) { $reg.Add([pscustomobject]@{ Kind = $t.Kind; Sub = $sub; Source = $src }) }
      }
    }
  }
  foreach ($t in @($glTargets)) { $reg.Add([pscustomobject]@{ Kind = 'opengl'; Sub = $t.Sub; Source = "OpenGL DLL '$($t.Value)'" }) }
  if (Test-LocalMachineKey $VmonKey) { $reg.Add([pscustomobject]@{ Kind = 'vmon'; Sub = $VmonKey; Source = 'virtual monitor settings written by vmon-config.ps1' }) }
  $regTargets = $reg.ToArray()
  Say "  registry keys to remove: $($regTargets.Count)"
}
if (-not $DriverOnly -and -not $Rollback) { $ssdtPlan = Get-SsdtPlan (Join-Path $env:windir 'System32\ACPITABL.DAT') (Join-Path $GpuRoot "backup\ACPITABL.DAT.removed-$ts") ([bool]$Force) }
# -DryRun 的末行是计划的总数：先打印残留报告、再打印计划，两次都不执行删除。真实运行以残留报告收尾。
$planLines = @(Format-UninstallPlan -PackagePlan $pkgPlan -DevicePlan $(if ($SsdtOnly -or $Rollback) { $null } else { $devices }) -ServicePlan $svcPlan -FilePlan $filePlan -CertPlan $(if ($SsdtOnly -or $Rollback) { $null } else { $certPlan }) -SsdtPlan $ssdtPlan -VulkanPlan $vulkanPlan -OpenClPlan $openClPlan -RegistryPlan $(if ($SsdtOnly -or $Rollback) { $null } else { $regTargets }) -DryRun:$DryRun)
if ($DryRun) {
  Invoke-ResidualReport -Failures @() -DryRun
  foreach ($l in $planLines) { Say $l }
  exit 0
}
foreach ($l in $planLines) { Say $l }

# ---- 0. Vulkan ICD：install-vulkan.ps1 -Uninstall 删注册表值与文件；两个视图的其它位置由值名判；失败只记 WARN ----
if (-not $SsdtOnly) {
  Say '=== vulkan ICD (PanVK)'
  $vkUn = Join-Path $GpuRoot 'vulkan\install-vulkan.ps1'
  if (Test-Path -LiteralPath $vkUn) {
    $code = Invoke-Native 'pwsh' @('-NoProfile', '-File', $vkUn, '-Uninstall')
    if ($code) { Say "  WARNING: vulkan ICD uninstall failed (exit $code); continuing with the driver packages" }
  }
  if (-not $vkTargets.Count) { Say '  no ICD value of this project in either Khronos\Vulkan\Drivers view' }
  foreach ($t in $vkTargets) {
    try {
      $k = Open-LocalMachineKey $t.Sub 'write'
      if (-not $k) { Say "  HKLM\$($t.Sub) not present"; continue }
      try {
        if ($null -eq $k.GetValue($t.Value, $null)) { Say "  HKLM\$($t.Sub) '$($t.Value)' not present" }
        else { $k.DeleteValue($t.Value); Say "  deleted HKLM\$($t.Sub) '$($t.Value)'" }
      } finally { $k.Dispose(); $k = $null }
      Remove-KhronosKeyIfEmpty $t.Sub
    } catch { Say "  WARNING: Khronos value: HKLM\$($t.Sub) '$($t.Value)': delete failed: $($_.Exception.Message)" }
  }
}

# ---- 0b. 只计算变体的 OpenCL 注册 ----
# 两个视图的 Khronos\OpenCL\Vendors 里，值名的文件名是 RusticlOpenCL(_x86).dll、路径属于本项目的删。
# 再删 <GpuRoot>\opencl\ 的四件。失败只记 WARN：DLL 被 OpenCL 程序占用时删不掉，注册表值已经删了，
# 加载器不会再加载它。删除失败按原因聚合，同一原因只写第一次、之后只计数；去重键是原因文本。
$script:clWarn = [ordered]@{}
function Add-ClWarn([string]$obj, [string]$reason) {
  if ($script:clWarn.Contains($reason)) { $script:clWarn[$reason] = @($script:clWarn[$reason][0], [int]$script:clWarn[$reason][1] + 1) }
  else { $script:clWarn[$reason] = @("${obj}: $reason", 1); Say "  WARNING: ${obj}: $reason" }
}
if (-not $SsdtOnly) {
  Say '=== opencl khronos (compute-only variant)'
  $clDel = 0
  foreach ($t in $clTargets) {
    try {
      $k = Open-LocalMachineKey $t.Sub 'write'
      if (-not $k) { Say "  HKLM\$($t.Sub) not present"; continue }
      try {
        if ($null -eq $k.GetValue($t.Value, $null)) { Say "  HKLM\$($t.Sub) '$($t.Value)' not present" }
        else { $k.DeleteValue($t.Value); $clDel++; Say "  deleted HKLM\$($t.Sub) '$($t.Value)'" }
      } finally { $k.Dispose(); $k = $null }
      Remove-KhronosKeyIfEmpty $t.Sub
    } catch { Add-ClWarn "Khronos value: HKLM\$($t.Sub) '$($t.Value)'" "delete failed: $($_.Exception.Message)" }
  }
  # 两个视图里为空的 Khronos\OpenCL（安装只计算变体时一并建出，值删完之后留着的是空键）：只删空的。
  foreach ($sub in $KhronosOpenClKeys) { Remove-KhronosKeyIfEmpty (Split-Path -Path $sub -Parent) }
  foreach ($f in $cl.Files) {
    $p = Join-Path $cl.Dir $f
    if (-not (Test-Path -LiteralPath $p)) { continue }
    try { Remove-Item -LiteralPath $p -Force; $clDel++; Say "  deleted $p" }
    catch { Add-ClWarn "OpenCL file: '$p'" "delete failed: $($_.Exception.Message) (close the OpenCL program and run again)" }
  }
  if (-not (Test-Path -LiteralPath $cl.Dir)) { Say "  $($cl.Dir) not present" }
  elseif (Get-ChildItem -LiteralPath $cl.Dir -Force) { Say "  kept $($cl.Dir) (other files still there)" }
  else { Remove-Item -LiteralPath $cl.Dir; Say "  removed empty $($cl.Dir)" }
  $warnN = 0; $warnParts = @()
  foreach ($r in $script:clWarn.Keys) { $c = [int]$script:clWarn[$r][1]; $warnN += $c; $warnParts += $(if ($c -gt 1) { "$($script:clWarn[$r][0]) (+$($c - 1) more of the same reason)" } else { "$($script:clWarn[$r][0])" }) }
  Say ("opencl khronos: {0} value(s) and file(s) removed, {1} WARN{2}" -f $clDel, $warnN, $(if ($warnN) { ': ' + ($warnParts -join '; ') } else { '' }))
}

if ($Rollback) {
  # ---- 回退：只换回 KMDF 留档包、只删wddm/mcdm 包；设备、服务、旧文件与证书不动 ----
  Say '=== rollback to the KMDF archive'
  $dev = Get-GpuDevice
  if ($dev) { Say ("  device {0}: {1}, class {2}, INF {3}" -f $InstanceId, $dev.Status, $dev.Class, (Get-DevProp 'DEVPKEY_Device_DriverInfPath')) }
  $kmdf = Install-KmdfArchive $RollbackPackage
  $code = Invoke-Native 'pnputil.exe' @('/restart-device', $InstanceId)
  if ($code -eq 3010) { $needReboot = $true }
  $dev = Wait-GpuDeviceOk
  $infNow = Get-DevProp 'DEVPKEY_Device_DriverInfPath'
  Say ("  after the rollback: device {0}, class {1}, INF {2}" -f $(if ($dev) { $dev.Status } else { 'absent' }), $(if ($dev) { $dev.Class } else { '-' }), $infNow)
  if (-not $dev -or $infNow -ne $kmdf.Driver) { throw "rollback did not take: device is not on $($kmdf.Driver); no package deleted (fix by hand: safe mode + pnputil /delete-driver, or recover.sh)" }
  $stage2 = @(Get-GpuPackages | Where-Object { $_.ClassName -in 'Display', 'ComputeAccelerator' })
  if (-not $stage2) { Say '  no stage-2 (WDDM/MCDM) package in the driver store' }
  foreach ($p in $stage2) {
    Say ("  remove: {0} {1} {2} {3}" -f $p.Driver, $p.Version, $p.ClassName, $p.OriginalFileName)
    $code = Invoke-Native 'pnputil.exe' @('/delete-driver', $p.Driver, '/uninstall', '/force')
    if ($code -eq 3010) { $needReboot = $true; $pkgTally.Removed++ }
    elseif ($code -in 0, 259) { $pkgTally.Removed++ }
    else { Add-TallyWarn $pkgTally $p.Driver "pnputil /delete-driver exit $code"; Add-Failure $p.Driver "pnputil /delete-driver exit $code" }
  }
  $dev = Get-GpuDevice
  if ($dev) { Say "  device now: $($dev.Status) ($($dev.FriendlyName), class $($dev.Class))" }
} elseif (-not $SsdtOnly) {
  # ---- 1. 设备：删包之前删 RK3588IDD 的节点（在场与不在场） ----
  Say '=== device nodes'
  foreach ($d in $devices) {
    Say ("  remove: {0} (status {1}, class {2}, present {3})" -f $d.InstanceId, $d.Status, $d.Class, $d.Present)
    $code = Invoke-Native 'pnputil.exe' @('/remove-device', $d.InstanceId)
    if ($code -eq 3010) { $needReboot = $true; $devTally.Removed++ }
    elseif ($code -eq 0) { $devTally.Removed++ }
    else { Add-TallyWarn $devTally $d.InstanceId "pnputil /remove-device exit $code"; Add-Failure $d.InstanceId "pnputil /remove-device exit $code" }
  }

  # ---- 2. 驱动包 ----
  Say '=== driver packages'
  $dev = Get-GpuDevice
  if ($dev) { Say ("  GPU device {0}: {1}, class {2}, INF {3}" -f $InstanceId, $dev.Status, $dev.Class, (Get-DevProp 'DEVPKEY_Device_DriverInfPath')) }
  # KMDF 驱动上过电时先下电（有日志的下电）；WDDM/MCDM 驱动的电源归驱动自己（SetPowerState/StopDevice），不做
  $gd = Join-Path $GpuRoot 'tools\gpudiag.ps1'
  if ($dev -and $dev.Status -eq 'OK' -and $dev.Class -eq 'System' -and (Test-Path -LiteralPath $gd)) {
    $r = @(& $gd state -PassThru -LogDir (Join-Path $GpuRoot 'logs')) | Where-Object { $_ -and $_.PSObject.Properties['Pre'] } | Select-Object -Last 1
    if ($r -and $r.Pre -and [int]$r.Pre.HwState -ne 0) {
      Say "  GPU powered by the KMDF driver (HwState $($r.Pre.HwState)): gpudiag power off first"
      & $gd power off -LogDir (Join-Path $GpuRoot 'logs')
      if ($LASTEXITCODE) { Say "  WARNING: power off returned $LASTEXITCODE; the driver tears down in D0Exit while it is removed" }
    }
  }
  foreach ($e in @($pkgPlan.Keep)) { Say ("  keep: {0} {1} {2} ({3})" -f $e.Published, $e.Original, $e.Version, $e.Reason); Add-TallyKept $pkgTally $e.Reason }
  if (-not @($pkgPlan.Remove).Count) { Say '  nothing to remove' }
  foreach ($e in @($pkgPlan.Remove)) {
    Say ("  remove: {0} {1} {2} ({3})" -f $e.Published, $e.Original, $e.Version, $e.Reason)
    $code = Invoke-Native 'pnputil.exe' @('/delete-driver', $e.Published, '/uninstall', '/force')
    if ($code -eq 3010) { $needReboot = $true; $pkgTally.Removed++ }
    elseif ($code -in 0, 259) { $pkgTally.Removed++ }
    else { Add-TallyWarn $pkgTally $e.Published "pnputil /delete-driver exit $code"; Add-Failure $e.Published "pnputil /delete-driver exit $code" }
  }

  # ---- 2b. 注册：MFT 的键（删包之后，适配器软件键可能随包一起没了）、OpenGL 的子键、虚拟显示器的配置键 ----
  Say '=== registry (MFT, OpenGL, virtual monitor)'
  if (-not $regTargets.Count) { Say '  nothing to remove' }
  foreach ($r in $regTargets) {
    # 键的打开或删除可能因 ACL、拒绝访问抛出：记 WARN 与失败后继续删后面的键、服务、旧文件与 SSDT。
    try {
      if (-not (Test-LocalMachineKey $r.Sub)) { Say "  HKLM\$($r.Sub) not present"; continue }
      Say ("  remove: HKLM\{0} ({1})" -f $r.Sub, $r.Source)
      $res = Remove-LocalMachineKey $r.Sub
      if ($res -eq 'removed') { $regTally.Removed++; Say '  removed' }
      else { Add-TallyWarn $regTally "HKLM\$($r.Sub)" $res; Add-Failure "HKLM\$($r.Sub)" $res }
    } catch { Add-RegistryFailure "HKLM\$($r.Sub)" $_.Exception.Message $regTally }
  }
  # 虚拟显示器键删掉之后 SOFTWARE\RK3588 为空时一并删；还有别的值或子键时不动（不是本项目的）。
  $r3588 = 'SOFTWARE\RK3588'
  try {
    if ((Test-LocalMachineKeyEmpty $r3588) -eq $true) {
      $res = Remove-LocalMachineKey $r3588
      if ($res -eq 'removed') { $regTally.Removed++; Say "  removed empty HKLM\$r3588" }
    }
  } catch { Add-RegistryFailure "HKLM\$r3588" $_.Exception.Message $regTally }

  # ---- 3. 服务：删包之后重新查键与在场设备（系统可能已经把这些键删掉） ----
  Say '=== services'
  $keyNow = @{}
  foreach ($n in $OurServiceNames) { $keyNow[$n] = [bool](Test-Path -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Services\$n") }
  $svcNow = @(Get-UninstallServicePlan $OurServiceNames $keyNow @(Get-PresentDeviceServices))
  foreach ($s in $svcNow) {
    if ($s.Action -eq 'absent') { continue }
    if ($s.Action -eq 'keep') { Say ("  keep: {0} (used by present device {1})" -f $s.Name, ($s.Devices -join ', ')); Add-TallyKept $svcTally "used by a present device"; continue }
    Say ("  remove: {0} (no present device uses it)" -f $s.Name)
    $code = Invoke-Native 'sc.exe' @('delete', $s.Name)
    if ($code -in 0, 1072) { $svcTally.Removed++ }
    else { Add-TallyWarn $svcTally $s.Name "sc.exe delete exit $code"; Add-Failure $s.Name "sc.exe delete exit $code" }
  }

  # ---- 4. 旧位置的文件：服务 ImagePath 的快照在删包之前取，删服务之后照样用它判 ----
  Say '=== old files'
  $fileNow = @(Get-UninstallFilePlan $oldItems $serviceImages)
  foreach ($f in $fileNow) {
    if (-not (Test-Path -LiteralPath $f.Path)) { continue }
    if ($f.Action -eq 'keep') { Say ("  keep: {0} ({1})" -f $f.Path, $f.Reason); Add-TallyKept $fileTally $f.Reason; continue }
    $extra = if ($f.Kind -eq 'dir' -and @($f.Detail).Count) { " (recursive: $(@($f.Detail) -join ', '))" } else { '' }
    Say ("  remove: {0}{1} (no service ImagePath points to it)" -f $f.Path, $extra)
    try {
      if ($f.Kind -eq 'dir') { Remove-Item -LiteralPath $f.Path -Recurse -Force -ErrorAction Stop } else { Remove-Item -LiteralPath $f.Path -Force -ErrorAction Stop }
      $fileTally.Removed++
    } catch { Add-TallyWarn $fileTally $f.Path "delete failed: $($_.Exception.Message)"; Add-Failure $f.Path "delete failed: $($_.Exception.Message)" }
  }

  # ---- 5. 证书的最后处理：按指纹删除，不按主题删除；保留的驱动包仍使用它签名时不删除 ----
  Say '=== test certificate'
  foreach ($c in $certPlan) {
    if ($c.Action -eq 'keep') { Say ("  keep: {0} in Cert:\LocalMachine\{1} ({2}; {3})" -f $c.Thumbprint, $c.Store, $c.Subject, $c.Reason); Add-TallyKept $certTally $c.Reason; continue }
    $found = Get-StoreCertificate $c.Store $c.Thumbprint
    if (-not $found) { Say "  gone already: Cert:\LocalMachine\$($c.Store)\$($c.Thumbprint)"; continue }
    Say ("  remove: {0} from Cert:\LocalMachine\{1} ({2})" -f $c.Thumbprint, $c.Store, $found.Subject)
    try {
      $x = [Security.Cryptography.X509Certificates.X509Store]::new($c.Store, 'LocalMachine')
      try { $x.Open('ReadWrite'); $x.Remove($found); $certTally.Removed++ } finally { $x.Close() }
    } catch { Add-TallyWarn $certTally "Cert:\LocalMachine\$($c.Store)" "delete failed: $($_.Exception.Message)"; Add-Failure "certificate $($c.Thumbprint)" "delete failed: $($_.Exception.Message)" }
    finally { $found.Dispose() }
  }
  if (-not $certPlan.Count) { Say '  no test certificate in Root or TrustedPublisher' }

  # ---- 6. SSDT：挪走我们的表 ----
  if ($null -ne $ssdtPlan) { Invoke-SsdtMove $ssdtPlan $ssdtTally }
}
if ($SsdtOnly) {
  # -SsdtOnly：计划已经打印过；这里只执行 SSDT 一段
  if ($null -ne $ssdtPlan) { Invoke-SsdtMove $ssdtPlan $ssdtTally }
}

# ---- 汇总：每类一行 ----
if (-not $SsdtOnly) { Write-ClassSummary 'drivers' $pkgTally }
if (-not $SsdtOnly -and -not $Rollback) {
  Write-ClassSummary 'devices' $devTally
  Write-ClassSummary 'registry' $regTally
  Write-ClassSummary 'services' $svcTally
  Write-ClassSummary 'files' $fileTally
  Write-ClassSummary 'certificate' $certTally
}
if ($null -ne $ssdtPlan) { Write-ClassSummary 'ssdt' $ssdtTally }

# ---- 7. 残留报告：清单内没删掉的、清单外像本项目的、设计里列出的不删项 ----
if (-not $SsdtOnly -and -not $Rollback) { Invoke-ResidualReport -Failures $script:failures }

if ($script:failures.Count) {
  Say ''
  Say ("FAILED: {0} item(s) could not be removed: {1}" -f $script:failures.Count, (($script:failures | Select-Object -First 5) -join '; '))
  if ($script:failures.Count -gt 5) { Say ("  (+{0} more of the same reasons; see the log)" -f ($script:failures.Count - 5)) }
  Say "log: $logPath"
  exit 1
}
Say ''
if ($needReboot) { Say "REBOOT REQUIRED (需要重启): $(if (Test-Path -LiteralPath 'C:\rock5t\tools\rock5t-boot.ps1') { 'C:\rock5t\tools\rock5t-boot.ps1 -Target windows   (a plain restart boots Armbian)' } else { 'restart Windows (if the board starts another system by default, choose Windows)' })" }
else { Say 'no reboot needed (不需要重启)' }
exit 0
