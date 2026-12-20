# dflip-decode.ps1：在电脑上解读板上 tracerpt 转出的 CSV。
# 板上 tracerpt 只解出提供者名和事件号，解不出任务名与字段名；本脚本按电脑上的事件清单
# （Get-WinEvent -ListProvider，与板上同为 26100）把"提供者 + 事件号 + 版本"换成任务名、操作码与字段名，
# 然后输出三段：
#   1. 按事件计数（提供者 | 事件号 | 任务名[/操作码] | 条数）；
#   2. 直接翻转相关事件的小计：同一任务按关键字段的取值分开计数（例如 fDirectFlip=1 / 0、
#      DxgKrnl 分析器事件的 Function、Dwm-Compositor 固定资源的返回值）；
#   3. 按时间列出直接翻转相关的事件（毫秒、PID、TID、任务名、字段 = 值），从第一条转变 / 固定事件开始。
# 只读 CSV、只查本机清单，不改系统设置，不需要管理员。
# 用法（pwsh 7）：
#   pwsh -NoProfile -File tools\board\dflip-decode.ps1 -Csv <a.csv>[,<b.csv>] [-Out <txt>] [-MaxTimeline 200]
# 证据里的 CSV 是 gzip 压缩的，先解到 tmp\ 下再传进来。
# 文档：TST-HLP-SCRPT
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string[]]$Csv,
    # 输出文本；不给则只打到屏幕
    [string]$Out = '',
    # 计数表最多列几行
    [int]$MaxCount = 40,
    # 时间线最多列几行（直接翻转相关事件每帧几条，全列会很长）
    [int]$MaxTimeline = 200,
    # 直接翻转相关事件：按"任务名 + 字段值"匹配（不按字段名匹配，免得 bDirectFlip 这类字段名把每帧的普通事件都挑进来）
    [string]$Pick = 'DIRECTFLIP|INDEPENDENTFLIP|SWAPCHAINCANDIDATE|LEGACYSWAPCHAIN|Dx_Flip|Pinning|ResourcePinned|UnPin|IndependentFlip|DirectFlip|FlipManagerIFlip|CheckMultiPlaneOverlay|MMIOFlipMultiPlaneOverlay3',
    # 时间线从第一条匹配这个正则的事件开始（之前的只计数不列出）；找不到时从第一条相关事件开始
    [string]$From = 'DIRECTFLIP_TRANSITION|PinDirectFlip|Pinning_'
)
$ErrorActionPreference = 'Stop'

$lines = [System.Collections.Generic.List[string]]::new()
function Say([string]$s) { $s; [void]$lines.Add($s) }

foreach ($c in $Csv) {
    if (-not (Test-Path -LiteralPath $c)) { [Console]::Error.WriteLine("csv not found: $c"); exit 2 }
}

# tracerpt 的 CSV：字符串值带双引号，引号里可以有逗号；字段前后有填充空格。
# DxgKrnl 一轮有二十多万行，逐字符的 PowerShell 循环太慢，拆行用一小段 C#。
if (-not ('DFlipCsv' -as [type])) {
    Add-Type -TypeDefinition @'
using System.Collections.Generic;
using System.Text;
public static class DFlipCsv {
    public static string[] Split(string l) {
        var outv = new List<string>();
        var sb = new StringBuilder();
        bool inq = false;
        foreach (char ch in l) {
            if (ch == '"') { inq = !inq; continue; }
            if (ch == ',' && !inq) { outv.Add(sb.ToString().Trim()); sb.Clear(); continue; }
            sb.Append(ch);
        }
        outv.Add(sb.ToString().Trim());
        return outv.ToArray();
    }
}
'@
}

# 清单缓存：提供者名 -> @{ "id/ver" = @{ Task; Opcode; Fields[] } }。
# 清单查不到的（例如只有 GUID 的 TraceLogging 提供者）记空表，事件按号显示。
$manifest = @{}
function Get-Manifest([string]$prov) {
    if ($manifest.ContainsKey($prov)) { return $manifest[$prov] }
    $map = @{}
    if ($prov -notmatch '^\{') {
        try {
            $p = Get-WinEvent -ListProvider $prov -ErrorAction Stop
            foreach ($e in $p.Events) {
                $fields = @()
                if ($e.Template) {
                    try {
                        $x = [xml]$e.Template
                        $fields = @($x.template.data | ForEach-Object { $_.name })
                    } catch { $fields = @() }
                }
                $task = if ($e.Task -and $e.Task.Name) { $e.Task.Name } else { '' }
                $op = if ($e.Opcode -and $e.Opcode.Name) { $e.Opcode.Name -replace '^win:', '' } else { '' }
                $v = @{ Task = $task; Opcode = $op; Fields = $fields }
                $map["$($e.Id)/$($e.Version)"] = $v
                if (-not $map.ContainsKey("$($e.Id)/*")) { $map["$($e.Id)/*"] = $v }
            }
        } catch {
            Say "note: no manifest on this PC for '$prov' ($($_.Exception.Message.Trim()))"
        }
    }
    $manifest[$prov] = $map
    return $map
}

