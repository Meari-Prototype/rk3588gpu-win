# tools/board/opencl-apps.ps1：在开发板上运行 clinfo、clpeak 与 CLBlast 的 xgemm 客户端，抽出关键读数。
# 每项打一行 RESULT，末行汇总；每个程序的原始输出各存一份。只用 PowerShell 7 自带的功能。
# 抽取函数只吃文本行；-SelfTest 用电脑上跑出来的真实输出核对它们，不上板。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  在开发板上运行 clinfo、clpeak 与 clblast_client_xgemm，抽出平台、设备、算力与带宽读数。
.DESCRIPTION
  产物目录取 tools\opencl\build-apps.ps1 编出的 pkg-<arch>。脚本按固定顺序运行三个程序：
  clinfo 数 rusticl 平台的个数，抽设备名、OpenCL 版本、扩展列表与 CL_DEVICE_LUID_KHR；
  clpeak 分三次运行，每次只跑一项（全局内存带宽、单精度算力、半精度算力），每次一个超时；
  clblast_client_xgemm 跑 256 与 1024 两个尺寸。
  每项一行 "RESULT <程序> <项> <字段…> status=<pass|fail|skip>"，末行 "RESULT summary …"。
  有一项 fail 时退出码 1，其余 0。原始输出存到 -OutDir 下的 <项>.txt 与 <项>.err.txt。
  程序输出英文：经 ssh 传回的中文会变成乱码。本脚本不开窗口，板上没有可见画面。
.PARAMETER AppsDir
  产物目录，里面有 clinfo.exe、clpeak.exe、clblast.dll 与 clblast_client_xgemm.exe。
.PARAMETER OutDir
  原始输出的存放目录，缺省是 <AppsDir>\out。
.PARAMETER ExpectLuid
  适配器 LUID 的期望值，写内核日志与 kmtprobe 的那一种形式，例如 0x00000000:0x0000ac59。
  给了就多打 luid_expect（折成内存序的 16 位十六进制）与 luid_match 两个字段。
.PARAMETER SelfTest
  电脑上的自测：不运行程序，只用这个目录里的真实输出核对抽取函数，最后打 SELFTEST 汇总。
.PARAMETER KeepEnv
  保留 OCL_ICD_FILENAMES 与 RUSTICL_* 环境变量。缺省清掉：留着它们，判的就不是注册之后走系统加载器的那条路。
.EXAMPLE
  pwsh -NoProfile -File tools\board\opencl-apps.ps1 -AppsDir C:\rock5t\apps\pkg-arm64 -ExpectLuid 0x00000000:0x0000ac59
.EXAMPLE
  pwsh -NoProfile -File tools\board\opencl-apps.ps1 -SelfTest tmp\opencl-apps\samples
#>
# 文档：CMP-CTS-APPS
#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Position = 0)][string]$AppsDir = '',
    [string]$OutDir = '',
    [string]$ExpectLuid = '',
    [int]$ClinfoTimeoutSec = 60,
    [int]$ClpeakTimeoutSec = 180,
    [int]$ClblastTimeoutSec = 180,
    [int]$MaxTimeGpuMs = 500,
    [int]$ClblastRuns = 2,
    [string]$ClPeakDevice = 'opencl:0',
    [switch]$KeepEnv,
    [string]$SelfTest = ''
)
$ErrorActionPreference = 'Stop'
$inv = [Globalization.CultureInfo]::InvariantCulture
$script:checks = [Collections.Generic.List[object]]::new()   # -SelfTest 的核对结论
$script:results = [Collections.Generic.List[object]]::new()  # 已打出的 RESULT 行

# ---- 抽取函数：只吃文本行，不碰进程与文件 ----

# clinfo 的一行是 "  字段名<两个以上空格>值"。要求两个以上空格，才不会把
# "Device Extensions with Version" 当成 "Device Extensions" 取出来。
function Get-ClInfoField {
    param([string[]]$Lines, [string]$Name)
    $re = '^  ' + [regex]::Escape($Name) + '\s{2,}(\S.*?)\s*$'
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, $re)
        if ($m.Success) { return $m.Groups[1].Value }
    }
    return $null
}

# clinfo 头部：平台总数与各平台名。详细部分每个平台会再打一次 "Platform Name"，
# 所以只取前 P 条（P 是 "Number of platforms" 报的数）。
function Get-ClInfoSummary {
    param([string[]]$Lines)
    $count = -1
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^Number of platforms\s{2,}(\d+)\s*$')
        if ($m.Success) { $count = [int]$m.Groups[1].Value; break }
    }
    $names = [Collections.Generic.List[string]]::new()
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^  Platform Name\s{2,}(\S.*?)\s*$')
        if (-not $m.Success) { continue }
        $names.Add($m.Groups[1].Value)
        if ($count -ge 0 -and $names.Count -ge $count) { break }
    }
    [pscustomobject]@{
        PlatformCount = $(if ($count -ge 0) { $count } else { $names.Count })
        PlatformNames = $names.ToArray()
    }
}

