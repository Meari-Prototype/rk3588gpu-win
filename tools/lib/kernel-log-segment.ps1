# kernel-log-segment.ps1：从本驱动的内核日志（C:\rock5t\gpu\logs\rk3588gpu-kernel.log）里取"一次运行期间新增的段落"，
#   并认出驱动自己写的日志轮转记号。
#   tools\board\ 下的 d9-apps.ps1、d11-apps.ps1、d12-apps.ps1 共用这一份判法，脚本 dot-source 本文件后调用：
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
#     $marker = Get-KernelLogRotateMarker $afterBytes   # 运行后文件以轮转记号开头时的 $null / { OldBytes = <n> }
#     $seg    = Get-KernelLogSegment -Before $beforeBytes -After $afterBytes -Old $oldBytes
#                 # -> { Lines = <string[]>; Rotated = <bool>; Lost = <bool> }
#
#   放在哪：仓库里是 tools\lib\kernel-log-segment.ps1；驱动包里要拷成 <包根>\lib\kernel-log-segment.ps1
#   （与 kernel-faults.ps1 同一目录）。板脚本按 <脚本目录>\lib\、<脚本目录>\..\lib\ 的次序找它，都找不到时停下并写出找过的位置；
#   只有 run 子命令需要它（list、prepare 不读内核日志）。
#
#   轮转记号：driver/log.c 的 GpuLogRotateLocked 在改名成功后给新文件写第一行，拼法是 driver/logring.h 的纯函数
#   GpuLogRotateMarker（主机单测编同一份）：
#     "--- rk3588gpu: log rotated, previous <改名前的文件长度> bytes are in rk3588gpu-kernel.log.1\n"
#   <改名前的文件长度> 就是改名后 .log.1 的长度（改名不动内容），也是轮转时当前文件的长度（log.c 里 *OldBytes = mFileBytes，
#   文件打开时按 GpuLogQueryFileBytes 取整份长度）。这一行不是 "[<秒>] <级别> " 格式，按行截段与按 E/W 行计数的调用方不会数到它。
#   改名失败或重开文件失败时不写记号（log.c 的 mFile == NULL 分支），这时只能按文件变短判轮转。
#
#   判法（Get-KernelLogSegment）：
#   - 轮转：运行后的文件比运行前短（只有改名会让文件变短；重开或写记号失败时只有这一条可用），或运行前文件为空而运行后
#     以轮转记号开头，或运行前后开头 256 字节不同（本次运行写了新记号，记号里的字节数与旧记号不同）。日志跨开机追加时，
#     很早一次轮转的记号会一直留在文件第一行（开发板实测：曾有一个包的五项读数因此把整份文件当段落，共 484962 行，
#     其中上一次开机的 5 行超时恢复 E 行导致三项误判 fail）；运行前后开头相同、运行后更长时按普通追加处理。
#   - 起点落在行边界：运行前的最后一行可能只写了一半（驱动按 64 KiB 一块追加），退到最后一个换行之后，这一行整行从运行后取。
#   - .log.1 是不是"运行前那份文件加本次运行的前半段"：记号里的字节数 N 与 .log.1 的长度相等（改名不动内容，这是硬判据），
#     且起点前 256 字节与运行前文件同位置一致；运行前为空时还要求 .log.1 自己不以轮转记号开头（以记号开头说明它是更早一次
#     轮转建出来的文件，本次运行的前半段在 .log.2 里）。对不上就说明 .log.1 来自更早的轮转，本次运行的前半段取不到，
#     Lost 记下这件事，段落只有新文件那一段。
#   - 拼接时 .log.1 的末尾不是换行（轮转在半行处断开）就先补一个换行，记号不黏在半行后面。
#
#   约束：本文件只定义函数，不运行程序，不读写文件，不改调用方的选项。

# 运行后文件第一行是轮转记号时返回记号里的字节数（改名前的文件长度 = .log.1 的长度），不是记号时返回 $null。
# $Bytes 是整份文件的字节；只解码第一行（记号行最长 95 字节，GPU_LOG_ROTATE_MAX 96 含结尾的 '\0'）。
function Get-KernelLogRotateMarker {
    param([byte[]]$Bytes)
    if ($null -eq $Bytes -or $Bytes.Length -eq 0) { return $null }
    $lim = [Math]::Min($Bytes.Length, 96)
    $end = -1
    for ($i = 0; $i -lt $lim; $i++) {
        if ($Bytes[$i] -eq 10) { $end = $i; break }
    }
    if ($end -lt 0) { $end = $lim }                    # 没有换行（运行在写记号的中途结束）：按已有字节判
    $line = [Text.Encoding]::UTF8.GetString($Bytes, 0, $end)
    if ($line.EndsWith("`r")) { $line = $line.Substring(0, $line.Length - 1) }
    $m = [regex]::Match($line, '^--- rk3588gpu: log rotated, previous (\d{1,20}) bytes are in rk3588gpu-kernel\.log\.1$')
    # 20 位十进制放不进 [long]：单份上限最多 512 MiB（8 位），超过 18 位的一律不当记号
    if (-not $m.Success -or $m.Groups[1].Value.Length -gt 18) { return $null }
    [pscustomobject]@{ OldBytes = [long]$m.Groups[1].Value }
}

