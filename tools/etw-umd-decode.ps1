# etw-umd-decode.ps1：电脑上解码 D3D 用户态驱动的分配日志（provider Microsoft-Windows-D3DUmdLogging）。
# 为什么要在电脑上解：系统没装这个 provider 的 manifest，wevtutil/wpa 拿不到字段名，tracerpt 只给出
# 二进制负载；负载格式是公开的（40 字节，字段顺序见 docs/external/d3d-runtime/README.md），按它自己解。
# 做法：tracerpt -of XML 取负载（这个 provider 没有 manifest，电脑上的 tracerpt 写成与 System 同级的
# <BinaryEventData>；有 manifest 或别的版本写 <Binary>，也见过切成串 <Data> 的），
# 按（进程，属主 hD3DAllocation，句柄 hDxgAllocation）配对事件 1/3，
# 事件 2 是 rundown，算作采集开始时就存在的映射。异常（未配对、属主非 0 但 Semantic 非 0、Size 为 0 等）列出来。
# -SelfTest 只用脚本内的样例负载与一段内置的 tracerpt XML，不读 .etl、不连开发板。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：KMD-DIAG-ETW
<#
.SYNOPSIS
  解码 D3D 用户态驱动的分配日志，输出配对与异常报告。

.DESCRIPTION
  采集在开发板上用 tools\board\etw-capture.ps1（或 logman / wpr 直接开同一个 provider）。

  pwsh -NoProfile -File tools\etw-umd-decode.ps1 -Path umd.etl [-Report umd.txt] [-ProcessId 4660] [-Xml out.xml] [-KeepXml]
  pwsh -NoProfile -File tools\etw-umd-decode.ps1 -SelfTest

.PARAMETER Path
  .etl 或已经用 tracerpt 转好的 .xml。.etl 会先跑 tracerpt -of XML。

.PARAMETER Xml
  tracerpt 的输出路径。不给时放在临时目录，解完删除（-KeepXml 保留）。

.PARAMETER Report
  报告同时写进这个文件（UTF-8 无 BOM）。

.PARAMETER ProcessId
  只解码这个进程号的事件。采集里同时有 dwm 等常驻进程的事件，判据只看用本驱动的测试进程。

.PARAMETER MaxList
  每类清单最多打印几条，其余只报条数。

.PARAMETER SelfTest
  用内置样例负载跑一遍解码与配对，与脚本内的预期表逐行比对。退出码 0 表示一致。

.EXAMPLE
  pwsh -NoProfile -File tools\etw-umd-decode.ps1 -SelfTest