# 平台名是 rusticl 的个数。PowerShell 的 -eq 对字符串不分大小写。
function Get-RusticlPlatformCount {
    param([string[]]$PlatformNames)
    @($PlatformNames | Where-Object { $_ -eq 'rusticl' }).Count
}

# clinfo 的详细部分：一个设备一块。块从 "Device Name" 起，到下一个设备或下一个平台名为止。
function Get-ClInfoDevices {
    param([string[]]$Lines)
    $devices = [Collections.Generic.List[object]]::new()
    $platform = ''
    $cur = $null
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^  Platform Name\s{2,}(\S.*?)\s*$')
        if ($m.Success) { $platform = $m.Groups[1].Value; $cur = $null; continue }
        $m = [regex]::Match($l, '^  Device Name\s{2,}(\S.*?)\s*$')
        if ($m.Success) {
            $cur = [pscustomobject]@{
                Platform = $platform
                Name     = $m.Groups[1].Value
                Block    = [Collections.Generic.List[string]]::new()
            }
            $devices.Add($cur)
            continue
        }
        if ($null -ne $cur) { $cur.Block.Add($l) }
    }
    $out = [Collections.Generic.List[object]]::new()
    foreach ($d in $devices) {
        $b = $d.Block.ToArray()
        $ext = Get-ClInfoField $b 'Device Extensions'
        $out.Add([pscustomobject]@{
            Platform       = $d.Platform
            Name           = $d.Name
            Version        = Get-ClInfoField $b 'Device Version'
            OpenClCVersion = Get-ClInfoField $b 'Device OpenCL C Version'
            LuidValid      = Get-ClInfoField $b 'Valid Device LUID'
            Luid           = Get-ClInfoField $b 'Device LUID'
            Extensions     = @($(if ($ext) { $ext -split '\s+' } else { @() }))
        })
    }
    $out.ToArray()
}

# 要报告的设备：优先给定平台下的那一个，没有就退回第一个。
function Select-ClInfoDevice {
    param([object[]]$Devices, [string]$Platform)
    foreach ($d in $Devices) { if ($d.Platform -eq $Platform) { return $d } }
    if ($Devices.Count) { return $Devices[0] }
    return $null
}

# LUID 的两种写法折成同一串小写十六进制，按内存序比较：
#   clinfo 打 "59ac-000000000000"，即 8 个字节从低地址到高地址；
#   内核日志与 kmtprobe 打 "00000000:0000ac59"，高 32 位在前、低 32 位在后，
#   开发板实测这个值对应的 8 字节是 59 ac 00 00 00 00 00 00。
function ConvertTo-LuidHex {
    param([string]$Text)
    if (-not $Text) { return $null }
    $t = $Text.Trim()
    $m = [regex]::Match($t, '^(?:0x)?([0-9a-fA-F]{1,8})\s*:\s*(?:0x)?([0-9a-fA-F]{1,8})$')
    if ($m.Success) {
        $high = [uint32]::Parse($m.Groups[1].Value, [Globalization.NumberStyles]::HexNumber, $inv)
        $low = [uint32]::Parse($m.Groups[2].Value, [Globalization.NumberStyles]::HexNumber, $inv)
        # GetBytes 在 Windows 上给的是小端，正好是内存序。
        $bytes = @([BitConverter]::GetBytes($low)) + @([BitConverter]::GetBytes($high))
        return (($bytes | ForEach-Object { $_.ToString('x2') }) -join '')
    }
    $hex = ($t -replace '[^0-9a-fA-F]', '').ToLowerInvariant()
    if ($hex.Length -eq 16) { return $hex }
    return $null
}

