# build-ssdt.ps1：电脑上用 WSL Ubuntu-24.04 的 iasl 编 acpi\gpu0-ssdt.asl → acpi\out\ACPITABL.DAT，并反汇编逐项核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-ACPI
<#
.SYNOPSIS
  编译测试 SSDT，产物 ACPITABL.DAT + 反汇编 gpu0-ssdt.dsl + SHA256SUMS + build-ssdt.log。

.DESCRIPTION
  1. 在 WSL（缺省 Ubuntu-24.04）里跑 `iasl -we`（警告当错误），要求输出 "0 Errors, 0 Warnings, 0 Remarks"。
     不用 WDK 的 asl.exe：它把对 External 方法的调用编掉且退出码仍为 0（本机实测）。
  2. 产物改名 ACPITABL.DAT；核对表头：签名 SSDT、长度 = 文件长度、校验和为 0、OEM ID "RKCP  "、
     OEM Table ID "RKGPU   "（install-gpu.ps1 / recover.sh 靠它认表）、Compiler ID "INTL"（证明是 iasl 编的）。
  3. `iasl -d` 反汇编成 gpu0-ssdt.dsl，核对：
     - GPU0：_HID "RKCP3005"、_UID 0、_CCA 0；_CRS = 二十三块 Memory32Fixed（GPU 0xFB000000/0x00200000、
       VOP2 0xFDD90000/0x4200、HDMI0 0xFDE80000/0x20000、HDMI1 0xFDEA0000/0x20000、
       PHY0 0xFED60000/0x10000、PHY1 0xFED70000/0x10000、VOP2 gamma-lut 0xFDD95000/0x1000、
       vdec0 0xFDC38000/0x800、AV1 解码器 0xFDC70000/0x800、AV1 的 VSI IOMMU 0xFDCA0000/0x600、
       venc0 0xFDBD0000/0x6000、venc0 的 IOMMU 组 0xFDBDF000/0x80、
       venc1 0xFDBE0000/0x6000、venc1 的 IOMMU 组 0xFDBEF000/0x80、
       vdec1 0xFDC48000/0x800、VDPU121 0xFDB50000/0x1000、rkjpegd 0xFDB90000/0x500、
       VEPU121 0xFDBA0000/0x10000、DP0 0xFDE50000/0x4000、
       vop_mmu（VOP2 的 IOMMU）0xFDD97E00/0x200、RGA3 核 0 0xFDB60000/0x1000、
       RGA3 核 1 0xFDB70000/0x1000、IEP2 0xFDBB0000/0x1000）+ 三十一个 Interrupt
       (ResourceConsumer, Level, ActiveHigh, Exclusive)，依次
       124/125/126/188/127/128/140/141/133/131/132/136/134/135/129/130/151/150/161/162/154/153/156/155/158/157/160/159/
       146/147/149
       （0x7C/0x7D/0x7E/0xBC/0x7F/0x80/0x8C/0x8D/0x85/0x83/0x84/0x88/0x86/0x87/0x81/0x82/0x97/0x96/0xA1/0xA2/
       0x9A/0x99/0x9C/0x9B/0x9E/0x9D/0xA0/0x9F/0x92/0x93/0x95），
       后二十七路是 vdec0、AV1、两个编码核、vdec1、VDPU121、rkjpegd、VEPU121 四核、RGA3 两核与 IEP2 的解码核/编码核
       与各自的 IOMMU 组（RGA3 每核一路、IEP2 一路，同时是单元与它的 IOMMU 的中断）；
       整段 _CRS 的文本与本脚本里的期望文本 $ExpectedGpuCrsText 逐行相同（这是 GPU 的资源不随新节点退化的判据）；
     - 表里四个设备按 GPU0、HRX0、USBC、WWS0 排列，每个设备的核对只看它自己的设备块（按大括号配对切出）；
       全表 _CRS 恰三份（GPU0、HRX0、USBC 各一份，WWS0 没有）；
     - HRX0：_HID "RKCP3008"、_UID 0、_CCA 0、_STA 返回 0xF（全表只有这一处 _STA，GPU0 不写）；
       _CRS = 一块 Memory32Fixed（接收控制器 0xFDEE0000/0x6000）+ 一个 Interrupt
       (ResourceConsumer, Level, ActiveHigh, Exclusive，GSIV 211 = dma)+ 一个 GpioInt
       (Edge, ActiveBoth, Exclusive, PullNone，资源源 \_SB.GPI2、第 15 脚)；
     - 连接器节点 \_SB.USBC（RKCP3007）在 GPU0 之后，子设备 CON0：_CRS 五项资源
       （I2cSerialBusV2 0x22/400 kHz、"\\_SB.I2C4"；GpioInt 12、Level、ActiveLow、"\\_SB.GPI3"；
       GpioIo 14、"\\_SB.GPI2"；GpioIo 20、21、"\\_SB.GPI0"；Memory32Fixed 0xFED80000/0x10000），
       _UPC = 1、9、0、0，_PLD 的组号 0 与组内位置 1，_DSD 的八项能力
       （DRP、3.0 A、无音频附件、PD、受电与供电、两个 PDO、SVID 0xFF01/Mode 0x1C46）；
     - 显示控制器节点已删除：全表没有 Device (DSP0)、没有 "RKCP3006"，_CCA Zero 恰两处（GPU0 与 HRX0，
       USBC 不写 _CCA）；
     - M.2 B 键槽的控制线节点 WWS0（在 USBC 之后）：_HID "PNP0C02"、_UID 9，没有 _CRS 与 _STA；三个内存域
       G2PT = SystemMemory 0xFEC30000/0x0C（GPIO2 的 SWPORT_DR_L、SWPORT_DDR_L）、G3PT = 0xFEC40000/0x0C（GPIO3）、
       WCRU = 0xFD7C0844/0x04（CRU GATE_CON17）与它们的字段；_INI 的方法体与按脚号生成的期望文本逐行一致：
       GATE_CON17 的 bit0、bit2 都为 0 时，按 power（GPIO2_B1）、airplane（GPIO3_A6）、reset（GPIO2_B3）的
       次序各写 SWPORT_DR_L、SWPORT_DDR_L 一笔，相邻两根之间 Sleep 500 毫秒；每笔的写掩码只含本线一位；
     - GPU0 的 OperationRegion PMUR = SystemMemory 0xFD8D8000/0x300，CRUR = SystemMemory 0xFD7C0000/0x910，字段偏移；
       全表 OperationRegion 六个（GPU0 两个、WWS0 三个、TZG0 一个）；
     - GPU0 只有 PWST/CLKE/CLKD/CKDV/PWON/PWOF 六个方法，参数个数 0/0/0/1/0/0，方法体与本脚本里的期望文本
       （= SSDT 设计稿的方法体，iasl 20230628 的反汇编写法）逐行一致；
     - 四个共有设备块没有 External 与 _DEP；全表 External 仅 \_SB.TADC，_DEP 与 _DSM 仅在 TZG0；
       没有 SCMI、_PS0/_PS3/_RST 等；_STA 只有 HRX0 一处，_INI 只有 WWS0 一处，GPU0 两者都没有。
     - TZG0 恰一处，_TZD 仅 \_SB.GPU0；_PSV 85 °C，_TC1 2、_TC2 3、_TSP 10；_DSM 使用 Microsoft 温控 UUID。
  4. 把反汇编再编一次，AML 必须与 ACPITABL.DAT 逐字节相同（证明反汇编如实反映了 AML）。
  5. 同一份源文件再加 `-D RKG_SSDT_AUDIO` 编一遍，得到带音频四个设备（三个 I2S 节点与 HRXA）的表
     `ACPITABL-audio.DAT`（反汇编 `gpu0-ssdt-audio.dsl`）。表头与回编同样核对，另核对：
     - GPU0、HRX0、USBC、WWS0 四个设备块的反汇编文本与缺省表逐个相同（四个设备逐字相同）；
     - I2H0（`RKCP3003`/5，`0xFDDF0000`、GSIV 217）与 I2H1（`RKCP3003`/6，`0xFDDF4000`、GSIV 218）：
       资源、`_DSD` 四项、`_DEP` 为方法（`CondRefOf` 成立时返回 `\_SB.DMA2`，否则空包）、`_INI`
       的三笔 CRU 写入、`_STA` 的 `CondRefOf`；
     - I2D0（`RKCP3003`/4，`0xFDDB0000`、GSIV 227，DP0 的音频输入 SPDIF_TX2）：资源、`_DSD` 四项
       （`"rockchip,dma"` = `"DMA1"`、`"rockchip,tx"` = 6、`"rockchip,hdmi-port"` = 2）、`_DEP` 为方法
       （`CondRefOf` 成立时返回 `\_SB.DMA1`，否则空包）、`_INI` 的五笔 CRU 写入（`CLKSEL_CON122`～`124`、
       `GATE_CON57`、`SOFTRST_CON57` 的高 16 位掩码与写入值）、`_STA` 的 `CondRefOf (\_SB.SPD2)` 与 PD_VO0 未上电时返回 0；
     - HRXA（`RKCP3009`/0，`0xFDDF8000`/`0x1000`、GSIV 219）：资源、`_DSD` 的 `"rockchip,dma"` = `"DMA2"`
       与 `"rockchip,rx"` = 21、`_DEP` 为方法（写法同 `I2H0`）、`_CCA` 0、`_STA` 直接返回 0xF；没有 `_INI` 与
       OperationRegion（I2S7 的门控与复位由输入音频驱动自己写，见 audio/design.md）；
     - 全表 `_CRS` 七份、`_STA` 五份、`_INI` 四份（I2H0、I2H1、I2D0、WWS0）、`_DEP` 五份（四个音频节点与
       `TZG0`，都是方法）、`OperationRegion` 十二份，`External` 仅 `\_SB.DMA1`、`\_SB.DMA2` 与 `\_SB.TADC`；
       温控区与缺省表逐字相同。
     `tools/build.ps1` 把这张表放成包根 `ACPITABL.DAT`（缺省安装），缺省表放成回退用的 `ACPITABL-no-audio.DAT`。
  两份表都从一份按 LF 写到临时目录的源副本编起：iasl 的 ASL 预处理只认 LF 结尾的指令行，`#ifdef`、`#endif`
  带 CR 时报未知指令；源文件本身按检出设置可能是 CRLF，不能依赖它。临时目录是仓库的 `tmp\build-ssdt\<hash>\`
  （`tmp\` 不入库），成功与失败都删除。

  任何一项不过就抛错（退出码非 0），产物留在原处供查看。

  改了 gpu0-ssdt.asl 的方法体或 GPU0 的 _CRS 后，本脚本的 $ExpectedMethods、$ExpectedGpuCrs 也要一起改；
  改了 WWS0 的线、次序或间隔后，本脚本的 $WwanLines、$WwanDelayMs 也要一起改（这是有意的双重录入）。

.PARAMETER Source
  ASL 源文件，缺省 <gpu-win>\acpi\gpu0-ssdt.asl。
.PARAMETER OutDir
  输出目录，缺省 <gpu-win>\acpi\out（tools\build.ps1 可以传自己的包目录）。
.PARAMETER Distro
  WSL 发行版名，缺省 Ubuntu-24.04（其中 /usr/bin/iasl 为 20230628）。
.PARAMETER ThermalTest
  另编带音频节点的 ACPITABL-tztest.DAT，_PSV 锁存首次温度加 3 °C。必须指定 acpi\out 之外的输出目录。

.EXAMPLE
  pwsh -NoProfile -File <仓库根>\tools\build-ssdt.ps1
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Source = (Join-Path $PSScriptRoot '..\acpi\gpu0-ssdt.asl'),
  [string]$OutDir = (Join-Path $PSScriptRoot '..\acpi\out'),
  [string]$Distro = 'Ubuntu-24.04',
  [switch]$ThermalTest
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 临时目录清理函数须定义在最早的 throw 之前：PowerShell 的 trap 覆盖整个脚本作用域，
# 参数校验提前抛错时也会触发 trap。
$workDir = $null
function Remove-WorkDir {
  if ($workDir -and (Test-Path -LiteralPath $workDir)) {
    Remove-Item -LiteralPath $workDir -Recurse -Force -ErrorAction SilentlyContinue
  }
}

# Set-Location 与 pwsh -WorkingDirectory 不更新 .NET 的 CurrentDirectory，相对路径须先按 PowerShell 会话位置展开。
$Source = [IO.Path]::GetFullPath($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Source))
$OutDir = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)))
$defaultOut = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\acpi\out')))
if ($ThermalTest -and [StringComparer]::OrdinalIgnoreCase.Equals($OutDir, $defaultOut)) {
  throw "ThermalTest output must not be the packaged ACPI directory: $OutDir"
}
if (-not (Test-Path -LiteralPath $Source)) { throw "source not found: $Source" }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$logPath = Join-Path $OutDir 'build-ssdt.log'
$baseName = [IO.Path]::GetFileNameWithoutExtension($Source)      # gpu0-ssdt
$audioBase = "$baseName-audio"                                  # gpu0-ssdt-audio（带音频节点的表）
$thermalBase = "$baseName-tztest"                              # 测试触发点的带音频节点表，仅供临时输出
$audioSuffix = 'RKG_SSDT_AUDIO'                                 # 源文件里 #ifdef 的符号
# 只清理本脚本自己的产物
foreach ($n in 'ACPITABL.DAT', 'ACPITABL-audio.DAT', "$baseName.aml", "$baseName.dsl", "$audioBase.aml", "$audioBase.dsl",
  'ACPITABL-tztest.DAT', "$thermalBase.aml", "$thermalBase.dsl", 'SHA256SUMS', 'build-ssdt.log', 'roundtrip.aml', 'roundtrip.dsl') {
  $p = Join-Path $OutDir $n
  if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force }
}
$log = [Collections.Generic.List[string]]::new()
function Out-Line([string]$s) { $log.Add($s); [Console]::WriteLine($s) }
function Save-Log { [IO.File]::WriteAllLines($logPath, $log, [Text.UTF8Encoding]::new($false)) }
$failures = [Collections.Generic.List[string]]::new()
function Assert-True([bool]$ok, [string]$what) {
  if ($ok) { Out-Line "  ok    $what" } else { Out-Line "  FAIL  $what"; $failures.Add($what) }
}

# Windows 路径 → WSL 路径（wslpath 认正斜杠写法）
function ConvertTo-WslPath([string]$p) {
  $r = (& wsl.exe -d $Distro -- wslpath -a ($p -replace '\\', '/')) | Select-Object -First 1
  if ($LASTEXITCODE -or -not $r) { throw "wslpath failed for $p (exit $LASTEXITCODE)" }
  return $r.Trim()
}
# 在 WSL 里跑一条命令，输出逐行进日志；返回退出码
function Invoke-Wsl([string]$cwd, [string[]]$argv) {
  Out-Line ("$ (cd $cwd) " + ($argv -join ' '))
  $out = & wsl.exe -d $Distro --cd $cwd -- @argv 2>&1
  $code = $LASTEXITCODE
  foreach ($l in $out) { Out-Line ("    " + "$l".TrimEnd()) }
  Out-Line "    exit $code"
  return [pscustomobject]@{ Code = $code; Text = ($out | ForEach-Object { "$_" }) -join "`n" }
}

