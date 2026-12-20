# hot-update-check.ps1：不重启系统换完驱动包之后，一条命令核对留下的事实。每项一行 `HOTUPD <key>=<value>`，末行
# `RESULT pass=<n> fail=<n>`。核对设备状态与版本、`oem*.inf`、从安装日志标记到尾部的全部内核日志段、本包 dwm 用户态驱动，
# 以及 dwm 的帧呈现/翻页计数（gpudiag disp 的 present calls + scan flip + mpo v3 count）是否增长。别的目录的同名实体只记一行 `dwm.pinned`，不判。`-Loop <N>` 每 20 s 重启一次设备并记 `\Memory\Pool Nonpaged Bytes`。
# 输出全英文（经 ssh 传回中文会变成乱码）；退出码：0 = fail 为 0，1 = 有失败项，2 = 参数用法不对。
# 用法：pwsh -NoProfile -File tools\board\hot-update-check.ps1 -InstallLog <1-install.txt> [-Package <包目录>] [-Since <分钟>] [-Loop 10] [-DryRun]
# 文档：TST-HLP-SCRPT
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$Package = '',
    [string]$InstallLog = '',
    [string]$InstanceId = 'ACPI\RKCP3005\0',
    [int]$Loop = 0,
    [int]$Since = 0,
    [string]$GpuRoot = 'C:\rock5t\gpu',
    [int]$LogWaitSec = 8,
    [int]$LoopGapSec = 20,
    [switch]$DryRun,
    [switch]$Session1Present
)
Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'
$KernelLog = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log'
$PwshPath = (Get-Process -Id $PID).Path
$script:Pass = 0
$script:Fail = 0

# ---- 判定函数（纯函数：只吃字符串 / 数字，不读设备、不读文件；单测用 AST 取出这几个直接喂板上原文） ----

# 一行 HOTUPD 行。值里的换行折成空格，保证一项只占一行。
function Format-HotUpdRow([string]$Key, [string]$Value) {
    $v = ($Value -replace '[\r\n]+', ' ').Trim()
    return "HOTUPD ${Key}=$v"
}

function Format-HotUpdResult([int]$Pass, [int]$Fail) {
    return "RESULT pass=$Pass fail=$Fail"
}

# gpudiag disp 的呈现/翻页计数：`present calls` 必须恰好一行；`scan ... flip` 与 `mpo ... v3 count` 可选、各至多一行。
# MPO 开启后 DWM 翻页走 SetVidPnSourceAddressWithMultiPlaneOverlay3，`present calls` 恒为 0，真实翻页增长在 scan 的
# flip 与 mpo 的 v3 count 上；有效总数取三者之和，来源写进 Source 供状态值标注。老日志缺 scan/mpo 行时按 0 计，行为不变。
function Get-HotUpdPresentCalls([string[]]$Lines) {
    $pc = [Collections.Generic.List[long]]::new()
    $sf = [Collections.Generic.List[long]]::new()
    $mp = [Collections.Generic.List[long]]::new()
    foreach ($l in $Lines) {
        if ($l -match '^\s*present\s+calls\s+(\d+)\b') { $pc.Add([long]$Matches[1]) }
        elseif ($l -match '^\s*scan\s+.*\bflip\s+(\d+)\b') { $sf.Add([long]$Matches[1]) }
        elseif ($l -match '^\s*mpo\s+v1\s+count\s+\d+\s*/\s*off\s+\d+\s*/\s*reject\s+\d+\s*;\s*v3\s+count\s+(\d+)\b') { $mp.Add([long]$Matches[1]) }
    }
    if ($pc.Count -ne 1) { return [pscustomobject]@{ Count = $null; Reason = "found $($pc.Count) 'present calls' line(s), want 1"; Source = '' } }
    if ($sf.Count -gt 1) { return [pscustomobject]@{ Count = $null; Reason = "found $($sf.Count) 'scan ... flip' line(s), want at most 1"; Source = '' } }
    if ($mp.Count -gt 1) { return [pscustomobject]@{ Count = $null; Reason = "found $($mp.Count) 'mpo ... v3 count' line(s), want at most 1"; Source = '' } }
    $p = $pc[0]
    $s = if ($sf.Count -eq 1) { $sf[0] } else { 0L }
    $m = if ($mp.Count -eq 1) { $mp[0] } else { 0L }
    $src = "present calls $p"
    if ($sf.Count -eq 1) { $src += " + scan flip $s" } else { $src += ' + scan flip absent' }
    if ($mp.Count -eq 1) { $src += " + mpo v3 count $m" } else { $src += ' + mpo v3 count absent' }
    return [pscustomobject]@{ Count = [long]($p + $s + $m); Reason = ''; Source = $src }
}

# 安装日志中的标记保存日志字节位置与 NTFS 文件 ID。
function Get-HotUpdInstallMark([string[]]$Lines) {
    $marks = [Collections.Generic.List[object]]::new()
    foreach ($l in $Lines) {
        if ($l -match '^\s*klog mark\s+(\d+)\s+(0x[0-9a-fA-F]+)\s*$') {
            $marks.Add([pscustomobject]@{ Length = [long]$Matches[1]; FileId = $Matches[2].ToLowerInvariant() })
        }
    }
    if ($marks.Count -eq 1) { return [pscustomobject]@{ Found = $true; Length = $marks[0].Length; FileId = $marks[0].FileId; Reason = '' } }
    if ($marks.Count -eq 0) { return [pscustomobject]@{ Found = $false; Length = -1L; FileId = ''; Reason = 'no klog mark line' } }
    return [pscustomobject]@{ Found = $false; Length = -1L; FileId = ''; Reason = "found $($marks.Count) klog mark lines" }
}

# 标记文件仍在当前日志时从长度处读；轮转一次时先读 .log.1，再接当前日志。
function Get-HotUpdMarkReadPlan($Mark, [string]$CurrentFileId, [string]$OldFileId) {
    if (-not $Mark -or -not $Mark.Found -or $Mark.Length -lt 0 -or -not $Mark.FileId -or -not $CurrentFileId) {
        return [pscustomobject]@{ Valid = $false; Rotation = 'unknown'; CurrentOffset = 0L; OldOffset = $null; Reason = 'file identity or mark is unreadable' }
    }
    if ($CurrentFileId -ieq $Mark.FileId) {
        return [pscustomobject]@{ Valid = $true; Rotation = 'none'; CurrentOffset = $Mark.Length; OldOffset = $null; Reason = '' }
    }
    if ($OldFileId -and $OldFileId -ieq $Mark.FileId) {
        return [pscustomobject]@{ Valid = $true; Rotation = 'once'; CurrentOffset = 0L; OldOffset = $Mark.Length; Reason = '' }
    }
    return [pscustomobject]@{ Valid = $false; Rotation = 'multiple-or-unknown'; CurrentOffset = 0L; OldOffset = $null; Reason = 'mark file ID is neither the current log nor .log.1' }
}

