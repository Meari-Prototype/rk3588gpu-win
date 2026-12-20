# install-vulkan.ps1：板上管理员运行：校验 PanVK 包（mesa\package.ps1 的输出）→ 拷 DLL/JSON 到 C:\rock5t\gpu\vulkan\ → 注册 Vulkan ICD。
# 首次在板上使用时先以 -VerifyOnly 核对包与注册。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-SET
<#
.SYNOPSIS
  在 ROCK 5T 的 Windows 上（管理员 pwsh）安装 / 卸载 / 核对本项目的 Vulkan ICD（Mesa PanVK，vulkan_panfrost.dll）。

.DESCRIPTION
  包 = mesa\package.ps1 的输出目录（mesa\out\<时间>\：vulkan_panfrost.dll、vulkan_panfrost.pdb、panfrost_icd.aarch64.json、
  install-vulkan.ps1、build-info.txt、SHA256SUMS），板上约定放 C:\rock5t\gpu\pkg\vulkan\<时间>\。
    pwsh -NoProfile -File <包>\install-vulkan.ps1 [-Pkg <包目录>]            安装（缺省 -Pkg = 本脚本所在目录）
    pwsh -NoProfile -File <包>\install-vulkan.ps1 -VerifyOnly [-Pkg <包目录>]  只核对，不改系统、不要管理员
    pwsh -NoProfile -File C:\rock5t\gpu\vulkan\install-vulkan.ps1 -Uninstall  卸载
  安装：
    1. 校验包：SHA256SUMS 里每个文件的哈希；vulkan_panfrost.dll、panfrost_icd.aarch64.json 必须在 SHA256SUMS 里；
       DLL 的 PE machine 必须是 0xAA64（ARM64）；JSON 的 library_path 必须正好是 C:\rock5t\gpu\vulkan\vulkan_panfrost.dll。
       系统必须是 ARM64（PROCESSOR_ARCHITECTURE / PROCESSOR_ARCHITEW6432）；System32\vulkan-1.dll 不在只警告
       （Vulkan loader 来自 LunarG Runtime）。
    2. C:\rock5t\gpu\vulkan\ 里已有不同的文件时先备份到 C:\rock5t\gpu\backup\vulkan-<时间>\，再拷包里的 DLL、PDB、JSON、
       build-info.txt、SHA256SUMS、install-vulkan.ps1 过去，拷完逐个核对哈希。DLL 正被进程加载时拷贝会失败：脚本报错停下，
       先关掉 vulkaninfo/vkcube 等 Vulkan 程序再来。
    3. 注册：HKLM\SOFTWARE\Khronos\Vulkan\Drivers 下建值，名 = JSON 的绝对路径 C:\rock5t\gpu\vulkan\panfrost_icd.aarch64.json，
       类型 REG_DWORD，数据 0（0 = 启用；Vulkan loader 的约定）。用 64 位注册表视图（ARM64 与 x64 进程共用，不进 WOW6432Node）。
       同一个键下别的 ICD 不动，只列出来。
    4. 打印结果；全程输出同时写 C:\rock5t\gpu\logs\install-vulkan-<时间>.log。不需要重启：下次启动的 Vulkan 程序就会枚举它
       （设备不在或 gpudiag bringup 没做时，vulkaninfo 会看到 0 个 panfrost 物理设备，那不是安装问题）。
  卸载（-Uninstall）：删上面那个注册表值（键里没有别的值也不删键）；删 C:\rock5t\gpu\vulkan\ 里本脚本装的 6 个文件（DLL 被占用时
    报错停下，注册表值已删、loader 不会再加载它，关掉程序后再跑一次）；不删 backup\、logs\。
  核对（-VerifyOnly）：只读。若 -Pkg 目录里有 SHA256SUMS，先核对包；再按包（没有包时按 C:\rock5t\gpu\vulkan\SHA256SUMS）核对
    已安装文件的哈希；核对注册表值存在且是 REG_DWORD 0；列出 Drivers 键下全部值。有任何不符退出码 1。

.PARAMETER Pkg
  包目录，缺省为本脚本所在目录。
.PARAMETER Uninstall
  卸载（删注册表值和已安装文件）。
.PARAMETER VerifyOnly
  只核对 SHA256 与注册表，不改系统、不要管理员、不写日志文件。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Pkg = $PSScriptRoot,
  [switch]$Uninstall,
  [switch]$VerifyOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'

$GpuRoot  = 'C:\rock5t\gpu'
$VkRoot   = Join-Path $GpuRoot 'vulkan'
$DllName  = 'vulkan_panfrost.dll'
$JsonName = 'panfrost_icd.aarch64.json'
$DllPath  = Join-Path $VkRoot $DllName      # = JSON 里的 library_path
$JsonPath = Join-Path $VkRoot $JsonName     # = 注册表值名
$Files    = @($DllName, 'vulkan_panfrost.pdb', $JsonName, 'build-info.txt', 'SHA256SUMS', 'install-vulkan.ps1')
$Required = @($DllName, $JsonName)
$RegSub   = 'SOFTWARE\Khronos\Vulkan\Drivers'

