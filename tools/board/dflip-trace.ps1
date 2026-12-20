# dflip-trace.ps1：板上采一次直接翻转的证据。两个会话同时录：
#   * wpr 开 dflip.wprp：dwm 一侧的 Dwm-Core / Dwm-Redir / Dwm-Compositor（用户态 provider）；
#   * logman 单开 DxgKrnl 会话（全部关键字、级别 5）：WPR 档的会话是分页内存，内核态的 DxgKrnl
#     写不进去（采到 0 条），logman 的会话在板上已采到 21.7 万条。
# 期间跑一次 d3d11probe -dflip（或干等 -Seconds 秒），停两个会话出两份 .etl，再用 tracerpt 把两份合成
# 一份按时间排好的 CSV，挑出与直接翻转相关的事件并按提供者计数。板上 tracerpt 解不出事件名，
# CSV 拷回电脑后用 dflip-decode.ps1 按本机清单解出任务名与字段名。
# 全程只用系统自带工具（wpr、logman、tracerpt），不下载、不装 manifest、不改系统设置；两个会话都是临时的
# （wpr -filemode 采到文件、退出前 -cancel 兜底；logman -ets 不落系统设置、退出前 stop 兜底）。
# 判读（与内核 FlipTrace 诊断互证）：
#   * Dwm-Core 的 ETWGUID_DIRECTFLIP_TRANSITIONEVENT（事件 144）fDirectFlip 保持 1 = dwm 进入直接翻转；
#     同一帧里 1 后紧跟 0 = 进入后立即失败退出（开发板实测的现象）；
#   * Dwm-Compositor 的 Pinning_Stop 带固定应用缓冲的返回值，负值 = 固定失败；
#   * DxgKrnl 分析器事件（Profiler，事件 105/106）的 DxgkPinDirectFlipResources = dwm 进内核固定应用缓冲；
#     MMIOFlipMultiPlaneOverlay3 / IndependentFlip 一类事件看翻页进硬件的路径。
# 用法（管理员 pwsh 7，板上 C:\rock5t\gpu 是 gpu-win 的拷贝）：
#   pwsh -NoProfile -File C:\rock5t\gpu\tools\board\dflip-trace.ps1 -ProbePath C:\rock5t\tmp\d3d11probe.exe
# 不给 -ProbePath 就只录 -Seconds 秒（探针由别的会话放进桌面会话时用；电脑上自测三步也用它）。
# 输出目录缺省 C:\rock5t\tmp\dflip；两份 etl + 合并 csv + 事件挑选 + 摘要都在里面，拷回电脑即可。
# 文档：TST-HLP-SCRPT
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding()]
param(
    # 要跑的 d3d11probe 路径（板上是 d3d11probe.exe 的 ARM64 包）。空 = 不跑探针，只按 -Seconds 录
    [string]$ProbePath = '',
    # 传给探针的参数（缺省 -dflip；探针自己的超时是 30 秒）
    [string]$ProbeArgs = '-dflip',
    # 不跑探针时的采集窗口（秒）
    [int]$Seconds = 15,
    [string]$Out = 'C:\rock5t\tmp\dflip',
    # 自定义 wpr 档（同目录的 dflip.wprp）
    [string]$Profile = (Join-Path $PSScriptRoot 'dflip.wprp'),
    # 转文本后挑事件的关键词（逗号分隔，按整行匹配；板上 CSV 里能匹配的主要是 DxgKrnl 分析器事件的函数名）
    [string]$Pick = 'DirectFlip,IndependentFlip,Flip,PresentHistory,SwapChain,Composition,Pinning',
    # 不开 DxgKrnl 会话（只录 dwm 一侧；DxgKrnl 全关键字一轮约 20 MB etl）
    [switch]$NoDxgKrnl
)

$ErrorActionPreference = 'Stop'

# 用法错误写到 stderr、退出码 2（同 etw-capture.ps1）
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { [Console]::Error.WriteLine('run from an elevated pwsh 7: wpr, logman and tracerpt need administrator'); exit 2 }
foreach ($t in @('wpr.exe', 'logman.exe', 'tracerpt.exe')) {
    if (-not (Get-Command $t -ErrorAction SilentlyContinue)) { [Console]::Error.WriteLine("$t not found: this script needs the in-box ETW tools"); exit 2 }
}
if (-not (Test-Path -LiteralPath $Profile)) { [Console]::Error.WriteLine("WPR profile not found: $Profile"); exit 2 }

