# build-usbc.ps1：构建连接器驱动 rk3588usbc（ARM64 Release，/W4 /WX，0 警告），写版本头 usbc\usbcversion.h，
#   用 CN=ROCK5T local driver test 测试签名，再打包到 out\usbc-<yyyyMMdd-HHmmss>\（.sys、盖章的 .inf、.cat、
#   rock5t-driver-test.cer、SHA256SUMS、usbcdiag.ps1）。中间产物在 usbc\build\，不进版本管理。不碰开发板、不安装、不下载。
#   工程文件照 rk3588tsadc：MSBuild ARM64 Release /p:SignMode=Off，WDK 与 SDK 取 ..\if_re\packages 里的 NuGet 包。
#   INF 的 DriverVer 每次出包按出包时刻改写：两包版本相同时 pnputil 认为已是最新，换不掉板上的旧 .sys。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  构建并打包连接器驱动 rk3588usbc（电脑上，ARM64 交叉编译；不碰板子）。

.DESCRIPTION
  1. 按出包时刻定版本号（0.<时>.<分>.<秒>），写进生成的头 usbc\usbcversion.h；内容不变时不写文件。
     驱动报告的版本（日志的 init: 行与 USBC_STATE.DriverVersion）与 .rc 的版本资源都取这一份。
  2. 64 位 MSBuild 编 usbc\rk3588usbc.vcxproj /t:Rebuild /p:Configuration=Release /p:Platform=ARM64
     /p:SignMode=Off /p:SpectreMitigation=false，日志 usbc\build\build-arm64.log。
     编译选项 /W4 /WX（rk3588usbc.vcxproj 的 TreatWarningAsError），日志里出现任何 warning 即失败。
  3. 取证书 CN=ROCK5T local driver test，导出 rock5t-driver-test.cer。
  4. 建 out\usbc-<时间>\，拷 .sys 与 .inf；包里的 INF 按前一天的日期与本次版本号重写 DriverVer 一行
     （与 tools\build.ps1 给 GPU 驱动盖章的做法相同），过 infverif /w（通用驱动的要求，日志 build\infverif.txt），
     signtool 签 .sys，inf2cat /os:Server10_arm64 出 .cat，
     signtool 签 .cat，写 SHA256SUMS，拷 tools\usbcdiag.ps1。
  5. 最后一行打印输出目录，供回执引用。
  6. 第 1～4 步结束后（含失败退出），版本头写回提交的缺省内容（版本 1.0.0.0），工作树不留改动。
     写回本身失败时写一行警告（版本头路径与原因）：第 1～4 步已失败时保留这几步的错误；第 1～4 步成功时以失败退出。
     第 5 步的输出目录在写回成功之后才打印。

.PARAMETER KeepBuild
  保留上一次的 usbc\build\ 内容（缺省也保留：/t:Rebuild 会自己覆盖产物与日志）。
#>
[CmdletBinding(PositionalBinding = $false)]
param(
  [switch]$KeepBuild
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
# NuGet 包根优先读环境变量 RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages（写法同 tools\build.ps1）。
$pkgs = if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath("$root\..\if_re\packages") }
# 会话里可能有多份大小写不同的 Path/PATH；MSBuild 把它们拷进子进程时会报 MSB6001，先合并成一份（同 test\run-core.ps1）。
. (Join-Path $PSScriptRoot 'env-dedup.ps1')
Merge-DuplicateEnvironment
# 版本头写回（Restore-VersionHeader），与 tools\build-regpeek.ps1 共用。
. (Join-Path $PSScriptRoot 'lib\version-header.ps1')
$project = "$root\usbc\rk3588usbc.vcxproj"
# 必须是 64 位 MSBuild；工作区的 path 变量有多份，不靠 PATH 查找。
$msbuild = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe'
$signtool = "$pkgs\Microsoft.Windows.SDK.CPP.10.0.26100.1\c\bin\10.0.26100.0\x64\signtool.exe"
$inf2cat = "$pkgs\Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\bin\10.0.26100.0\x86\inf2cat.exe"
$infverif = "$pkgs\Microsoft.Windows.WDK.x64.10.0.26100.6584\c\tools\10.0.26100.0\x64\infverif.exe"   # x64 主机版，与 tools\build.ps1 同一份
$buildDir = "$root\usbc\build"
$log = "$buildDir\build-arm64.log"
$certSubject = 'CN=ROCK5T local driver test'
$utf8 = [Text.UTF8Encoding]::new($false)

# ---- 版本号与盖章（纯函数：不读文件、不碰构建目录；tools\test\test-tools.ps1 直接喂输入） -----------------------------
# 版本号 0.<时>.<分>.<秒>，出包时刻的本地时间。日期写在 INF 的 DriverVer 日期字段里，两处合起来每次出包都不同，
# 同一天里后出的包更大（pnputil 按 DriverVer 比较新旧）。四段各不超过 255：诊断接口的 USBC_STATE.DriverVersion
# 每段占 8 位（0xMMmmrrbb），超了装不进状态结构，所以不用 tools\build.ps1 给 GPU 驱动的那套 <WDDM>.0.<月日>.<时分>
# （月日与时分都超过 255）。秒这一段是为了同一分钟内出两次包也不撞版本。
function Get-DriverVersion([datetime]$Now) {
  return '0.{0}.{1}.{2}' -f $Now.Hour, $Now.Minute, $Now.Second
}