Out-Line "build-ssdt $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz')"
Out-Line "source  $Source"
Out-Line "outdir  $OutDir"
Out-Line ("sha256  " + (Get-FileHash -LiteralPath $Source -Algorithm SHA256).Hash.ToLower() + "  " + (Split-Path $Source -Leaf))

# ---- 0. 源文件静态检查：传感器与音频依赖以外不引用固件对象，不使用 SCMI ----
Out-Line "=== source checks"
$srcText = [IO.File]::ReadAllText($Source)
$srcCode = [regex]::Replace($srcText, '(?s)/\*.*?\*/', '')          # 去掉块注释
$srcCode = [regex]::Replace($srcCode, '//[^\n]*', '')               # 去掉行注释
# 带音频节点的段用 #ifdef 包起：缺省表的源检查先把它去掉，音频表另查那一段。
$srcDefault = [regex]::Replace($srcCode, '(?s)#ifdef\s+RKG_SSDT_AUDIO.*?#endif', '')
$extDefault = [regex]::Matches($srcDefault, '\bExternal\s*\(\s*\\_SB\.(\w+)\s*,\s*(\w+)\s*\)')
Assert-True (([regex]::Matches($srcDefault, '\bExternal\s*\(')).Count -eq 1 -and $extDefault.Count -eq 1 -and
  $extDefault[0].Groups[1].Value -eq 'TADC' -and $extDefault[0].Groups[2].Value -eq 'DeviceObj') `
  'the default table External is only \_SB.TADC DeviceObj'
Assert-True (-not ($srcDefault -match 'SCMI')) 'no reference to \_SB.SCMI in the ASL code'
Assert-True (([regex]::Matches($srcCode, '#ifdef\s+RKG_SSDT_AUDIO')).Count -eq 2) `
  'two #ifdef RKG_SSDT_AUDIO regions: the _DEP Externals and the audio devices (two I2S nodes, SPDIF_TX2 and HRXA)'
