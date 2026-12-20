# build-regpeek.ps1：构建只读寄存器读取驱动 rk3588regpeek（ARM64 Release，/W4 /WX，0 警告），写版本头
#   regpeek\regpeekversion.h，用 CN=ROCK5T local driver test 测试签名，再打包到 out\regpeek-<yyyyMMdd-HHmmss>\
#   （.sys、盖章的 .inf、.cat、rock5t-driver-test.cer、devgen.exe、install-regpeek.ps1、uninstall-regpeek.ps1、
#   regpeek.ps1、SHA256SUMS）。中间产物在 regpeek\build\，不进版本管理。不碰开发板、不安装、不下载。
#   工程文件、编译选项、签名与打包照 usbc\ 与 tools\build-usbc.ps1；devgen.exe 取 WDK ARM64 包的同一份（照 idd\build.ps1）。
#   INF 的 DriverVer 每次出包按出包时刻改写：两包版本相同时 pnputil 认为已是最新，换不掉板上装着的旧 .sys。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  构建并打包只读寄存器读取驱动 rk3588regpeek（电脑上，ARM64 交叉编译；不碰板子）。

.DESCRIPTION
  1. 按出包时刻定版本号（0.<时>.<分>.<秒>），写进生成的头 regpeek\regpeekversion.h；内容不变时不写文件。
     .rc 的版本资源取这一份。
  2. 64 位 MSBuild 编 regpeek\rk3588regpeek.vcxproj /t:Rebuild /p:Configuration=Release /p:Platform=ARM64
     /p:SignMode=Off /p:SpectreMitigation=false，日志 regpeek\build\build-arm64.log。
     编译选项 /W4 /WX（rk3588regpeek.vcxproj 的 TreatWarningAsError），日志里出现任何 warning 即失败。
  3. 取证书 CN=ROCK5T local driver test，导出 rock5t-driver-test.cer。
  4. 建 out\regpeek-<时间>\，拷 .sys 与 .inf；包里的 INF 按前一天的日期与本次版本号重写 DriverVer 一行
     （与 tools\build.ps1 给 GPU 驱动盖章的做法相同），过 infverif /w（通用驱动的要求，日志 build\infverif.txt），
     signtool 签 .sys，inf2cat /os:Server10_arm64 出 .cat，
     signtool 签 .cat，核对两个签名，拷 devgen.exe 与三个脚本，写 SHA256SUMS。
  5. 最后一行打印输出目录，供回执引用。
  6. 第 1～4 步结束后（含失败退出），版本头写回提交的缺省内容（版本 1.0.0.0），工作树不留改动。
     写回本身失败时写一行警告（版本头路径与原因）：第 1～4 步已失败时保留这几步的错误；第 1～4 步成功时以失败退出。
     第 5 步的输出目录在写回成功之后才打印。
#>
[CmdletBinding(PositionalBinding = $false)]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
# NuGet 包根优先读环境变量 RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages（写法同 tools\build.ps1）。
$pkgs = if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath("$root\..\if_re\packages") }
# 会话里可能有多份大小写不同的 Path/PATH；MSBuild 把它们拷进子进程时会报 MSB6001，先合并成一份（同 test\run-core.ps1）。
. (Join-Path $PSScriptRoot 'env-dedup.ps1')
Merge-DuplicateEnvironment
# 版本头写回（Restore-VersionHeader），与 tools\build-usbc.ps1 共用。
. (Join-Path $PSScriptRoot 'lib\version-header.ps1')
$project = "$root\regpeek\rk3588regpeek.vcxproj"
# 必须是 64 位 MSBuild；工作区的 path 变量有多份，不靠 PATH 查找。
$msbuild = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe'
$signtool = "$pkgs\Microsoft.Windows.SDK.CPP.10.0.26100.1\c\bin\10.0.26100.0\x64\signtool.exe"
$inf2cat = "$pkgs\Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\bin\10.0.26100.0\x86\inf2cat.exe"
$infverif = "$pkgs\Microsoft.Windows.WDK.x64.10.0.26100.6584\c\tools\10.0.26100.0\x64\infverif.exe"   # x64 主机版，与 tools\build.ps1 同一份
$devgen = "$pkgs\Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\tools\10.0.26100.0\ARM64\devgen.exe"
$buildDir = "$root\regpeek\build"
$log = "$buildDir\build-arm64.log"
$certSubject = 'CN=ROCK5T local driver test'
$utf8 = [Text.UTF8Encoding]::new($false)