New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$Etl = Join-Path $Out "dflip-$Stamp.etl"
$DxgEtl = Join-Path $Out "dflip-$Stamp-dxgkrnl.etl"
$Csv = Join-Path $Out "dflip-$Stamp.csv"
$PickTxt = Join-Path $Out "dflip-$Stamp-events.txt"
$Summary = Join-Path $Out "dflip-$Stamp.txt"
# DxgKrnl 的 logman 会话：参数同 dxg-run.sh（开发板实测 21.7 万条、Buffers Lost 0）
$DxgSession = 'rkdflipdxg'
$DxgGuid = '{802ec45a-1e99-4b83-9920-87c98277ba9d}'
$Fail = 0
function Say([string]$s) { $s; Add-Content -LiteralPath $Summary -Value $s -Encoding utf8NoBOM }
# 外部工具：退出码 + 合并输出（wpr/logman/tracerpt 的失败只在退出码与提示文字里，不抛异常）
function Invoke-Exe([string]$Exe, [string[]]$ArgList) {
    $o = & $Exe @ArgList 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ }
    [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($o -join ' | ') }
}

Say "dflip-trace start $(Get-Date -Format s)"
Say "  out $Out, probe '$ProbePath' args '$ProbeArgs', window $Seconds s (probe empty), profile $Profile, dxgkrnl $(-not $NoDxgKrnl)"

# 上一轮被强行中断时会话还开着：先收掉
[void](Invoke-Exe 'wpr' @('-cancel'))
[void](Invoke-Exe 'logman' @('stop', $DxgSession, '-ets'))

# ---- 1. 开始录：先开 DxgKrnl，再开 wpr（dwm 一侧） ----
$dxgOn = $false
if (-not $NoDxgKrnl) {
    $r = Invoke-Exe 'logman' @('start', $DxgSession, '-p', $DxgGuid, '0xFFFFFFFFFFFFFFFF', '5', '-bs', '1024', '-nb', '64', '256', '-o', $DxgEtl, '-ets')
    if ($r.Code -ne 0) { $Fail++; Say "FAIL: logman start $DxgSession exit $($r.Code) $($r.Text) (continuing with the dwm side only)" }
    else { $dxgOn = $true }
}
$r = Invoke-Exe 'wpr' @('-start', $Profile, '-filemode')
if ($r.Code -ne 0) {
    $Fail++
    Say "FAIL: wpr -start exit $($r.Code) $($r.Text)"
    [void](Invoke-Exe 'wpr' @('-cancel'))
    if ($dxgOn) { [void](Invoke-Exe 'logman' @('stop', $DxgSession, '-ets')) }
    Say 'RESULT: FAIL (no etl, nothing converted)'
    exit 1
}
Say "  recording started (wpr: dwm-core + dwm-redir + dwm-compositor; logman: dxgkrnl $(if ($dxgOn) { 'on' } else { 'off' }))"