# 设备状态行拆成字段。行形状取开发板上安装日志的原文
# 'ACPI\RKCP3005\0: status OK, class Display, problem 0, INF oem31.inf, version <驱动版本>'
# 与 'ACPI\RKCP3005\0: OK, problem code 0, class Display, INF oem30.inf, version <驱动版本>'，
# 本脚本自己写的那一行也是这个形状。取最后一条匹配的行；缺的字段留空串。
function Get-HotUpdDevState([string[]]$Lines) {
    $s = [pscustomobject]@{ Line = ''; Status = ''; Class = ''; Problem = ''; Inf = ''; Version = ''; Package = '' }
    foreach ($l in $Lines) {
        if ($l -notmatch 'class ' -or $l -notmatch 'version ') { continue }
        $s.Line = $l.Trim()
        $s.Status = ''; $s.Class = ''; $s.Problem = ''; $s.Inf = ''; $s.Version = ''; $s.Package = ''
        if ($l -match 'status ([A-Za-z]+)') { $s.Status = $Matches[1] }
        elseif ($l -match ': ([A-Za-z]+), ') { $s.Status = $Matches[1] }
        if ($l -match "class '?([\w ]+?)'?,") { $s.Class = $Matches[1].Trim() }
        if ($l -match 'problem (?:code )?(\d+)') { $s.Problem = $Matches[1] }
        if ($l -match "INF '?([\w.-]+)'?") { $s.Inf = $Matches[1] }
        if ($l -match 'version ([0-9.]+)') { $s.Version = $Matches[1] }
        if ($l -match '\(package ([0-9.]+)\)') { $s.Package = $Matches[1] }
    }
    return $s
}

# 升级前的三项：这次升级的安装日志里第一条设备状态行——脚本开头 '=== 2. current state' 那一段是装之前读的，
# 装完的结果行与 'after the restart:' 行在它后面（开发板实测）。
# 同一进程里设备已经是升级后的状态，现读一次只会得到升级后的值，不能拿来当前一态用。
# 认行的条件与设备状态行同一个形状：类、问题码、版本三项都在（包信息那种只写 version 的行不算）。
function Get-HotUpdBeforeState([string[]]$Lines) {
    foreach ($l in $Lines) {
        if ($l -match 'class ' -and $l -match 'problem ' -and $l -match 'version ') { return Get-HotUpdDevState @($l) }
    }
    return Get-HotUpdDevState @()
}

# 日志是不是"没真正安装"：同版本零变更装包写 'RESULT: OK (recorded only)'（Write-UnchangedRecord，install-resident.ps1），
# 只读查询写 'RESULT: OK (read only)'，未记录写 'RESULT: FAILED (not recorded)'，空跑写 'RESULT: DRYRUN'；这几种都没有
# 真正 pnputil 装 KMD，也没有 klog mark 与 kmd 行。看末尾的 RESULT 行：脚本写完就退出，它总在尾部。
function Test-HotUpdRecordedOnlyLog([string]$Path) {
    $tail = @(Get-Content -LiteralPath $Path -Tail 40 -ErrorAction SilentlyContinue)
    $result = ''
    foreach ($l in $tail) { if ($l -match '^\s*RESULT:\s*(.+?)\s*$') { $result = $Matches[1] } }
    return [bool]($result -match 'recorded only|read only|not recorded|DRYRUN')
}

# 缺省取时间戳最新的 resident 日志；其它安装日志没有装前设备状态行，不能作为 before 来源。
# 按名字从新到旧取第一份真正装过的（跳过 RESULT: OK (recorded only) / OK (read only) / FAILED (not recorded) / DRYRUN：
# 那些日志里没有 kmd / hotupdate / klog mark 行，选它会让 before.* 与内核日志标记都落空）。全部都是非真实安装日志时
# 才退回最新一份，并把原因写进 Reason 与 Note。显式 -InstallLog 给哪份就用哪份，行为不变。
function Get-HotUpdInstallLogInfo([string]$Requested, [string]$Root) {
    if ($Requested) {
        if (-not (Test-Path -LiteralPath $Requested)) { return [pscustomobject]@{ Path = $Requested; IsResident = $false; Reason = "install log $Requested not found"; Note = '' } }
        if ([IO.Path]::GetFileName($Requested) -notmatch '^resident-.+\.log$') {
            return [pscustomobject]@{ Path = $Requested; IsResident = $false; Reason = "install log $Requested is not resident-*.log"; Note = '' }
        }
        return [pscustomobject]@{ Path = $Requested; IsResident = $true; Reason = ''; Note = '' }
    }
    $dir = Join-Path $Root 'logs'
    $logs = @(Get-ChildItem -LiteralPath $dir -Filter 'resident-*.log' -File -ErrorAction SilentlyContinue | Sort-Object Name -Descending)
    if (-not @($logs).Count) { return [pscustomobject]@{ Path = ''; IsResident = $false; Reason = "no resident-*.log in $dir"; Note = '' } }
    $skipped = [Collections.Generic.List[string]]::new()
    $pick = $null
    foreach ($f in $logs) {
        if (Test-HotUpdRecordedOnlyLog $f.FullName) { $skipped.Add($f.Name); continue }
        $pick = $f
        break
    }
    if ($pick) {
        $note = ''
        if ($skipped.Count) { $note = "skipped $($skipped.Count) newer log(s) that did not install (RESULT: OK (recorded only) / OK (read only) / FAILED (not recorded) / DRYRUN): $($skipped -join ', '); the last real install is the before source" }
        return [pscustomobject]@{ Path = $pick.FullName; IsResident = $true; Reason = ''; Note = $note }
    }
    return [pscustomobject]@{ Path = $logs[0].FullName; IsResident = $true; Reason = "only non-install logs (RESULT: OK (recorded only) / OK (read only) / FAILED (not recorded) / DRYRUN) in ${dir}: the package was not installed by any of them"; Note = "only non-install logs: the newest of $($logs.Count) ($($logs[0].Name)) is used" }
}

# 驱动日志窗口的起点（行号，0 基）。脚本的用法是"一次升级之后"跑，升级那一次的停止与启动已经写进日志，
# 所以缺省从文件尾回溯到最后一段停止与启动：最后一次 'stop device:' 之前的最后一次 'start device: OK (' 之后。
# 这样窗口里有这次的交回行、待机行、汇总行与启动行，上一次重启的行不进来。
# 给 -Since <分钟> 时改按日志行首的秒数取：从最后一行往前这么多分钟。两个锚点都没有时回行数，窗口为空。
# 没有停止行时从最后一次 'start device: OK (' 之后算起：这次的停止即使没写汇总行，行也仍在窗口里。
function Get-HotUpdWindowStart([string[]]$Lines, [int]$SinceMin) {
    $n = @($Lines).Count
    if ($n -eq 0) { return 0 }
    if ($SinceMin -gt 0) {
        $last = 0.0
        for ($i = $n - 1; $i -ge 0; $i--) { if ($Lines[$i] -match '^\[\s*(\d+\.\d+)\]') { $last = [double]$Matches[1]; break } }
        $lim = $last - ($SinceMin * 60.0)
        for ($i = 0; $i -lt $n; $i++) {
            if ($Lines[$i] -match '^\[\s*(\d+\.\d+)\]' -and [double]$Matches[1] -ge $lim) { return $i }
        }
        return 0
    }
    $s = -1
    for ($i = $n - 1; $i -ge 0; $i--) { if ($Lines[$i] -match 'stop device:') { $s = $i; break } }
    if ($s -lt 0) {
        for ($i = $n - 1; $i -ge 0; $i--) { if ($Lines[$i] -match 'start device: OK \(') { return $i + 1 } }
        return $n
    }
    for ($i = $s - 1; $i -ge 0; $i--) { if ($Lines[$i] -match 'start device: OK \(') { return $i + 1 } }
    return 0
}

