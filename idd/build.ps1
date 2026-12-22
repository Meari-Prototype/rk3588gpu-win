# build.ps1：电脑上编译 rk3588idd（内置虚拟显示器驱动，ARM64 Release，/W4 /WX），
#   生成驱动包到 idd\out\<时间>\：idd\{dll + 两份盖章 INF（组件驱动 + 扩展 INF）+ 两份签名 cat}、
#   install-idd.ps1 / uninstall-idd.ps1 / ccd-topo.ps1 / vmon-config.ps1 / vmon-log.ps1、
#   rock5t-driver-test.cer、build-info.txt、SHA256SUMS。工具路径、盖章 / 签名 / inf2cat / infverif
#   用法照 tools\build.ps1（只读参照，不改它）。不改动开发板、不下载、不安装。
#   tools\build.ps1 以同一 -Version 调本脚本，把输出整包拷进 GPU 整包的 idd\（本脚本自己不变，最后一行
#   "output: <目录>" 是 tools\build.ps1 找输出的依据，别改格式）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-CFG-INST
<#
.SYNOPSIS
  idd\ 生成驱动包（MSBuild ARM64 Release → infverif → signtool → inf2cat → 签 cat）。

.DESCRIPTION
  MSBuild 缺省增量（/t:Build）：idd\build\ARM64\Release\ 里已有的目标文件只在源文件或编译参数变了时重编。
  -Clean 改用 /t:Rebuild 全量重编。MSBuild 之前取全机构建名额（tools\lib\build-queue.ps1），编完释放；
  由 tools\build.ps1 调用时沿用它已取得的名额。

.PARAMETER Version
  a.b.c.d，各段 ≤ 65535；缺省 0.0.<MMdd>.<HHmm>。只写进 INF 的 DriverVer，不传给 MSBuild。
.PARAMETER Clean
  MSBuild 用 /t:Rebuild 全量重编。
.PARAMETER CertSubject
  签名用的测试证书主题，缺省为日常开发包的证书。tools\build.ps1 传入整包使用的主题，发布包因此整包使用同一张证书。

.EXAMPLE
  pwsh -NoProfile -File .\idd\build.ps1
#>
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Version,
  [switch]$Clean,
  [string]$CertSubject = 'CN=ROCK5T local driver test'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))          # gpu-win
$idd  = $PSScriptRoot
# NuGet 包根优先读环境变量 RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages（写法同 tools\build.ps1）。
$pkgs = if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath((Join-Path $root '..\if_re\packages')) }
$msbuild  = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe'  # 必须 64 位
$signtool = "$pkgs\Microsoft.Windows.SDK.CPP.10.0.26100.1\c\bin\10.0.26100.0\x64\signtool.exe"
$inf2cat  = "$pkgs\Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\bin\10.0.26100.0\x86\inf2cat.exe"
$infverif = "$pkgs\Microsoft.Windows.WDK.x64.10.0.26100.6584\c\tools\10.0.26100.0\x64\infverif.exe"   # x64 主机版（ARM64 包里只有 ARM64 版）
$utf8 = [Text.UTF8Encoding]::new($false)

$now = Get-Date
$stamp = $now.ToString('yyyyMMdd-HHmmss')
if (-not $Version) { $Version = '0.0.{0}.{1}' -f [int]$now.ToString('MMdd'), [int]$now.ToString('HHmm') }
$parts = $Version.Split('.')
if ($parts.Count -ne 4 -or ($parts | Where-Object { $_ -notmatch '^\d+$' -or [int64]$_ -gt 65535 })) { throw "bad -Version '$Version' (a.b.c.d, each <= 65535)" }