try {
    # ---- 2. 采集窗口：跑一次 -dflip（或干等） ----
    if ($ProbePath -ne '' -and (Test-Path -LiteralPath $ProbePath)) {
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $p = Start-Process -FilePath $ProbePath -ArgumentList $ProbeArgs -PassThru -Wait
        Say ("  probe exit code {0} after {1:n1} s (stdout goes to the probe's own console)" -f $p.ExitCode, $sw.Elapsed.TotalSeconds)
        if ($p.ExitCode -ne 0) { $Fail++ }
        # 探针退出后再录一小段：dwm 退出直接翻转的转变事件在最后几帧
        Start-Sleep -Seconds 2
    } else {
        if ($ProbePath -ne '') { $Fail++; Say "  probe not found: $ProbePath (recording the plain window instead)" }
        Say "  no probe: recording $Seconds s of the desktop"
        Start-Sleep -Seconds $Seconds
    }

    # ---- 3. 停止，出两份 etl ----
    $r = Invoke-Exe 'wpr' @('-stop', $Etl)
    if ($r.Code -ne 0 -or -not (Test-Path -LiteralPath $Etl)) { $Fail++; Say "FAIL: wpr -stop exit $($r.Code) $($r.Text)" }
    else { Say ("  etl {0} ({1} bytes)" -f (Split-Path $Etl -Leaf), (Get-Item -LiteralPath $Etl).Length) }
    if ($dxgOn) {
        # 丢失计数写进摘要：Events Lost / Buffers Lost 非 0 时 DxgKrnl 的计数不全
        $q = Invoke-Exe 'logman' @('query', $DxgSession, '-ets')
        $lost = ($q.Text -split ' \| ' | Where-Object { $_ -match 'Lost|Buffers Written' }) -join '; '
        $r = Invoke-Exe 'logman' @('stop', $DxgSession, '-ets')
        $dxgOn = $false
        if ($r.Code -ne 0 -or -not (Test-Path -LiteralPath $DxgEtl)) { $Fail++; Say "FAIL: logman stop $DxgSession exit $($r.Code) $($r.Text)" }
        else { Say ("  etl {0} ({1} bytes; {2})" -f (Split-Path $DxgEtl -Leaf), (Get-Item -LiteralPath $DxgEtl).Length, $lost) }
    }

    # ---- 4. tracerpt 把两份 etl 合成一份按时间排好的 CSV ----
    # 板上 tracerpt 只解出提供者名与事件号；任务名、字段名在电脑上用 dflip-decode.ps1 按清单解
    $inputs = @(@($Etl, $DxgEtl) | Where-Object { Test-Path -LiteralPath $_ })
    if ($inputs.Count -gt 0) {
        $r = Invoke-Exe 'tracerpt' (@($inputs) + @('-of', 'CSV', '-o', $Csv, '-y'))
        if ($r.Code -ne 0 -or -not (Test-Path -LiteralPath $Csv)) { $Fail++; Say "FAIL: tracerpt exit $($r.Code) $($r.Text)" }
        else {
            $Lines = [IO.File]::ReadAllLines($Csv)
            Say ("  csv {0} ({1} lines, from {2} etl)" -f (Split-Path $Csv -Leaf), $Lines.Count, $inputs.Count)

            # ---- 5. 挑事件并按提供者计数（一条合成的正则，二十多万行也要快） ----
            $picks = $Pick.Split(',') | ForEach-Object { $_.Trim() } | Where-Object { $_ }
            $re = [regex]::new((($picks | ForEach-Object { [regex]::Escape($_) }) -join '|'))
            $hit = [System.Collections.Generic.List[string]]::new()
            $prov = @{}
            for ($i = 1; $i -lt $Lines.Count; $i++) {
                $l = $Lines[$i]
                $n = $l.Split(',', 2)[0].Trim()
                if ($prov.ContainsKey($n)) { $prov[$n]++ } else { $prov[$n] = 1 }
                if ($re.IsMatch($l)) { [void]$hit.Add($l) }
            }
            [IO.File]::WriteAllLines($PickTxt, $hit)
            Say ("  picked {0} lines into {1} (keywords: {2})" -f $hit.Count, (Split-Path $PickTxt -Leaf), ($picks -join ' / '))

            # 两边都要有事件，否则分不清直接翻转还是合成
            Say '  events per provider (first csv column):'
            foreach ($e in ($prov.GetEnumerator() | Sort-Object Value -Descending)) {
                Say ("    {0,8}  {1}" -f $e.Value, $e.Key)
            }
            $need = @('Microsoft-Windows-Dwm-Core')
            if (-not $NoDxgKrnl) { $need += 'Microsoft-Windows-DxgKrnl' }
            foreach ($n in $need) {
                if (-not $prov.ContainsKey($n)) { $Fail++; Say "FAIL: no $n events in the csv" }
            }
            Say '  decode on the PC: pwsh -NoProfile -File tools\board\dflip-decode.ps1 -Csv <this csv>'
        }
    }
} finally {
    # 无论成败都把会话收掉，别把下一轮堵住
    [void](Invoke-Exe 'wpr' @('-cancel'))
    if ($dxgOn) { [void](Invoke-Exe 'logman' @('stop', $DxgSession, '-ets')) }
}

Say "dflip-trace done $(Get-Date -Format s), failures $Fail"
if ($Fail -ne 0) { Say 'RESULT: FAIL' } else { Say 'RESULT: PASS' }
exit ($Fail -ne 0 ? 1 : 0)