# 驱动日志窗口的判据。入参是驱动日志的原文行，每项一条记录（Key / Ok / Value）：
#   kernel.handback            正常交回，或两个口都连接时按设计拒绝交回，均可通过；无回调记 INFO，其他拒绝失败。
#   kernel.not-post-display    旧串 'is not the POST display' 与除两口都亮外的 'keep port none' 拒绝行必须为 0。
#   kernel.leaked-on-purpose   'leaked on purpose' 不得出现（driver/dispout_core.c）。
#   kernel.context-kept        'context kept' 不得出现（driver/dispout_core.c）。
#   kernel.standby-not-confirmed  'standby still NOT confirmed' 不得出现。这一行只在再关一次也没读到待机回执时写
#                              （driver/dispout_core.c）。第一次没回执写的是 W 'port 1 standby was not confirmed by
#                              the close'，再关一次读到就过；复制模式下第二个口本来就在待机，写的是
#                              'port 1 was already in standby before the close'。这两行都不是失败行，
#                              前者只记个数写进本项的值里。
#   kernel.stop-summary        'stop device: disp leaks:' 的扫描块、显示上下文、vop_mmu paging 三个泄漏计数必须为 0
#                              （driver/dispout_core.c；老日志没有 vop_mmu paging 字段时按 0 计，向后兼容）。
#                              'port 1 standby unconfirmed' 计数只记录：第一次关没回执就加一，再关一次读到照常释放，
#                              那是特意支持的一路，不是泄漏。
#   kernel.start-device        'start device: OK (' 至少一条：设备在这次窗口里确实起过。
function Get-HotUpdKernelChecks([string[]]$Lines) {
    $c = [Collections.Generic.List[object]]::new()
    $hb = @($Lines | Where-Object { $_ -match 'disp\.post: stop\+release: target \d+ -> keep port \d+ \(' })
    $designedRe = 'disp\.post: stop\+release: target \d+ -> keep port none \(both ports are lit;[^)]*\); port 0 connected 1 active \d+ mode \S+, port 1 connected 1 active \d+ mode \S+, clone \d+'
    $designed = @($Lines | Where-Object { $_ -match $designedRe })
    $badRefusal = @($Lines | Where-Object { ($_ -match 'is not the POST display' -or $_ -match '-> keep port none \(') -and $_ -notmatch $designedRe })
    $stopRelease = @($Lines | Where-Object { $_ -match 'disp\.post: stop\+release:' })
    $sdrN = 0; $ddiSeen = $false
    foreach ($l in $Lines) {
        if ($l -notmatch 'diag: stop device: ddi counts') { continue }
        $ddiSeen = $true
        if ($l -match '\bStopDeviceAndReleasePostDisplayOwnership=(\d+)') { $sdrN += [int]$Matches[1] }
    }
    $hbValue = ''
    $hbOk = $null
    if ($badRefusal.Count) {
        $hbOk = $false
        $hbValue = "$($badRefusal.Count) disallowed refusal line(s) (want 0: only 'both ports are lit' with both ports connected is accepted; first: $($badRefusal[0].Trim()))"
    } elseif ($hb.Count) {
        $hbOk = $true
        $hbValue = "normal hand-back x$($hb.Count); $($hb[$hb.Count - 1].Trim())"
    } elseif ($designed.Count) {
        $hbOk = $true
        $hbValue = "refused by design x$($designed.Count): both ports are lit and connected; StopDevice cleans up both ports; $($designed[0].Trim())"
    } elseif ($stopRelease.Count -or $sdrN) {
        $hbOk = $false
        $hbValue = "the system called the hand-back entry but the driver wrote neither a normal hand-back nor the designed refusal (StopDeviceAndReleasePostDisplayOwnership=$sdrN)"
    } else {
        $hbValue = "INFO: no stop+release line and no hand-back call in stop-device ddi counts$(if (-not $ddiSeen) { ' (no ddi counts line in the window)' }); the system did not call the entry on this restart-device"
    }
    $c.Add([pscustomobject]@{ Key = 'kernel.handback'; Ok = $hbOk; Value = $hbValue })
    $refusalValue = "$($badRefusal.Count) (want 0: 'is not the POST display' and other 'keep port none' refusals fall back to StopDevice)"
    if ($designed.Count) { $refusalValue += "; accepted by design x$($designed.Count): both ports are lit and connected; StopDevice cleans up both ports" }
    $c.Add([pscustomobject]@{ Key = 'kernel.not-post-display'; Ok = ($badRefusal.Count -eq 0); Value = $refusalValue })
    $bans = @(
        @{ Key = 'kernel.leaked-on-purpose'; Re = 'leaked on purpose'; What = 'a scanout block or a display context was leaked' },
        @{ Key = 'kernel.context-kept'; Re = 'context kept'; What = 'the port 0 retry thread did not exit' },
        @{ Key = 'kernel.standby-not-confirmed'; Re = 'standby still NOT confirmed'; What = 'the second close did not confirm port 1 standby either, so the scanout block is kept' }
    )
    foreach ($b in $bans) {
        $hit = @($Lines | Where-Object { $_ -match $b.Re })
        $n = $hit.Count
        $v = "$n"
        if ($n -gt 0) { $v = "$n (want 0: $($b.What); first: $($hit[0].Trim()))" }
        $c.Add([pscustomobject]@{ Key = $b.Key; Ok = ($n -eq 0); Value = $v })
    }
    # 第一次关没读到回执的 W 行只记个数：再关一次读到就照常释放
    $miss = @($Lines | Where-Object { $_ -match 'standby was not confirmed by the close' }).Count
    for ($i = 0; $i -lt $c.Count; $i++) {
        if ($c[$i].Key -eq 'kernel.standby-not-confirmed') { $c[$i].Value = "$($c[$i].Value), first-close misses $miss (recorded only: the second close read it back)" }
    }
    $sm = @($Lines | Where-Object { $_ -match 'stop device: disp leaks: scanout block \d+, display context \d+, (?:vop_mmu paging \d+, )?port 1 standby unconfirmed \d+' })
    if ($sm.Count) {
        $last = $sm[$sm.Count - 1]
        $mm = [regex]::Match($last, 'scanout block (\d+), display context (\d+), (?:vop_mmu paging (\d+), )?port 1 standby unconfirmed (\d+)')
        $blk = [int]$mm.Groups[1].Value; $ctx = [int]$mm.Groups[2].Value
        $hasMmu = $mm.Groups[3].Success
        $mmu = if ($hasMmu) { [int]$mm.Groups[3].Value } else { 0 }
        $hold = [int]$mm.Groups[4].Value
        $v = if ($hasMmu) { "scanout block $blk, display context $ctx, vop_mmu paging $mmu, port 1 standby unconfirmed $hold" } else { "scanout block $blk, display context $ctx, port 1 standby unconfirmed $hold" }
        if (($blk + $ctx + $mmu) -ne 0) {
            $v += if ($hasMmu) { ' (want 0 and 0 and 0: a leaked scanout block, a kept display context or a vop_mmu paging leak needs a reboot)' } else { ' (want 0 and 0: a leaked scanout block or a kept display context needs a reboot)' }
        } else {
            $v += ' (the standby count is recorded only: a first-close miss that the second close fixed is not a leak)'
        }
        $c.Add([pscustomobject]@{ Key = 'kernel.stop-summary'; Ok = (($blk + $ctx + $mmu) -eq 0); Value = $v })
    } else {
        $c.Add([pscustomobject]@{ Key = 'kernel.stop-summary'; Ok = $false; Value = "none (want 'stop device: disp leaks: scanout block <n>, display context <n>, [vop_mmu paging <n>, ]port 1 standby unconfirmed <n>')" })
    }
    $sd = @($Lines | Where-Object { $_ -match 'start device: OK \(' }).Count
    $v = "$sd"
    if ($sd -eq 0) { $v = '0 (want >= 1: the device came up inside this window)' }
    $c.Add([pscustomobject]@{ Key = 'kernel.start-device'; Ok = ($sd -ge 1); Value = $v })
    return $c
}