$logDir = Join-Path $idd "out\logs\$stamp"
$out = Join-Path $idd "out\$stamp"
New-Item -ItemType Directory -Force $logDir | Out-Null
$console = [Collections.Generic.List[string]]::new()
function Say([string]$s) { $console.Add($s); [Console]::WriteLine($s) }
function Save-Console { [IO.File]::WriteAllLines((Join-Path $logDir 'build.txt'), [string[]]$console, $utf8) }
function Fail([string]$s) { Say "FAILED: $s"; Save-Console; throw $s }
# infverif 的模式表（纯函数；tools\build.ps1 与 idd\build.ps1 各有一份逐字相同的副本，改一处要同时改另一处）。
# 本项目的 INF 一律按通用驱动的要求核对（声明式与驱动包隔离）；社区驱动的 INF 归上游，它们把 .sys 装进
# DIRID 12，/w 报 1322，改用缺省模式。表外的名字直接报错，新加的 INF 不会悄悄按缺省模式核对。
function Get-InfVerifMode([string]$InfName) {
  $project = @('/w', '/v')
  $why = 'Windows Driver requirements (declarative and driver package isolation)'
  switch ([IO.Path]::GetFileName($InfName).ToLowerInvariant()) {
    'rk3588gpu.inf'       { return @{ Args = $project; Reason = $why } }
    'rk3588gpu-mcdm.inf'  { return @{ Args = $project; Reason = $why } }
    'rk3588hdmirx.inf'    { return @{ Args = $project; Reason = $why } }
    'rk3588hdmirxaud.inf' { return @{ Args = $project; Reason = $why } }
    'rk3588idd.inf'       { return @{ Args = $project; Reason = $why } }
    'rk3588idd-ext.inf'   { return @{ Args = $project; Reason = $why } }
    'rk3588usbc.inf'      { return @{ Args = $project; Reason = $why } }
    'rk3588regpeek.inf'   { return @{ Args = $project; Reason = $why } }
    'pl330dma.inf'        { return @{ Args = @('/v'); Reason = 'third-party community driver: its INF copies pl330dma.sys to DIRID 12 (1322 under /w)' } }
    'rk3xi2c.inf'         { return @{ Args = @('/v'); Reason = 'third-party community driver: its INF copies rk3xi2c.sys to DIRID 12 (1322 under /w)' } }
    default { throw "no infverif mode for '$InfName' (add it to Get-InfVerifMode)" }
  }
}
foreach ($t in $msbuild, $signtool, $inf2cat, $infverif) { if (-not (Test-Path -LiteralPath $t)) { Fail "tool not found: $t" } }

Say "rk3588idd build $Version ($stamp, IddCx 1.10 target / 1.4 minimum)"
Say "root    $root"
Say "logs    $logDir"