# clpeak 的文本输出分四层：平台行（2 空格）、设备行（4 空格）、项名行（6 空格）、
# 读数行（8 空格，"名字 : 值 单位"）。整项不支持时，项名行下面是一行 "[unsupported] 原因"。
function Get-ClPeakDevices {
    param([string[]]$Lines)
    $devices = [Collections.Generic.List[object]]::new()
    $platIndex = -1
    $plat = ''
    $dev = $null
    $section = ''
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^  Platform (\d+):\s*(.*?)\s*$')
        if ($m.Success) { $platIndex = [int]$m.Groups[1].Value; $plat = $m.Groups[2].Value; $dev = $null; continue }
        $m = [regex]::Match($l, '^    Device (\d+):\s*(.*?)\s*$')
        if ($m.Success) {
            $dev = [pscustomobject]@{
                PlatformIndex = $platIndex
                Platform      = $plat
                Index         = [int]$m.Groups[1].Value
                Name          = $m.Groups[2].Value
                Reads         = [Collections.Generic.List[object]]::new()
                Notes         = [Collections.Generic.List[object]]::new()
            }
            $devices.Add($dev)
            $section = ''
            continue
        }
        if ($null -eq $dev) { continue }
        $m = [regex]::Match($l, '^ {8}(\S+)\s*:\s*(.+?)\s*$')
        if ($m.Success) {
            $dev.Reads.Add([pscustomobject]@{ Section = $section; Row = $m.Groups[1].Value; Text = $m.Groups[2].Value })
            continue
        }
        $m = [regex]::Match($l, '^ {8}(\[[a-z]+\].*?)\s*$')
        if ($m.Success) { $dev.Notes.Add([pscustomobject]@{ Section = $section; Text = $m.Groups[1].Value }); continue }
        $m = [regex]::Match($l, '^ {6}(\S.*?)\s*$')
        if ($m.Success) { $section = $m.Groups[1].Value; continue }
    }
    $devices.ToArray()
}

# 取某个设备某一项里的一行读数。Value 是数值（取不到数值时为空），Unit 是单位，Text 是原文。
function Get-ClPeakReading {
    param([object]$Device, [string]$Section, [string]$Row)
    foreach ($r in $Device.Reads) {
        if ($r.Section -ne $Section -or $r.Row -ne $Row) { continue }
        $m = [regex]::Match($r.Text, '^([0-9]+(?:\.[0-9]+)?)\s*(\S*)$')
        if ($m.Success) {
            return [pscustomobject]@{ Value = [double]::Parse($m.Groups[1].Value, $inv); Unit = $m.Groups[2].Value; Text = $r.Text }
        }
        return [pscustomobject]@{ Value = $null; Unit = ''; Text = $r.Text }
    }
    return $null
}

# 整项不支持的说明行，例如 "[unsupported] No half precision support"。
function Get-ClPeakNote {
    param([object]$Device, [string]$Section)
    foreach ($n in $Device.Notes) { if ($n.Section -eq $Section) { return $n.Text } }
    return $null
}

# 把读数折成 GFLOPS 与 GB/s，方便与别处的读数对照。单位不认识时返回空。
function ConvertTo-Gflops {
    param($Value, [string]$Unit)
    if ($null -eq $Value) { return $null }
    switch ($Unit.ToUpperInvariant()) {
        'TFLOPS' { return [math]::Round(($Value * 1000), 1) }
        'GFLOPS' { return $Value }
        default { return $null }
    }
}

function ConvertTo-Gbs {
    param($Value, [string]$Unit)
    if ($null -eq $Value) { return $null }
    switch ($Unit.ToUpperInvariant()) {
        'TB/S' { return [math]::Round(($Value * 1000), 1) }
        'GB/S' { return $Value }
        default { return $null }
    }
}

# 矩阵尺寸那一列可能带 K、M 后缀（1024 打成 "1K"），折成整数。样例是电脑上的原始输出
# tmp\opencl-apps\samples\clblast-xgemm-1024.txt 第 32 行。
function ConvertTo-Size {
    param([string]$Text)
    $m = [regex]::Match($Text.Trim(), '^([0-9]+(?:\.[0-9]+)?)([KMG]?)$')
    if (-not $m.Success) { return $null }
    $v = [double]::Parse($m.Groups[1].Value, $inv)
    switch ($m.Groups[2].Value) {
        'K' { $v *= 1024 }
        'M' { $v *= 1048576 }
        'G' { $v *= 1073741824 }
    }
    return [int]$v
}

# clblast_client_xgemm 的结果表：表头以 "m;" 开头，数据行各列用 ';' 分开。
# 列序 m;n;k;layout;transA;transB;lda;ldb;ldc;offa;offb;offc;alpha;beta;ms_1;GFLOPS_1;GBs_1，
# 所以第 15、16、17 列（下标 14、15、16）是毫秒、GFLOPS 与 GB/s。样例是电脑上的原始输出
# tmp\<任务号>\pctest-clblast-xgemm.txt 第 31 行。
function Get-ClBlastRow {
    param([string[]]$Lines)
    $header = -1
    for ($i = 0; $i -lt $Lines.Count; $i++) { if ($Lines[$i] -match '^\s*m;\s*n;\s*k;') { $header = $i; break } }
    if ($header -lt 0) { return $null }
    $row = $null
    for ($i = $header + 1; $i -lt $Lines.Count; $i++) {
        $f = @($Lines[$i].Split(';') | ForEach-Object { $_.Trim() })
        if ($f.Count -ge 17 -and $null -ne (ConvertTo-Size $f[0])) { $row = $f }
    }
    if ($null -eq $row) { return $null }
    [pscustomobject]@{
        M      = ConvertTo-Size $row[0]
        N      = ConvertTo-Size $row[1]
        K      = ConvertTo-Size $row[2]
        Ms     = [double]::Parse($row[14], $inv)
        GFlops = [double]::Parse($row[15], $inv)
        GBs    = [double]::Parse($row[16], $inv)
    }
}