$ext = [regex]::Matches($srcCode, '\bExternal\s*\(\s*\\_SB\.(\w+)\s*,\s*(\w+)\s*\)')
Assert-True (([regex]::Matches($srcCode, '\bExternal\s*\(')).Count -eq 3 -and $ext.Count -eq 3 -and
  @($ext | Where-Object { $_.Groups[2].Value -ne 'DeviceObj' }).Count -eq 0 -and
  (($ext | ForEach-Object { $_.Groups[1].Value }) -join ',') -eq 'DMA1,DMA2,TADC') `
  'the audio table Externals are \_SB.DMA1, \_SB.DMA2 and \_SB.TADC DeviceObj'

# ---- 1. 编译 ----
Out-Line "=== compile (iasl -we)"
# iasl 的 ASL 预处理只认 LF 结尾的指令行：带 CR 的 #ifdef、#endif 会被当成未知指令，而 .asl 按检出设置
# 可能是 CRLF。因此把源文件按 LF 复制到仓库的 tmp\build-ssdt\<hash>\，两份表都从这份副本编起，源文件本身不动。
$tagOf = -join ([Security.Cryptography.SHA256]::Create().ComputeHash(
    [Text.Encoding]::UTF8.GetBytes($OutDir.ToLower()))[0..3] | ForEach-Object { $_.ToString('x2') })
$workDir = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\tmp\build-ssdt\$tagOf"))
New-Item -ItemType Directory -Force $workDir | Out-Null
# 临时目录只放按 LF 写的源副本，放在仓库的 tmp\ 下（不入库）。成功与失败都删掉：
# 各项检查不通过、iasl 或 wslpath 抛错时也要清理，因此中途抛错由下面的 trap 收尾。
trap { Remove-WorkDir; throw $_ }
$workAsl = Join-Path $workDir "$baseName.asl"
[IO.File]::WriteAllText($workAsl, ($srcText -replace "`r`n", "`n"), [Text.UTF8Encoding]::new($false))
Out-Line "copied  $workAsl (LF line endings, the compiler reads this copy)"
$wSrcDir = ConvertTo-WslPath $workDir
$wOut = ConvertTo-WslPath $OutDir
$srcLeaf = Split-Path $workAsl -Leaf
$ver = Invoke-Wsl $wSrcDir @('iasl', '-v')
$iaslVersion = if ($ver.Text -match 'version (\d{8})') { $Matches[1] } else { 'unknown' }
Out-Line "iasl version $iaslVersion"
if ($iaslVersion -ne '20230628') { Out-Line "  WARNING: expected iasl 20230628; the method body texts below were taken from that version" }
$c = Invoke-Wsl $wSrcDir @('iasl', '-we', '-p', "$wOut/$baseName", $srcLeaf)
Assert-True ($c.Code -eq 0) 'iasl exit code 0'
$sum = [regex]::Match($c.Text, '(\d+) Errors?, (\d+) Warnings?, (\d+) Remarks?')
Assert-True ($sum.Success -and $sum.Groups[1].Value -eq '0' -and $sum.Groups[2].Value -eq '0' -and $sum.Groups[3].Value -eq '0') `
  ("iasl summary '0 Errors, 0 Warnings, 0 Remarks' (got '" + $sum.Value + "')")
$aml = Join-Path $OutDir "$baseName.aml"
if (-not (Test-Path -LiteralPath $aml)) { Save-Log; throw "no AML produced ($aml); see $logPath" }
$dat = Join-Path $OutDir 'ACPITABL.DAT'
Move-Item -LiteralPath $aml $dat

# ---- 2. 表头 ----
Out-Line "=== table header (ACPITABL.DAT)"
$b = [IO.File]::ReadAllBytes($dat)
$ascii = { param($o, $n) [Text.Encoding]::ASCII.GetString($b, $o, $n) }
$csum = 0; foreach ($x in $b) { $csum = ($csum + $x) -band 0xFF }
Out-Line ("  length {0} bytes, sha256 {1}" -f $b.Length, (Get-FileHash -LiteralPath $dat -Algorithm SHA256).Hash.ToLower())
Assert-True ($b.Length -ge 36) 'at least a 36-byte header'
Assert-True ((& $ascii 0 4) -eq 'SSDT') "signature 'SSDT'"
Assert-True ([BitConverter]::ToUInt32($b, 4) -eq $b.Length) 'header length = file length'
Assert-True ($b[8] -eq 2) 'revision 2'
Assert-True ($csum -eq 0) 'checksum: all bytes sum to 0 (mod 256)'
Assert-True ((& $ascii 10 6) -eq 'RKCP  ') "OEM ID 'RKCP  '"
Assert-True ((& $ascii 16 8) -eq 'RKGPU   ') "OEM Table ID 'RKGPU   '"
Assert-True ([BitConverter]::ToUInt32($b, 24) -eq 1) 'OEM revision 1'
Assert-True ((& $ascii 28 4) -eq 'INTL') "compiler ID 'INTL' (iasl, not asl.exe 'MSFT')"

# ---- 3. 反汇编并核对 ----
Out-Line "=== disassemble (iasl -d) and check"
$d = Invoke-Wsl $wOut @('iasl', '-p', $baseName, '-d', 'ACPITABL.DAT')
Assert-True ($d.Code -eq 0) 'iasl -d exit code 0'
$dsl = Join-Path $OutDir "$baseName.dsl"
if (-not (Test-Path -LiteralPath $dsl)) { Save-Log; throw "no disassembly produced ($dsl); see $logPath" }
$dslText = [IO.File]::ReadAllText($dsl)
$dslLines = $dslText -split "`r?`n"

# 3a. 设备与资源
# 按大括号配对切出单个 Device 块的文本：表里四个设备 GPU0、HRX0、USBC（含子设备 CON0）、WWS0 的要求不同，
# 核对分别落在各自的块里。这样别的设备的资源不会混进某个设备的计数，GPU0 的 _CRS 也能整段比对。
function Get-DeviceBlock([string[]]$lines, [string]$name, [string]$kind = 'Device') {
  for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -notmatch ('^\s*{0} \({1}\)' -f $kind, $name)) { continue }
    $depth = 0
    $sb = [Text.StringBuilder]::new()
    for ($j = $i; $j -lt $lines.Count; $j++) {
      $l = $lines[$j]
      [void]$sb.Append($l); [void]$sb.Append("`n")
      $depth += ([regex]::Matches($l, '\{')).Count
      $depth -= ([regex]::Matches($l, '\}')).Count
      if ($depth -le 0 -and $j -gt $i) { break }
    }
    return $sb.ToString()
  }
  return $null
}
function ConvertTo-NormText([string]$s) {
  (($s -split "\r?\n") | ForEach-Object { $_.Trim() } | Where-Object { $_ }) -join "`n"
}
$gpu0 = Get-DeviceBlock $dslLines 'GPU0'
$hrx0 = Get-DeviceBlock $dslLines 'HRX0'
$usbc = Get-DeviceBlock $dslLines 'USBC'
Assert-True ($null -ne $gpu0) 'Device (GPU0) block found'
Assert-True ($null -ne $hrx0) 'Device (HRX0) block found'
Assert-True ($null -ne $usbc) 'Device (USBC) block found'
$gpuText = "$gpu0"
$usbcText = "$usbc"
$usbcAt = $dslText.IndexOf('Device (USBC)')
$crs = [regex]::Match($gpuText, '(?s)Name \(_CRS, ResourceTemplate \(\).*?\r?\n\s*\}\)')
$crsH = [regex]::Match("$hrx0", '(?s)Name \(_CRS, ResourceTemplate \(\).*?\}\)')
Assert-True ($dslText -match 'DefinitionBlock \("", "SSDT", 2, "RKCP  ", "RKGPU   ", 0x00000001\)') 'DefinitionBlock SSDT rev 2, RKCP / RKGPU, OEM revision 1'
Assert-True ($dslText -match '(?m)^\s*Scope \(\\_SB\)\s*$') 'Scope (\_SB)'
Assert-True ($dslText -match 'Device \(GPU0\)') 'Device (GPU0)'
Assert-True (([regex]::Matches($dslText, 'Device \(GPU0\)')).Count -eq 1) 'Device (GPU0) appears exactly once'
Assert-True ($dslText -match 'Device \(HRX0\)') 'Device (HRX0)'
Assert-True (([regex]::Matches($dslText, 'Device \(HRX0\)')).Count -eq 1) 'Device (HRX0) appears exactly once'
Assert-True ($dslText -match 'Name \(_HID, "RKCP3005"\)') '_HID "RKCP3005"'
Assert-True ($dslText -match 'Name \(_UID, Zero\)') '_UID 0'
Assert-True (([regex]::Matches($dslText, 'Name \(_CCA, Zero\)')).Count -eq 2) '_CCA 0 (exactly two Name (_CCA, Zero): GPU0 and HRX0; USBC has none)'
Assert-True $crs.Success '_CRS resource template present (GPU0)'
Assert-True $crsH.Success '_CRS resource template present (HRX0)'
Assert-True (([regex]::Matches($gpuText, 'Name \(_CRS, ResourceTemplate \(\)')).Count -eq 1) 'GPU0 has exactly one _CRS'
Assert-True (([regex]::Matches($dslText, 'Name \(_CRS, ResourceTemplate \(\)')).Count -eq 3) 'exactly three _CRS in the table (GPU0, HRX0, USBC)'
if ($crs.Success) {
  $mems = [regex]::Matches($crs.Value, '(?s)Memory32Fixed \(ReadWrite,\s*(0x[0-9A-F]{8}),\s*// Address Base\s*(0x[0-9A-F]{8}),\s*// Address Length')
  Assert-True ($mems.Count -eq 23) "_CRS has exactly 23 Memory32Fixed (got $($mems.Count))"
  # 期望值也走 ToUInt32 解析：pwsh 会把 0xFDD90000 这类字面量解析成负 Int32，直接写字面量比较必不相等
  $want = @('0xFB000000', '0x00200000', '0xFDD90000', '0x00004200', '0xFDE80000', '0x00020000',
    '0xFDEA0000', '0x00020000', '0xFED60000', '0x00010000', '0xFED70000', '0x00010000',
    '0xFDD95000', '0x00001000', '0xFDC38000', '0x00000800', '0xFDC70000', '0x00000800',
    '0xFDCA0000', '0x00000600', '0xFDBD0000', '0x00006000', '0xFDBDF000', '0x00000080',
    '0xFDBE0000', '0x00006000', '0xFDBEF000', '0x00000080', '0xFDC48000', '0x00000800',
    '0xFDB50000', '0x00001000', '0xFDB90000', '0x00000500', '0xFDBA0000', '0x00010000',
    '0xFDE50000', '0x00004000', '0xFDD97E00', '0x00000200', '0xFDB60000', '0x00001000',
    '0xFDB70000', '0x00001000', '0xFDBB0000', '0x00001000') |
    ForEach-Object { [Convert]::ToUInt32($_, 16) }
  for ($i = 0; $i -lt 23 -and $i -lt $mems.Count; $i++) {
    Assert-True ([Convert]::ToUInt32($mems[$i].Groups[1].Value, 16) -eq $want[2 * $i] -and [Convert]::ToUInt32($mems[$i].Groups[2].Value, 16) -eq $want[2 * $i + 1]) `
      ("Memory32Fixed {0} = 0x{1:X8} / 0x{2:X8}" -f $i, $want[2 * $i], $want[2 * $i + 1])
  }
  $irqs = [regex]::Matches($crs.Value, '(?s)Interrupt \(([^)]*)\)\s*\{\s*(0x[0-9A-F]+),\s*\}')
  Assert-True ($irqs.Count -eq 31) "_CRS has exactly 31 Interrupt descriptors (got $($irqs.Count))"
  $want = @(124, 125, 126, 188, 127, 128, 140, 141, 133, 131, 132, 136, 134, 135, 129, 130, 151, 150, 161, 162,
    154, 153, 156, 155, 158, 157, 160, 159, 146, 147, 149)
  for ($i = 0; $i -lt [Math]::Min(31, $irqs.Count); $i++) {
    $attr = $irqs[$i].Groups[1].Value -replace '\s', ''
    $gsiv = [Convert]::ToUInt32($irqs[$i].Groups[2].Value, 16)
    Assert-True ($attr -like 'ResourceConsumer,Level,ActiveHigh,Exclusive*') "_CRS interrupt $i is ResourceConsumer, Level, ActiveHigh, Exclusive"
    Assert-True ($gsiv -eq $want[$i]) ("_CRS interrupt {0} = GSIV {1} (got {2})" -f $i, $want[$i], $gsiv)
  }
}

# 3a1. GPU0 的资源不随新节点退化：整段 _CRS 的文本与下面的期望文本相同（GPU 寄存器、六块显示窗口、vdec0 窗口、
# AV1 的两块窗口、编码核 0/1 的四块窗口、vdec1、VDPU121、rkjpegd 与 VEPU121 的窗口、DP0 的窗口、vop_mmu 的窗口、
# RGA3 两核的窗口、IEP2 的窗口与二十七路视频中断）。上一条路径逐个断言了 23 块内存与 31 个中断，这里再按整段文本比对一次：
# 任一项增减、换值、换顺序都会不同。
$ExpectedGpuCrsText = @'
Name (_CRS, ResourceTemplate ()  // _CRS: Current Resource Settings
{
Memory32Fixed (ReadWrite,
0xFB000000,         // Address Base
0x00200000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDD90000,         // Address Base
0x00004200,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDE80000,         // Address Base
0x00020000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDEA0000,         // Address Base
0x00020000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFED60000,         // Address Base
0x00010000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFED70000,         // Address Base
0x00010000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDD95000,         // Address Base
0x00001000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDC38000,         // Address Base
0x00000800,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDC70000,         // Address Base
0x00000800,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDCA0000,         // Address Base
0x00000600,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDBD0000,         // Address Base
0x00006000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDBDF000,         // Address Base
0x00000080,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDBE0000,         // Address Base
0x00006000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDBEF000,         // Address Base
0x00000080,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDC48000,         // Address Base
0x00000800,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDB50000,         // Address Base
0x00001000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDB90000,         // Address Base
0x00000500,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDBA0000,         // Address Base
0x00010000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDE50000,         // Address Base
0x00004000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDD97E00,         // Address Base
0x00000200,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDB60000,         // Address Base
0x00001000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDB70000,         // Address Base
0x00001000,         // Address Length
)
Memory32Fixed (ReadWrite,
0xFDBB0000,         // Address Base
0x00001000,         // Address Length
)
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000007C,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000007D,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000007E,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x000000BC,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000007F,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000080,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000008C,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000008D,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000085,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000083,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000084,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000088,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000086,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000087,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000081,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000082,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000097,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000096,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x000000A1,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x000000A2,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000009A,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000099,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000009C,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000009B,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000009E,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000009D,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x000000A0,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x0000009F,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000092,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000093,
}
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
{
0x00000095,
}
})
'@
$ExpectedGpuCrs = $ExpectedGpuCrsText -split "`r?`n" | ForEach-Object { $_.Trim() } | Where-Object { $_ }
$gpuCrsNorm = ConvertTo-NormText $crs.Value
$sameCrs = ($ExpectedGpuCrs -join "`n") -ceq $gpuCrsNorm
Assert-True $sameCrs ("GPU0 _CRS is unchanged: 23 Memory32Fixed + 31 Interrupt, same order and values ({0} lines)" -f @($ExpectedGpuCrs).Count)
if (-not $sameCrs) {
  Out-Line "    expected:"; $ExpectedGpuCrs | ForEach-Object { Out-Line "      $_" }
  Out-Line "    got:"; $gpuCrsNorm -split "`n" | ForEach-Object { Out-Line "      $_" }
}

# 3a2. 连接器节点 USBC 与子设备 CON0（给 rk3588usbc.sys，硬 ID ACPI\RKCP3007）
$gpuAt = $dslText.IndexOf('Device (GPU0)')
Assert-True ($gpuAt -ge 0 -and $usbcAt -gt $gpuAt) 'Device (USBC) present after Device (GPU0)'
Assert-True (([regex]::Matches($dslText, 'Device \(USBC\)')).Count -eq 1) 'Device (USBC) appears exactly once'
Assert-True (([regex]::Matches($dslText, '"RKCP3007"')).Count -eq 1) '"RKCP3007" appears exactly once'
Assert-True ($usbcText -match 'Name \(_HID, "RKCP3007"\)') 'USBC _HID "RKCP3007"'
Assert-True ($usbcText -match 'Name \(_UID, Zero\)') 'USBC _UID 0'
Assert-True (([regex]::Matches($usbcText, 'Device \(CON0\)')).Count -eq 1) 'Device (CON0) appears exactly once'
$usbcCrs = [regex]::Match($usbcText, '(?s)Name \(_CRS, ResourceTemplate \(\).*?\r?\n\s*\}\)')
Assert-True $usbcCrs.Success 'USBC _CRS resource template present'
if ($usbcCrs.Success) {
  # 压平前先去掉行注释：iasl 在资源描述符与名称行后面加的注释会夹在字段之间。
  $usbcFlat = [regex]::Replace($usbcCrs.Value, '//[^\n]*', '') -replace '\s', ''
  $nI2c = [regex]::Matches($usbcFlat, 'I2cSerialBusV2\(').Count
  $nInt = [regex]::Matches($usbcFlat, 'GpioInt\(').Count
  $nIo = [regex]::Matches($usbcFlat, 'GpioIo\(').Count
  $nMem = [regex]::Matches($usbcFlat, 'Memory32Fixed\(').Count
  Assert-True (($nI2c + $nInt + $nIo + $nMem) -eq 5) ("USBC _CRS has exactly 5 resource descriptors: {0} I2c + {1} GpioInt + {2} GpioIo + {3} Memory32Fixed" -f $nI2c, $nInt, $nIo, $nMem)
  Assert-True ($nI2c -eq 1 -and $nInt -eq 1 -and $nIo -eq 2 -and $nMem -eq 1) 'USBC _CRS resource types: 1 I2C, 1 GPIO interrupt, 2 GPIO I/O, 1 memory'
  Assert-True $usbcFlat.Contains('I2cSerialBusV2(0x0022,ControllerInitiated,0x00061A80,AddressingMode7Bit,"\\_SB.I2C4",0x00,ResourceConsumer,,Exclusive,)') `
    'USBC _CRS: I2C 0x22 on \_SB.I2C4 at 400 kHz, 7-bit, exclusive (FUSB302)'
  Assert-True $usbcFlat.Contains('GpioInt(Level,ActiveLow,Exclusive,PullNone,0x0000,"\\_SB.GPI3",0x00,ResourceConsumer,,){0x000C}') `
    'USBC _CRS: GPIO interrupt \_SB.GPI3 pin 12, level, active low, no pull (INT_N)'
  Assert-True $usbcFlat.Contains('GpioIo(Exclusive,PullNone,0x0000,0x0000,IoRestrictionOutputOnly,"\\_SB.GPI2",0x00,ResourceConsumer,,){0x000E}') `
    'USBC _CRS: GPIO output \_SB.GPI2 pin 14 (5 V switch)'
  Assert-True $usbcFlat.Contains('GpioIo(Exclusive,PullNone,0x0000,0x0000,IoRestrictionOutputOnly,"\\_SB.GPI0",0x00,ResourceConsumer,,){0x0014,0x0015}') `
    'USBC _CRS: GPIO outputs \_SB.GPI0 pins 20, 21 (SBU bias)'
  Assert-True $usbcFlat.Contains('Memory32Fixed(ReadWrite,0xFED80000,0x00010000,)') `
    'USBC _CRS: memory 0xFED80000 / 0x10000 (combo PHY0 PCS and PMA)'

  $usbcFlatAll = [regex]::Replace($usbcText, '//[^\n]*', '') -replace '\s', ''
  Assert-True $usbcFlatAll.Contains('Name(_ADR,Zero)') 'CON0 _ADR 0 (no _HID, enumerated under the port controller)'
  Assert-True $usbcFlatAll.Contains('Name(_UPC,Package(0x04){One,0x09,Zero,Zero})') 'CON0 _UPC = 1, 9, 0, 0 (connectable, Type-C with USB2 and SS switch)'
  Assert-True $usbcFlatAll.Contains('Name(_PLD,Package(0x01){ToPLD(') 'CON0 _PLD is a package holding one PLD buffer'
  Assert-True $usbcFlatAll.Contains('PLD_Revision=0x2') 'CON0 _PLD revision 2'
  Assert-True $usbcFlatAll.Contains('PLD_GroupToken=0x0,PLD_GroupPosition=0x1') 'CON0 _PLD group token 0, group position 1 (connector ID 1)'
  Assert-True $usbcFlatAll.Contains('Name(_DSD,Package(0x02){ToUUID("6b856e62-40f4-4688-bd46-5e888a2260de")') `
    'CON0 _DSD starts with the Type-C connector capabilities UUID'
  Assert-True ([regex]::Matches($usbcFlatAll, 'Package\(0x08\)\{Package\(0x02\)\{').Count -eq 1) 'CON0 _DSD has one capability list of 8 entries'
  $caps = [ordered]@{
    'One,0x04' = 'capability 1: DRP'
    '0x02,0x04' = 'capability 2: 3.0 A sourcing'
    '0x03,Zero' = 'capability 3: no audio accessory'
    '0x04,One' = 'capability 4: PD supported'
    '0x05,0x03' = 'capability 5: sink and source'
    '0x06,Package(0x01){0x0401912C}' = 'capability 6: source PDO 5 V / 3 A, one PDO in the package'
    '0x07,Package(0x01){0x04019064}' = 'capability 7: sink PDO 5 V / 1 A, one PDO in the package'
    '0x08,Package(0x02){0xFF01,0x1C46}' = 'capability 8: alternate mode SVID 0xFF01, mode 0x00001C46'
  }
  foreach ($pair in $caps.Keys) {
    Assert-True $usbcFlatAll.Contains("Package(0x02){$pair}") $caps[$pair]
  }
}

# 3a3. 显示控制器节点已删除：整表没有 DSP0、没有 "RKCP3006"。
Assert-True (([regex]::Matches($dslText, '"RKCP3006"')).Count -eq 0) '"RKCP3006" does not appear (display node removed)'
Assert-True (-not ($dslText -match 'Device \(DSP0\)')) 'no Device (DSP0)'
# HRXA 只在带音频节点的表里：缺省表没有该设备，也没有它的硬件 ID。
Assert-True (([regex]::Matches($dslText, '"RKCP3009"')).Count -eq 0) '"RKCP3009" does not appear in the default table (HRXA is audio-table only)'
Assert-True (-not ($dslText -match 'Device \(HRXA\)')) 'no Device (HRXA) in the default table'

# 3a4. HRX0 节点（HDMI 接收控制器，采集驱动 rk3588hdmirx.sys 绑定）：内容对应
# docs/hdmi-rx/capture/controller/design.md 的"HRX-CAP-CTRL-ACPI ACPI 节点"一节；
# _CRS 的顺序就是驱动认资源的顺序：内存、dma 中断、5V 检测的 GPIO 中断。
Assert-True ("$hrx0" -match 'Name \(_HID, "RKCP3008"\)') '_HID "RKCP3008" in HRX0'
Assert-True ("$hrx0" -match 'Name \(_UID, Zero\)') '_UID 0 in HRX0'
Assert-True ("$hrx0" -match 'Name \(_CCA, Zero\)') '_CCA 0 in HRX0'
Assert-True ("$hrx0" -match '(?s)Method \(_STA, 0, NotSerialized\).*?\{\s*Return \(0x0F\)\s*\}') '_STA returns 0xF in HRX0'
if ($crsH.Success) {
  $memsH = [regex]::Matches($crsH.Value, '(?s)Memory32Fixed \(ReadWrite,\s*(0x[0-9A-F]{8}),\s*// Address Base\s*(0x[0-9A-F]{8}),\s*// Address Length')
  Assert-True ($memsH.Count -eq 1) "HRX0 _CRS has exactly 1 Memory32Fixed (got $($memsH.Count))"
  if ($memsH.Count -eq 1) {
    # 期望值走 ToUInt32 解析，理由同 GPU0：pwsh 把 0xFDEE0000 这类字面量解析成负 Int32
    $wantH = @('0xFDEE0000', '0x00006000') | ForEach-Object { [Convert]::ToUInt32($_, 16) }
    Assert-True ([Convert]::ToUInt32($memsH[0].Groups[1].Value, 16) -eq $wantH[0] -and [Convert]::ToUInt32($memsH[0].Groups[2].Value, 16) -eq $wantH[1]) `
      'HRX0 Memory32Fixed = 0xFDEE0000 / 0x00006000 (接收控制器)'
  }
  $irqsH = [regex]::Matches($crsH.Value, '(?s)Interrupt \(([^)]*)\)\s*\{\s*(0x[0-9A-F]+),\s*\}')
  Assert-True ($irqsH.Count -eq 1) "HRX0 _CRS has exactly 1 Interrupt descriptor (got $($irqsH.Count))"
  if ($irqsH.Count -eq 1) {
    $attrH = $irqsH[0].Groups[1].Value -replace '\s', ''
    $gsivH = [Convert]::ToUInt32($irqsH[0].Groups[2].Value, 16)
    Assert-True ($attrH -like 'ResourceConsumer,Level,ActiveHigh,Exclusive*') 'HRX0 interrupt is ResourceConsumer, Level, ActiveHigh, Exclusive'
    Assert-True ($gsivH -eq 211) "HRX0 interrupt = GSIV 211 (dma, got $gsivH)"
  }
  # GpioInt 反汇编成多行：属性行含资源源字符串，脚号列表前有 "// Pin list" 注释、脚号后无逗号。
  # GpioInt 恰一个、脚号列表恰一项：整体截出脚号列表再数脚，多出的 GpioInt 或第二个脚都判 FAIL，
  # 不会像单次 Match 那样取列表最后一个脚核对、把脚 15 的核对绕过去
  $gpiosH = [regex]::Matches($crsH.Value, 'GpioInt \(([^)]*)\)\s*\{([^}]*)\}')
  Assert-True ($gpiosH.Count -eq 1) "HRX0 _CRS has exactly 1 GpioInt (got $($gpiosH.Count))"
  if ($gpiosH.Count -eq 1) {
    $attrG = $gpiosH[0].Groups[1].Value -replace '\s', ''
    $pinsG = [regex]::Matches($gpiosH[0].Groups[2].Value, '0x[0-9A-F]+')
    Assert-True ($pinsG.Count -eq 1) "HRX0 GpioInt pin list has exactly 1 pin (got $($pinsG.Count))"
    if ($pinsG.Count -eq 1) {
      $pinG = [Convert]::ToUInt32($pinsG[0].Value, 16)
      Assert-True ($attrG -like 'Edge,ActiveBoth,Exclusive,PullNone*') 'HRX0 GpioInt is Edge, ActiveBoth, Exclusive, PullNone'
      Assert-True ($crsH.Value.Contains('\\_SB.GPI2')) 'HRX0 GpioInt resource source is \\_SB.GPI2'
      Assert-True ($pinG -eq 15) "HRX0 GpioInt pin = 15 (GPIO2_B7, got $pinG)"
    }
  }
}

# 3b. OperationRegion 与字段
Assert-True ($dslText -match 'OperationRegion \(PMUR, SystemMemory, 0xFD8D8000, 0x0300\)') 'OperationRegion PMUR SystemMemory 0xFD8D8000 length 0x300 (PMU1)'
Assert-True ($dslText -match 'OperationRegion \(CRUR, SystemMemory, 0xFD7C0000, 0x0910\)') 'OperationRegion CRUR SystemMemory 0xFD7C0000 length 0x910 (CRU)'
Assert-True (([regex]::Matches($gpuText, 'OperationRegion \(')).Count -eq 2) 'exactly two OperationRegions in GPU0'
Assert-True (([regex]::Matches($dslText, 'OperationRegion \(')).Count -eq 6) 'exactly six OperationRegions in the table (GPU0 two, WWS0 three, TZG0 one)'
$fields = [ordered]@{ BISC = 0x10C; BIAK = 0x118; BIST = 0x120; PGSC = 0x14C; PGST = 0x180; RPST = 0x290; S158 = 0x578; G066 = 0x908; G067 = 0x90C }
foreach ($f in $fields.Keys) {
  $pat = 'Offset \(0x{0:X}\),\s*\r?\n\s*{1},\s+32' -f $fields[$f], $f
  Assert-True ($dslText -match $pat) ("field {0} at offset 0x{1:X}, 32 bits" -f $f, $fields[$f])
}
Assert-True (([regex]::Matches($dslText, 'Field \((PMUR|CRUR), DWordAcc, NoLock, WriteAsZeros\)')).Count -eq 2) 'both Fields DWordAcc, NoLock, WriteAsZeros'

# 3c. 四个共有设备不依赖固件对象；全表仅温控区的 External/_DEP/_DSM 例外。
# _STA 只许 HRX0 写一个，_INI 只许 WWS0 写一个。GPU0 的块里两者都不许出现：GPU0 不写 _STA（缺省即存在且启用），
# 也不写开机时会自动执行的方法（开机路径不访问 GPU）。
foreach ($bad in 'SCMI', '_PS0', '_PS3', '_PR0', '_PR3', '_RST', '_DSW') {
  Assert-True (-not ($dslText -match [regex]::Escape($bad))) "no $bad in the table"
}
foreach ($dev in 'GPU0', 'HRX0', 'USBC', 'WWS0') {
  $deviceBlock = Get-DeviceBlock $dslLines $dev
  foreach ($bad in 'External', '_DEP', '_DSM') {
    Assert-True (-not ($deviceBlock -match [regex]::Escape($bad))) "no $bad in $dev"
  }
}
Assert-True (([regex]::Matches($dslText, '\bExternal \(')).Count -eq 1 -and
  $dslText -match 'External \(_SB_\.TADC, DeviceObj\)') 'default table: only External \_SB.TADC DeviceObj'
Assert-True (([regex]::Matches($dslText, 'Method \(_DEP, ')).Count -eq 1 -and
  ([regex]::Matches($dslText, 'Name \(_DEP, ')).Count -eq 0) 'default table: only one _DEP method (TZG0)'
Assert-True (([regex]::Matches($dslText, 'Method \(_DSM, ')).Count -eq 1) 'default table: only one _DSM method (TZG0)'
foreach ($bad in 'External', 'SCMI', '_STA', '_PS0', '_PS3', '_PR0', '_PR3', '_INI', '_DEP', '_RST', '_DSW', '_DSM') {
  Assert-True (-not ("$gpu0" -match [regex]::Escape($bad))) "no $bad in GPU0"
}
Assert-True (([regex]::Matches($dslText, 'Method \(_STA')).Count -eq 1) 'exactly one Method (_STA) in the table (HRX0)'
Assert-True (([regex]::Matches($dslText, 'Method \(_INI')).Count -eq 1) 'exactly one Method (_INI) in the table (WWS0)'

# 3d. 方法：名字、参数个数、方法体逐行比对
# 期望文本 = SSDT 设计稿的方法体，按 iasl 20230628 的反汇编写法（去掉空行与缩进后比较）。
$ExpectedMethods = [ordered]@{
  'PWST' = @{ Args = 0; Body = @'
Return (((RPST >> One) & One))
'@ }
  'CLKE' = @{ Args = 0; Body = @'
G066 = 0x00D20000
Return ((G066 & 0x7FDA))
'@ }
  'CLKD' = @{ Args = 0; Body = @'
G066 = 0x00D200D2
Return ((G066 & 0xD2))
'@ }
  'CKDV' = @{ Args = 1; Body = @'
S158 = (0x001F0000 | (Arg0 & 0x1F))
S158 = 0x00E00000
S158 = 0x40000000
Return ((S158 & 0x40FF))
'@ }
  'PWON' = @{ Args = 0; Body = @'
If ((((RPST >> One) & One) == Zero))
{
PGSC = 0x00010000
Local0 = Zero
While ((((RPST >> One) & One) == Zero))
{
If ((Local0 >= 0x03E8))
{
Return (One)
}
Stall (0x0A)
Local0++
}
}
BISC = 0x00010000
Local0 = Zero
While (((BIAK & One) != Zero))
{
If ((Local0 >= 0x03E8))
{
Return (0x02)
}
Stall (0x0A)
Local0++
}
Local0 = Zero
While (((BIST & One) != Zero))
{
If ((Local0 >= 0x03E8))
{
Return (0x03)
}
Stall (0x0A)
Local0++
}
Return (Zero)
'@ }
  'PWOF' = @{ Args = 0; Body = @'
BISC = 0x00010001
Local0 = Zero
While (((BIAK & One) == Zero))
{
If ((Local0 >= 0x03E8))
{
Return (0x02)
}
Stall (0x0A)
Local0++
}
Local0 = Zero
While (((BIST & One) == Zero))
{
If ((Local0 >= 0x03E8))
{
Return (0x03)
}
Stall (0x0A)
Local0++
}
PGSC = 0x00010001
Local0 = Zero
While ((((RPST >> One) & One) != Zero))
{
If ((Local0 >= 0x03E8))
{
Return (One)
}
Stall (0x0A)
Local0++
}
Return (Zero)
'@ }
}
# 从反汇编里切出每个方法体：Method (NAME, n, Serialized) 之后的第一个 { 到配对的 }
function Get-MethodBodies([string[]]$lines) {
  $res = [ordered]@{}
  for ($i = 0; $i -lt $lines.Count; $i++) {
    $m = [regex]::Match($lines[$i], '^\s*Method \((\w{4}), (\d), (\w+)\)')
    if (-not $m.Success) { continue }
    $depth = 0; $body = [Collections.Generic.List[string]]::new(); $started = $false
    for ($j = $i + 1; $j -lt $lines.Count; $j++) {
      $l = $lines[$j].Trim()
      if ($l -eq '{') { $depth++; if (-not $started) { $started = $true; continue } }
      elseif ($l -eq '}') { $depth--; if ($depth -eq 0) { break } }
      if ($started -and $l) { $body.Add($l) }
    }
    $res[$m.Groups[1].Value] = [pscustomobject]@{ Args = [int]$m.Groups[2].Value; Kind = $m.Groups[3].Value; Body = $body.ToArray(); Line = $i + 1 }
  }
  return $res
}
# 只取 GPU0 块里的方法；HRX0 的 _STA 已在 3a3 单独核对。
$methods = Get-MethodBodies ($gpu0 -split "`r?`n")
Assert-True ((@($methods.Keys) -join ',') -eq (@($ExpectedMethods.Keys) -join ',')) `
  ("methods in order {0} (got {1})" -f (@($ExpectedMethods.Keys) -join ','), (@($methods.Keys) -join ','))
foreach ($name in $ExpectedMethods.Keys) {
  if (-not $methods.Contains($name)) { Assert-True $false "method $name present"; continue }
  $got = $methods[$name]; $exp = $ExpectedMethods[$name]
  Assert-True ($got.Args -eq $exp.Args -and $got.Kind -eq 'Serialized') ("method {0}: {1} argument(s), Serialized" -f $name, $exp.Args)
  $expLines = @($exp.Body -split "`r?`n" | ForEach-Object { $_.Trim() } | Where-Object { $_ })
  $same = ($expLines.Count -eq $got.Body.Count)
  if ($same) { for ($k = 0; $k -lt $expLines.Count; $k++) { if ($expLines[$k] -cne $got.Body[$k]) { $same = $false; break } } }
  Assert-True $same ("method {0}: body matches the expected text ({1} lines)" -f $name, $expLines.Count)
  if (-not $same) {
    Out-Line "    expected:"; $expLines | ForEach-Object { Out-Line "      $_" }
    Out-Line "    got (gpu0-ssdt.dsl line $($got.Line)):"; $got.Body | ForEach-Object { Out-Line "      $_" }
  }
}

# ---- 3e. M.2 B 键槽的控制线节点 WWS0 ----
# 节点没有本项目的驱动：_HID 是 PNP0C02（主板资源），由 Windows 自带的 machine.inf 以空驱动接管。
# 开机时 _INI 把三根控制线依次设为输出高。三根线、次序与间隔按下表录入，与 ASL 有意双重录入：
# 每根线先写 SWPORT_DR_L、再写 SWPORT_DDR_L，写入值 = (1 << (16 + 位号)) | (1 << 位号)，高 16 位是写掩码；
# 三根脚的位号都小于 16，都在 L 寄存器里。Value 一列按脚号手算，与 rk3588peek-lte 的 test\test-lines.c
# 的期望值相同；下面再由 Pin 算一遍，两者必须相等。
$WwanLines = @(
  [pscustomobject]@{ Name = 'power';    Group = 2; Pin = 9;  Region = 'G2PT'; Dr = 'G2DR'; Ddr = 'G2DD'; Value = 0x02000200 }   # GPIO2_B1
  [pscustomobject]@{ Name = 'airplane'; Group = 3; Pin = 6;  Region = 'G3PT'; Dr = 'G3DR'; Ddr = 'G3DD'; Value = 0x00400040 }   # GPIO3_A6
  [pscustomobject]@{ Name = 'reset';    Group = 2; Pin = 11; Region = 'G2PT'; Dr = 'G2DR'; Ddr = 'G2DD'; Value = 0x08000800 }   # GPIO2_B3
)
$WwanDelayMs = 500
# 三个内存域：GPIO2、GPIO3 各从 SWPORT_DR_L（+0x00）到 SWPORT_DDR_L（+0x08），CRU 只取 GATE_CON17（+0x844）。
# 基址按字符串写，理由同 GPU0：pwsh 把 0xFEC30000 这类字面量解析成负 Int32。
$WwanRegions = @(
  @{ Name = 'G2PT'; Base = '0xFEC30000'; Len = '0x0C'; Fields = 'G2DR,32,Offset(0x08),G2DD,32' }
  @{ Name = 'G3PT'; Base = '0xFEC40000'; Len = '0x0C'; Fields = 'G3DR,32,Offset(0x08),G3DD,32' }
  @{ Name = 'WCRU'; Base = '0xFD7C0844'; Len = '0x04'; Fields = 'G017,32' }
)
$wws0 = Get-DeviceBlock $dslLines 'WWS0'
Assert-True ($null -ne $wws0) 'Device (WWS0) block found'
$wwsText = "$wws0"
$wwsFlat = [regex]::Replace($wwsText, '//[^\n]*', '') -replace '\s', ''
$wwsAt = $dslText.IndexOf('Device (WWS0)')
Assert-True (([regex]::Matches($dslText, 'Device \(WWS0\)')).Count -eq 1) 'Device (WWS0) appears exactly once'
Assert-True ($usbcAt -ge 0 -and $wwsAt -gt $usbcAt) 'Device (WWS0) comes after Device (USBC)'
Assert-True ($wwsText -match 'Name \(_HID, "PNP0C02"') 'WWS0 _HID "PNP0C02" (motherboard resources, inbox null driver)'
Assert-True ($wwsText -match 'Name \(_UID, 0x09\)') 'WWS0 _UID 9'
foreach ($bad in '_CID', '_ADR', '_CRS', '_STA', '_DEP', '_PS0', '_PS3', '_PR0', '_PR3', '_RST', '_DSD', '_DSM') {
  Assert-True (-not ($wwsText -match [regex]::Escape($bad))) "no $bad in WWS0"
}
Assert-True (([regex]::Matches($wwsText, 'OperationRegion \(')).Count -eq $WwanRegions.Count) `
  ("WWS0 has exactly {0} OperationRegions" -f $WwanRegions.Count)
foreach ($r in $WwanRegions) {
  Assert-True ($wwsText -match ('OperationRegion \({0}, SystemMemory, {1}, {2}\)' -f $r.Name, $r.Base, $r.Len)) `
    ("WWS0 OperationRegion {0} SystemMemory {1} length {2}" -f $r.Name, $r.Base, $r.Len)
  Assert-True $wwsFlat.Contains(('Field({0},DWordAcc,NoLock,WriteAsZeros){{{1}}}' -f $r.Name, $r.Fields)) `
    ("WWS0 Field {0} DWordAcc, NoLock, WriteAsZeros: {1}" -f $r.Name, $r.Fields)
}
# 每根线：写入值只含本位的数据与本位的掩码；掩码不含 GPIO2_B6（第 14 位，Type-C 的 VBUS 使能）；
# 线所在的内存域的基址 = GPIO1 的 0xFEC20000 + (组号 - 1) * 0x10000。
$gpioBase1 = [Convert]::ToUInt32('FEC20000', 16)
foreach ($l in $WwanLines) {
  $calc = (1 -shl (16 + $l.Pin)) -bor (1 -shl $l.Pin)
  Assert-True ($l.Pin -lt 16 -and $calc -eq $l.Value) ("WWS0 {0}: write value 0x{1:X8} = (1 << (16 + {2})) | (1 << {2})" -f $l.Name, $l.Value, $l.Pin)
  Assert-True ((($l.Value -shr 16) -eq ($l.Value -band 0xFFFF)) -and (($l.Value -band 0xFFFF) -eq (1 -shl $l.Pin))) `
    ("WWS0 {0}: the write mask and the data are the single bit {1}" -f $l.Name, $l.Pin)
  Assert-True ($l.Group -ne 2 -or ((($l.Value -shr 16) -band (1 -shl 14)) -eq 0)) ("WWS0 {0}: the write mask does not cover GPIO2_B6" -f $l.Name)
  $reg = @($WwanRegions | Where-Object { $_.Name -eq $l.Region })
  Assert-True ($reg.Count -eq 1 -and [Convert]::ToUInt32($reg[0].Base, 16) -eq ($gpioBase1 + [uint32](($l.Group - 1) * 0x10000))) `
    ("WWS0 {0}: region {1} is the GPIO{2} controller" -f $l.Name, $l.Region, $l.Group)
}
# _INI 的期望方法体由上表生成：GATE_CON17 的 bit0（PCLK_GPIO2）与 bit2（PCLK_GPIO3）都为 0（门开）时才写；
# 每根线两笔（DR、DDR），相邻两根之间一次 Sleep。写法是 iasl 20230628 的反汇编写法。
$wwsExpect = [Collections.Generic.List[string]]::new()
$wwsExpect.Add('If (((G017 & 0x05) == Zero))')
$wwsExpect.Add('{')
for ($i = 0; $i -lt $WwanLines.Count; $i++) {
  if ($i -gt 0) { $wwsExpect.Add(('Sleep (0x{0:X4})' -f $WwanDelayMs)) }
  $wwsExpect.Add(('{0} = 0x{1:X8}' -f $WwanLines[$i].Dr, $WwanLines[$i].Value))
  $wwsExpect.Add(('{0} = 0x{1:X8}' -f $WwanLines[$i].Ddr, $WwanLines[$i].Value))
}
$wwsExpect.Add('}')
$wwsMethods = Get-MethodBodies ($wwsText -split "`r?`n")
Assert-True ((@($wwsMethods.Keys) -join ',') -eq '_INI') ("WWS0 has exactly one method, _INI (got {0})" -f (@($wwsMethods.Keys) -join ','))
if ($wwsMethods.Contains('_INI')) {
  $got = $wwsMethods['_INI']
  Assert-True ($got.Args -eq 0 -and $got.Kind -eq 'Serialized') 'WWS0 _INI: 0 arguments, Serialized'
  $same = ($wwsExpect.Count -eq $got.Body.Count)
  if ($same) { for ($k = 0; $k -lt $wwsExpect.Count; $k++) { if ($wwsExpect[$k] -cne $got.Body[$k]) { $same = $false; break } } }
  Assert-True $same ("WWS0 _INI: gate check, then power, airplane, reset (DR then DDR each), Sleep {0} ms between lines ({1} lines)" -f $WwanDelayMs, $wwsExpect.Count)
  if (-not $same) {
    Out-Line "    expected:"; $wwsExpect | ForEach-Object { Out-Line "      $_" }
    Out-Line "    got:"; $got.Body | ForEach-Object { Out-Line "      $_" }
  }
}

# ---- 3f. 带音频节点的表：GPU0、HRX0、USBC、WWS0 与缺省表逐字相同，另加三个 I2S 节点与它们的 _INI ----
# 生成驱动包时，这张表改名为 ACPITABL.DAT 并缺省安装；不带音频节点的表改名为 ACPITABL-no-audio.DAT。
# 板上同一时间只能有一张 System32\ACPITABL.DAT，安装脚本以 -NoAudioNodes 选择不带音频节点的表。
Out-Line "=== audio table (iasl -we -D $audioSuffix)"
$ca = Invoke-Wsl $wSrcDir @('iasl', '-we', '-D', $audioSuffix, '-p', "$wOut/$audioBase", $srcLeaf)
Assert-True ($ca.Code -eq 0) 'iasl exit code 0 (audio table)'
$sa = [regex]::Match($ca.Text, '(\d+) Errors?, (\d+) Warnings?, (\d+) Remarks?')
Assert-True ($sa.Success -and $sa.Groups[1].Value -eq '0' -and $sa.Groups[2].Value -eq '0' -and $sa.Groups[3].Value -eq '0') `
  ("audio table iasl summary '0 Errors, 0 Warnings, 0 Remarks' (got '" + $sa.Value + "')")
$audioAml = Join-Path $OutDir "$audioBase.aml"
if (-not (Test-Path -LiteralPath $audioAml)) { Save-Log; throw "no AML produced ($audioAml); see $logPath" }
$audioDat = Join-Path $OutDir 'ACPITABL-audio.DAT'
Move-Item -LiteralPath $audioAml $audioDat

Out-Line "=== table header (ACPITABL-audio.DAT)"
$ba = [IO.File]::ReadAllBytes($audioDat)
$ascA = { param($o, $n) [Text.Encoding]::ASCII.GetString($ba, $o, $n) }
$csumA = 0; foreach ($x in $ba) { $csumA = ($csumA + $x) -band 0xFF }
Out-Line ("  length {0} bytes, sha256 {1}" -f $ba.Length, (Get-FileHash -LiteralPath $audioDat -Algorithm SHA256).Hash.ToLower())
Assert-True ($ba.Length -gt $b.Length) 'the audio table is larger than the default one (two extra devices)'
Assert-True ((& $ascA 0 4) -eq 'SSDT') "audio table signature 'SSDT'"
Assert-True ([BitConverter]::ToUInt32($ba, 4) -eq $ba.Length) 'audio table header length = file length'
Assert-True ($ba[8] -eq 2) 'audio table revision 2'
Assert-True ($csumA -eq 0) 'audio table checksum: all bytes sum to 0 (mod 256)'
Assert-True ((& $ascA 10 6) -eq 'RKCP  ') "audio table OEM ID 'RKCP  '"
Assert-True ((& $ascA 16 8) -eq 'RKGPU   ') "audio table OEM Table ID 'RKGPU   '"
Assert-True ([BitConverter]::ToUInt32($ba, 24) -eq 1) 'audio table OEM revision 1'
Assert-True ((& $ascA 28 4) -eq 'INTL') "audio table compiler ID 'INTL'"

Out-Line "=== disassemble the audio table (iasl -d) and check"
$da = Invoke-Wsl $wOut @('iasl', '-p', $audioBase, '-d', 'ACPITABL-audio.DAT')
Assert-True ($da.Code -eq 0) 'iasl -d exit code 0 (audio table)'
$dslAudio = Join-Path $OutDir "$audioBase.dsl"
if (-not (Test-Path -LiteralPath $dslAudio)) { Save-Log; throw "no disassembly produced ($dslAudio); see $logPath" }
$dslTextA = [IO.File]::ReadAllText($dslAudio)
$dslLinesA = $dslTextA -split "`r?`n"

# 四个设备的块与缺省表逐个比对：资源、方法体、注释的写法都相同才算"逐字相同"。
foreach ($dev in 'GPU0', 'HRX0', 'USBC', 'WWS0') {
  $defBlock = ConvertTo-NormText (Get-DeviceBlock $dslLines $dev)
  $audBlock = ConvertTo-NormText (Get-DeviceBlock $dslLinesA $dev)
  Assert-True ([bool]$defBlock -and $defBlock -ceq $audBlock) `
    ("audio table: Device ({0}) block is identical to the default table's" -f $dev)
}
# 温控区与设备块使用同一大括号配对规则，检查限定在本区，避免别的对象满足断言。
function Assert-ThermalZone([string]$text, [string]$what, [switch]$Test) {
  $zone = Get-DeviceBlock ($text -split "`r?`n") 'TZG0' 'ThermalZone'
  Assert-True (([regex]::Matches($text, 'ThermalZone \(TZG0\)')).Count -eq 1) "$what`: exactly one ThermalZone (TZG0)"
  Assert-True ($zone -match '(?s)Name \(_TZD, Package \(0x01\).*?\\_SB\.GPU0\s*\}\)') "$what`: _TZD contains only \_SB.GPU0"
  Assert-True ($zone -match 'Method \(_DEP, 0, NotSerialized\)') "$what`: _DEP is a zero-argument method"
  Assert-True ($zone -match 'Method \(_DSM, 4, Serialized\)' -and
    $zone -match '14d399cd-7a27-4b18-8fb4-7cb7b9f4e500') "$what`: _DSM uses the Microsoft thermal UUID"
  Assert-True ($zone -match 'OperationRegion \(TSRG, SystemMemory, 0xFEC00000, 0x30\)' -and
    $zone -match '(?s)Field \(TSRG, DWordAcc, NoLock, Preserve\).*?Offset \(0x2C\),\s*PTMP,\s*32') "$what`: local DATA(0) field at 0xFEC0002C"
  Assert-True ($zone -match 'Method \(_TMP, 0, Serialized\)' -and $zone -notmatch '\bPTMP\s*=') "$what`: _TMP reads the temperature field without writing it"
  foreach ($value in @(@('_TC1', '0x02'), @('_TC2', '0x03'), @('_TSP', '0x0A'))) {
    Assert-True ($zone -match ('Name \({0}, {1}\)' -f $value[0], $value[1])) ("$what`: {0} is {1}" -f $value[0], $value[1])
  }
  if ($Test) {
    Assert-True ($zone -match 'Method \(_PSV, 0, Serialized\)' -and $zone -match 'Name \(PTRP, Zero\)') "$what`: _PSV is the latched test method"
  } else {
    Assert-True ($zone -match 'Name \(_PSV, 0x0DFE\)' -and $zone -notmatch '\bPTRP\b') "$what`: _PSV is 85 C, without the test latch"
  }
  return ConvertTo-NormText $zone
}
$thermalDefault = Assert-ThermalZone $dslText 'default table'
$thermalAudio = Assert-ThermalZone $dslTextA 'audio table'
Assert-True ([bool]$thermalDefault -and $thermalDefault -ceq $thermalAudio) 'audio table: TZG0 block is identical to the default table'
Assert-True (([regex]::Matches($dslTextA, 'Device \(I2H0\)')).Count -eq 1) 'audio table: Device (I2H0) appears exactly once'
Assert-True (([regex]::Matches($dslTextA, 'Device \(I2H1\)')).Count -eq 1) 'audio table: Device (I2H1) appears exactly once'
Assert-True (([regex]::Matches($dslTextA, 'Device \(I2D0\)')).Count -eq 1) 'audio table: Device (I2D0) appears exactly once'
Assert-True (([regex]::Matches($dslTextA, 'Device \(HRXA\)')).Count -eq 1) 'audio table: Device (HRXA) appears exactly once'
Assert-True (-not ($dslTextA -match 'Device \(I2S[456]\)')) 'audio table: no Device (I2S4) / Device (I2S5) / Device (I2S6) (node names differ from the firmware)'
$usbcAtA = $dslTextA.IndexOf('Device (USBC)')
$i2h0AtA = $dslTextA.IndexOf('Device (I2H0)')
$i2h1AtA = $dslTextA.IndexOf('Device (I2H1)')
$i2d0AtA = $dslTextA.IndexOf('Device (I2D0)')
$hrxaAtA = $dslTextA.IndexOf('Device (HRXA)')
Assert-True ($usbcAtA -ge 0 -and $i2h0AtA -gt $usbcAtA -and $i2h1AtA -gt $i2h0AtA -and $i2d0AtA -gt $i2h1AtA -and $hrxaAtA -gt $i2d0AtA) `
  'audio table: the four audio devices come after USBC, in the order I2H0, I2H1, I2D0, HRXA'
Assert-True (([regex]::Matches($dslTextA, 'Name \(_CRS, ResourceTemplate \(\)')).Count -eq 7) `
  'audio table: exactly seven _CRS (GPU0, HRX0, USBC, I2H0, I2H1, I2D0, HRXA)'
Assert-True (([regex]::Matches($dslTextA, 'Name \(_CCA, Zero\)')).Count -eq 3) 'audio table: _CCA 0 exactly three times (GPU0, HRX0, HRXA)'
Assert-True (([regex]::Matches($dslTextA, 'Method \(_STA, ')).Count -eq 5) `
  'audio table: five _STA (HRX0 and HRXA are NotSerialized, the three I2S nodes are Serialized)'
Assert-True (([regex]::Matches($dslTextA, 'Method \(_INI, 0, Serialized\)')).Count -eq 4) 'audio table: four _INI (WWS0, I2H0, I2H1, I2D0)'
Assert-True (([regex]::Matches($dslTextA, '(Name|Method) \(_DEP, ')).Count -eq 5) 'audio table: five _DEP (I2H0, I2H1, I2D0, HRXA, TZG0)'
Assert-True (([regex]::Matches($dslTextA, 'OperationRegion \(')).Count -eq 12) `
  'audio table: twelve OperationRegions (PMUR, CRUR, G2PT, G3PT, WCRU, I5C0, I6C0, S2C0, S2GC, S2RS, S2PM, TSRG)'
Assert-True (([regex]::Matches($dslTextA, '\bExternal \(')).Count -eq 3) 'audio table: exactly three Externals'
Assert-True ($dslTextA -match 'External \(_SB_\.DMA1, DeviceObj\)') 'audio table: External \_SB.DMA1 DeviceObj'
Assert-True ($dslTextA -match 'External \(_SB_\.DMA2, DeviceObj\)') 'audio table: External \_SB.DMA2 DeviceObj'
Assert-True ($dslTextA -match 'External \(_SB_\.TADC, DeviceObj\)') 'audio table: External \_SB.TADC DeviceObj'
Assert-True (([regex]::Matches($dslTextA, 'Name \(_HID, "RKCP3003"\)')).Count -eq 3) 'audio table: all three audio output nodes _HID "RKCP3003"'

# 四个音频节点的 _DEP 是方法而不是数据对象：节点块里有方法声明，有 CondRefOf (\_SB.DMA1/2)，包里的名字只在
# 条件成立的分支里。写成 Name 数据对象时这个名字在表载入时就要解析，固件没有该设备时整表能否载入没有参考，
# 因此另判一条“块里没有 Name (_DEP”。
function Assert-AudioDep([string]$text, [string]$what, [string]$dma = 'DMA2') {
  Assert-True ($text -match 'Method \(_DEP, 0, NotSerialized\)') "$what`: _DEP is a method"
  Assert-True ($text -match ('If \(CondRefOf \(\\_SB\.' + $dma + '\)\)')) "$what`: _DEP probes \_SB.$dma with CondRefOf"
  Assert-True ($text -match ('(?s)If \(CondRefOf \(\\_SB\.' + $dma + '\)\)\s*\{\s*Return \(Package \(0x01\)\s*\{\s*\\_SB\.' + $dma + '\s*\}\)')) `
    "$what`: _DEP returns one element, \_SB.$dma, in the CondRefOf branch"
  Assert-True (-not ($text -match 'Name \(_DEP')) "$what`: no _DEP package data object"
}

# 每个节点的资源、_DSD、_DEP、_INI 的三笔写入（整字）与 _STA 的固件节点探测。
# _INI 的写入值按高 16 位写使能掩码折算：CLKSEL_CON140 的 [9:5] 与 bit10、CLKSEL_CON144 的 [7:3] 与
# bit8 是源与源分频，CLKSEL_CON141、CON145 是整字的小数分频（分子 [31:16]、分母 [15:0]），
# CLKSEL_CON142、CON146 的 [1:0] 是 MCLK 选择。
$wantI2s = @(
  @{ Name = 'I2H0'; Uid = '0x05'; Addr = '0xFDDF0000'; Gsiv = 217; Tx = '0x02'; Port = 'Zero'
    Reg = 'I5C0'; Base = '0xFD7C0530'; Src = 'I2S5'
    W0 = '0x07E00400'; W1 = '0x00010040'; W2 = '0x00030001'; F0 = 'S140'; F1 = 'S141'; F2 = 'S142' },
  @{ Name = 'I2H1'; Uid = '0x06'; Addr = '0xFDDF4000'; Gsiv = 218; Tx = '0x04'; Port = 'One'
    Reg = 'I6C0'; Base = '0xFD7C0540'; Src = 'I2S6'
    W0 = '0x01F80100'; W1 = '0x00010040'; W2 = '0x00030001'; F0 = 'S144'; F1 = 'S145'; F2 = 'S146' }
)
foreach ($w in $wantI2s) {
  $t = ConvertTo-NormText (Get-DeviceBlock $dslLinesA $w.Name)
  # 压平前先去掉行注释：iasl 在资源描述符后面加的"// Address Base"一类注释会夹在参数之间。
  $flat = ([regex]::Replace($t, '//[^\n]*', '') -replace '\s', '')
  Assert-True ($t -match ('Name \(_UID, ' + $w.Uid + '\)')) ("audio table: {0} _UID {1}" -f $w.Name, $w.Uid)
  Assert-True ($flat.Contains('Memory32Fixed(ReadWrite,' + $w.Addr + ',0x00001000')) `
    ("audio table: {0} _CRS memory {1} / 0x1000" -f $w.Name, $w.Addr)
  $irqA = [regex]::Match($flat, 'Interrupt\((ResourceConsumer,Level,ActiveHigh,Exclusive[^)]*)\)\{0x([0-9A-F]+),\}')
  Assert-True ($irqA.Success -and [Convert]::ToUInt32($irqA.Groups[2].Value, 16) -eq $w.Gsiv) `
    ("audio table: {0} _CRS interrupt GSIV {1}" -f $w.Name, $w.Gsiv)
  foreach ($dsd in @(@('rockchip,dma', '"DMA2"'), @('rockchip,tx', $w.Tx), @('rockchip,tplg', '"hdmi"'),
      @('rockchip,hdmi-port', $w.Port))) {
    Assert-True $flat.Contains('"' + $dsd[0] + '",' + $dsd[1]) `
      ("audio table: {0} _DSD {1} = {2}" -f $w.Name, $dsd[0], $dsd[1])
  }
  Assert-AudioDep $t ("audio table: " + $w.Name)
  Assert-True ($t -match ('OperationRegion \(' + $w.Reg + ', SystemMemory, ' + $w.Base + ', 0x0C\)')) `
    ("audio table: {0} _INI OperationRegion {1} at {2}" -f $w.Name, $w.Reg, $w.Base)
  Assert-True ($t -match ('(?m)^\s*' + $w.F0 + ',\s+32,\s*$')) ("audio table: {0} _INI field {1}" -f $w.Name, $w.F0)
  Assert-True ($t -match ('(?m)^\s*' + $w.F1 + ',\s+32,\s*$')) ("audio table: {0} _INI field {1}" -f $w.Name, $w.F1)
  Assert-True ($t -match ('(?m)^\s*' + $w.F2 + ',\s+32\s*$')) ("audio table: {0} _INI field {1}" -f $w.Name, $w.F2)
  Assert-True ($t -match ('(?m)^\s*' + $w.F0 + ' = ' + $w.W0 + '\s*$')) `
    ("audio table: {0} _INI writes the source and its divider {1}" -f $w.Name, $w.W0)
  Assert-True ($t -match ('(?m)^\s*' + $w.F1 + ' = ' + $w.W1 + '\s*$')) `
    ("audio table: {0} _INI writes the fractional divider {1}" -f $w.Name, $w.W1)
  Assert-True ($t -match ('(?m)^\s*' + $w.F2 + ' = ' + $w.W2 + '\s*$')) `
    ("audio table: {0} _INI writes the MCLK select {1}" -f $w.Name, $w.W2)
  Assert-True ($t -match ('CondRefOf \(\\_SB\.' + $w.Src + '\)')) ("audio table: {0} _STA probes (\\_SB.{1})" -f $w.Name, $w.Src)
  Assert-True (([regex]::Matches($t, 'Return \(0x0F\)')).Count -eq 1) `
    ("audio table: {0} _STA returns 0x0F when the firmware node is absent" -f $w.Name)
}

# 掩码覆盖的位号（低 16 位）：连续的一段写成 "5..0"，不连续的几位用逗号分开，例如 "13, 10"。
function Format-MaskBits([int]$mask) {
  $runs = @()
  $b = 15
  while ($b -ge 0) {
    if (($mask -band (1 -shl $b)) -eq 0) { $b--; continue }
    $hi = $b
    while ($b -ge 0 -and ($mask -band (1 -shl $b)) -ne 0) { $b-- }
    $lo = $b + 1
    if ($hi -eq $lo) { $runs += "$hi" } else { $runs += "$hi..$lo" }
  }
  if ($runs.Count -eq 0) { return 'no bit' }
  return 'bits ' + ($runs -join ', ')
}

# I2D0：DP0 的音频输入 SPDIF_TX2，供社区的 rk3xi2sbus 与补丁版 csaudiork3x 用；节点内容对应
# docs/install/acpi/README.md 的"DP 音频的 SPDIF 节点"一节。SPDIF_TX2 与 DP0 同在 PD_VO0，走 DMA1 请求号 6；
# _INI 配 MCLK_SPDIF2_DP0 = 24.576 MHz（512 × 48 kHz）并打开四个门、放开两个复位；_STA 多一条判据，PD_VO0 没上电时返回 0。
$i2d0 = ConvertTo-NormText (Get-DeviceBlock $dslLinesA 'I2D0')
Assert-True ($null -ne $i2d0) 'audio table: Device (I2D0) block found'
if ($i2d0) {
  # 压平前先去掉行注释，理由同上。
  $flat0 = ([regex]::Replace($i2d0, '//[^\n]*', '') -replace '\s', '')
  Assert-True ($i2d0 -match 'Name \(_HID, "RKCP3003"\)') 'audio table: I2D0 _HID "RKCP3003"'
  Assert-True ($i2d0 -match 'Name \(_UID, 0x04\)') 'audio table: I2D0 _UID 4 (DP0 audio node)'
  Assert-True $flat0.Contains('Memory32Fixed(ReadWrite,0xFDDB0000,0x00001000,)') `
    'audio table: I2D0 _CRS memory 0xFDDB0000 / 0x1000 (SPDIF_TX2)'
  $irq0 = [regex]::Match($flat0, 'Interrupt\((ResourceConsumer,Level,ActiveHigh,Exclusive[^)]*)\)\{0x([0-9A-F]+),\}')
  Assert-True ($irq0.Success -and [Convert]::ToUInt32($irq0.Groups[2].Value, 16) -eq 227) `
    'audio table: I2D0 _CRS interrupt GSIV 227 (SPI 195)'
  foreach ($dsd in @(@('rockchip,dma', '"DMA1"'), @('rockchip,tx', '0x06'), @('rockchip,tplg', '"hdmi"'),
      @('rockchip,hdmi-port', '0x02'))) {
    Assert-True $flat0.Contains('"' + $dsd[0] + '",' + $dsd[1]) `
      ("audio table: I2D0 _DSD {0} = {1}" -f $dsd[0], $dsd[1])
  }
  Assert-AudioDep $i2d0 'audio table: I2D0' 'DMA1'
  # 三处 CRU 选择器与门控、复位各开一个内存域；PMU1 的内存域只给 _STA 读 BISR_STATUS4 的 bit17。
  $regs0 = @(@{ Name = 'S2C0'; Base = '0xFD7C04E8'; Len = '0x0C'; Fields = 'S122,32,S123,32,S124,32' }
    @{ Name = 'S2GC'; Base = '0xFD7C08E4'; Len = '0x04'; Fields = 'G057,32' }
    @{ Name = 'S2RS'; Base = '0xFD7C0AE4'; Len = '0x04'; Fields = 'R057,32' }
    @{ Name = 'S2PM'; Base = '0xFD8D8290'; Len = '0x04'; Fields = 'PWR4,32' })
  foreach ($r in $regs0) {
    Assert-True ($i2d0 -match ('OperationRegion \({0}, SystemMemory, {1}, {2}\)' -f $r.Name, $r.Base, $r.Len)) `
      ("audio table: I2D0 OperationRegion {0} SystemMemory {1} length {2}" -f $r.Name, $r.Base, $r.Len)
    Assert-True $flat0.Contains(('Field({0},DWordAcc,NoLock,Preserve){{{1}}}' -f $r.Name, $r.Fields)) `
      ("audio table: I2D0 Field {0} DWordAcc, NoLock, Preserve: {1}" -f $r.Name, $r.Fields)
  }
  # 五笔写入：MCLK_SPDIF2_DP0 = AUPLL 786.432 MHz * 2 / 64 = 24.576 MHz（512 × 48 kHz），四个门打开、两个复位放开。
  # CLKSEL_CON123 是整字的小数分频，没有写使能掩码。
  $writes0 = @(@('S122', '0x01F80100', 'the source (AUPLL) and its divider'),
    @('S123', '0x00020040', 'the fractional divider 2/64 (24.576 MHz)'),
    @('S124', '0x00030001', 'the MCLK select'),
    @('G057', '0x003C0000', 'the four gates of SPDIF2_DP0 opened'),
    @('R057', '0x00440000', 'the H and M domain resets of SPDIF2_DP0 released'))
  foreach ($wv in $writes0) {
    Assert-True ($i2d0 -match ('(?m)^\s*' + $wv[0] + ' = ' + $wv[1] + '\s*$')) `
      ("audio table: I2D0 _INI writes {0} = {1}: {2}" -f $wv[0], $wv[1], $wv[2])
  }
  # 掩码（高 16 位）只覆盖 SPDIF2_DP0 自己的位：CLKSEL_CON122 [8:3]、CLKSEL_CON124 [1:0]、
  # GATE_CON57 [5:2]、SOFTRST_CON57 bit6 与 bit2。
  $masks0 = @(@{ F = 'S122'; V = 0x01F80100; Mask = 0x000001F8 }
    @{ F = 'S124'; V = 0x00030001; Mask = 0x00000003 }
    @{ F = 'G057'; V = 0x003C0000; Mask = 0x0000003C }
    @{ F = 'R057'; V = 0x00440000; Mask = 0x00000044 })
  foreach ($m in $masks0) {
    Assert-True (($m.Mask -ne 0) -and (($m.V -shr 16) -eq $m.Mask) -and (($m.V -band 0xFFFF) -eq ($m.V -band $m.Mask))) `
      ("audio table: I2D0 _INI {0}: write 0x{1:X8}, mask 0x{2:X4} covers {3} of that register" -f $m.F, $m.V, $m.Mask,
        (Format-MaskBits $m.Mask))
  }
  Assert-True ($i2d0 -match 'CondRefOf \(\\_SB\.SPD2\)') 'audio table: I2D0 _STA probes (\_SB.SPD2)'
  Assert-True ($i2d0 -match '\(\(\(PWR4 >> 0x11\) & One\) == Zero\)') `
    'audio table: I2D0 _STA returns 0 when PMU1 BISR_STATUS4 bit17 (PD_VO0) is 0'
  Assert-True (([regex]::Matches($i2d0, 'Return \(0x0F\)')).Count -eq 1) `
    'audio table: I2D0 _STA returns 0x0F when \_SB.SPD2 is absent and PD_VO0 is up'
}

# HRXA：HDMI 接收一侧的音频输入设备（I2S7_8CH），给本项目的输入音频驱动 rk3588hdmirxaud.sys 绑定；
# 节点内容对应 docs/hdmi-rx/capture/audio/design.md 的"HRXA 节点"一节。与三个 I2S 节点不同：没有 _INI 与
# OperationRegion（I2S7 的门控与复位由驱动在两项判定通过后自己写），_STA 直接返回 0xF，多一个 _CCA 0。
$hrxa = ConvertTo-NormText (Get-DeviceBlock $dslLinesA 'HRXA')
Assert-True ($null -ne $hrxa) 'audio table: Device (HRXA) block found'
if ($hrxa) {
  # 压平前先去掉行注释：iasl 在资源描述符后面加的"// Address Base"一类注释会夹在参数之间。
  $hrxaFlat = ([regex]::Replace($hrxa, '//[^\n]*', '') -replace '\s', '')
  Assert-True ($hrxa -match 'Name \(_HID, "RKCP3009"\)') 'audio table: HRXA _HID "RKCP3009"'
  Assert-True ($hrxa -match 'Name \(_UID, Zero\)') 'audio table: HRXA _UID 0'
  Assert-True ($hrxa -match 'Name \(_CCA, Zero\)') 'audio table: HRXA _CCA 0'
  Assert-True ($hrxa -match '(?s)Method \(_STA, 0, NotSerialized\).*?\{\s*Return \(0x0F\)\s*\}') `
    'audio table: HRXA _STA returns 0xF (plain, no CondRefOf probe)'
  Assert-True $hrxaFlat.Contains('Memory32Fixed(ReadWrite,0xFDDF8000,0x00001000,)') `
    'audio table: HRXA _CRS memory 0xFDDF8000 / 0x1000 (I2S7_8CH)'
  $irqX = [regex]::Match($hrxaFlat, 'Interrupt\((ResourceConsumer,Level,ActiveHigh,Exclusive[^)]*)\)\{0x([0-9A-F]+),\}')
  Assert-True ($irqX.Success -and [Convert]::ToUInt32($irqX.Groups[2].Value, 16) -eq 219) `
    'audio table: HRXA _CRS interrupt GSIV 219 (SPI 187)'
  Assert-True $hrxaFlat.Contains('"rockchip,dma","DMA2"') 'audio table: HRXA _DSD "rockchip,dma" = "DMA2"'
  $rxVal = [regex]::Match($hrxaFlat, '"rockchip,rx",(0x[0-9A-F]+)')
  Assert-True ($rxVal.Success -and [Convert]::ToUInt32($rxVal.Groups[1].Value, 16) -eq 21) `
    'audio table: HRXA _DSD "rockchip,rx" = 21 (DMAC2 peripheral request)'
  Assert-AudioDep $hrxa 'audio table: HRXA'
  # _STA 直接返回 0xF（上面已断言方法体只有一句 Return），因此这里只判这两项不存在；方法式 _DEP 里的
  # CondRefOf 不在此列。
  foreach ($bad in 'OperationRegion', '_INI') {
    Assert-True (-not ($hrxa -match $bad)) "audio table: no $bad in HRXA"
  }
}

$roundtrips = @(@{ Dsl = "$baseName.dsl"; Dat = $dat; What = 'ACPITABL.DAT' },
                @{ Dsl = "$audioBase.dsl"; Dat = $audioDat; What = 'ACPITABL-audio.DAT' })
if ($ThermalTest) {
  Out-Line '=== thermal test table (audio nodes, first temperature plus 3 C)'
  $ct = Invoke-Wsl $wSrcDir @('iasl', '-we', '-D', $audioSuffix, '-D', 'RKG_SSDT_TZ_TEST', '-p', "$wOut/$thermalBase", $srcLeaf)
  $st = [regex]::Match($ct.Text, '(\d+) Errors?, (\d+) Warnings?, (\d+) Remarks?')
  Assert-True ($ct.Code -eq 0 -and $st.Success -and $st.Groups[1].Value -eq '0' -and
    $st.Groups[2].Value -eq '0' -and $st.Groups[3].Value -eq '0') 'thermal test table: iasl 0 Errors, 0 Warnings, 0 Remarks'
  $thermalAml = Join-Path $OutDir "$thermalBase.aml"
  if (-not (Test-Path -LiteralPath $thermalAml)) { Save-Log; throw "no thermal test AML produced ($thermalAml); see $logPath" }
  $thermalDat = Join-Path $OutDir 'ACPITABL-tztest.DAT'
  Move-Item -LiteralPath $thermalAml $thermalDat
  $dt = Invoke-Wsl $wOut @('iasl', '-p', $thermalBase, '-d', 'ACPITABL-tztest.DAT')
  Assert-True ($dt.Code -eq 0) 'thermal test table: iasl -d exit code 0'
  $thermalDsl = Join-Path $OutDir "$thermalBase.dsl"
  if (-not (Test-Path -LiteralPath $thermalDsl)) { Save-Log; throw "no thermal test disassembly produced ($thermalDsl); see $logPath" }
  $null = Assert-ThermalZone ([IO.File]::ReadAllText($thermalDsl)) 'thermal test table' -Test
  $roundtrips += @{ Dsl = "$thermalBase.dsl"; Dat = $thermalDat; What = 'ACPITABL-tztest.DAT' }
}

# ---- 4. 回编：反汇编再编一次，必须与对应的表逐字节相同 ----
Out-Line "=== round trip (compile the disassembly again)"
foreach ($rt in $roundtrips) {
  $rtRun = Invoke-Wsl $wOut @('iasl', '-we', '-p', 'roundtrip', $rt.Dsl)
  $rtAml = Join-Path $OutDir 'roundtrip.aml'
  $rtOk = ($rtRun.Code -eq 0) -and (Test-Path -LiteralPath $rtAml)
  if ($rtOk) {
    $rtOk = (Get-FileHash -LiteralPath $rtAml).Hash -eq (Get-FileHash -LiteralPath $rt.Dat).Hash
  }
  Assert-True $rtOk ("AML compiled from the disassembly is byte-identical to {0}" -f $rt.What)
  foreach ($n in 'roundtrip.aml', 'roundtrip.dsl') { $p = Join-Path $OutDir $n; if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force } }
}

# ---- 5. 哈希 ----
Out-Line "=== SHA256SUMS"
$hashNames = @('ACPITABL.DAT', 'ACPITABL-audio.DAT', "$baseName.dsl", "$audioBase.dsl")
if ($ThermalTest) { $hashNames += 'ACPITABL-tztest.DAT', "$thermalBase.dsl" }
$sums = foreach ($n in $hashNames) {
  '{0}  {1}' -f (Get-FileHash -LiteralPath (Join-Path $OutDir $n) -Algorithm SHA256).Hash.ToLower(), $n
}
[IO.File]::WriteAllLines((Join-Path $OutDir 'SHA256SUMS'), [string[]]$sums, [Text.UTF8Encoding]::new($false))
$sums | ForEach-Object { Out-Line "  $_" }

if ($failures.Count) {
  Out-Line "RESULT: FAIL ($($failures.Count) check(s) failed)"
  Save-Log
  throw ("build-ssdt failed: " + ($failures -join '; '))
}
Out-Line "RESULT: OK  (ACPITABL.DAT $($b.Length) bytes, ACPITABL-audio.DAT $($ba.Length) bytes, iasl $iaslVersion)"
# 临时目录已由 Remove-WorkDir 清掉（失败路径由 trap 做同一件事）。
Remove-WorkDir
Save-Log