# ---- 1. MSBuild（ARM64 Release） ------------------------------------------------------------------------------------
# 缺省增量（/t:Build），-Clean 全量（/t:Rebuild）。全机构建名额只在 MSBuild 期间持有，Fail 抛出时由 finally 释放。
$env:VSLANG = '1033'
$msLog = Join-Path $logDir 'build-arm64.log'
$dll = Join-Path $idd 'build\ARM64\Release\rk3588idd.dll'
$msTarget = if ($Clean) { 'Rebuild' } else { 'Build' }
$cpuHelper = Join-Path $root 'tools\lib\cpu-affinity.ps1'
if (Test-Path -LiteralPath $cpuHelper -PathType Leaf) { . $cpuHelper; $null = Set-GpuWinCpuPolicy 'all' }
. (Join-Path $root 'tools\lib\build-queue.ps1')
$queue = Enter-BuildQueue 'idd\build.ps1'
try {
  Say "=== msbuild (rk3588idd, ARM64 Release, $msTarget)"
  & $msbuild (Join-Path $idd 'rk3588idd.vcxproj') "/t:$msTarget" '/m' '/p:MultiProcessorCompilation=true' /p:Configuration=Release /p:Platform=ARM64 /p:SignMode=Off `
    /p:SpectreMitigation=false '/nologo' '/v:minimal' "/flp:LogFile=$msLog;Verbosity=normal;Encoding=UTF-8" |
    ForEach-Object { Say "  $_" }
  $msExit = $LASTEXITCODE
} finally {
  Exit-BuildQueue $queue
}
$diag = @(Select-String -LiteralPath $msLog -Pattern '\b(warning|error) [A-Z]+\d+' | ForEach-Object { $_.Line.Trim() })
if ($msExit -ne 0 -or $diag.Count -ne 0) {
  $diag | ForEach-Object { Say "  $_" }
  Fail "msbuild exit $msExit, $($diag.Count) warning/error lines (see $msLog)"
}
if (-not (Test-Path -LiteralPath $dll)) { Fail "msbuild ok but dll not found: $dll" }
Say "  msbuild ok: 0 errors, 0 warnings -> $dll"

# ---- 2. 打包目录 + 两份 INF 盖章 + infverif ------------------------------------------------------------------------
New-Item -ItemType Directory $out | Out-Null
$drvDir = Join-Path $out 'idd'
New-Item -ItemType Directory $drvDir | Out-Null
Copy-Item -LiteralPath $dll $drvDir
$driverVerDate = $now.AddDays(-1).ToString('MM/dd/yyyy', [Globalization.CultureInfo]::InvariantCulture)
# 组件驱动 INF 与扩展 INF 一起盖章、同版本：两份 INF 是同一个包的两次发布，版本号必须一致。
$ivWarn = 0
foreach ($infName in 'rk3588idd.inf', 'rk3588idd-ext.inf') {
  $infText = [IO.File]::ReadAllText((Join-Path $idd $infName), [Text.Encoding]::ASCII)
  $infStamped = [regex]::Replace($infText, '(?m)^DriverVer\s*=.*$', "DriverVer   = $driverVerDate,$Version")
  if ($infStamped -eq $infText -and $infText -notmatch [regex]::Escape("DriverVer   = $driverVerDate,$Version")) { Fail "DriverVer line not found in $infName" }
  if ($infStamped -match '[^\x00-\x7F]') { Fail "$infName must stay ASCII" }
  [IO.File]::WriteAllText((Join-Path $drvDir $infName), $infStamped, [Text.Encoding]::ASCII)
  Say "=== inf: $infName DriverVer = $driverVerDate,$Version"
  # 两份 INF 都是本项目自己的，按模式表用 /w /v 核对；日志第一行写模式与理由，屏幕只打印三类行。有任何 WARNING
  # 行即停（infverif 遇到 WARNING 仍以 0 退出），判据与 tools\build.ps1 的 Invoke-InfVerifCheck 相同；结论行的格式
  # 也相同，tools\build.ps1 按这一格式把两行并进整包 build-info.txt 的 infverif 一行。
  $ivMode = Get-InfVerifMode $infName
  $ivArgs = $ivMode.Args
  $iv = @("mode: $($ivArgs -join ' ') ($($ivMode.Reason))") + @(& $infverif @ivArgs (Join-Path $drvDir $infName) 2>&1 | ForEach-Object { "$_" })
  $ivExit = $LASTEXITCODE
  $ivLog = 'infverif-{0}.txt' -f [IO.Path]::GetFileNameWithoutExtension($infName)
  [IO.File]::WriteAllLines((Join-Path $logDir $ivLog), [string[]]$iv, $utf8)
  $iv | Where-Object { $_ -match 'ERROR|WARNING|INF is' } | ForEach-Object { Say "  $_" }
  if ($ivExit -ne 0) { Fail "infverif exit $ivExit ($infName), see $logDir\$ivLog" }
  $ivN = @($iv | Where-Object { $_ -match 'WARNING' }).Count
  if ($ivN -ne 0 -and $ivArgs -contains '/w') { Fail "infverif ($infName, $($ivArgs -join ' ')): $ivN warning(s), want 0 for a project INF (the WARNING lines are above), see $logDir\$ivLog" }
  $ivWarn += $ivN
  Say "  infverif ok ($infName, $($ivArgs -join ' '), $ivN warning(s))"
}

# ---- 3. 签名 + inf2cat + 签两份 cat -------------------------------------------------------------------------------
$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object Subject -eq $certSubject | Select-Object -First 1
if (-not $cert) { Fail "test certificate '$certSubject' not found in Cert:\CurrentUser\My" }
Say "=== sign (cert $($cert.Thumbprint))"
& $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My (Join-Path $drvDir 'rk3588idd.dll') 2>&1 | ForEach-Object { Say "  $_" }
if ($LASTEXITCODE) { Fail "signtool (dll) failed ($LASTEXITCODE)" }
# 两份 INF 在同一目录，一次 inf2cat 按各自的 CatalogFile 生成两份 .cat。
& $inf2cat /os:Server10_arm64 "/driver:$drvDir" 2>&1 | ForEach-Object { Say "  $_" }
if ($LASTEXITCODE) { Fail "inf2cat failed ($LASTEXITCODE)" }
foreach ($cat in 'rk3588idd.cat', 'rk3588idd-ext.cat') {
  $catPath = Join-Path $drvDir $cat
  if (-not (Test-Path -LiteralPath $catPath)) { Fail "inf2cat did not create $cat" }
  & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My $catPath 2>&1 | ForEach-Object { Say "  $_" }
  if ($LASTEXITCODE) { Fail "signtool ($cat) failed ($LASTEXITCODE)" }
}
foreach ($n in 'rk3588idd.dll', 'rk3588idd.cat', 'rk3588idd-ext.cat') {
  $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $drvDir $n)
  if ($null -eq $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint) { Fail "idd\$n is not signed by $certSubject" }
  Say "  idd\$n signed by $($sig.SignerCertificate.Subject) (local status: $($sig.Status))"
}
Export-Certificate -Cert $cert -FilePath (Join-Path $out 'rock5t-driver-test.cer') | Out-Null

# ---- 4. 开发板侧文件（安装脚本）--------------------------------------------------------------------------------------------
Copy-Item -LiteralPath (Join-Path $idd 'install-idd.ps1') $out
Copy-Item -LiteralPath (Join-Path $idd 'uninstall-idd.ps1') $out
Copy-Item -LiteralPath (Join-Path $idd 'ccd-topo.ps1') $out
Copy-Item -LiteralPath (Join-Path $idd 'vmon-config.ps1') $out
Copy-Item -LiteralPath (Join-Path $idd 'vmon-log.ps1') $out
Say '=== board files: install-idd.ps1, uninstall-idd.ps1, ccd-topo.ps1, vmon-config.ps1, vmon-log.ps1, rock5t-driver-test.cer'

# ---- 5. build-info.txt、SHA256SUMS --------------------------------------------------------------------------------
$info = @(
  "rk3588idd virtual monitor package (device name: RK3588 Virtual Monitor; 1 adapter / 1 to 4 monitors (Count, connector = slot 0..3) / 28-mode list with Mode as the preferred mode (default 1920x1080@60); switches Presence, Count, Mode in the device hardware key (HKLM\SYSTEM\CurrentControlSet\Enum\<device instance>\Device Parameters), re-read every 2 s; the legacy machine key HKLM\SOFTWARE\RK3588\VirtualMonitor is migrated when writable and read as a fallback otherwise; render-adapter selection + swapchain observation)"
  "version        $Version"
  "built (local)  $($now.ToString('yyyy-MM-dd HH:mm:ss zzz'))"
  "DriverVer      $driverVerDate,$Version  (date = yesterday, same rule as tools\build.ps1)"
  "msbuild        $msbuild (ARM64 Release, exit 0, 0 warnings, 0 errors; /W4 /WX; IddCx 1.10 target, IDDCX_MINIMUM_VERSION_REQUIRED=4; SpectreMitigation=false)"
  "wdk/sdk        $pkgs (WDK 10.0.26100.6584, SDK 10.0.26100.1)"
  "certificate    $certSubject $($cert.Thumbprint)"
  "inf2cat        /os:Server10_arm64 (two INFs: rk3588idd.inf, rk3588idd-ext.inf); infverif /w /v passed for both ($ivWarn warning(s))"
  "idd\           rk3588idd.dll (sha256 $((Get-FileHash -LiteralPath (Join-Path $drvDir 'rk3588idd.dll') -Algorithm SHA256).Hash.ToLower())), stamped rk3588idd.inf and rk3588idd-ext.inf, signed rk3588idd.cat and rk3588idd-ext.cat"
  "hw id          SWC\RKCP3005_RK3588IDD (created by the extension INF idd\rk3588idd-ext.inf: AddComponent on the GPU device ACPI\RKCP3005; the child device exists and works only while its parent is started)"
  "switches       NoSetRenderAdapter / UseSystemBuffer default 0"
  "topology       ccd-topo.ps1 (pwsh 7, console session only: query = read-only / idd = only the IDD path, VALIDATE then APPLY+SAVE_TO_DATABASE, VERIFY + VERIFY-DB / extend = EXTEND / internal = raw INTERNAL (DB check only); -DryRun = VALIDATE only)"
  "vmon-config    vmon-config.ps1 (pwsh 7, administrator): -Show (default) / -Presence 0|1 / -Count 1..4 / -Mode <w>x<h>@<r> / -Reset / -Restart (pnputil /restart-device) / -WaitSec (10) / -DryRun / -LogDir (C:\rock5t\idd\logs); writes the device hardware key and waits for a matching 'VMON config applied' line"
  "vmon-log       vmon-log.ps1 (pwsh 7, read only): -Mode mark | since | current / -Match / -NoLines / -WaitFor <regex> -WaitSec (30) / -LogDir (C:\rock5t\idd\logs) / -MarkFile (C:\rock5t\tmp\vmon-logmark.txt); driver log lines after a byte mark or of the current host since its last D0_ENTRY, with per-slot summary lines for the board slices"
  "logs           C:\rock5t\idd\logs (driver) / $logDir (build)"
)
[IO.File]::WriteAllLines((Join-Path $out 'build-info.txt'), [string[]]$info, $utf8)
$sums = Get-ChildItem -LiteralPath $out -File -Recurse | Where-Object Name -ne 'SHA256SUMS' | Sort-Object FullName |
  ForEach-Object { '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower(), $_.FullName.Substring($out.Length + 1) }
[IO.File]::WriteAllLines((Join-Path $out 'SHA256SUMS'), [string[]]$sums, $utf8)
Copy-Item -LiteralPath (Join-Path $out 'SHA256SUMS'), (Join-Path $out 'build-info.txt') $logDir

Say '=== package'
$sums | ForEach-Object { Say "  $_" }
Say "output: $out"
Save-Console