# ---- 运行与输出 ----

# 一行 RESULT 的一个字段。值里有空格时加双引号，读日志时按空白切分仍是一段。
function New-ResultField {
    param([string]$Key, $Value)
    if ($null -eq $Value -or "$Value" -eq '') { return "$Key=-" }
    $v = "$Value"
    if ($v -match '\s') { return "$Key=`"$v`"" }
    return "$Key=$v"
}

# 打一行 RESULT 并记进汇总。status 取 pass、fail、skip。
function Add-Result {
    param([string]$Program, [string]$Item, [string]$Status, [string[]]$Fields = @())
    $line = 'RESULT ' + $Program + ' ' + $Item
    if ($Fields.Count) { $line += ' ' + ($Fields -join ' ') }
    $line += ' status=' + $Status
    $script:results.Add([pscustomobject]@{ Program = $Program; Status = $Status })
    $line
}

# 跑一个程序，超时杀进程。标准输出与标准错误各存一个文件。
function Invoke-AppRun {
    param([string]$Exe, [string[]]$Arguments, [int]$TimeoutSec, [string]$OutFile, [string]$ErrFile)
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -NoNewWindow -PassThru `
        -RedirectStandardOutput $OutFile -RedirectStandardError $ErrFile
    $timedOut = $false
    if (-not $p.WaitForExit($TimeoutSec * 1000)) {
        $timedOut = $true
        try { $p.Kill($true) } catch { }
        $p.WaitForExit()
    }
    $sw.Stop()
    [pscustomobject]@{
        TimedOut = $timedOut
        ExitCode = $(if ($timedOut) { -1 } else { $p.ExitCode })
        Seconds  = [math]::Round($sw.Elapsed.TotalSeconds, 1)
        Lines    = @($(if (Test-Path -LiteralPath $OutFile) { [IO.File]::ReadAllLines($OutFile) } else { @() }))
    }
}

function Find-Sample {
    param([string]$Dir, [string[]]$Names)
    foreach ($n in $Names) {
        $p = Join-Path $Dir $n
        if (Test-Path -LiteralPath $p) { return $p }
    }
    return $null
}

function Add-SelfCheck {
    param([string]$Name, $Want, $Got)
    $script:checks.Add([pscustomobject]@{ Name = $Name; Ok = ("$Want" -eq "$Got"); Want = "$Want"; Got = "$Got" })
}

# ---- 电脑上的自测 ----

# 用 T13 在电脑上跑出来的真实输出核对抽取函数：样本是 clinfo、clpeak 与
# clblast_client_xgemm 的原样输出，不跑程序、不上板。
function Invoke-SelfTest {
    param([string]$Dir)
    if (-not (Test-Path -LiteralPath $Dir)) { throw "self-test directory not found: $Dir" }
    "SELFTEST dir $Dir"

    $clinfoPath = Find-Sample $Dir @('clinfo.txt', 'pctest-clinfo.txt')
    if (-not $clinfoPath) { 'SELFTEST clinfo SKIP (no clinfo sample here)' }
    else {
        "SELFTEST input clinfo $clinfoPath"
        $lines = [IO.File]::ReadAllLines($clinfoPath)
        $sum = Get-ClInfoSummary $lines
        Add-SelfCheck 'clinfo.platforms' 2 $sum.PlatformCount
        Add-SelfCheck 'clinfo.platform-names' 'NVIDIA CUDA|Intel(R) OpenCL Graphics' ($sum.PlatformNames -join '|')
        Add-SelfCheck 'clinfo.rusticl-count' 0 (Get-RusticlPlatformCount $sum.PlatformNames)
        # 派生输入：把真实平台名换成 rusticl，只验证数个数与选设备这两条路。
        Add-SelfCheck 'clinfo.rusticl-count-derive' 1 (Get-RusticlPlatformCount @('rusticl', 'NVIDIA CUDA'))
        $devs = @(Get-ClInfoDevices $lines)
        Add-SelfCheck 'clinfo.devices' 2 $devs.Count
        Add-SelfCheck 'clinfo.dev0-platform' 'NVIDIA CUDA' $devs[0].Platform
        Add-SelfCheck 'clinfo.dev0-name' 'NVIDIA GeForce RTX 4070 SUPER' $devs[0].Name
        Add-SelfCheck 'clinfo.dev0-version' 'OpenCL 3.0 CUDA' $devs[0].Version
        Add-SelfCheck 'clinfo.dev0-openclc' 'OpenCL C 1.2' $devs[0].OpenClCVersion
        Add-SelfCheck 'clinfo.dev0-luid' 'd849-010000000000' $devs[0].Luid
        Add-SelfCheck 'clinfo.dev0-luid-valid' 'Yes' $devs[0].LuidValid
        Add-SelfCheck 'clinfo.dev1-name' 'Intel(R) UHD Graphics 770' $devs[1].Name
        Add-SelfCheck 'clinfo.dev1-luid' '965b-010000000000' $devs[1].Luid
        Add-SelfCheck 'clinfo.dev0-exts' 26 $devs[0].Extensions.Count
        Add-SelfCheck 'clinfo.dev0-has-device-uuid' $true ($devs[0].Extensions -contains 'cl_khr_device_uuid')
        Add-SelfCheck 'clinfo.dev0-has-extmem-win32' $true ($devs[0].Extensions -contains 'cl_khr_external_memory_win32')
        Add-SelfCheck 'clinfo.dev1-exts' 65 $devs[1].Extensions.Count
        Add-SelfCheck 'clinfo.select-first-when-no-rusticl' 'NVIDIA GeForce RTX 4070 SUPER' (Select-ClInfoDevice -Devices $devs -Platform 'rusticl').Name
        Add-SelfCheck 'clinfo.select-by-platform' 'Intel(R) UHD Graphics 770' (Select-ClInfoDevice -Devices $devs -Platform 'Intel(R) OpenCL Graphics').Name
    }

    # LUID：两边的写法折成内存序的 16 位十六进制后应当相等。板上那个值的 8 字节是 59 ac 00 00 00 00 00 00。
    Add-SelfCheck 'luid.from-kernel-log' '59ac000000000000' (ConvertTo-LuidHex '0x00000000:0x0000ac59')
    Add-SelfCheck 'luid.from-clinfo' '59ac000000000000' (ConvertTo-LuidHex '59ac-000000000000')
    Add-SelfCheck 'luid.equal-two-forms' $true ((ConvertTo-LuidHex '00000000:0000ac59') -eq (ConvertTo-LuidHex '59ac-000000000000'))
    Add-SelfCheck 'luid.nvidia-sample' 'd849010000000000' (ConvertTo-LuidHex 'd849-010000000000')
    Add-SelfCheck 'luid.reject-garbage' '' (ConvertTo-LuidHex 'not-a-luid')

    $clpeakPath = Find-Sample $Dir @('clpeak.txt', 'pctest-clpeak.txt')
    if (-not $clpeakPath) { 'SELFTEST clpeak SKIP (no clpeak sample here)' }
    else {
        "SELFTEST input clpeak $clpeakPath"
        $lines = [IO.File]::ReadAllLines($clpeakPath)
        $devs = @(Get-ClPeakDevices $lines)
        Add-SelfCheck 'clpeak.devices' 2 $devs.Count
        Add-SelfCheck 'clpeak.dev0-platform' 'NVIDIA CUDA' $devs[0].Platform
        Add-SelfCheck 'clpeak.dev0-name' 'NVIDIA GeForce RTX 4070 SUPER' $devs[0].Name
        Add-SelfCheck 'clpeak.dev1-name' 'Intel(R) UHD Graphics 770' $devs[1].Name
        Add-SelfCheck 'clpeak.dev1-index' 1 $devs[1].Index
        $sp = Get-ClPeakReading $devs[0] 'Single-precision compute' 'float'
        Add-SelfCheck 'clpeak.sp-float-value' 34.8 $sp.Value
        Add-SelfCheck 'clpeak.sp-float-unit' 'TFLOPS' $sp.Unit
        $bw = Get-ClPeakReading $devs[0] 'Global memory bandwidth' 'float'
        Add-SelfCheck 'clpeak.bw-float-value' 405 $bw.Value
        Add-SelfCheck 'clpeak.bw-float-unit' 'GB/s' $bw.Unit
        Add-SelfCheck 'clpeak.bw-float2-value' 417 (Get-ClPeakReading $devs[0] 'Global memory bandwidth' 'float2').Value
        Add-SelfCheck 'clpeak.hp-absent-on-dev0' '' (Get-ClPeakReading $devs[0] 'Half-precision compute' 'half')
        $hp = Get-ClPeakReading $devs[1] 'Half-precision compute' 'half'
        Add-SelfCheck 'clpeak.hp-half-value' 1.45 $hp.Value
        Add-SelfCheck 'clpeak.hp-half-unit' 'TFLOPS' $hp.Unit
        Add-SelfCheck 'clpeak.dev1-sp-float-value' 749 (Get-ClPeakReading $devs[1] 'Single-precision compute' 'float').Value
        Add-SelfCheck 'clpeak.to-gflops-tflops' 34800 (ConvertTo-Gflops 34.8 'TFLOPS')
        Add-SelfCheck 'clpeak.to-gflops-gflops' 749 (ConvertTo-Gflops 749 'GFLOPS')
        Add-SelfCheck 'clpeak.to-gbs-tbs' 7680 (ConvertTo-Gbs 7.68 'TB/s')
        Add-SelfCheck 'clpeak.to-gbs-gbs' 405 (ConvertTo-Gbs 405 'GB/s')
    }

    $p256 = Find-Sample $Dir @('clblast-xgemm-256.txt', 'pctest-clblast-xgemm.txt')
    if (-not $p256) { 'SELFTEST clblast SKIP (no clblast sample here)' }
    else {
        "SELFTEST input clblast $p256"
        $row = Get-ClBlastRow ([IO.File]::ReadAllLines($p256))
        Add-SelfCheck 'clblast.256-m' 256 $row.M
        Add-SelfCheck 'clblast.256-n' 256 $row.N
        Add-SelfCheck 'clblast.256-k' 256 $row.K
        Add-SelfCheck 'clblast.256-gflops' 656.6 $row.GFlops
        Add-SelfCheck 'clblast.256-ms' 0.05 $row.Ms
        Add-SelfCheck 'clblast.256-gbs' 20.6 $row.GBs
        # 1024 那一档不在早先的样本里；这份样本取自在电脑上跑出来的真实输出，
        # 尺寸打成 "1K"，走的是带 K 后缀的那条路。
        $p1024 = Find-Sample $Dir @('clblast-xgemm-1024.txt')
        if (-not $p1024) { 'SELFTEST clblast.1024 SKIP (no 1024 sample here)' }
        else {
            "SELFTEST input clblast-1024 $p1024"
            $row2 = Get-ClBlastRow ([IO.File]::ReadAllLines($p1024))
            Add-SelfCheck 'clblast.1024-m' 1024 $row2.M
            Add-SelfCheck 'clblast.1024-gflops' 3480.0 $row2.GFlops
            Add-SelfCheck 'clblast.1024-gbs' 27.2 $row2.GBs
        }
        Add-SelfCheck 'clblast.size-plain' 256 (ConvertTo-Size '256')
        Add-SelfCheck 'clblast.size-k' 1024 (ConvertTo-Size '1K')
        Add-SelfCheck 'clblast.size-reject' '' (ConvertTo-Size 'x')
        if ($null -ne (Find-Sample $Dir @('clinfo.txt', 'pctest-clinfo.txt'))) {
            Add-SelfCheck 'clblast.no-table-in-clinfo' '' (Get-ClBlastRow ([IO.File]::ReadAllLines((Find-Sample $Dir @('clinfo.txt', 'pctest-clinfo.txt')))))
        }
    }

    foreach ($c in $script:checks) {
        if ($c.Ok) { "SELFTEST $($c.Name) PASS" } else { "SELFTEST $($c.Name) FAIL want=$($c.Want) got=$($c.Got)" }
    }
    $bad = @($script:checks | Where-Object { -not $_.Ok }).Count
    "SELFTEST summary checks=$($script:checks.Count) pass=$($script:checks.Count - $bad) fail=$bad"
    # 退出码放进脚本变量：函数打印的东西要留在标准输出上，不能让 return 收走。
    $script:selfTestCode = $(if ($bad -eq 0) { 0 } else { 1 })
}

# ---- 主流程 ----

if ($SelfTest) {
    Invoke-SelfTest -Dir $SelfTest
    exit $script:selfTestCode
}

if (-not $AppsDir) { throw 'give -AppsDir <directory with clinfo.exe, clpeak.exe, clblast_client_xgemm.exe>' }
$AppsDir = (Resolve-Path -LiteralPath $AppsDir).Path
if (-not $OutDir) { $OutDir = Join-Path $AppsDir 'out' }
New-Item -ItemType Directory -Force $OutDir | Out-Null
"OPENCL-APPS: dir $AppsDir"
"OPENCL-APPS: out $OutDir"

# 判的必须是注册之后走系统加载器这条路，所以先清掉换实现与换输出的变量。
if (-not $KeepEnv) {
    $drop = @('OCL_ICD_FILENAMES') + @([Environment]::GetEnvironmentVariables('Process').Keys | Where-Object { $_ -like 'RUSTICL_*' })
    foreach ($n in $drop) { [Environment]::SetEnvironmentVariable($n, $null, 'Process') }
    "OPENCL-APPS: cleared OCL_ICD_FILENAMES and RUSTICL_*"
}

$expectHex = ConvertTo-LuidHex $ExpectLuid

# ---- clinfo ----
$exe = Join-Path $AppsDir 'clinfo.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    Add-Result 'clinfo' 'platform' 'fail' @((New-ResultField 'reason' "clinfo.exe not found under $AppsDir"))
}
else {
    $r = Invoke-AppRun -Exe $exe -Arguments @() -TimeoutSec $ClinfoTimeoutSec `
        -OutFile (Join-Path $OutDir 'clinfo.txt') -ErrFile (Join-Path $OutDir 'clinfo.err.txt')
    $sum = Get-ClInfoSummary $r.Lines
    $rusticl = Get-RusticlPlatformCount $sum.PlatformNames
    $devs = @(Get-ClInfoDevices $r.Lines)
    $dev = Select-ClInfoDevice -Devices $devs -Platform 'rusticl'
    $fields = @(
        (New-ResultField 'platforms' $sum.PlatformCount),
        (New-ResultField 'rusticl' $rusticl),
        (New-ResultField 'devices' $devs.Count)
    )
    if ($null -ne $dev) {
        $fields += (New-ResultField 'device' $dev.Name)
        $fields += (New-ResultField 'version' $dev.Version)
        $fields += (New-ResultField 'exts' $dev.Extensions.Count)
        $fields += (New-ResultField 'luid' $dev.Luid)
        $fields += (New-ResultField 'luid_valid' $dev.LuidValid)
        # 抽出来的扩展列表单独打一行，板上一眼能看出缺哪几项。
        'exts: ' + ($dev.Extensions -join ' ')
        if ($dev.Platform -ne 'rusticl') { 'OPENCL-APPS: no rusticl platform, reporting device of platform ' + $dev.Platform }
        if ($expectHex) {
            $gotHex = ConvertTo-LuidHex $dev.Luid
            $fields += (New-ResultField 'luid_expect' $expectHex)
            $fields += (New-ResultField 'luid_match' $(if ($gotHex -eq $expectHex) { 'yes' } else { 'no' }))
        }
    }
    $status = 'pass'
    $reason = ''
    if ($r.TimedOut) { $status = 'fail'; $reason = "timeout after ${ClinfoTimeoutSec}s" }
    elseif ($r.ExitCode -ne 0) { $status = 'fail'; $reason = "exit=$($r.ExitCode)" }
    elseif ($rusticl -ne 1) { $status = 'fail'; $reason = "rusticl platforms=$rusticl, want 1" }
    elseif ($null -eq $dev) { $status = 'fail'; $reason = 'no device in the output' }
    elseif ($expectHex -and (ConvertTo-LuidHex $dev.Luid) -ne $expectHex) { $status = 'fail'; $reason = 'LUID differs from -ExpectLuid' }
    if ($reason) { $fields += (New-ResultField 'reason' $reason) }
    Add-Result 'clinfo' 'platform' $status $fields
}

# ---- clpeak：分三次运行，每次只跑一项 ----
$exe = Join-Path $AppsDir 'clpeak.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    foreach ($k in @('global_memory_bandwidth', 'single_precision_compute', 'half_precision_compute')) {
        Add-Result 'clpeak' $k 'fail' @((New-ResultField 'reason' "clpeak.exe not found under $AppsDir"))
    }
}
else {
    $items = @(
        @{ Key = 'global_memory_bandwidth'; Section = 'Global memory bandwidth'; Row = 'float'; Arg = '--global-memory-bandwidth'; File = 'clpeak-bw.txt' },
        @{ Key = 'single_precision_compute'; Section = 'Single-precision compute'; Row = 'float'; Arg = '--single-precision-compute'; File = 'clpeak-sp.txt' },
        @{ Key = 'half_precision_compute'; Section = 'Half-precision compute'; Row = 'half'; Arg = '--half-precision-compute'; File = 'clpeak-hp.txt' }
    )
    foreach ($it in $items) {
        # 一项一次调用：一项超时不影响别项，日志也能对上是哪一项卡住。
        $r = Invoke-AppRun -Exe $exe -Arguments @($it.Arg, '--devices', $ClPeakDevice, '--max-time-gpu', "$MaxTimeGpuMs") `
            -TimeoutSec $ClpeakTimeoutSec -OutFile (Join-Path $OutDir $it.File) -ErrFile (Join-Path $OutDir ($it.File -replace '\.txt$', '.err.txt'))
        $devs = @(Get-ClPeakDevices $r.Lines)
        $pd = $(if ($devs.Count) { $devs[0] } else { $null })
        $fields = @()
        if ($null -ne $pd) { $fields += (New-ResultField 'device' $pd.Name) }
        $read = $(if ($null -ne $pd) { Get-ClPeakReading $pd $it.Section $it.Row } else { $null })
        $status = 'pass'
        $reason = ''
        if ($r.TimedOut) { $status = 'fail'; $reason = "timeout after ${ClpeakTimeoutSec}s" }
        elseif ($null -eq $pd) { $status = 'fail'; $reason = 'no device in the output' }
        elseif ($r.ExitCode -ne 0) { $status = 'fail'; $reason = "exit=$($r.ExitCode)" }
        elseif ($null -eq $read) {
            # 设备跑不了这一项时 clpeak 什么都不打，只在 --verbose 下说一句；
            # 所以"输出里没有这一段"按跳过记，原因写这一条事实。
            $note = Get-ClPeakNote $pd $it.Section
            $status = 'skip'
            $reason = $(if ($note) { $note } else { "no $($it.Section) section in the output; clpeak prints nothing for a test the device cannot run" })
        }
        elseif ($null -eq $read.Value) { $status = 'skip'; $reason = $read.Text }
        else {
            $fields += (New-ResultField 'value' $read.Value)
            $fields += (New-ResultField 'unit' $read.Unit)
            $norm = $(if ($it.Key -eq 'global_memory_bandwidth') { ConvertTo-Gbs $read.Value $read.Unit } else { ConvertTo-Gflops $read.Value $read.Unit })
            if ($null -ne $norm) { $fields += (New-ResultField $(if ($it.Key -eq 'global_memory_bandwidth') { 'gbs' } else { 'gflops' }) $norm) }
        }
        if ($reason) { $fields += (New-ResultField 'reason' $reason) }
        Add-Result 'clpeak' $it.Key $status $fields
    }
}