# 用户态驱动所在的目录：取 '...\rk3588gpu_umd*.dll' 的父目录，去重、按出现顺序。入参的行可以是安装日志的
# WARNING 原文（'dwm pid 3924: C:\Windows\System32\DriverStore\FileRepository\...\rk3588gpu_umd_arm64.DLL'），
# 也可以是本脚本列的 dwm 模块行（'<进程> <模块全路径>'）。
function Get-HotUpdUmdDirs([string[]]$Lines) {
    $d = [Collections.Generic.List[string]]::new()
    foreach ($l in $Lines) {
        foreach ($m in [regex]::Matches($l, '([A-Za-z]:\\[^:*?"<>|\r\n]*?)\\rk3588gpu_umd[A-Za-z0-9_]*\.[Dd][Ll][Ll]')) {
            $p = $m.Groups[1].Value
            if (-not @($d | Where-Object { $_ -ieq $p }).Count) { $d.Add($p) }
        }
    }
    return $d.ToArray()
}

# 非分页池的逐轮走势：每轮都涨 = 每重启一次漏一点，判失败。少于两轮不判（Ok 为空）。
# 取不到的轮次（$null）跳过，比的是有值的那几轮，取不到的个数写进 Note；一个值都没有时不判。
function Get-HotUpdPoolVerdict($Values) {
    $all = @($Values)
    $k = @($all | Where-Object { $null -ne $_ })
    $miss = $all.Count - $k.Count
    $missNote = if ($miss) { ", $miss round(s) without a value" } else { '' }
    if ($k.Count -lt 2) { return [pscustomobject]@{ Ok = $null; Note = " (not judged: $($k.Count) round(s) with a value$missNote)" } }
    $rises = 0
    for ($i = 1; $i -lt $k.Count; $i++) { if ($k[$i] -gt $k[$i - 1]) { $rises++ } }
    return [pscustomobject]@{ Ok = ($rises -lt ($k.Count - 1)); Note = " ($rises of $($k.Count - 1) round(s) higher than the one before$missNote)" }
}

# 设备挂的 INF 必须是 oem<n>.inf：新包装进去时 pnputil 给它一个新的 oem 号（开发板实测）。
function Test-HotUpdOemInf([string]$Inf) {
    return [bool]($Inf -match '^oem\d+\.inf$')
}

# 用户态驱动所在的目录必须是本包的 DriverStore 目录，形状对还不够：别的目录是旧包留下的，升级后 dwm 还拿旧实体
# （开发板实测）。mcdm 变体的目录名多一段 '-mcdm'。
function Test-HotUpdUmdDir([string]$Dir) {
    return [bool]($Dir -match '\\DriverStore\\FileRepository\\rk3588gpu(-mcdm)?\.inf_arm64_[0-9a-f]+$')
}