# ---- 版本号与盖章（纯函数：不读文件、不碰构建目录；tools\test\test-tools.ps1 直接喂输入） -----------------------------
# 版本号 0.<时>.<分>.<秒>，出包时刻的本地时间。日期写在 INF 的 DriverVer 日期字段里，两处合起来每次出包都不同，
# 同一天里后出的包更大（pnputil 按 DriverVer 比较新旧）。四段各不超过 255：诊断接口的 DriverVersion 每段占 8 位
# （0xMMmmrrbb，连接器驱动用；两个包的版本规则相同），所以不用 tools\build.ps1 的那套 <WDDM>.0.<月日>.<时分>
# （月日与时分都超过 255）。秒这一段是为了同一分钟内出两次包也不撞版本。
function Get-DriverVersion([datetime]$Now) {
  return '0.{0}.{1}.{2}' -f $Now.Hour, $Now.Minute, $Now.Second
}

# 版本头（纯函数）：内容只由版本号决定。每次出包都写一次，内容不变时不写文件——文件一写，包含它的
# rk3588regpeek.rc 就要重编。头文件由 .rc 包含，所以注释与内容保持 ASCII。
function Get-VersionHeaderText([string]$Version) {
  $v = $Version.Split('.')
  $packed = '0x{0:X2}{1:X2}{2:X2}{3:X2}u' -f [int]$v[0], [int]$v[1], [int]$v[2], [int]$v[3]
  return (@(
    '/* regpeekversion.h: version of rk3588regpeek.sys, written by tools\build-regpeek.ps1 for every package.',
    '   The comments in this file are intentionally in English: rk3588regpeek.rc includes this header and',
    '   .rc files stay ASCII.',
    '   This header is the single place the version lives: build-regpeek.ps1 writes it and stamps the same',
    '   four numbers into the DriverVer line of the package INF. The .rc version resource takes the four',
    '   numbers and REGPEEK_VER_STRING from here. Sources compiled without the script use the default',
    '   in regpeek/regpeek_ioctl.h. */',
    '// SPDX-License-Identifier: MIT',
    '// Copyright (c) 2026 Meari',
    '#ifndef REGPEEK_VERSION_H',
    '#define REGPEEK_VERSION_H',
    '',
    "#define REGPEEK_VER_A    $($v[0])",
    "#define REGPEEK_VER_B    $($v[1])",
    "#define REGPEEK_VER_C    $($v[2])",
    "#define REGPEEK_VER_D    $($v[3])",
    ('#define REGPEEK_VER_STRING  "' + $Version + '"'),
    "#define REGPEEK_DRIVER_VERSION $packed",
    '',
    '#endif /* REGPEEK_VERSION_H */'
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
$versionHeader = "$root\regpeek\regpeekversion.h"
# 版本头纳入版本管理，提交的是缺省版本 1.0.0.0 的内容。出包时写进本次版本号，编译与签名结束后（含失败退出）
# 用同一个纯函数写回缺省内容，工作树保持干净（出包流程要求打包工作树干净）；写回的内容与提交的文件逐字节相同，
# 由 tools\test\test-tools.ps1 核对。包里的 .sys 在编译时已取到本次版本号、INF 已盖章，写回不影响包。
# 不用 git 恢复：没有 git 的环境也能运行本脚本。
$defaultHeaderVersion = '1.0.0.0'
# 写回时照用检出时的换行（core.autocrlf 为 true 时检出的是 CRLF）：换行不同则文件大小不同，git status 只凭大小
# 与索引里记的不同就判为已修改，不再比较内容。
$headerNewline = if ((Test-Path -LiteralPath $versionHeader) -and [IO.File]::ReadAllText($versionHeader).Contains("`r`n")) { "`r`n" } else { "`n" }

foreach ($tool in @($msbuild, $signtool, $inf2cat, $infverif, $devgen, $project)) {
  if (-not (Test-Path -LiteralPath $tool)) { throw "not found: $tool" }
}
# INF 与 .rc 按项目规则保持 ASCII：注释是英文，文件里不能有多字节字符。
foreach ($textFile in "$root\regpeek\rk3588regpeek.inf", "$root\regpeek\rk3588regpeek.rc") {
  $bytes = [IO.File]::ReadAllBytes($textFile)
  if (@($bytes | Where-Object { $_ -gt 0x7F }).Count -ne 0) {
    throw "$textFile must stay ASCII (INF and .rc files keep English comments)"
  }
}

$env:VSLANG = '1033'
New-Item -ItemType Directory -Force $buildDir | Out-Null

# 编译与签名都在 try 里：不论成功还是失败退出，finally 都把版本头写回缺省内容（见 $defaultHeaderVersion 的说明）。
# $packaged 只在 try 走到末尾时为真；写回失败时 Restore-VersionHeader 按它决定只警告（保留 try 里抛出的错误）还是抛错。
$packaged = $false
try {
  # ---- 0. 版本头 -------------------------------------------------------------------------------------------------------
  Save-TextIfChanged $versionHeader (Get-VersionHeaderText $version)
  [Console]::WriteLine("rk3588regpeek $version ($stamp)")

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
  $sys = "$buildDir\ARM64\Release\rk3588regpeek.sys"
  if (-not (Test-Path -LiteralPath $sys)) { throw "driver binary not found: $sys" }
  [Console]::WriteLine("build: ok (0 errors, 0 warnings), $sys")

  # ---- 2. 打包与签名 ---------------------------------------------------------------------------------------------------
  $cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object Subject -eq $certSubject | Select-Object -First 1
  if (-not $cert) { throw "test certificate not found: $certSubject" }
  $out = "$root\out\regpeek-" + $stamp
  New-Item -ItemType Directory -Force $out | Out-Null
  Copy-Item $sys $out
  $stampedInf = Get-StampedInfText ([IO.File]::ReadAllText("$root\regpeek\rk3588regpeek.inf")) $driverVer
  if ($stampedInf -match '[^\x00-\x7F]') { throw "$root\regpeek\rk3588regpeek.inf must stay ASCII" }
  [IO.File]::WriteAllText("$out\rk3588regpeek.inf", $stampedInf, [Text.Encoding]::ASCII)
  [Console]::WriteLine("=== inf (regpeek): DriverVer   = $driverVer")
  # 本项目的 INF 过通用驱动的要求。日志与编译日志同放构建目录；不出包时不写。
  $iv = @(& $infverif /w /v "$out\rk3588regpeek.inf" 2>&1 | ForEach-Object { "$_" })
  $ivExit = $LASTEXITCODE
  [IO.File]::WriteAllLines("$buildDir\infverif.txt", [string[]]$iv, $utf8)
  $iv | Where-Object { $_ -match 'ERROR|WARNING|INF is' } | ForEach-Object { [Console]::WriteLine("  $_") }
  if ($ivExit) { throw "infverif failed (exit $ivExit), see $buildDir\infverif.txt" }
  Copy-Item "$PSScriptRoot\regpeek.ps1", "$PSScriptRoot\install-regpeek.ps1", "$PSScriptRoot\uninstall-regpeek.ps1" $out
  Copy-Item $devgen $out
  Export-Certificate -Cert $cert -FilePath "$out\rock5t-driver-test.cer" | Out-Null

  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My "$out\rk3588regpeek.sys"
  if ($LASTEXITCODE) { throw "signtool (sys) failed ($LASTEXITCODE)" }
  & $inf2cat /os:Server10_arm64 /driver:$out | Select-Object -Last 3
  if ($LASTEXITCODE) { throw "inf2cat failed ($LASTEXITCODE)" }
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My "$out\rk3588regpeek.cat"
  if ($LASTEXITCODE) { throw "signtool (cat) failed ($LASTEXITCODE)" }
  foreach ($name in 'rk3588regpeek.sys', 'rk3588regpeek.cat') {
    $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $out $name)
    if ($null -eq $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint) {
      throw "$name is not signed by $certSubject"
    }
    [Console]::WriteLine("  $name signed by $($sig.SignerCertificate.Subject) (local status: $($sig.Status))")
  }

  # ---- 3. 哈希表 -------------------------------------------------------------------------------------------------------
  $sums = Get-ChildItem -LiteralPath $out -File | Where-Object Name -ne 'SHA256SUMS' | Sort-Object Name |
    ForEach-Object { '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower(), $_.Name }
  [IO.File]::WriteAllLines("$out\SHA256SUMS", [string[]]$sums, $utf8)
  $sums | ForEach-Object { [Console]::WriteLine($_) }
  $packaged = $true
} finally {
  Restore-VersionHeader $versionHeader ((Get-VersionHeaderText $defaultHeaderVersion).Replace("`n", $headerNewline)) $packaged
}
"output: $out"