# 版本头（纯函数）：内容只由版本号决定。每次出包都写一次，内容不变时不写文件——文件一写，包含它的 device.c、
# diag.c 与 rk3588usbc.rc 都要重编。头文件由 .rc 包含，所以注释与内容保持 ASCII。
function Get-VersionHeaderText([string]$Version) {
  $v = $Version.Split('.')
  $packed = '0x{0:X2}{1:X2}{2:X2}{3:X2}u' -f [int]$v[0], [int]$v[1], [int]$v[2], [int]$v[3]
  return (@(
    '/* usbcversion.h: version of rk3588usbc.sys, written by tools\build-usbc.ps1 for every package.',
    '   The comments in this file are intentionally in English: rk3588usbc.rc includes this header and',
    '   .rc files stay ASCII.',
    '   This header is the single place the version lives: build-usbc.ps1 writes it, stamps the same four',
    '   numbers into the DriverVer line of the package INF, and the driver reports them (the "init:" log',
    '   line and USBC_STATE.DriverVersion). The .rc version resource takes the four numbers and',
    '   USBC_VER_STRING from here. Sources compiled without the script (the host unit test',
    '   test/hosttest_usbc.c) use the default in usbc/usbc_ioctl.h instead. */',
    '// SPDX-License-Identifier: MIT',
    '// Copyright (c) 2026 Meari',
    '#ifndef USBC_VERSION_H',
    '#define USBC_VERSION_H',
    '',
    "#define USBC_VER_A    $($v[0])",
    "#define USBC_VER_B    $($v[1])",
    "#define USBC_VER_C    $($v[2])",
    "#define USBC_VER_D    $($v[3])",
    ('#define USBC_VER_STRING  "' + $Version + '"'),
    "#define USBC_DRIVER_VERSION $packed",
    '',
    '#endif /* USBC_VERSION_H */'
  ) -join "`n") + "`n"
}

# INF 盖章（纯函数）：只改写 DriverVer 一行。找不到或不只一行时抛错，不出没盖章的包（两包 DriverVer 相同时
# pnputil 回 "Driver package is up-to-date"，板上换不掉旧 .sys）。
function Get-StampedInfText([string]$Text, [string]$DriverVer) {
  $line = "DriverVer   = $DriverVer"
  $count = [regex]::Matches($Text, '(?m)^DriverVer\s*=.*$').Count
  if ($count -ne 1) { throw "INF must have exactly one DriverVer line (found $count)" }
  return [regex]::Replace($Text, '(?m)^DriverVer\s*=.*$', $line)
}

# 内容不变时不写文件：一写，包含它的源文件就要重编。比较时两边都不计换行的差别。
function Save-TextIfChanged([string]$Path, [string]$Text) {
  if (Test-Path -LiteralPath $Path) {
    $old = [IO.File]::ReadAllText($Path)
    if (($old -replace "`r`n", "`n") -eq ($Text -replace "`r`n", "`n")) { return }
  }
  [IO.File]::WriteAllText($Path, $Text, $utf8)
}

$now = Get-Date
$stamp = $now.ToString('yyyyMMdd-HHmmss')
$version = Get-DriverVersion $now
# 日期取前一天：inf2cat 按 UTC 比较，日本时间 0–9 点的当天日期会被判成未来（同 tools\build.ps1）。
$driverVer = $now.AddDays(-1).ToString('MM/dd/yyyy', [Globalization.CultureInfo]::InvariantCulture) + ",$version"
$versionHeader = "$root\usbc\usbcversion.h"
# 版本头纳入版本管理，提交的是缺省版本 1.0.0.0 的内容。出包时写进本次版本号，编译与签名结束后（含失败退出）
# 用同一个纯函数写回缺省内容，工作树保持干净（出包流程要求打包工作树干净）；写回的内容与提交的文件逐字节相同，
# 由 tools\test\test-tools.ps1 核对。包里的 .sys 在编译时已取到本次版本号、INF 已盖章，写回不影响包。
# 不用 git 恢复：没有 git 的环境也能运行本脚本。
$defaultHeaderVersion = '1.0.0.0'
# 写回时照用检出时的换行（core.autocrlf 为 true 时检出的是 CRLF）：换行不同则文件大小不同，git status 只凭大小
# 与索引里记的不同就判为已修改，不再比较内容。
$headerNewline = if ((Test-Path -LiteralPath $versionHeader) -and [IO.File]::ReadAllText($versionHeader).Contains("`r`n")) { "`r`n" } else { "`n" }