# ---- clblast：256 与 1024 两个尺寸 ----
$exe = Join-Path $AppsDir 'clblast_client_xgemm.exe'
if (-not (Test-Path -LiteralPath $exe)) {
    foreach ($size in @(256, 1024)) {
        Add-Result 'clblast' "xgemm_$size" 'fail' @((New-ResultField 'reason' "clblast_client_xgemm.exe not found under $AppsDir"))
    }
}
else {
    foreach ($size in @(256, 1024)) {
        $r = Invoke-AppRun -Exe $exe -Arguments @('-m', "$size", '-n', "$size", '-k', "$size", '-runs', "$ClblastRuns") `
            -TimeoutSec $ClblastTimeoutSec -OutFile (Join-Path $OutDir "clblast-xgemm-$size.txt") -ErrFile (Join-Path $OutDir "clblast-xgemm-$size.err.txt")
        $row = Get-ClBlastRow $r.Lines
        $fields = @((New-ResultField 'size' $size))
        $status = 'pass'
        $reason = ''
        if ($r.TimedOut) { $status = 'fail'; $reason = "timeout after ${ClblastTimeoutSec}s" }
        elseif ($null -eq $row) { $status = 'fail'; $reason = "no result row in the output; exit=$($r.ExitCode)" }
        elseif ($row.M -ne $size) { $status = 'fail'; $reason = "result row is m=$($row.M), want $size" }
        else {
            $fields += (New-ResultField 'm' $row.M)
            $fields += (New-ResultField 'n' $row.N)
            $fields += (New-ResultField 'k' $row.K)
            $fields += (New-ResultField 'gflops' $row.GFlops)
            $fields += (New-ResultField 'ms' $row.Ms)
            $fields += (New-ResultField 'gbs' $row.GBs)
        }
        if ($reason) { $fields += (New-ResultField 'reason' $reason) }
        Add-Result 'clblast' "xgemm_$size" $status $fields
    }
}

# ---- 汇总 ----
$pass = @($script:results | Where-Object { $_.Status -eq 'pass' }).Count
$skip = @($script:results | Where-Object { $_.Status -eq 'skip' }).Count
$fail = @($script:results | Where-Object { $_.Status -eq 'fail' }).Count
$code = $(if ($fail -gt 0) { 1 } else { 0 })
# 末行留给汇总行：读日志的人按末行判成败。存放位置的说明写在它前面。
"OPENCL-APPS: raw output in $OutDir"
"RESULT summary items=$($script:results.Count) pass=$pass skip=$skip fail=$fail exit=$code"
exit $code