# 取运行期间新增的内核日志行（纯函数）。三个输入是运行前、运行后与 .log.1 三份文件的字节（文件不存在时传空数组），
# 输出 { Lines; Rotated; Lost }。判法见文件头。
function Get-KernelLogSegment {
    param([byte[]]$Before, [byte[]]$After, [byte[]]$Old)
    if ($null -eq $Before) { $Before = @() }
    if ($null -eq $After) { $After = @() }
    if ($null -eq $Old) { $Old = @() }
    # 起点落在行边界：运行前最后一个换行之后（最后一行只写一半时整行从运行后取）
    $from = 0
    for ($i = $Before.Length - 1; $i -ge 0; $i--) {
        if ($Before[$i] -eq 10) { $from = $i + 1; break }
    }
    # 运行前后开头至多 256 字节比较：追加时运行前的内容原样留在运行后开头（驱动只在末尾追加）
    $same = $true
    if ($Before.Length -gt 0 -and $After.Length -gt 0) {
        $k = [Math]::Min(256, [Math]::Min($Before.Length, $After.Length))
        for ($i = 0; $i -lt $k; $i++) {
            if ($Before[$i] -ne $After[$i]) { $same = $false; break }
        }
    }
    $marker = Get-KernelLogRotateMarker $After
    $rotatedBytes = -1L
    if ($null -ne $marker) { $rotatedBytes = $marker.OldBytes }
    $rotated = $false
    if ($After.Length -lt $Before.Length) {
        $rotated = $true                                  # 变短只能是轮转（旧文件被改名成 .log.1）
    } elseif ($Before.Length -eq 0) {
        $rotated = ($null -ne $marker)                    # 运行前为空：文件是本次运行里建出来的，记号就是本次运行的轮转
    } else {
        $rotated = -not $same                             # 有内容：开头变了才是轮转（旧记号留在第一行时开头不变）
    }
    $lost = $false
    $parts = [Collections.Generic.List[byte]]::new()
    if ($rotated) {
        $aligned = ($Old.Length -ge $from)
        if ($aligned -and $rotatedBytes -ge 0) {
            # 硬判据：.log.1 的长度必须等于记号里的改名长度，它才是这次轮转改名出去的那份文件
            $aligned = ($Old.Length -eq $rotatedBytes)
        }
        if ($aligned -and $from -gt 0) {
            # 起点前 256 字节与运行前文件同位置核对：对不上说明 .log.1 来自更早的一次轮转
            $k = [Math]::Min(256, $from)
            for ($i = 0; $i -lt $k; $i++) {
                if ($Old[$from - $k + $i] -ne $Before[$from - $k + $i]) { $aligned = $false; break }
            }
        }
        if ($aligned -and $from -eq 0 -and $null -ne (Get-KernelLogRotateMarker $Old)) {
            # .log.1 自己以轮转记号开头：它是更早一次轮转建出来的文件，本次运行的前半段在 .log.2 里
            $aligned = $false
        }
        if ($aligned) {
            for ($i = $from; $i -lt $Old.Length; $i++) { $parts.Add($Old[$i]) }
            # 轮转在半行处断开时补一个换行，记号不黏在半行后面（记号总在行首）
            if ($parts.Count -gt 0 -and $parts[$parts.Count - 1] -ne 10) { $parts.Add(10) }
        } else {
            $lost = $true
        }
        for ($i = 0; $i -lt $After.Length; $i++) { $parts.Add($After[$i]) }
    } else {
        for ($i = $from; $i -lt $After.Length; $i++) { $parts.Add($After[$i]) }
    }
    $text = [Text.Encoding]::UTF8.GetString($parts.ToArray())
    $lines = @($text -split "`r?`n" | Where-Object { $_ -ne '' })
    [pscustomobject]@{ Lines = [string[]]$lines; Rotated = $rotated; Lost = $lost }
}