# 形状之外再比一次：目录必须就是设备现在这个包在 FileRepository 里的目录。取不到包目录（Get-WindowsDriver 读不了）
# 时回 $null，只判形状。
function Test-HotUpdUmdDirIsPackage([string]$Dir, [string]$StoreDir) {
    if (-not $StoreDir -or -not $Dir) { return $null }
    return [bool]($Dir.TrimEnd('\') -ieq $StoreDir.TrimEnd('\'))
}

# dwm 的判据。入参是本包在 FileRepository 的目录（Get-HotUpdStoreDir，读不到给空串）与 dwm 的模块行原文。
# 本包目录的 rk3588gpu_umd_arm64.dll 在 → 通过：垫片按目录载入，新实体已进进程。旧目录的同名实体留在 Pinned 里，
# 调用方只记一行 dwm.pinned、不计失败：实体把自己钉在进程里，重启 dwm 才换掉（开发板实测）。
# 只有旧目录 → 不通过。包目录读不到时只判形状（任一行是 DriverStore 的 rk3588gpu(-mcdm).inf_arm64_<哈希> 目录），
# 判断依据写进值里。返回 { Ok; Value; Pinned }。
function Get-HotUpdDwmVerdict([string]$StoreDir, [string[]]$Lines) {
    $dirs = [Collections.Generic.List[string]]::new()
    foreach ($l in $Lines) {
        foreach ($m in [regex]::Matches($l, '([A-Za-z]:\\[^:*?"<>|\r\n]*?)\\rk3588gpu_umd_arm64\.[Dd][Ll][Ll]')) {
            $p = $m.Groups[1].Value
            if (-not @($dirs | Where-Object { $_ -ieq $p }).Count) { $dirs.Add($p) }
        }
    }
    $pkg = $StoreDir.TrimEnd('\')
    if (-not $pkg) {
        $shaped = @($dirs | Where-Object { Test-HotUpdUmdDir $_ })
        $v = "$(if ($dirs.Count) { $dirs -join ',' } else { 'none' }) (package dir unknown: Get-WindowsDriver gave none, so only the shape is judged: DriverStore\FileRepository\rk3588gpu(-mcdm).inf_arm64_<hash>)"
        return [pscustomobject]@{ Ok = ($shaped.Count -ge 1); Value = $v; Pinned = @() }
    }
    $loaded = [bool](@($dirs | Where-Object { $_ -ieq $pkg }).Count)
    $pinned = @($dirs | Where-Object { $_ -ine $pkg })
    $loadedNote = if ($loaded) { 'the package directory is loaded in dwm' } else { 'want rk3588gpu_umd_arm64.dll from it' }
    $v = "$(if ($dirs.Count) { $dirs -join ',' } else { 'none' }) (package dir $pkg; $loadedNote"
    if ($pinned.Count) {
        $pinnedNote = if ($loaded) { 'the copy in the other directory stays pinned in the process until it restarts' } else { 'the other directory is the old copy' }
        $v += "; $pinnedNote (dwm.pinned)"
    }
    $v += ')'
    return [pscustomobject]@{ Ok = $loaded; Value = $v; Pinned = $pinned }
}

# ---- 读设备与日志（要管理员，不在单测里跑） ----

function Out-HotUpd([string]$Key, [string]$Value) {
    [Console]::Out.WriteLine((Format-HotUpdRow $Key $Value))
}

# Ok 为空的行只记录，不计入 pass / fail
function Add-HotUpdCheck([string]$Key, [string]$Value, $Ok) {
    [Console]::Out.WriteLine((Format-HotUpdRow $Key $Value))
    if ($Ok -eq $true) { $script:Pass++ }
    elseif ($Ok -eq $false) { $script:Fail++ }
}

# 属性不存在时 Get-PnpDeviceProperty 回 Type=Empty 的对象（没有 Data 成员），StrictMode 3 下 .Data 会抛
function Get-DevProp([string]$Key) {
    $x = Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName $Key -ErrorAction SilentlyContinue
    if ($x -and $x.PSObject.Properties['Data']) { return $x.Data }
    return $null
}

# 设备当前这个包在 FileRepository 里的目录：DEVPKEY_Device_DriverInfPath = oemNN.inf，再到驱动库里找那个包的
# 目录（Get-WindowsDriver 要管理员）。读不到时回空串，调用方只判形状。
function Get-HotUpdStoreDir {
    $oem = Get-DevProp 'DEVPKEY_Device_DriverInfPath'
    if (-not $oem) { return '' }
    try {
        $p = @(Get-WindowsDriver -Online -ErrorAction Stop | Where-Object { $_.Driver -eq $oem }) | Select-Object -First 1
        if ($p -and $p.OriginalFileName) { return (Split-Path -Parent $p.OriginalFileName) }
    } catch { }
    return ''
}

# 设备状态行，形状与安装日志、回归脚本相同
function Get-DevLine {
    $d = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
    $st = if ($d) { $d.Status } else { 'absent' }
    $cl = if ($d) { $d.Class } else { '-' }
    return ("${InstanceId}: status $st, class $cl, problem $(Get-DevProp 'DEVPKEY_Device_ProblemCode'), " +
        "INF $(Get-DevProp 'DEVPKEY_Device_DriverInfPath'), version $(Get-DevProp 'DEVPKEY_Device_DriverVersion')")
}

# 包版本：包 INF 的 DriverVer。包根没有 INF：普通变体在 wddm\rk3588gpu.inf，只计算变体在 mcdm\，虚拟显示器在 idd\idd\（开发板实测）。
# 先认 wddm\rk3588gpu.inf，
# 其次按路径顺序认任意 *.inf（含包根的老布局）。都没给或读不到时回空串（版本不判）。
function Get-PackageVersion([string]$Dir) {
    if (-not $Dir) { return '' }
    $cands = [Collections.Generic.List[string]]::new()
    $w = Join-Path $Dir 'wddm\rk3588gpu.inf'
    if (Test-Path -LiteralPath $w) { $cands.Add($w) }
    foreach ($f in @(Get-ChildItem -LiteralPath $Dir -Filter '*.inf' -File -Recurse -ErrorAction SilentlyContinue | Sort-Object FullName)) {
        if ($f.FullName -ine $w) { $cands.Add($f.FullName) }
    }
    foreach ($f in $cands) {
        $t = [IO.File]::ReadAllText($f)
        if ($t -match '(?im)^\s*DriverVer\s*=\s*[^,\r\n]*,\s*([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+)') { return $Matches[1] }
    }
    return ''
}

# 读取当前日志或 .log.1 的 NTFS File ID，供安装标记定位轮转前的文件。
function Get-HotUpdFileId([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return '' }
    try {
        $out = @(& fsutil.exe file queryfileid $Path 2>$null | ForEach-Object { "$_" })
        if ($LASTEXITCODE -ne 0) { return '' }
        foreach ($line in $out) { if ($line -match '(?i)File ID is (0x[0-9a-f]+)') { return $Matches[1].ToLowerInvariant() } }
    } catch { }
    return ''
}

# 从字节偏移读完整行。偏移落在旧的半行中时，先跳到下一行首。
function Get-HotUpdLogRange([string]$Path, [long]$Offset) {
    if (-not (Test-Path -LiteralPath $Path)) { return [pscustomobject]@{ Valid = $false; Lines = @(); Complete = $false; Reason = "$Path not found" } }
    $fs = $null; $sr = $null
    try {
        $fs = [IO.FileStream]::new($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite, Delete')
        $length = $fs.Length
        if ($Offset -lt 0 -or $Offset -gt $length) { return [pscustomobject]@{ Valid = $false; Lines = @(); Complete = $false; Reason = "offset $Offset is outside $Path ($length bytes)" } }
        if ($Offset -gt 0) {
            [void]$fs.Seek($Offset - 1, [IO.SeekOrigin]::Begin)
            if ($fs.ReadByte() -ne 10) { while (($b = $fs.ReadByte()) -ge 0 -and $b -ne 10) { } }
        } else { [void]$fs.Seek(0, [IO.SeekOrigin]::Begin) }
        $sr = [IO.StreamReader]::new($fs, [Text.Encoding]::UTF8, $true, 65536, $true)
        $lines = [Collections.Generic.List[string]]::new()
        while ($null -ne ($line = $sr.ReadLine())) { if ($line -ne '') { $lines.Add($line) } }
        $sr.Dispose(); $sr = $null
        $complete = $true
        if ($length -gt 0) { [void]$fs.Seek($length - 1, [IO.SeekOrigin]::Begin); $complete = ($fs.ReadByte() -eq 10) }
        if ($length -ne (Get-Item -LiteralPath $Path).Length) { $complete = $false }
        if (-not $complete -and $lines.Count) { $lines.RemoveAt($lines.Count - 1) }
        return [pscustomobject]@{ Valid = $true; Lines = $lines.ToArray(); Complete = $complete; Reason = '' }
    } catch {
        return [pscustomobject]@{ Valid = $false; Lines = @(); Complete = $false; Reason = $_.Exception.Message }
    } finally { if ($sr) { $sr.Dispose() }; if ($fs) { $fs.Dispose() } }
}

# 按标记的 File ID 读取本次安装以来的全部日志行。
function Get-HotUpdMarkedWindow($Mark) {
    $oldPath = "$KernelLog.1"
    $currentId = Get-HotUpdFileId $KernelLog
    $oldId = Get-HotUpdFileId $oldPath
    $plan = Get-HotUpdMarkReadPlan $Mark $currentId $oldId
    if (-not $plan.Valid) { return [pscustomobject]@{ Valid = $false; Lines = @(); Complete = $false; Note = $plan.Reason } }
    if ($plan.Rotation -eq 'none') {
        $r = Get-HotUpdLogRange $KernelLog $plan.CurrentOffset
        if (-not $r.Valid) { return [pscustomobject]@{ Valid = $false; Lines = @(); Complete = $false; Note = $r.Reason } }
        $note = "from install mark offset $($Mark.Length) in the current log (File ID $($Mark.FileId)); covers every stop/start segment to the tail"
        $lines = $r.Lines
        $complete = $r.Complete
    } else {
        $old = Get-HotUpdLogRange $oldPath $plan.OldOffset
        if (-not $old.Valid) { return [pscustomobject]@{ Valid = $false; Lines = @(); Complete = $false; Note = $old.Reason } }
        $current = Get-HotUpdLogRange $KernelLog $plan.CurrentOffset
        if (-not $current.Valid) { return [pscustomobject]@{ Valid = $false; Lines = @(); Complete = $false; Note = $current.Reason } }
        $joined = [Collections.Generic.List[string]]::new()
        foreach ($line in $old.Lines) { $joined.Add($line) }
        foreach ($line in $current.Lines) { $joined.Add($line) }
        $lines = $joined.ToArray()
        $complete = $old.Complete -and $current.Complete
        $note = "from install mark offset $($Mark.Length) in .log.1 (File ID $($Mark.FileId)), then the current log; covers every stop/start segment to the tail"
    }
    $finalPlan = Get-HotUpdMarkReadPlan $Mark (Get-HotUpdFileId $KernelLog) (Get-HotUpdFileId $oldPath)
    if (-not $finalPlan.Valid -or $finalPlan.Rotation -ne $plan.Rotation) {
        return [pscustomobject]@{ Valid = $false; Lines = @(); Complete = $false; Note = 'log rotated while the marked window was read' }
    }
    return [pscustomobject]@{ Valid = $true; Lines = $lines; Complete = $complete; Note = $note }
}

# 先等当前日志长度稳定；有有效安装标记时从标记读到尾，失败时退回旧窗口并写明原因。
function Get-KernelWindow([int]$SinceMin, [int]$WaitSec, [string]$InstallLogPath = '') {
    if (-not (Test-Path -LiteralPath $KernelLog)) {
        return [pscustomobject]@{ Lines = @(); Complete = $false; Note = "$KernelLog not found" }
    }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $last = (Get-Item -LiteralPath $KernelLog).Length
    $grown = 0.0
    while ($sw.Elapsed.TotalSeconds -lt $WaitSec) {
        Start-Sleep -Milliseconds 500
        $now = (Get-Item -LiteralPath $KernelLog).Length
        if ($now -ne $last) { $last = $now; $grown = $sw.Elapsed.TotalSeconds; continue }
        if ($now -gt 0 -and (($sw.Elapsed.TotalSeconds - $grown) -ge 1.0)) { break }
    }
    $fallbackWhy = ''
    if ($InstallLogPath) {
        if (Test-Path -LiteralPath $InstallLogPath) {
            $mark = Get-HotUpdInstallMark @(Get-Content -LiteralPath $InstallLogPath)
            if ($mark.Found) {
                $marked = Get-HotUpdMarkedWindow $mark
                if ($marked.Valid) {
                    $inc = if (-not $marked.Complete) { ', incomplete: the last block is still being written' } else { '' }
                    return [pscustomobject]@{ Lines = @($marked.Lines); Complete = $marked.Complete; Note = "$(@($marked.Lines).Count) line(s), $($marked.Note)$inc" }
                }
                $fallbackWhy = "install mark unavailable ($($marked.Note))"
            } else { $fallbackWhy = "install mark unavailable ($($mark.Reason))" }
        } else { $fallbackWhy = "install log $InstallLogPath not found; install mark unavailable" }
    }
    $txt = ''
    # 共享模式带 Delete：日志文件正被驱动以 DELETE_ON_CLOSE 或轮转方式持有，缺 Delete 时打开失败（同 Get-HotUpdLogRange）
    $fs = [IO.FileStream]::new($KernelLog, 'Open', 'Read', [IO.FileShare]'ReadWrite, Delete')
    try { $txt = [IO.StreamReader]::new($fs, [Text.Encoding]::UTF8).ReadToEnd() } finally { $fs.Dispose() }
    $complete = $true
    if ($txt.Length -and -not $txt.EndsWith("`n")) { $complete = $false; $txt = $txt.Substring(0, $txt.LastIndexOf("`n") + 1) }
    $all = @($txt -split "`r?`n" | Where-Object { $_ -ne '' })
    $s = Get-HotUpdWindowStart $all $SinceMin
    # 恒为数组：StrictMode 3.0 下 if/else 的 @() 经表达式展平成 $null，调用方的 .Lines.Count 会抛"找不到属性 Count"
    $win = @(if ($s -lt $all.Count) { $all[$s..($all.Count - 1)] })
    $note = if ($SinceMin -gt 0) { "line $($s + 1) of $($all.Count): the last $SinceMin min" }
    elseif ($s -eq $all.Count) { "no 'stop device:' line and no 'start device: OK (' line in $($all.Count) line(s)" }
    else { "line $($s + 1) of $($all.Count): back from the tail to the last stop segment" }
    if ($fallbackWhy) { $note = "$fallbackWhy; fallback: $note" }
    return [pscustomobject]@{ Lines = $win; Complete = $complete; Note = $note }
}

# 非分页池的当前值（字节）。计数器名随系统语言变：先在英文名下取，取不到改 WMI 的性能类（同源瞬时值，不受语言影响）。
# 两个都取不到时回 $null——回一个数会让"没上涨"的判据把取不到当成好结果。
function Get-PoolNonpaged {
    try { return [long](Get-Counter '\Memory\Pool Nonpaged Bytes' -ErrorAction Stop).CounterSamples[0].CookedValue } catch { }
    try {
        $m = Get-CimInstance -ClassName Win32_PerfRawData_PerfOS_Memory -ErrorAction Stop
        if ($m -and $m.PSObject.Properties['PoolNonpagedBytes']) { return [long]$m.PoolNonpagedBytes }
    } catch { }
    return $null
}

# 重启 GPU 设备并等它回到 OK。停机与起机各黑一次，一轮只黑约 2 s
function Restart-Dev([int]$WaitSec = 60) {
    $o = @(& pnputil.exe /restart-device $InstanceId 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
    $st = ''
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $WaitSec) {
        $d = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
        if ($d) { $st = "$($d.Status)"; if ($st -eq 'OK') { break } }
        Start-Sleep -Milliseconds 500
    }
    return [pscustomobject]@{ Code = $code; Status = $st; Output = ($o -join ' | ') }
}

# dwm 进程里我们用户态驱动的模块行（'<进程> <模块全路径>'）。受保护进程读不了模块表时写一行原因
function Get-DwmUmdLines {
    $out = [Collections.Generic.List[string]]::new()
    foreach ($p in @(Get-Process -Name dwm -ErrorAction SilentlyContinue)) {
        try {
            foreach ($m in @($p.Modules)) {
                if ($m.ModuleName -match '^rk3588gpu_umd|^vulkan_panfrost') { $out.Add("$($p.ProcessName)($($p.Id)) $($m.FileName)") }
            }
        } catch { $out.Add("$($p.ProcessName)($($p.Id)) (module list not readable: $($_.Exception.Message))") }
    }
    return $out.ToArray()
}

# 在会话 1 显示固定深灰窗口。窗口出现后泵一次消息，再保持三秒后关闭。
function Show-HotUpdPresentWindow {
    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Drawing
    $form = [Windows.Forms.Form]::new()
    try {
        $form.StartPosition = [Windows.Forms.FormStartPosition]::Manual
        $form.Location = [Drawing.Point]::new(64, 64)
        $form.ClientSize = [Drawing.Size]::new(256, 256)
        $form.BackColor = [Drawing.Color]::FromArgb(0x40, 0x40, 0x40)
        $form.TopMost = $true
        $form.Text = ''
        $form.Show()
        [void][Windows.Forms.Application]::DoEvents()
        Start-Sleep -Seconds 3
        [void][Windows.Forms.Application]::DoEvents()
    } finally {
        if (-not $form.IsDisposed) { $form.Close(); $form.Dispose() }
    }
}

# 从管理员会话读 gpudiag disp 的 present calls / scan flip / mpo v3 count 行（有效翻页或呈现总数）。
function Get-HotUpdGpudiagPresentCount {
    $gpudiag = Join-Path $GpuRoot 'tools\gpudiag.ps1'
    if (-not (Test-Path -LiteralPath $gpudiag)) { return [pscustomobject]@{ Count = $null; Reason = "gpudiag script $gpudiag not found" } }
    try {
        $lines = @(& $PwshPath -NoProfile -File $gpudiag disp 2>&1 | ForEach-Object { "$_" })
        $code = $LASTEXITCODE
        if ($code -ne 0) { return [pscustomobject]@{ Count = $null; Reason = "gpudiag disp exited $code" } }
        return (Get-HotUpdPresentCalls $lines)
    } catch {
        return [pscustomobject]@{ Count = $null; Reason = "gpudiag disp failed: $($_.Exception.Message)" }
    }
}

# >>> session1-principal
# 会话 1 一次性计划任务的 principal：交互登录的控制台用户，缺省以最高权限运行（RunLevel Highest）。
# 不写 RunLevel 时任务以最低权限的用户账户（LUA）运行 [网页: https://learn.microsoft.com/powershell/module/scheduledtasks/new-scheduledtaskprincipal?view=windowsserver2025-ps]：
# 子进程不带 Administrators 组，读写不了只许 SYSTEM 与 Administrators 访问的位置，例如内核日志目录 C:\rock5t\gpu\logs
# （开发板实测：capture-check.ps1 的子进程读日志时 Access ... is denied）与 gpudiag 的管理员级 Escape（返回 0xC0000022）。
# 缺省与会话 1 常驻代理（tools\board\lc\lc-agent-run.ps1 的 ensure）同为 Highest：同一份脚本经代理或经计划任务进会话 1，
# 权限相同。给 -Limited 时必须给 -Reason，写明为何要受限令牌，例如第三方应用要按控制台用户平常的样子不提升运行。
function New-Session1Principal {
    param([Parameter(Mandatory)][string]$UserId, [switch]$Limited, [string]$Reason = '')
    if ($Limited -and -not $Reason.Trim()) {
        throw 'New-Session1Principal -Limited needs -Reason: say why the session 1 child must not get the admin token'
    }
    $level = if ($Limited) { 'Limited' } else { 'Highest' }
    return New-ScheduledTaskPrincipal -UserId $UserId -LogonType Interactive -RunLevel $level
}
# <<< session1-principal
# 用一次性交互计划任务把纯色窗口开进控制台用户的会话。
function Invoke-HotUpdPresentTask {
    $consoleUser = ''
    try { $consoleUser = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { }
    if (-not $consoleUser) { return [pscustomobject]@{ Ok = $false; Reason = 'no console user (Win32_ComputerSystem.UserName empty)' } }

    $stamp = Get-Date -Format 'yyyyMMdd-HHmmssfff'
    $taskName = "rock5t-hotupd-present-$stamp"
    $registered = $false
    $ok = $false
    $reason = ''
    $unregErr = ''
    $lastRes = $null
    try {
        $action = New-ScheduledTaskAction -Execute $PwshPath -Argument "-NoProfile -WindowStyle Hidden -STA -File `"$PSCommandPath`" -Session1Present" -WorkingDirectory (Split-Path -Parent $PSCommandPath)
        $principal = New-Session1Principal -UserId $consoleUser
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds 90)
        Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
        $registered = $true
        Start-ScheduledTask -TaskName $taskName -ErrorAction Stop
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) {
            Start-Sleep -Milliseconds 200
            $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
        }
        if ($st -ne 'Running') {
            try { $lastRes = (Get-ScheduledTaskInfo -TaskName $taskName -ErrorAction Stop).LastTaskResult } catch { }
            $resText = if ($null -ne $lastRes) { '0x{0:X8}' -f [uint32]$lastRes } else { 'n/a' }
            $reason = "session 1 task did not enter Running (state=$st, LastTaskResult=$resText)"
        } else {
            while ($st -eq 'Running' -and $sw.Elapsed.TotalSeconds -lt 90) {
                Start-Sleep -Milliseconds 200
                $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
            }
            if ($st -eq 'Running') {
                try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
                $reason = 'session 1 task exceeded 90 s'
            } else {
                $lastRes = (Get-ScheduledTaskInfo -TaskName $taskName -ErrorAction Stop).LastTaskResult
                $resText = '0x{0:X8}' -f [uint32]$lastRes
                if ([uint32]$lastRes -eq 0) { $ok = $true }
                else { $reason = "session 1 task returned LastTaskResult=$resText" }
            }
        }
    } catch {
        $reason = "session 1 task failed: $($_.Exception.Message)"
    } finally {
        if ($registered) {
            try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { $unregErr = $_.Exception.Message }
        }
    }
    if ($unregErr) {
        if ($reason) { $reason += '; ' }
        $reason += "could not unregister session 1 task: $unregErr"
        $ok = $false
    }
    if (-not $ok -and -not $reason) { $reason = 'session 1 task did not complete' }
    return [pscustomobject]@{ Ok = $ok; Reason = $reason }
}

function Add-HotUpdPresentCheck {
    $before = Get-HotUpdGpudiagPresentCount
    $task = Invoke-HotUpdPresentTask
    if (-not $task.Ok) {
        Add-HotUpdCheck 'dwm.presents' "n/a (session 1 window: $($task.Reason); before=$(if ($null -ne $before.Count) { $before.Count } else { "unreadable: $($before.Reason)" }))" $null
        return
    }
    Start-Sleep -Seconds 1
    $after = Get-HotUpdGpudiagPresentCount
    if ($null -eq $before.Count) {
        Add-HotUpdCheck 'dwm.presents' "n/a (gpudiag before window: $($before.Reason); after=$(if ($null -ne $after.Count) { $after.Count } else { "unreadable: $($after.Reason)" }))" $null
    } elseif ($null -eq $after.Count) {
        Add-HotUpdCheck 'dwm.presents' "n/a (gpudiag after window: $($after.Reason); before=$($before.Count))" $null
    } else {
        $delta = [long]$after.Count - [long]$before.Count
        Add-HotUpdCheck 'dwm.presents' "before=$($before.Count) after=$($after.Count) growth=$delta (want > 0; source: before[$($before.Source)] after[$($after.Source)])" ($delta -gt 0)
    }
}

# ---- 主流程 ----

if ($Session1Present) {
    try { Show-HotUpdPresentWindow; exit 0 }
    catch { [Console]::Error.WriteLine("HOTUPD session1 error=$($_.Exception.Message)"); exit 1 }
}

if ($Loop -lt 0) {
    [Console]::Out.WriteLine('HOTUPD error=Loop must be 0 or more')
    [Console]::Out.WriteLine((Format-HotUpdResult 0 1))
    exit 2
}
if ($Since -lt 0) {
    [Console]::Out.WriteLine('HOTUPD error=Since must be 0 (the last stop segment) or more minutes')
    [Console]::Out.WriteLine((Format-HotUpdResult 0 1))
    exit 2
}
# 防闪烁：轮间隔不少于 20 s（WCAG 2.3.1 / ITU-R BT.1702），给得更小也按 20 s 跑
$gapNote = ''
if ($LoopGapSec -lt 20) { $LoopGapSec = 20; $gapNote = ' (raised from the value given: 20 s is the anti-flicker lower bound)' }
if ($DryRun) {
    Out-HotUpd 'plan.device' "${InstanceId}; package $(if ($Package) { $Package } else { 'none (the version is not judged)' })"
    if ($InstallLog -and [IO.Path]::GetFileName($InstallLog) -notmatch '^resident-.+\.log$') {
        $beforePlan = "unknown: $InstallLog is not resident-*.log; before.state / before.version / before.inf will include this reason"
    } elseif ($InstallLog) {
        $beforePlan = "the first device state line of $InstallLog (HOTUPD before.state / before.version / before.inf); nothing is read from the device for the before state"
    } else {
        $beforePlan = "the first device state line of the newest resident-*.log under $(Join-Path $GpuRoot 'logs'); a newer non-install log (RESULT: OK (recorded only) / OK (read only) / FAILED (not recorded) / DRYRUN) is passed over in favour of the last real install; if none exists, before.* will be unknown"
    }
    Out-HotUpd 'plan.before' $beforePlan
    Out-HotUpd 'plan.after' 'read from the device now (HOTUPD after.state / after.version / after.inf); after.version is judged equal to the package INF DriverVer, after.inf must be oem<n>.inf'
    $winPlan = if ($Since -gt 0) { "from the install mark to the tail when available, otherwise the last $Since min" } else { 'from the install mark to the tail when available, otherwise from the last stop segment' }
    Out-HotUpd 'plan.kernel' "$KernelLog, $winPlan; HOTUPD kernel.window"
    Out-HotUpd 'plan.judge' 'kernel.handback: normal hand-back or the designed both-ports-lit refusal passes; other refusals fail; no hand-back call is INFO; kernel.not-post-display / kernel.leaked-on-purpose / kernel.context-kept / kernel.standby-not-confirmed must be 0; kernel.stop-summary needs scanout block 0, display context 0 and vop_mmu paging 0 when that field is present (the port 1 count is recorded only); kernel.start-device >= 1'
    Out-HotUpd 'plan.dwm' 'rk3588gpu_umd_arm64.dll from the package FileRepository directory inside dwm (HOTUPD dwm.umd: the package directory must be loaded there; a copy in another directory is recorded as dwm.pinned, not judged)'
    Out-HotUpd 'plan.presents' 'the session 1 static window is shown for 3 s; gpudiag disp present calls + scan flip + mpo v3 count (effective total) is read before and after, and growth > 0 passes; unreadable values or an unavailable session 1 task are n/a'
    if ($Loop -gt 0) { Out-HotUpd 'plan.loop' "$Loop x pnputil /restart-device, ${LoopGapSec} s apart$gapNote; pool-nonpaged recorded after each round (HOTUPD loop.<n>, loop.pool-nonpaged); a round without a value is written n/a" }
    else { Out-HotUpd 'plan.loop' 'no device restart (-Loop 0)' }
    [Console]::Out.WriteLine('RESULT: DRYRUN (nothing was read, nothing was written)')
    exit 0
}

$pre = @()
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { $pre += 'not running as administrator (pnputil and the dwm module list need it)' }
$dev = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
if (-not $dev) { $pre += "device $InstanceId not present: this is the board guard (a PC must not go past here)" }
if ($pre.Count) {
    foreach ($p in $pre) { [Console]::Out.WriteLine("HOTUPD error=$p") }
    [Console]::Out.WriteLine((Format-HotUpdResult 0 1))
    exit 1
}

$installInfo = Get-HotUpdInstallLogInfo $InstallLog $GpuRoot
$selectedInstallLog = ''
$b = Get-HotUpdDevState @()
$bWhy = $installInfo.Reason
if ($installInfo.IsResident) {
    $selectedInstallLog = $installInfo.Path
    $b = Get-HotUpdBeforeState @(Get-Content -LiteralPath $selectedInstallLog)
    if (-not $b.Line) { $bWhy = "no device state line in $selectedInstallLog" }
}
Out-HotUpd 'before.state' $(if ($b.Line) { "status $($b.Status), class $($b.Class), problem $($b.Problem)" } else { "unknown ($bWhy)" })
Out-HotUpd 'before.version' $(if ($b.Line) { $b.Version } else { "unknown ($bWhy)" })
Out-HotUpd 'before.inf' $(if ($b.Line) { $b.Inf } else { "unknown ($bWhy)" })
# 缺省选日志时若跳过了只记录的日志（或只有它们），把这件事写出来，免得以为用的是最新那份
if ($installInfo.Note) { Out-HotUpd 'before.pick' $installInfo.Note }

if ($Loop -gt 0) {
    $vals = [Collections.Generic.List[object]]::new()
    for ($i = 1; $i -le $Loop; $i++) {
        # 防闪烁：每轮只有一次桌面 -> 黑 -> 桌面，轮间隔不少于 20 s（WCAG 2.3.1 / ITU-R BT.1702），见上面钳到 20 的那一段
        if ($i -gt 1) { Start-Sleep -Seconds $LoopGapSec }
        $r = Restart-Dev
        $v = Get-PoolNonpaged
        $vals.Add($v)
        $pv1 = if ($null -eq $v) { 'n/a (neither \Memory\Pool Nonpaged Bytes nor Win32_PerfRawData_PerfOS_Memory could be read)' } else { "$v" }
        Out-HotUpd "loop.$i" "restart-device exit $($r.Code), status $($r.Status), pool-nonpaged=$pv1"
    }
    $pv = Get-HotUpdPoolVerdict $vals.ToArray()
    Add-HotUpdCheck 'loop.pool-nonpaged' ("$((@($vals) | ForEach-Object { if ($null -eq $_) { 'n/a' } else { "$_" } }) -join '/')$($pv.Note)") $pv.Ok
}

$a = Get-HotUpdDevState ([string[]]@(Get-DevLine))
$want = ''
if ($Package) { $want = Get-PackageVersion $Package }
Add-HotUpdCheck 'after.state' "status $($a.Status), class $($a.Class), problem $($a.Problem)" (($a.Status -eq 'OK') -and ($a.Problem -eq '0'))
if ($want) {
    Add-HotUpdCheck 'after.version' "$($a.Version) (package $want)" ($a.Version -eq $want)
} else {
    Add-HotUpdCheck 'after.version' "$($a.Version) (not judged: $(if ($Package) { "no DriverVer in the INFs under $Package" } else { 'no -Package' }))" $null
}
Add-HotUpdCheck 'after.inf' $a.Inf (Test-HotUpdOemInf $a.Inf)

$win = Get-KernelWindow $Since $LogWaitSec $selectedInstallLog
$inc = ''
if (-not $win.Complete) { $inc = ', incomplete: the last block is still being written' }
Out-HotUpd 'kernel.window' "$(@($win.Lines).Count) line(s), $($win.Note)$inc"
foreach ($c in (Get-HotUpdKernelChecks @($win.Lines))) { Add-HotUpdCheck $c.Key $c.Value $c.Ok }

$mods = @(Get-DwmUmdLines)
Out-HotUpd 'dwm.modules' "$($mods.Count) user-mode driver module line(s)"
foreach ($m in $mods) { Out-HotUpd 'dwm.module' $m }
$store = Get-HotUpdStoreDir
$dv = Get-HotUpdDwmVerdict $store $mods
Add-HotUpdCheck 'dwm.umd' $dv.Value $dv.Ok
foreach ($p in $dv.Pinned) { Out-HotUpd 'dwm.pinned' $p }
Add-HotUpdPresentCheck

[Console]::Out.WriteLine((Format-HotUpdResult $script:Pass $script:Fail))
if ($script:Fail -gt 0) { exit 1 }
exit 0
