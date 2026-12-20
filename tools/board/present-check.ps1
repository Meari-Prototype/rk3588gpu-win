# present-check.ps1：新路径黑屏的只读诊断——把"dwm 有没有呈现、内核有没有收到 Present、扫描地址有没有换"三类证据
# 一次收齐。为什么需要它：dwm 反复重建主表面时，用户态日志能刷到几万行、内核日志 50 万行，靠手工 grep 容易漏；
# 这个脚本只数条数并打印每个类别的最后几行。
# 输出（全是英文，经 ssh 传回不乱码）：
#   umd <file>: <count> 文件名与各类计数
#   last <category>: 该类别最后 3 行原文
#   kernel: 各类计数与最后 3 行（只从最后一次加载标记开始流式读，不把整个日志读进内存）
#   gpudiag disp 的前 12 行
# 不写任何文件、不改注册表、不重启设备。用法：pwsh -NoProfile -File present-check.ps1
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param(
    [string]$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
    [string]$UmdDir = 'C:\rock5t\tmp',
    [int]$Tail = 3
)
$ErrorActionPreference = 'Continue'

# ---- 1. 用户态驱动日志：呈现路线、结果与 SetDisplayMode 的成败 --------------------------------------------------------
$umdPatterns = [ordered]@{
    'entry (_Present)'      = '^_Present\s*$'
    'present route'         = '^Present #\d+:'
    'present done'          = '^Present done #\d+:'
    'present cb'            = '^PresentCb'
    'present miss'          = '^PresentMiss #\d+:'
    'blt'                   = '^Blt #\d+:'
    'blt failed'            = '^Blt FAILED #\d+:'
    'setdisplaymode ok'     = '^SetDisplayMode ok #\d+:'
    'setdisplaymode failed' = '^SetDisplayMode FAILED #\d+:'
}
Get-ChildItem -Path (Join-Path $UmdDir 'd3d10umd-*.log') -File -ErrorAction SilentlyContinue | ForEach-Object {
    $name = $_.Name
    $lines = @(Get-Content $_.FullName -ErrorAction SilentlyContinue)
    "umd $name : $($lines.Count) lines"
    foreach ($k in $umdPatterns.Keys) {
        $m = @($lines | Select-String -Pattern $umdPatterns[$k])
        "  {0,-22} {1}" -f $k, $m.Count
        if ($m.Count -gt 0) {
            $m | Select-Object -Last $Tail | ForEach-Object { "    last: $($_.Line)" }
        }
    }
}

# ---- 2. 内核日志：只读本次加载，流式统计 Present 回码、翻页、可见性、VidPn 提交 ------------------------------
# 先按 4 MiB 块从文件尾回扫最后一次 "GpuDisplay 1 from the boot option" 或驱动加载行（" loaded (WDDM"），
# 再从那一行的行首用 StreamReader 顺序读。Latin-1 让 1 字节 = 1 字符，回扫得到的字符索引就是字节偏移。
function Find-LastTextOffset([string]$Path, [string]$Needle) {
    $enc = [Text.Encoding]::GetEncoding(28591)
    $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try {
        $chunk = 4MB
        $overlap = $Needle.Length - 1
        $pos = $fs.Length
        while ($pos -gt 0) {
            $start = [Math]::Max([int64]0, $pos - $chunk)
            $len = [int]($pos - $start)
            $buf = [byte[]]::new($len)
            $fs.Position = $start
            $got = 0
            while ($got -lt $len) {
                $n = $fs.Read($buf, $got, $len - $got)
                if ($n -le 0) { break }
                $got += $n
            }
            $s = $enc.GetString($buf, 0, $got)
            $idx = $s.LastIndexOf($Needle, [StringComparison]::Ordinal)
            if ($idx -ge 0) { return [int64]$start + $idx }
            if ($start -eq 0) { break }
            $pos = $start + $overlap          # 下一块往回多带 needle 长度，跨块命中不会漏
        }
        return [int64]-1
    } finally {
        $fs.Dispose()
    }
}
function Get-LineStart([string]$Path, [int64]$Offset) {
    if ($Offset -le 0) { return [int64]0 }
    $enc = [Text.Encoding]::GetEncoding(28591)
    $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try {
        $back = [Math]::Min([int64]65536, $Offset)
        $start = $Offset - $back
        $buf = [byte[]]::new([int]$back)
        $fs.Position = $start
        $got = 0
        while ($got -lt $buf.Length) {
            $n = $fs.Read($buf, $got, $buf.Length - $got)
            if ($n -le 0) { break }
            $got += $n
        }
        $idx = $enc.GetString($buf, 0, $got).LastIndexOf("`n", [StringComparison]::Ordinal)
        if ($idx -ge 0) { return $start + $idx + 1 }
        return $start
    } finally {
        $fs.Dispose()
    }
}
if (Test-Path $KernelLog) {
    $kPatterns = [ordered]@{
        'ddi present'        = 'ddi: Present #'
        'disp.flip'          = 'disp.flip:'
        'visibility'         = 'disp.vidpn: visibility:'
        'vidpn commit'       = 'disp.vidpn: commit:'
        'vop2 switch'        = 'disp.vop2: switch'
        'present counts'     = 'disp present counts'
        'qai drivercaps'     = 'qai: DRIVERCAPS'
    }
    $marks = @(
        (Find-LastTextOffset $KernelLog 'GpuDisplay 1 from the boot option'),
        (Find-LastTextOffset $KernelLog ' loaded (WDDM')
    )
    $mark = ($marks | Measure-Object -Maximum).Maximum
    if ($mark -ge 0) {
        $start = Get-LineStart $KernelLog $mark
        $where = "offset $start (last load marker)"
    } else {
        $start = [int64]0
        $where = 'start (no load marker found)'
    }
    $kCounts = [ordered]@{}
    $kLast = @{}
    foreach ($k2 in $kPatterns.Keys) {
        $kCounts[$k2] = 0
        $kLast[$k2] = [Collections.Generic.Queue[string]]::new()
    }
    $lineCount = 0
    $fs = [IO.File]::Open($KernelLog, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try {
        $fs.Position = $start
        $sr = [IO.StreamReader]::new($fs, [Text.Encoding]::UTF8, $true, 65536)
        try {
            while ($null -ne ($line = $sr.ReadLine())) {
                $lineCount++
                foreach ($k2 in $kPatterns.Keys) {
                    if ($line.IndexOf($kPatterns[$k2], [StringComparison]::Ordinal) -ge 0) {
                        $kCounts[$k2]++
                        $q = $kLast[$k2]
                        $q.Enqueue($line)
                        while ($q.Count -gt $Tail) { [void]$q.Dequeue() }
                    }
                }
            }
        } finally {
            $sr.Dispose()
        }
    } finally {
        $fs.Dispose()
    }
    "kernel $KernelLog : $lineCount lines from $where"
    foreach ($k2 in $kPatterns.Keys) {
        "  {0,-18} {1}" -f $k2, $kCounts[$k2]
        foreach ($line in $kLast[$k2]) { "    last: $line" }
    }
} else {
    "kernel $KernelLog : not found"
}

# ---- 3. 0xE03 摘要 ----------------------------------------------------------------------------------------------------
$gpudiag = 'C:\rock5t\gpu\tools\gpudiag.ps1'
if (Test-Path $gpudiag) {
    & pwsh -NoProfile -File $gpudiag disp 2>&1 | Select-Object -First 12 | ForEach-Object { "  $_" }
}