#>
#Requires -Version 7.0
[CmdletBinding()]
param(
    [string]$Path,
    [string]$Xml,
    [string]$Report,
    [int]$ProcessId = 0,
    [int]$MaxList = 50,
    [switch]$KeepXml,
    [switch]$SelfTest
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$ProviderName = 'Microsoft-Windows-D3DUmdLogging'
$ProviderGuid = 'a688ee40-d8d9-4736-b6f9-6b74935ba3b1'
$PayloadSize = 40

# ---- 负载 → 记录 ---------------------------------------------------------------------------------------------------------
function ConvertTo-Record {
    param([object]$Event)
    $rec = [pscustomobject]@{
        Id = [int]$Event.Id; Pid = [uint32]$Event.Pid; Bad = $false; Reason = ''; Len = 0
        Owner = [uint64]0; Handle = [uint64]0; Offset = [uint64]0; Size = [uint64]0
        Usage = [uint32]0; Semantic = [uint32]0; Packed = $false; Renamed = $false; Matched = $false
    }
    $hex = ('' + $Event.Hex) -replace '\s', ''
    if (-not $hex -or $hex.Length % 2 -ne 0 -or $hex -notmatch '^[0-9A-Fa-f]+$') {
        $rec.Bad = $true; $rec.Reason = 'payload is missing or not hex'; return $rec
    }
    $bytes = [Convert]::FromHexString($hex)
    $rec.Len = $bytes.Length
    # 长度不是 40 说明采集到的是别的事件或负载前面多了头：宁可报出来，也不要按错位解出假数据
    if ($bytes.Length -ne $PayloadSize) {
        $rec.Bad = $true; $rec.Reason = "payload is $($bytes.Length) bytes, expected $PayloadSize"; return $rec
    }
    # 板上是 ARM64、电脑是 x64，都是小端；负载按 4 个 u64 加 2 个 u32 紧排
    $rec.Owner = [BitConverter]::ToUInt64($bytes, 0)
    $rec.Handle = [BitConverter]::ToUInt64($bytes, 8)
    $rec.Offset = [BitConverter]::ToUInt64($bytes, 16)
    $rec.Size = [BitConverter]::ToUInt64($bytes, 24)
    $rec.Usage = [BitConverter]::ToUInt32($bytes, 32)
    $rec.Semantic = [BitConverter]::ToUInt32($bytes, 36)
    $rec.Packed = [bool]($rec.Usage -band 0x1)
    $rec.Renamed = [bool]($rec.Usage -band 0x2)
    $rec
}
function ConvertTo-Records {
    param([object[]]$Events)
    $out = [Collections.Generic.List[object]]::new()
    foreach ($e in $Events) { $out.Add((ConvertTo-Record -Event $e)) }
    $out
}
# 自测用的负载拼装：字段顺序与上面解析的一致，改一处就要改另一处
function New-PayloadHex {
    param([uint64]$Owner, [uint64]$Handle, [uint64]$Offset, [uint64]$Size, [uint32]$Usage, [uint32]$Semantic)
    $b = [byte[]]::new($PayloadSize)
    [BitConverter]::GetBytes($Owner).CopyTo($b, 0)
    [BitConverter]::GetBytes($Handle).CopyTo($b, 8)
    [BitConverter]::GetBytes($Offset).CopyTo($b, 16)
    [BitConverter]::GetBytes($Size).CopyTo($b, 24)
    [BitConverter]::GetBytes($Usage).CopyTo($b, 32)
    [BitConverter]::GetBytes($Semantic).CopyTo($b, 36)
    [Convert]::ToHexString($b)
}
function Get-SemanticName([uint32]$v) {
    switch ($v) {
        0 { 'D3D resource' }
        1 { 'DMA buffer' }
        2 { 'upload staging' }
        3 { 'readback staging' }
        4 { 'context save' }
        default { if ($v -le 0xFFFF) { 'driver defined' } else { 'unknown' } }
    }
}
function Format-RecordLine([object]$r) {
    'event {0} pid {1} owner 0x{2:x16} handle 0x{3:x16} offset {4} size {5} usage 0x{6:x} semantic {7}' -f `
        $r.Id, $r.Pid, $r.Owner, $r.Handle, $r.Offset, $r.Size, $r.Usage, $r.Semantic
}

# ---- 报告 ---------------------------------------------------------------------------------------------------------------
function Format-Report {
    param([object[]]$Records, [string]$Source, [int]$MaxList = 50, [int]$PidFilter = 0)
    $lines = [Collections.Generic.List[string]]::new()
    $nMap = 0; $nRundown = 0; $nUnmap = 0; $nUnknown = 0; $nBad = 0; $nPacked = 0; $nRenamed = 0
    foreach ($r in $Records) {
        switch ($r.Id) {
            1 { $nMap++ }
            2 { $nRundown++ }
            3 { $nUnmap++ }
            default { $nUnknown++ }
        }
        if ($r.Bad) { $nBad++; continue }
        # Packed/Renamed 只看建立映射的事件 1/2：解除映射按规则带同样的位，算进来会把数字翻倍
        if (($r.Id -eq 1 -or $r.Id -eq 2) -and $r.Packed) { $nPacked++ }
        if (($r.Id -eq 1 -or $r.Id -eq 2) -and $r.Renamed) { $nRenamed++ }
    }

    # 配对：同（属主，句柄）可能先后有多个映射（重命名、句柄复用），所以按后进先出配，不按一对一。
    # 句柄只在进程内有意义，采集里又有 dwm 等常驻进程，键里必须带进程号，否则跨进程会配成一对
    $open = [Collections.Generic.Dictionary[string, Collections.Generic.List[object]]]::new()
    $nPairs = 0
    foreach ($r in $Records) { $r.Matched = $false }
    foreach ($r in $Records) {
        if ($r.Bad) { continue }
        $key = '{0}/{1}/{2}' -f $r.Pid, $r.Owner, $r.Handle
        if ($r.Id -eq 3) {
            if ($open.ContainsKey($key) -and $open[$key].Count -gt 0) {
                $prev = $open[$key][$open[$key].Count - 1]
                $open[$key].RemoveAt($open[$key].Count - 1)
                $prev.Matched = $true; $r.Matched = $true; $nPairs++
            }
        } elseif ($r.Id -eq 1 -or $r.Id -eq 2) {
            if (-not $open.ContainsKey($key)) { $open[$key] = [Collections.Generic.List[object]]::new() }
            $open[$key].Add($r)
        }
    }
    $leftOpen = [Collections.Generic.List[object]]::new()
    $orphan = [Collections.Generic.List[object]]::new()
    foreach ($r in $Records) {
        if ($r.Bad) { continue }
        if (($r.Id -eq 1 -or $r.Id -eq 2) -and -not $r.Matched) { $leftOpen.Add($r) }
        elseif ($r.Id -eq 3 -and -not $r.Matched) { $orphan.Add($r) }
    }

    # 异常：驱动侧的约束违约，逐条给出是哪个分配、哪个字段、什么取值
    $anoms = [Collections.Generic.List[object]]::new()
    foreach ($r in $Records) {
        if ($r.Bad) { $anoms.Add([pscustomobject]@{ Record = $r; Reason = $r.Reason }); continue }
        if ($r.Handle -eq 0) { $anoms.Add([pscustomobject]@{ Record = $r; Reason = 'hDxgAllocation is zero' }) }
        if ($r.Size -eq 0) { $anoms.Add([pscustomobject]@{ Record = $r; Reason = 'size is zero' }) }
        if ($r.Owner -eq 0 -and $r.Semantic -eq 0) {
            $anoms.Add([pscustomobject]@{ Record = $r; Reason = 'internal allocation with semantic 0' })
        }
        if ($r.Owner -ne 0 -and $r.Semantic -ne 0) {
            $anoms.Add([pscustomobject]@{ Record = $r; Reason = ('owner is non-zero but semantic is {0}' -f $r.Semantic) })
        }
    }

    # 按属主汇总：属主 0 是驱动内部分配，其余是 D3D 资源
    $owners = @{}
    foreach ($r in $Records) {
        if ($r.Bad) { continue }
        if (-not $owners.ContainsKey($r.Owner)) { $owners[$r.Owner] = [pscustomobject]@{ Map = 0; Unmap = 0; Open = 0 } }
        $o = $owners[$r.Owner]
        if ($r.Id -eq 3) { $o.Unmap++ } else { $o.Map++ }
        if (($r.Id -eq 1 -or $r.Id -eq 2) -and -not $r.Matched) { $o.Open++ }
    }
    # 按进程分组：etl 里有 dwm 等常驻进程的事件，判据只看测试进程，先用这一节把条数分开
    $pids = @{}
    foreach ($r in $Records) {
        if (-not $pids.ContainsKey($r.Pid)) { $pids[$r.Pid] = [pscustomobject]@{ Map = 0; Unmap = 0; Open = 0 } }
        $p = $pids[$r.Pid]
        if ($r.Bad) { continue }
        if ($r.Id -eq 3) { $p.Unmap++ } else { $p.Map++ }
        if (($r.Id -eq 1 -or $r.Id -eq 2) -and -not $r.Matched) { $p.Open++ }
    }
    $sem = @{}
    foreach ($r in $Records) {
        if ($r.Bad -or $r.Id -eq 3) { continue }
        if (-not $sem.ContainsKey($r.Semantic)) { $sem[$r.Semantic] = 0 }
        $sem[$r.Semantic]++
    }

    $lines.Add('=== UMD allocation log ===')
    $lines.Add(('{0,-18}: {1}' -f 'source', $Source))
    $lines.Add(('{0,-18}: {1}' -f 'records', $Records.Count))
    if ($PidFilter -gt 0) { $lines.Add(('{0,-18}: {1}' -f 'pid filter', $PidFilter)) }
    $lines.Add(('{0,-18}: {1}' -f 'map (1)', $nMap))
    $lines.Add(('{0,-18}: {1}' -f 'rundown (2)', $nRundown))
    $lines.Add(('{0,-18}: {1}' -f 'unmap (3)', $nUnmap))
    $lines.Add(('{0,-18}: {1}' -f 'unknown events', $nUnknown))
    $lines.Add(('{0,-18}: {1}' -f 'bad payloads', $nBad))
    $lines.Add(('{0,-18}: {1}' -f 'packed', $nPacked))
    $lines.Add(('{0,-18}: {1}' -f 'renamed', $nRenamed))
    $lines.Add(('{0,-18}: {1}' -f 'matched pairs', $nPairs))
    $lines.Add(('{0,-18}: {1}' -f 'left open', $leftOpen.Count))
    $lines.Add(('{0,-18}: {1}' -f 'unmap without map', $orphan.Count))

    $sections = @(
        @{ Title = '--- left open'; List = $leftOpen; What = 'map or rundown without unmap' }
        @{ Title = '--- unmap without map'; List = $orphan; What = 'unmap of a mapping that started before the capture' }
    )
    foreach ($s in $sections) {
        $lines.Add($s.Title)
        if ($s.List.Count -eq 0) { $lines.Add('  (none)'); continue }
        for ($i = 0; $i -lt $s.List.Count -and $i -lt $MaxList; $i++) { $lines.Add('  ' + (Format-RecordLine $s.List[$i])) }
        if ($s.List.Count -gt $MaxList) { $lines.Add(('  ... {0} more' -f ($s.List.Count - $MaxList))) }
    }

    $lines.Add('--- processes')
    if ($pids.Count -eq 0) { $lines.Add('  (none)') }
    foreach ($p in ($pids.Keys | Sort-Object { [uint32]$_ })) {
        $lines.Add(('  pid {0} map {1} unmap {2} open {3}' -f $p, $pids[$p].Map, $pids[$p].Unmap, $pids[$p].Open))
    }

    $lines.Add('--- owners')
    if ($owners.Count -eq 0) { $lines.Add('  (none)') }
    foreach ($o in ($owners.Keys | Sort-Object { [uint64]$_ })) {
        $lines.Add(('  owner 0x{0:x16} map {1} unmap {2} open {3}' -f $o, $owners[$o].Map, $owners[$o].Unmap, $owners[$o].Open))
    }

    $lines.Add('--- semantics')
    if ($sem.Count -eq 0) { $lines.Add('  (none)') }
    foreach ($v in ($sem.Keys | Sort-Object { [uint64]$_ })) {
        $lines.Add(('  semantic {0} {1} : {2}' -f $v, (Get-SemanticName $v), $sem[$v]))
    }

    $lines.Add('--- anomalies')
    if ($anoms.Count -eq 0) { $lines.Add('  (none)') }
    for ($i = 0; $i -lt $anoms.Count -and $i -lt $MaxList; $i++) {
        $a = $anoms[$i]
        $head = if ($a.Record.Bad) { 'event {0}' -f $a.Record.Id } else { Format-RecordLine $a.Record }
        $lines.Add(('  {0}: {1}' -f $head, $a.Reason))
    }
    if ($anoms.Count -gt $MaxList) { $lines.Add(('  ... {0} more' -f ($anoms.Count - $MaxList))) }

    if ($anoms.Count -eq 0 -and $leftOpen.Count -eq 0 -and $orphan.Count -eq 0) { $lines.Add('RESULT: ok') }
    else {
        $lines.Add(('RESULT: {0} anomaly(ies), {1} left open, {2} unmap without map' -f $anoms.Count, $leftOpen.Count, $orphan.Count))
    }
    $lines
}

# ---- .etl → 事件 --------------------------------------------------------------------------------------------------------
function ConvertFrom-Etl {
    param([string]$EtlPath, [string]$XmlOut)
    if (-not (Get-Command tracerpt.exe -ErrorAction SilentlyContinue)) { throw 'tracerpt.exe not found: it ships with Windows (System32)' }
    $o = & tracerpt.exe $EtlPath -of XML -o $XmlOut -y 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ }
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $XmlOut)) {
        throw ('tracerpt failed (exit {0}): {1}' -f $LASTEXITCODE, ($o -join ' | '))
    }
}
# 流式读 XML：一次采集的 XML 有几十万事件，整份读成 [xml] 会占掉几百 MB
function Get-EtwEvents {
    param([string]$XmlPath)
    $out = [Collections.Generic.List[object]]::new()
    $settings = [System.Xml.XmlReaderSettings]::new()
    $settings.IgnoreWhitespace = $true
    $settings.DtdProcessing = [System.Xml.DtdProcessing]::Ignore
    $reader = [System.Xml.XmlReader]::Create($XmlPath, $settings)
    try {
        # 不能用 while (ReadToFollowing('Event'))：ReadOuterXml 读完停在下一个节点上，下一轮
        # ReadToFollowing 又从当前节点往后找，会漏掉隔一个事件。这里每轮先看当前节点，读完不推进
        while (-not $reader.EOF) {
            if ($reader.NodeType -eq [System.Xml.XmlNodeType]::Element -and $reader.LocalName -eq 'Event') {
                $frag = $reader.ReadOuterXml()
                # 采到的系统事件占绝大多数：先按文本筛 provider，命中了才建 DOM
                if ($frag -notmatch $ProviderGuid -and $frag -notmatch $ProviderName) { continue }
                $doc = [System.Xml.XmlDocument]::new()
                try { $doc.LoadXml($frag) } catch { continue }
                $idNode = $doc.SelectSingleNode("//*[local-name()='EventID']")
                # 负载在哪：这个 provider 没有 manifest，电脑上的 tracerpt 把它写成与 System 同级的
                # <BinaryEventData>（开发板采集的样本就是这样，418 条全是这个写法）。
                # 加了 manifest 或换 tracerpt 版本时写成 <Binary>；下面这两个都是兜底，先命中的为准
                $hex = ''
                foreach ($tag in @('BinaryEventData', 'Binary')) {
                    $binNode = $doc.SelectSingleNode("//*[local-name()='$tag']")
                    if ($binNode) { $hex = $binNode.InnerText.Trim() }
                    if ($hex) { break }
                }
                if (-not $hex) {
                    # 兜底：有的版本把负载切成一串 <Data>，按文档顺序拼回去
                    $parts = @($doc.SelectNodes("//*[local-name()='Data']") | ForEach-Object { $_.InnerText.Trim() })
                    $hex = ($parts -join '')
                }
                $id = if ($idNode) { [int]$idNode.InnerText.Trim() } else { 0 }
                # 进程号在 System 的 Execution 上：配对与判据都要按进程分开，所以读进记录
                # 变量不能叫 $pid：它是 PowerShell 的只读自动变量（当前进程号）
                $procNode = $doc.SelectSingleNode("//*[local-name()='Execution']/@ProcessID")
                $procId = [uint32]0
                if ($procNode) {
                    $t = "$($procNode.Value)".Trim()
                    if ($t -match '^0[xX]([0-9A-Fa-f]+)$') { $procId = [Convert]::ToUInt32($Matches[1], 16) }
                    elseif ($t -match '^\d+$') { $procId = [uint32]$t }
                }
                $out.Add([pscustomobject]@{ Id = $id; Pid = $procId; Hex = $hex })
                continue
            }
            if (-not $reader.Read()) { break }
        }
    } finally { $reader.Dispose() }
    $out
}

# ---- 自测：内置样例负载 ---------------------------------------------------------------------------------------------------
# 覆盖事件 1/2/3、Packed、Renamed、内部分配（属主 0）、rundown 报的映射被解除、重命名配对，
# 三种异常（Size 0、属主非 0 但 Semantic 非 0、内部分配 Semantic 0），两种坏负载（短、非十六进制），
# 跨进程的同（属主，句柄）。Semantic 取遍 SDK 的 0～5 和范围外的 0x10000。
$SelfTestPid = [uint32]0x1A2B       # 用本驱动的测试进程
$SelfTestOtherPid = [uint32]0x0555  # 常驻进程，例如 dwm
$SelfTestSamples = @(
    @{ Id = 3; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1001 0x2001 0 4096 0x0 0x0 }          # 采集开始前就存在的映射被解除
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1001 0x2001 0 4096 0x0 0x0 }          # 资源占一个分配
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1001 0x2003 0 8192 0x2 0x0 }          # 重命名出来的新映射（Renamed）
    @{ Id = 3; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1001 0x2001 0 4096 0x0 0x0 }          # 旧映射解除
    @{ Id = 2; Pid = $SelfTestPid; Hex = (New-PayloadHex 0 0x2002 0 1024 0x0 0x1).ToUpper() }   # rundown 报的 DMA 缓冲，大写十六进制
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1002 0x2004 256 4096 0x1 0x0 }        # 打包进更大分配（Packed）
    @{ Id = 3; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1002 0x2004 256 4096 0x1 0x0 }
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1003 0x2005 0 0 0x0 0x0 }             # Size 为 0：异常
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1003 0x2006 0 4096 0x0 0x2 }          # 属主非 0 但 Semantic 非 0：异常
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0 0x2007 0 512 0x0 0x0 }                # 内部分配但 Semantic 为 0：异常
    @{ Id = 1; Pid = $SelfTestPid; Hex = '0011223344556677' }                                    # 负载只有 8 字节：异常
    @{ Id = 3; Pid = $SelfTestPid; Hex = New-PayloadHex 0x1001 0x2003 0 8192 0x2 0x0 }          # 重命名对的另一半
    @{ Id = 3; Pid = $SelfTestPid; Hex = New-PayloadHex 0 0x2002 0 1024 0x0 0x1 }               # rundown 报的映射被解除
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0 0x2010 0 2048 0x0 0x3 }               # Semantic 3 只下载暂存
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0 0x2011 0 2048 0x0 0x4 }               # Semantic 4 上下文保存
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0 0x2012 0 2048 0x0 0x5 }               # Semantic 5 驱动自定
    @{ Id = 1; Pid = $SelfTestPid; Hex = New-PayloadHex 0 0x2013 0 2048 0x0 0x10000 }           # 越界的 Semantic
    @{ Id = 1; Pid = $SelfTestPid; Hex = 'not-a-hex-payload' }                                   # 负载不是十六进制：异常
    @{ Id = 1; Pid = $SelfTestOtherPid; Hex = New-PayloadHex 0x1001 0x2001 0 4096 0x0 0x0 }     # 别的进程里同（属主，句柄）：不能配上
)
$SelfTestExpected = @'
=== UMD allocation log ===
source            : selftest (built-in samples)
records           : 19
map (1)           : 13
rundown (2)       : 1
unmap (3)         : 5
unknown events    : 0
bad payloads      : 2
packed            : 1
renamed           : 1
matched pairs     : 4
left open         : 8
unmap without map : 1
--- left open
  event 1 pid 6699 owner 0x0000000000001003 handle 0x0000000000002005 offset 0 size 0 usage 0x0 semantic 0
  event 1 pid 6699 owner 0x0000000000001003 handle 0x0000000000002006 offset 0 size 4096 usage 0x0 semantic 2
  event 1 pid 6699 owner 0x0000000000000000 handle 0x0000000000002007 offset 0 size 512 usage 0x0 semantic 0
  event 1 pid 6699 owner 0x0000000000000000 handle 0x0000000000002010 offset 0 size 2048 usage 0x0 semantic 3
  event 1 pid 6699 owner 0x0000000000000000 handle 0x0000000000002011 offset 0 size 2048 usage 0x0 semantic 4
  event 1 pid 6699 owner 0x0000000000000000 handle 0x0000000000002012 offset 0 size 2048 usage 0x0 semantic 5
  event 1 pid 6699 owner 0x0000000000000000 handle 0x0000000000002013 offset 0 size 2048 usage 0x0 semantic 65536
  event 1 pid 1365 owner 0x0000000000001001 handle 0x0000000000002001 offset 0 size 4096 usage 0x0 semantic 0
--- unmap without map
  event 3 pid 6699 owner 0x0000000000001001 handle 0x0000000000002001 offset 0 size 4096 usage 0x0 semantic 0
--- processes
  pid 1365 map 1 unmap 0 open 1
  pid 6699 map 11 unmap 5 open 7
--- owners
  owner 0x0000000000000000 map 6 unmap 1 open 5
  owner 0x0000000000001001 map 3 unmap 3 open 1
  owner 0x0000000000001002 map 1 unmap 1 open 0
  owner 0x0000000000001003 map 2 unmap 0 open 2
--- semantics
  semantic 0 D3D resource : 6
  semantic 1 DMA buffer : 1
  semantic 2 upload staging : 1
  semantic 3 readback staging : 1
  semantic 4 context save : 1
  semantic 5 driver defined : 1
  semantic 65536 unknown : 1
--- anomalies
  event 1 pid 6699 owner 0x0000000000001003 handle 0x0000000000002005 offset 0 size 0 usage 0x0 semantic 0: size is zero
  event 1 pid 6699 owner 0x0000000000001003 handle 0x0000000000002006 offset 0 size 4096 usage 0x0 semantic 2: owner is non-zero but semantic is 2
  event 1 pid 6699 owner 0x0000000000000000 handle 0x0000000000002007 offset 0 size 512 usage 0x0 semantic 0: internal allocation with semantic 0
  event 1: payload is 8 bytes, expected 40
  event 1: payload is missing or not hex
RESULT: 5 anomaly(ies), 8 left open, 1 unmap without map
'@

# 自测的第二部分：内置一段 tracerpt -of XML 的输出，跑真正的 Get-EtwEvents。
# 这三条取自开发板采集的 UMD tracerpt XML：
# 本 provider 的负载写成与 System 同级的 <BinaryEventData>，事件 1 与事件 3 是同一对映射。
# 另放一条别的 provider 的，核对按 GUID 过滤。<Binary>、<Data> 两种写法只是兜底，这里不再造。
$SelfTestXml = @'
<?xml version="1.0" encoding="utf-8"?>
<Events>
<Event xmlns="http://schemas.microsoft.com/win/2004/08/events/event">
	<System>
		<Provider Guid="{9e814aad-3204-11d2-9a82-006008a86939}" />
		<EventID>0</EventID>
		<Version>2</Version>
		<Level>0</Level>
		<Task>0</Task>
		<Opcode>0</Opcode>
		<Keywords>0x0</Keywords>
		<TimeCreated SystemTime="2026-10-22T23:10:04.096269600+08:59" />
		<Correlation ActivityID="{00000000-0000-0000-0000-000000000000}" />
		<Execution ProcessID="7044" ThreadID="8224" ProcessorID="0" KernelTime="0" UserTime="30" />
		<Channel />
		<Computer />
	</System>
	<EventData>
		<Data Name="BufferSize">    8192</Data>
		<Data Name="SessionNameString">rks12umd</Data>
	</EventData>
</Event>
<Event xmlns="http://schemas.microsoft.com/win/2004/08/events/event">
	<System>
		<Provider Guid="{a688ee40-d8d9-4736-b6f9-6b74935ba3b1}" />
		<EventID>1</EventID>
		<Version>0</Version>
		<Level>0</Level>
		<Task>1</Task>
		<Opcode>1</Opcode>
		<Keywords>0x8000000000000001</Keywords>
		<TimeCreated SystemTime="2026-10-22T23:10:05.368214800+08:59" />
		<Correlation ActivityID="{00000000-0000-0000-0000-000000000000}" />
		<Execution ProcessID="7780" ThreadID="4240" ProcessorID="4" KernelTime="30" UserTime="105" />
		<Channel />
		<Computer />
	</System>
	<BinaryEventData>00000000000000000007004000000000000000000000000000100000000000000000000007000000</BinaryEventData>
</Event>
<Event xmlns="http://schemas.microsoft.com/win/2004/08/events/event">
	<System>
		<Provider Guid="{a688ee40-d8d9-4736-b6f9-6b74935ba3b1}" />
		<EventID>3</EventID>
		<Version>0</Version>
		<Level>0</Level>
		<Task>1</Task>
		<Opcode>2</Opcode>
		<Keywords>0x8000000000000001</Keywords>
		<TimeCreated SystemTime="2026-10-22T23:10:07.199805300+08:59" />
		<Correlation ActivityID="{00000000-0000-0000-0000-000000000000}" />
		<Execution ProcessID="7780" ThreadID="4240" ProcessorID="4" KernelTime="225" UserTime="165" />
		<Channel />
		<Computer />
	</System>
	<BinaryEventData>00000000000000000007004000000000000000000000000000100000000000000000000007000000</BinaryEventData>
</Event>
</Events>
'@
# 解出来的字段：属主 0（驱动内部分配）、句柄 0x40000700、偏移 0、大小 4096、Usage 0、Semantic 7
$SelfTestXmlExpect = @(
    @{ Id = 1; Pid = 7780; Owner = 0; Handle = 0x40000700; Offset = 0; Size = 4096; Usage = 0x0; Semantic = 0x7 }
    @{ Id = 3; Pid = 7780; Owner = 0; Handle = 0x40000700; Offset = 0; Size = 4096; Usage = 0x0; Semantic = 0x7 }
)
$SelfTestPidRecords = 18

# ---- 主流程 -------------------------------------------------------------------------------------------------------------
if ($SelfTest) {
    $events = [Collections.Generic.List[object]]::new()
    foreach ($s in $SelfTestSamples) { $events.Add([pscustomobject]@{ Id = $s.Id; Pid = $s.Pid; Hex = $s.Hex }) }
    $recs = ConvertTo-Records -Events $events
    # 自测固定打印上限：外部传 -MaxList 时也不会把预期表截短
    $lines = @(Format-Report -Records $recs -Source 'selftest (built-in samples)' -MaxList 50)
    $lines | ForEach-Object { $_ }
    $want = $SelfTestExpected -split "`n"
    $diff = 0
    $n = [Math]::Max($want.Count, $lines.Count)
    for ($i = 0; $i -lt $n; $i++) {
        $e = if ($i -lt $want.Count) { $want[$i] } else { '(missing in expected)' }
        $a = if ($i -lt $lines.Count) { $lines[$i] } else { '(missing in report)' }
        if ($e -cne $a) { $diff++; "selftest: line $($i + 1) differs"; "  expected: $e"; "  actual  : $a" }
    }
    # -ProcessId 的判据：只看测试进程，别的进程的条数不算
    $testOnly = @($recs | Where-Object { $_.Pid -eq $SelfTestPid })
    "selftest: pid $SelfTestPid records $($testOnly.Count), expected $SelfTestPidRecords"
    if ($testOnly.Count -ne $SelfTestPidRecords) { $diff++ }

    # 内置的 tracerpt XML：条数、进程号、字段
    $tmpXml = Join-Path ([IO.Path]::GetTempPath()) 's12-15-selftest-tracerpt.xml'
    Set-Content -LiteralPath $tmpXml -Value $SelfTestXml -Encoding utf8NoBOM
    try { $xmlEvents = @(Get-EtwEvents -XmlPath $tmpXml) } finally { Remove-Item -LiteralPath $tmpXml -ErrorAction SilentlyContinue }
    "selftest: xml events $($xmlEvents.Count), expected $($SelfTestXmlExpect.Count)"
    if ($xmlEvents.Count -ne $SelfTestXmlExpect.Count) { $diff++ }
    else {
        for ($i = 0; $i -lt $xmlEvents.Count; $i++) {
            $r = ConvertTo-Record -Event $xmlEvents[$i]; $e = $SelfTestXmlExpect[$i]
            foreach ($k in @('Id', 'Pid', 'Owner', 'Handle', 'Offset', 'Size', 'Usage', 'Semantic')) {
                if ([uint64]$r.$k -ne [uint64]$e[$k]) { "selftest: xml event $i $k is $($r.$k), expected $($e[$k])"; $diff++ }
            }
        }
    }

    "selftest: samples $($SelfTestSamples.Count), records $($recs.Count), differing lines $diff"
    if ($diff -gt 0) { 'selftest: FAIL'; exit 1 }
    "selftest: PASS ($($want.Count) report lines match, $($SelfTestXmlExpect.Count) xml events match)"
    exit 0
}

# 用法错误写到 stderr、退出码 2：Write-Error 在 Stop 下会抛终止错误，退出码就变成 1 了
if (-not $Path) { [Console]::Error.WriteLine('give -Path <etl|xml> (or -SelfTest)'); exit 2 }
if (-not (Test-Path -LiteralPath $Path)) { [Console]::Error.WriteLine("not found: $Path"); exit 2 }

$xmlPath = $Xml
$tempXml = $false
if ($Path -match '\.xml$') { $xmlPath = $Path }
else {
    if (-not $xmlPath) {
        $xmlPath = Join-Path ([IO.Path]::GetTempPath()) ((Split-Path (Resolve-Path -LiteralPath $Path).Path -Leaf) + '.tracerpt.xml')
        $tempXml = $true
    }
    try { ConvertFrom-Etl -EtlPath $Path -XmlOut $xmlPath }
    catch { [Console]::Error.WriteLine("tracerpt: $_"); exit 2 }
}

$events = @(Get-EtwEvents -XmlPath $xmlPath)
if ($events.Count -eq 0) {
    "note: no events from $ProviderName ($ProviderGuid)"
    'note: check that the session was running while the D3D program ran, and that the payload is in <BinaryEventData> or <Binary>'
}
if ($ProcessId -gt 0) {
    # 判据只看用本驱动的测试进程：dwm 等常驻进程的事件在这里去掉，配对也随之分开
    $all = $events.Count
    $events = @($events | Where-Object { $_.Pid -eq $ProcessId })
    "process filter: pid $ProcessId, $($events.Count) of $all events"
}
$recs = @(ConvertTo-Records -Events $events)
$lines = @(Format-Report -Records $recs -Source $Path -MaxList $MaxList -PidFilter $ProcessId)
$lines | ForEach-Object { $_ }
if ($Report) {
    Set-Content -LiteralPath $Report -Value $lines -Encoding utf8NoBOM
    "report written: $Report"
}
if ($tempXml) {
    if ($KeepXml) { "xml kept: $xmlPath" } else { Remove-Item -LiteralPath $xmlPath -ErrorAction SilentlyContinue }
}
exit 0