if ($Uninstall -and $VerifyOnly) { throw '-Uninstall and -VerifyOnly exclude each other' }

$logPath = $null
if (-not $VerifyOnly) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin) { throw 'run as administrator' }
  New-Item -ItemType Directory -Force (Join-Path $GpuRoot 'logs') | Out-Null
  $logPath = Join-Path $GpuRoot "logs\install-vulkan-$ts.log"
}
function Say([string]$s = '') { [Console]::Out.WriteLine($s); [Console]::Out.Flush(); if ($logPath) { [IO.File]::AppendAllText($logPath, $s + "`n", $Utf8) } }
function Sha([string]$p) { (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower() }

# SHA256SUMS → @{ 文件名(小写) = @{ Name; Hash } }
function Read-Sums([string]$path) {
  $m = [ordered]@{}
  foreach ($line in Get-Content -LiteralPath $path) {
    if (-not $line.Trim()) { continue }
    $h, $n = $line.Trim() -split '\s+', 2
    $n = $n.TrimStart('*')
    $m[$n.ToLower()] = @{ Name = $n; Hash = $h.ToLower() }
  }
  return $m
}
# 核对目录里的文件；返回不符的条数
function Test-Dir([string]$dir, $sums, [string]$what) {
  $bad = 0
  foreach ($e in $sums.Values) {
    $f = Join-Path $dir $e.Name
    if (-not (Test-Path -LiteralPath $f)) { Say "  MISSING  $what $($e.Name)"; $bad++; continue }
    if ((Sha $f) -ne $e.Hash) { Say "  MISMATCH $what $($e.Name)"; $bad++; continue }
    Say "  ok       $what $($e.Name)"
  }
  return $bad
}
function Get-PeMachine([string]$path) {
  $b = [IO.File]::ReadAllBytes($path)
  $pe = [BitConverter]::ToInt32($b, 0x3C)
  if ($b[$pe] -ne 0x50 -or $b[$pe + 1] -ne 0x45) { return -1 }
  return [BitConverter]::ToUInt16($b, $pe + 4)
}
function Open-DriversKey([bool]$write) {
  $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry64)
  if ($write) { return $base.CreateSubKey($RegSub, $true) }
  return $base.OpenSubKey($RegSub, $false)
}
function Show-Drivers {
  $k = Open-DriversKey $false
  if (-not $k) { Say "  HKLM\$RegSub does not exist"; return }
  try {
    $names = @($k.GetValueNames())
    if (-not $names) { Say "  HKLM\$RegSub has no values" }
    foreach ($n in $names) { Say ("  HKLM\{0}: '{1}' = {2} ({3})" -f $RegSub, $n, $k.GetValue($n), $k.GetValueKind($n)) }
  } finally { $k.Dispose() }
}

Say "install-vulkan.ps1 $ts  mode=$(if ($Uninstall) { 'uninstall' } elseif ($VerifyOnly) { 'verify' } else { 'install' })  pkg=$Pkg"

# ---- 卸载 ----
if ($Uninstall) {
  Say '=== uninstall'
  $k = Open-DriversKey $true
  try {
    if ($null -ne $k.GetValue($JsonPath, $null)) { $k.DeleteValue($JsonPath); Say "  deleted registry value '$JsonPath'" }
    else { Say "  registry value '$JsonPath' not present" }
  } finally { $k.Dispose() }
  foreach ($n in $Files) {
    $f = Join-Path $VkRoot $n
    if (Test-Path -LiteralPath $f) {
      try { Remove-Item -LiteralPath $f -Force } catch { throw "cannot delete $f (still loaded by a Vulkan program? close it and run -Uninstall again): $_" }
      Say "  deleted $f"
    }
  }
  if ((Test-Path -LiteralPath $VkRoot) -and -not (Get-ChildItem -LiteralPath $VkRoot -Force)) { Remove-Item -LiteralPath $VkRoot; Say "  removed empty $VkRoot" }
  Show-Drivers
  Say 'uninstall done'
  exit 0
}