function Get-EventInfo([string]$prov, [string]$id, [string]$ver) {
    $m = Get-Manifest $prov
    if ($m.ContainsKey("$id/$ver")) { return $m["$id/$ver"] }
    if ($m.ContainsKey("$id/*")) { return $m["$id/*"] }
    return $null
}

# 提供者名缩短，方便时间线阅读
function Short([string]$prov) {
    switch -regex ($prov) {
        'Dwm-Core$' { return 'DwmCore' }
        'Dwm-Redir$' { return 'DwmRedir' }
        'Dwm-Compositor$' { return 'DwmComp' }
        'DxgKrnl$' { return 'DxgKrnl' }
        default { return $prov }
    }
}

# 小计按这些字段的取值分开（转变方向、分析器函数名、返回值）
$SplitFields = '^(fDirectFlip|Function|hr|HRESULT|Status|IsDirectFlipCompatible)$'

$counts = @{}
$sub = @{}
$timeline = [System.Collections.Generic.List[string]]::new()
$matched = 0
$t0 = $null
$started = $false
$pending = [System.Collections.Generic.List[object]]::new()   # 找不到 -From 时回退用
$rows = 0

foreach ($c in $Csv) {
    Say "input $c"
    $first = $true
    foreach ($l in [System.IO.File]::ReadLines($c)) {
        if ($first) { $first = $false; continue }   # 表头
        if ([string]::IsNullOrWhiteSpace($l)) { continue }
        $f = [DFlipCsv]::Split($l)
        if ($f.Length -lt 19) { continue }
        $prov = $f[0]
        if ($prov -eq 'EventTrace' -or $prov -eq 'PerfInfo') { continue }
        $rows++
        $id = $f[2]; $ver = $f[3]
        $info = Get-EventInfo $prov $id $ver
        $task = if ($info -and $info.Task) { $info.Task } else { "id$id" }
        $op = if ($info) { $info.Opcode } else { '' }
        $name = if ($op -and $op -notin @('Info', '')) { "$task/$op" } else { $task }
        $key = "$(Short $prov)|$id|$name"
        if ($counts.ContainsKey($key)) { $counts[$key]++ } else { $counts[$key] = 1 }

        $vals = [System.Collections.Generic.List[string]]::new()
        for ($i = 19; $i -lt $f.Length; $i++) { [void]$vals.Add($f[$i]) }
        while ($vals.Count -gt 0 -and $vals[$vals.Count - 1] -eq '') { $vals.RemoveAt($vals.Count - 1) }
        if ("$name $($vals -join ' ')" -notmatch $Pick) { continue }
        $matched++

        $pairs = @()
        $split = ''
        for ($i = 0; $i -lt $vals.Count; $i++) {
            $fn = if ($info -and $i -lt $info.Fields.Count) { $info.Fields[$i] } else { "_$i" }
            $pairs += "$fn=$($vals[$i])"
            if ($split -eq '' -and $fn -match $SplitFields) { $split = " $fn=$($vals[$i])" }
        }
        $sk = "$(Short $prov)|$id|$name$split"
        if ($sub.ContainsKey($sk)) { $sub[$sk]++ } else { $sub[$sk] = 1 }

        $t = [int64]0
        [void][int64]::TryParse($f[16], [ref]$t)
        $text = "$name " + ($pairs -join ' ')
        if (-not $started) {
            if ($text -notmatch $From) {
                if ($pending.Count -lt $MaxTimeline) { [void]$pending.Add(@($t, $f[9], $f[10], (Short $prov), $text)) }
                continue
            }
            $started = $true
            $t0 = $t
        }
        if ($timeline.Count -lt $MaxTimeline) {
            [void]$timeline.Add(('{0,10:n3} ms  pid {1,-10} tid {2,-10} {3,-8} {4}' -f (($t - $t0) / 10000.0), $f[9], $f[10], (Short $prov), $text))
        }
    }
}
if (-not $started -and $pending.Count -gt 0) {
    $t0 = $pending[0][0]
    foreach ($p in $pending) {
        [void]$timeline.Add(('{0,10:n3} ms  pid {1,-10} tid {2,-10} {3,-8} {4}' -f (($p[0] - $t0) / 10000.0), $p[1], $p[2], $p[3], $p[4]))
    }
}

Say "events $rows (EventTrace / PerfInfo header rows skipped), direct flip related $matched"
Say ''
Say "== event counts (top $MaxCount; provider | id | task[/opcode]) =="
foreach ($e in ($counts.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First $MaxCount)) {
    Say ('{0,8}  {1}' -f $e.Value, $e.Key)
}
Say ''
Say '== direct flip related events (provider | id | task[/opcode] [key field=value]) =='
foreach ($e in ($sub.GetEnumerator() | Sort-Object Value -Descending)) {
    Say ('{0,8}  {1}' -f $e.Value, $e.Key)
}
Say ''
$fromNote = if ($started) { "from the first event matching '$From'" } else { "no event matches '$From'; from the first related event" }
Say "== direct flip timeline (first $($timeline.Count) lines, $fromNote; ms from that event) =="
foreach ($t in $timeline) { Say $t }

if ($Out -ne '') {
    [System.IO.File]::WriteAllLines($Out, $lines)
}
exit 0