foreach ($tool in @($msbuild, $signtool, $inf2cat, $infverif, $project)) {
  if (-not (Test-Path -LiteralPath $tool)) { throw "not found: $tool" }
}
$env:VSLANG = '1033'
New-Item -ItemType Directory -Force $buildDir | Out-Null

# 编译与签名都在 try 里：不论成功还是失败退出，finally 都把版本头写回缺省内容（见 $defaultHeaderVersion 的说明）。
# $packaged 只在 try 走到末尾时为真；写回失败时 Restore-VersionHeader 按它决定只警告（保留 try 里抛出的错误）还是抛错。
$packaged = $false
try {
  # ---- 0. 版本头 -------------------------------------------------------------------------------------------------------
  Save-TextIfChanged $versionHeader (Get-VersionHeaderText $version)
  [Console]::WriteLine("rk3588usbc $version ($stamp)")

  # ---- 1. 构建 ---------------------------------------------------------------------------------------------------------
  & $msbuild $project /t:Rebuild /p:Configuration=Release /p:Platform=ARM64 /p:SignMode=Off /p:SpectreMitigation=false `
    /nologo /v:minimal "/flp:LogFile=$log;Verbosity=normal;Encoding=UTF-8"
  $buildExit = $LASTEXITCODE
  $hits = @()
  if (Test-Path -LiteralPath $log) {
    $hits = @(Get-Content -LiteralPath $log | Where-Object { $_ -match ': (warning|error) [A-Z]+\d+' })
  }
  if ($buildExit -ne 0 -or $hits.Count -ne 0) {
    $hits | ForEach-Object { $_.Trim() }
    throw "build failed (exit $buildExit, $($hits.Count) warnings/errors; log $log)"
  }
  $sys = "$buildDir\ARM64\Release\rk3588usbc.sys"
  if (-not (Test-Path -LiteralPath $sys)) { throw "driver binary not found: $sys" }
  [Console]::WriteLine("build: ok (0 errors, 0 warnings), $sys")

  # ---- 2. 打包与签名 ---------------------------------------------------------------------------------------------------
  $cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object Subject -eq $certSubject | Select-Object -First 1
  if (-not $cert) { throw "test certificate not found: $certSubject" }
  $out = "$root\out\usbc-" + $stamp
  New-Item -ItemType Directory -Force $out | Out-Null
  Copy-Item $sys, "$PSScriptRoot\usbcdiag.ps1" $out
  $stampedInf = Get-StampedInfText ([IO.File]::ReadAllText("$root\usbc\rk3588usbc.inf")) $driverVer
  if ($stampedInf -match '[^\x00-\x7F]') { throw "$root\usbc\rk3588usbc.inf must stay ASCII" }
  [IO.File]::WriteAllText("$out\rk3588usbc.inf", $stampedInf, [Text.Encoding]::ASCII)
  [Console]::WriteLine("=== inf (usbc): DriverVer   = $driverVer")
  # 本项目的 INF 过通用驱动的要求。日志与编译日志同放构建目录；不出包时不写。
  $iv = @(& $infverif /w /v "$out\rk3588usbc.inf" 2>&1 | ForEach-Object { "$_" })
  $ivExit = $LASTEXITCODE
  [IO.File]::WriteAllLines("$buildDir\infverif.txt", [string[]]$iv, $utf8)
  $iv | Where-Object { $_ -match 'ERROR|WARNING|INF is' } | ForEach-Object { [Console]::WriteLine("  $_") }
  if ($ivExit) { throw "infverif failed (exit $ivExit), see $buildDir\infverif.txt" }
  Export-Certificate -Cert $cert -FilePath "$out\rock5t-driver-test.cer" | Out-Null

  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My "$out\rk3588usbc.sys"
  if ($LASTEXITCODE) { throw "signtool (sys) failed ($LASTEXITCODE)" }
  & $inf2cat /os:Server10_arm64 /driver:$out | Select-Object -Last 3
  if ($LASTEXITCODE) { throw "inf2cat failed ($LASTEXITCODE)" }
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My "$out\rk3588usbc.cat"
  if ($LASTEXITCODE) { throw "signtool (cat) failed ($LASTEXITCODE)" }
  $usbcBtOut = "$root\out\board-tools"
  & pwsh -NoProfile -File "$PSScriptRoot\build-board-tools.ps1" -OutDir $usbcBtOut -Tools 'usbcdiag' | Out-Null
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath "$usbcBtOut\usbcdiag.native.dll")) {
    throw "build-board-tools.ps1 (usbcdiag) failed (exit $LASTEXITCODE)"
  }
  Copy-Item "$usbcBtOut\usbcdiag.native.dll" $out

  Get-FileHash "$out\*" | ForEach-Object { '{0}  {1}' -f $_.Hash.ToLower(), (Split-Path $_.Path -Leaf) } | Set-Content "$out\SHA256SUMS"
  Get-Content "$out\SHA256SUMS"
  $packaged = $true
} finally {
  Restore-VersionHeader $versionHeader ((Get-VersionHeaderText $defaultHeaderVersion).Replace("`n", $headerNewline)) $packaged
}
"output: $out"