# ---- 1. 校验包 ----
Say '=== 1. verify the package'
$pkgSums = $null
$pkgSumsPath = Join-Path $Pkg 'SHA256SUMS'
if (Test-Path -LiteralPath $pkgSumsPath) {
  $pkgSums = Read-Sums $pkgSumsPath
  $bad = Test-Dir $Pkg $pkgSums 'pkg'
  foreach ($n in $Required) { if (-not $pkgSums.Contains($n.ToLower())) { Say "  $n not listed in SHA256SUMS"; $bad++ } }
  if ($bad) { if ($VerifyOnly) { Say "package: $bad problem(s)"; $verifyBad = $bad } else { throw "package check failed ($bad)" } }
  else {
    $m = Get-PeMachine (Join-Path $Pkg $DllName)
    if ($m -ne 0xAA64) { throw ('{0} PE machine is 0x{1:X4}, not 0xAA64 (ARM64)' -f $DllName, $m) }
    $j = Get-Content -LiteralPath (Join-Path $Pkg $JsonName) -Raw | ConvertFrom-Json
    if ($j.ICD.library_path -ne $DllPath) { throw "$JsonName library_path is '$($j.ICD.library_path)', expected '$DllPath'" }
    Say ("  {0}: ARM64; {1}: api_version {2}, library_path {3}" -f $DllName, $JsonName, $j.ICD.api_version, $j.ICD.library_path)
  }
} elseif (-not $VerifyOnly) {
  throw "SHA256SUMS not found in $Pkg"
} else {
  Say "  no SHA256SUMS in ${Pkg}: checking the installed files against $VkRoot\SHA256SUMS"
}
$arch = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
if ($arch -ne 'ARM64') { if ($VerifyOnly) { Say "  NOTE: this machine is $arch, not ARM64" } else { throw "this machine is $arch, not ARM64" } }
$loader = Join-Path $env:SystemRoot 'System32\vulkan-1.dll'
if (Test-Path -LiteralPath $loader) { Say "  Vulkan loader: $loader $((Get-Item -LiteralPath $loader).VersionInfo.FileVersion)" }
else { Say "  WARNING: $loader not found (install the LunarG Windows ARM64 Vulkan Runtime)" }

# ---- 只核对 ----
if ($VerifyOnly) {
  $bad = 0
  if (Test-Path variable:verifyBad) { $bad += $verifyBad }
  Say "=== installed files ($VkRoot)"
  $sums = $pkgSums
  if (-not $sums) {
    $instSums = Join-Path $VkRoot 'SHA256SUMS'
    if (Test-Path -LiteralPath $instSums) { $sums = Read-Sums $instSums } else { Say "  $instSums not found"; $bad++ }
  }
  if ($sums) { $bad += Test-Dir $VkRoot $sums 'installed' }
  Say '=== registry'
  $k = Open-DriversKey $false
  $v = $null; $kind = $null
  if ($k) { try { $v = $k.GetValue($JsonPath, $null); if ($null -ne $v) { $kind = $k.GetValueKind($JsonPath) } } finally { $k.Dispose() } }
  if ($null -eq $v) { Say "  MISSING  HKLM\$RegSub '$JsonPath'"; $bad++ }
  elseif ($kind -ne [Microsoft.Win32.RegistryValueKind]::DWord -or $v -ne 0) { Say "  WRONG    HKLM\$RegSub '$JsonPath' = $v ($kind), expected REG_DWORD 0"; $bad++ }
  else { Say "  ok       HKLM\$RegSub '$JsonPath' = 0 (REG_DWORD)" }
  Show-Drivers
  Say "verify: $(if ($bad) { "$bad problem(s)" } else { 'all ok' })"
  exit ([int]($bad -ne 0))
}

# ---- 2. 拷文件 ----
Say "=== 2. copy to $VkRoot"
New-Item -ItemType Directory -Force $VkRoot | Out-Null
$toCopy = @($Files | Where-Object { Test-Path -LiteralPath (Join-Path $Pkg $_) })
$changed = @($toCopy | Where-Object { $d = Join-Path $VkRoot $_; (Test-Path -LiteralPath $d) -and ((Sha $d) -ne (Sha (Join-Path $Pkg $_))) })
if ($changed) {
  $bk = Join-Path $GpuRoot "backup\vulkan-$ts"
  New-Item -ItemType Directory -Force $bk | Out-Null
  foreach ($n in $changed) { Copy-Item -LiteralPath (Join-Path $VkRoot $n) (Join-Path $bk $n) }
  Say "  previous files backed up to $bk ($($changed -join ', '))"
}
foreach ($n in $toCopy) {
  $src = Join-Path $Pkg $n; $dst = Join-Path $VkRoot $n
  if ([IO.Path]::GetFullPath($src) -ieq [IO.Path]::GetFullPath($dst)) { Say "  same file  $n"; continue }
  try { Copy-Item -LiteralPath $src $dst -Force } catch { throw "cannot write $dst (vulkan_panfrost.dll loaded by a running Vulkan program? close it and run again): $_" }
  if ((Sha $dst) -ne (Sha $src)) { throw "copy of $n does not match" }
  Say "  copied     $n"
}

# ---- 3. 注册 ----
Say '=== 3. register the ICD'
$k = Open-DriversKey $true
try {
  $k.SetValue($JsonPath, 0, [Microsoft.Win32.RegistryValueKind]::DWord)
  Say "  HKLM\$RegSub '$JsonPath' = 0 (REG_DWORD)"
} finally { $k.Dispose() }
Show-Drivers

# ---- 4. 结果 ----
Say '=== done'
Say "  $DllPath  sha256 $(Sha $DllPath)"
Say '  no reboot needed. Next: as administrator, gpudiag bringup (if not done since boot), then vulkaninfo --summary.'
Say "  check later: pwsh -NoProfile -File $VkRoot\install-vulkan.ps1 -VerifyOnly"
exit 0
