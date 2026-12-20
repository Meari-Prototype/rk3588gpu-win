# tools/board/pix-capture.ps1：在开发板上用 PIX 的命令行工具抓一帧 d3d12probe -present，
# 回放抓帧文件，把回放存出的渲染目标与抓帧时记下的截图在中心 32×32 区域逐像素比对。
# 找 PIX、拼命令行、解码 PNG 与比对都是只吃参数的函数，电脑上由 tools\test\test-pix-capture.ps1 核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D12-LAYR-PIX
<#
.SYNOPSIS
  抓一帧 d3d12probe -present，回放后把渲染目标与抓帧截图比对。

.DESCRIPTION
  前置：
  - PIX 装在 C:\Program Files\Microsoft PIX 下，脚本取版本号最大的、其中有 pixtool.exe 的目录。
    没有 PIX 时打一行 RESULT pix skip reason=PIX not installed，退出码 0。
  - d3d12probe.exe 在脚本所在目录，或用 -ProbeDir 指出它的目录。
  - 探针要 11_0 的设备与交换链，脚本给本进程设 RK_D3D12=1、RK_D3D12_LEVEL=11_0，
    pixtool 与它启动的探针都继承这两个变量。
  会话：
  - 抓帧的对象开 256×256 窗口并逐帧呈现，只在控制台会话（会话 1）里有画面。从 ssh 的会话 0
    启动时，脚本经一次性计划任务把自己转到控制台用户的会话，输出照原样转回本进程。
  结果：
  - 抓帧、回放、比对各一行 RESULT pix <capture|replay|compare> <pass|fail|skip> <读数>，
    fail 与 skip 另写 reason；回放失败时 reason 是 pixtool 输出里的错误行原文。
  - 末行 RESULT pix-capture pass=<n> fail=<n> skip=<n>；有 fail 时退出码 1。
  子命令写法（pixtool --help 的原文，PIX 2611.19）：
  - 一条 pixtool 命令行可以写多个子命令。抓帧照 --help 的示例
    "pixtool launch d3d12hellotriangle.exe take-capture --open save-capture foo.wpix" 写成一条：
    take-capture 抓"当前启动的程序"，save-capture 存"当前打开的抓帧"，两者与 launch 必须在同一个 pixtool 进程里。
  - launch <exe> 之后的词由 pixtool 解析，探针参数不能直接跟在探针路径后面：-present 会被当作 launch 的选项，
    pixtool 报 Unknown option 'present'。探针参数整串作为 launch 的一个选项传入。选项名取自同一台机器上
    pixtool --help launch 的原文（--help 规定的单个命令的帮助写法；launch --help 不被接受）：原文里名字含
    command-line 或 arg 的 --<名>= 选项；原文里没有这样的选项时用 --command-line=（推断，未核实）。
    帮助原文存进 -WorkDir 的 help-launch-out.txt，抓帧失败时据此改正。
  - 回放与截图各一条：open-capture <抓帧> save-resource <png> [选资源的选项]（PIX 命令行文档的示例）、
    open-capture <抓帧> save-screenshot <png>（--help 的命令表）。
  回放选哪个事件（pixtool --help save-resource 的原文，PIX 2611.19）：
  - "Saves a resource from a given draw call"；缺省取"the last event in the capture that has that resource
    bound"的 RTV 0；--global-id=<Global ID> 指定事件，--marker=<name> 指定 PIX 标记、取其下最后一个绑定了该资源
    的子事件。缺省找不到时 pixtool 报 PIXTOOL12 "Requested resource with specified Global ID does not exist"
    （开发板上 -present 的抓帧从第 7 个事件倒查到第 1 个都没有）。
  - 脚本先用 open-capture <抓帧> save-event-list <csv> 取事件表，再按次序选：给了 -ReplayMarker 时用 --marker=；
    事件表里有绘制调用时取最后一个的 --global-id=；没有绘制调用、只有 ClearRenderTargetView 时取最后一个
    ClearRenderTargetView 的 --global-id=（帮助只写了绘制调用，清除事件是否算"绑定"未核实）；都没有时不带选项。
    两个选项名在运行时读 pixtool --help save-resource 取得；帮助里没有时不带该选项，并写一行原因。
  - 帮助的退出码在开发板上恒为 -1（标准错误为空），不能据此判断帮助是否取到；只看输出里有没有选项。
  - 回放在 pixtool 的进程里重建 D3D12 设备，同样要继承 RK_D3D12=1 与 RK_D3D12_LEVEL=11_0：没有这两个变量时，
    pixtool 报 E_PIX_DEVICE_CREATION_FAILED（PIXTOOL7），回放失败的 reason 末尾写出这两个变量的取值。
  程序输出的字符串用英文：经 ssh 传回的中文会变成乱码。

.PARAMETER PixRoot
  PIX 的安装根目录，缺省 C:\Program Files\Microsoft PIX。

.PARAMETER ProbeDir
  探针所在目录，缺省是脚本所在目录。

.PARAMETER ProbeArgs
  传给探针的参数，缺省 -present；整串经 launch 的一个选项传入（见"子命令写法"）。探针的 -seconds 只给 -dflip 用，
  -present 带上它按参数错误退出。

.PARAMETER ProcessName
  被抓帧的进程名（不带 .exe），缺省 d3d12probe。

.PARAMETER WorkDir
  抓帧文件、两张 PNG 与 pixtool 输出的目录，缺省 C:\rock5t\tmp\pix。

.PARAMETER ProbeWaitSec
  等探针进程出现的秒数，缺省 60。pixtool 在探针出现之前退出时不再等。

.PARAMETER PixtoolTimeoutSec
  单条 pixtool 命令行的超时秒数，缺省 300。

.PARAMETER ReplayMarker
  回放时存哪个 PIX 标记之下的渲染目标（save-resource 的 --marker=），缺省不给，按事件表选事件。
  只在抓帧对象写了 PIX 标记时使用；d3d12probe 不写标记。

.PARAMETER NoSession1
  不把自身转到控制台会话，就在当前会话里抓帧。

.PARAMETER Inner
  供计划任务调用的内部模式：在 -OutFile 写输出与结束标记，不转发到会话 1。

.PARAMETER OutFile
  内部模式的输出文件。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\tmp\pix-capture.ps1

.EXAMPLE
  pwsh -NoProfile -File tools\board\pix-capture.ps1 -ProbeDir C:\rock5t\tmp\x8 -NoSession1
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$PixRoot = 'C:\Program Files\Microsoft PIX',
    [string]$ProbeDir = $PSScriptRoot,
    [string]$ProbeArgs = '-present',
    [string]$ProcessName = 'd3d12probe',
    [string]$WorkDir = 'C:\rock5t\tmp\pix',
    [int]$ProbeWaitSec = 60,
    [int]$PixtoolTimeoutSec = 300,
    [string]$ReplayMarker = '',
    [switch]$NoSession1,
    [switch]$Inner,
    [string]$OutFile = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# ---- 纯函数：找版本目录、拼命令行、取错误行、解码 PNG、比对中心区域 ----

# 目录名按版本号降序排列。解析不了的名字（例如 Documentation）跳过。
function Sort-PixDirNames {
    param([string[]]$Names)
    $pairs = [Collections.Generic.List[object]]::new()
    foreach ($raw in @($Names)) {
        $n = "$raw".Trim()
        $v = [version]'0.0'
        if (-not [version]::TryParse($n, [ref]$v)) { continue }
        $pairs.Add([pscustomobject]@{ Name = $n; Version = $v })
    }
    return @($pairs | Sort-Object -Property Version -Descending | ForEach-Object { $_.Name })
}

# 版本号最大的目录名；没有可解析的名字时返回空串。
function Select-PixDirName {
    param([string[]]$Names)
    $names = @(Sort-PixDirNames -Names $Names)
    if (-not $names.Count) { return '' }
    return $names[0]
}

# PIX 的 pixtool.exe 的完整路径：按版本号从大到小找第一个其中有 pixtool.exe 的目录。
# 目录里没有 pixtool.exe 的版本（例如只装了文档）不选，返回空串表示没装。
function Resolve-PixToolPath {
    param([string]$Root, [string[]]$Names)
    if (-not (Test-Path -LiteralPath $Root -PathType Container)) { return '' }
    foreach ($n in @(Sort-PixDirNames -Names $Names)) {
        $candidate = Join-Path (Join-Path $Root $n) 'pixtool.exe'
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
    }
    return ''
}

# launch 传被启动程序参数的选项名（不带 -- 与 =）。输入是 pixtool --help launch 的输出行，从中收集全部
# 形如 --<名>= 的选项，按两轮取：
#   1. 名字恰为 command-line 或 commandline（不分大小写）；
#   2. 名字里有整词 arg、args 或 arguments（以 - 分词，例如 program-args 算，target、argb 不算）。
# 只按子串匹配会把 --target=、--working-directory= 一类误当成参数项。两轮都没有时 Found 为假，
# Name 是推断的 command-line。
function Get-PixLaunchArgOption {
    param([string[]]$HelpLines)
    $names = [Collections.Generic.List[string]]::new()
    foreach ($l in @($HelpLines)) {
        foreach ($m in [regex]::Matches("$l", '--([A-Za-z][A-Za-z0-9-]*)=')) { $names.Add($m.Groups[1].Value) }
    }
    foreach ($n in $names) {
        if ($n -match '(?i)^command-?line$') { return [pscustomobject]@{ Name = $n; Found = $true } }
    }
    foreach ($n in $names) {
        if ($n -match '(?i)(^|-)(args?|arguments)(-|$)') { return [pscustomobject]@{ Name = $n; Found = $true } }
    }
    return [pscustomobject]@{ Name = 'command-line'; Found = $false }
}

# 参数项及其来源的一句说明（英文，进运行输出与抓帧失败的 reason）。抓帧失败时读者据此区分
# "帮助里写着的选项被拒"与"推断的选项名不对"。
function Get-PixArgOptionNote {
    param($ArgOption)
    if ($ArgOption.Found) { return "launch option --$($ArgOption.Name)= taken from pixtool --help launch" }
    return "launch option --$($ArgOption.Name)= inferred (not in pixtool --help launch)"
}

# pixtool 的四条命令行，各起一个 pixtool 进程。写法见文件头的"子命令写法"一条。
# Capture：启动探针、抓一帧、存抓帧文件；探针参数整串放进 launch 的 --<ArgOption>= 一个词，不拆开。
# EventList：打开抓帧文件，把事件表存成 CSV，供选回放的事件。
# Replay、Screenshot：打开抓帧文件，回放后存渲染目标（ReplayOptions 是选资源的选项，接在 png 之后）；
# 存抓帧时记下的截图。
function Get-PixCommands {
    param(
        [string]$ProbePath,
        [string]$ProbeArgs,
        [string]$CapPath,
        [string]$RtPath,
        [string]$ShotPath,
        [string]$EventListPath = '',
        [string[]]$ReplayOptions = @(),
        [string]$ArgOption = 'command-line'
    )
    $capture = @('launch', $ProbePath)
    $probeLine = (("$ProbeArgs" -replace '\s+', ' ').Trim())
    if ($probeLine) { $capture += "--$ArgOption=$probeLine" }
    $capture += @('take-capture', '--open', 'save-capture', $CapPath)
    $replay = @('open-capture', $CapPath, 'save-resource', $RtPath)
    foreach ($o in @($ReplayOptions)) { if ("$o") { $replay += "$o" } }
    [pscustomobject]@{
        Capture = $capture
        EventList = @('open-capture', $CapPath, 'save-event-list', $EventListPath)
        Replay = $replay
        Screenshot = @('open-capture', $CapPath, 'save-screenshot', $ShotPath)
    }
}

# save-resource 选事件的两个选项名（不带 -- 与 =）。输入是 pixtool --help save-resource 的输出行；
# 开发板上的原文写作 "--global-id=<Global ID>" 与 "--marker=<name>"。帮助里没有的项为空串。
# 只看输出内容，不看退出码：帮助的退出码在开发板上恒为 -1。
function Get-PixSaveResourceOptions {
    param([string[]]$HelpLines)
    $res = [pscustomobject]@{ GlobalId = ''; Marker = '' }
    foreach ($l in @($HelpLines)) {
        foreach ($m in [regex]::Matches("$l", '--([A-Za-z][A-Za-z0-9-]*)=')) {
            $n = $m.Groups[1].Value
            if (-not $res.GlobalId -and $n -match '(?i)^global-?id$') { $res.GlobalId = $n }
            if (-not $res.Marker -and $n -match '(?i)^marker$') { $res.Marker = $n }
        }
    }
    return $res
}

# 把一行 CSV 按逗号切成字段：双引号内的逗号不切，字段外层的双引号去掉，"" 还原为 "。
function Split-PixCsvLine {
    param([string]$Line)
    $fields = [Collections.Generic.List[string]]::new()
    $cur = [Text.StringBuilder]::new()
    $inQuote = $false
    $s = "$Line"
    for ($i = 0; $i -lt $s.Length; $i++) {
        $c = $s[$i]
        if ($inQuote) {
            if ($c -eq '"') {
                if ($i + 1 -lt $s.Length -and $s[$i + 1] -eq '"') { [void]$cur.Append('"'); $i++ } else { $inQuote = $false }
            } else { [void]$cur.Append($c) }
        } elseif ($c -eq '"') {
            $inQuote = $true
        } elseif ($c -eq ',') {
            $fields.Add($cur.ToString().Trim()); [void]$cur.Clear()
        } else { [void]$cur.Append($c) }
    }
    $fields.Add($cur.ToString().Trim())
    return , $fields.ToArray()
}

# 解析 save-event-list 存出的 CSV：返回 Events（每项 Id 为整数、Name 为事件名原文）、Header（表头原文，找不到表头时
# 是第一行）、Skipped（字段数与表头不符而跳过的行数）与 Reason（解析不了或有跳过时的原因）。
# 本机没有这份 CSV 的格式说明：表头取第一行含"Global ID"一类列名的行（名字去掉空白与下划线后为 globalid），
# 事件名取列名为 Name、Event 或 Event Name 的列，没有时取名字里含 name 的第一列；两列都按表头里的列位取。
# 事件名本身可能带不加引号的逗号（例如 DrawInstanced(6, 1, 0, 0)），按逗号切开后字段数多于表头：
# 事件名是最后一列时，把多出的字段以逗号拼回事件名；不是最后一列时无法判断哪几段属于事件名，跳过该行并计数，
# 不猜列位（猜错会静默选错事件）。字段数少于表头的行同样跳过并计数。
function ConvertFrom-PixEventList {
    param([string[]]$Lines)
    $res = [pscustomobject]@{ Events = @(); Reason = ''; Header = ''; Skipped = 0 }
    $all = @(@($Lines) | Where-Object { "$_".Trim() })
    if (-not $all.Count) { $res.Reason = 'event list is empty'; return $res }
    $start = -1
    $head = @()
    for ($i = 0; $i -lt $all.Count; $i++) {
        $f = Split-PixCsvLine $all[$i]
        if (@($f | Where-Object { ($_ -replace '[\s_]', '') -ieq 'globalid' }).Count) { $start = $i; $head = $f; break }
    }
    if ($start -lt 0) {
        $res.Header = "$($all[0])"
        $res.Reason = "event list has no Global ID column; first line: $($all[0])"
        return $res
    }
    $res.Header = "$($all[$start])"
    $idIdx = -1
    $nameIdx = -1
    for ($k = 0; $k -lt $head.Count; $k++) {
        if ($idIdx -lt 0 -and ($head[$k] -replace '[\s_]', '') -ieq 'globalid') { $idIdx = $k }
        if ($nameIdx -lt 0 -and $head[$k] -match '(?i)^(name|event|event name)$') { $nameIdx = $k }
    }
    if ($nameIdx -lt 0) {
        for ($k = 0; $k -lt $head.Count; $k++) { if ($head[$k] -match '(?i)name') { $nameIdx = $k; break } }
    }
    if ($nameIdx -lt 0) {
        $res.Reason = "event list has no event name column; header: $($res.Header)"
        return $res
    }
    $nameLast = ($nameIdx -eq $head.Count - 1)
    $events = [Collections.Generic.List[object]]::new()
    $rowCount = 0
    for ($i = $start + 1; $i -lt $all.Count; $i++) {
        $rowCount++
        $f = Split-PixCsvLine $all[$i]
        if ($f.Count -lt $head.Count -or ($f.Count -gt $head.Count -and -not $nameLast)) { $res.Skipped++; continue }
        $name = $f[$nameIdx]
        if ($f.Count -gt $head.Count) { $name = ($f[$nameIdx..($f.Count - 1)] -join ', ') }
        $id = 0L
        if (-not [long]::TryParse("$($f[$idIdx])".Trim(), [ref]$id)) { $res.Skipped++; continue }
        $events.Add([pscustomobject]@{ Id = $id; Name = "$name".Trim() })
    }
    $skipNote = ''
    if ($res.Skipped) {
        $skipNote = "skipped $($res.Skipped) of $rowCount row(s) whose field count differs from the header ($($head.Count) field(s)) or whose Global ID is not a number"
    }
    if (-not $rowCount) { $res.Reason = 'event list has a header but no rows'; return $res }
    if (-not $events.Count) {
        $res.Reason = "event list has no usable row; $skipNote; header: $($res.Header)".Replace('; ; ', '; ')
        return $res
    }
    $res.Events = $events.ToArray()
    $res.Reason = $skipNote
    return $res
}

# 选回放的事件与 save-resource 的选项。次序：
#   1. 给了标记名且帮助里有 --marker=：--marker=<名>；
#   2. 事件表里有绘制调用（Draw…、ExecuteIndirect、DispatchMesh）：Global ID 最大的一个，--global-id=<号>；
#   3. 没有绘制调用、有 ClearRenderTargetView：Global ID 最大的一个，--global-id=<号>；
#   4. 都没有：不带选项，按 pixtool 的缺省（最后一个绑定了 RTV 0 的事件）。
# 帮助里没有 --global-id= 时 2、3 两步不选，落到 4。Kind 是 marker、draw、clear 或 default；
# Note 是英文的一句说明，进运行输出与回放失败的 reason。
function Select-PixReplayTarget {
    param(
        [object[]]$Events = @(),
        [pscustomobject]$Options,
        [string]$Marker = '',
        [string]$ListReason = ''
    )
    $res = [pscustomobject]@{ Kind = 'default'; Options = @(); Id = -1; Name = ''; Note = '' }
    if ($Marker) {
        if ($Options.Marker) {
            $res.Kind = 'marker'
            $res.Options = @("--$($Options.Marker)=$Marker")
            $res.Note = "replay selection: marker '$Marker' via --$($Options.Marker)="
            return $res
        }
        $res.Note = "replay selection: -ReplayMarker given but pixtool --help save-resource has no --marker= option; "
    }
    if (-not $Options.GlobalId) {
        $res.Note += 'replay selection: default (pixtool --help save-resource has no --global-id= option)'
        return $res
    }
    $list = @($Events | Where-Object { $null -ne $_ })
    $draws = @($list | Where-Object { "$($_.Name)" -match '(?i)\b(Draw\w*|ExecuteIndirect|DispatchMesh)\b' } | Sort-Object -Property Id)
    $clears = @($list | Where-Object { "$($_.Name)" -match '(?i)\bClearRenderTargetView\b' } | Sort-Object -Property Id)
    $pick = $null
    if ($draws.Count) { $pick = $draws[-1]; $res.Kind = 'draw' }
    elseif ($clears.Count) { $pick = $clears[-1]; $res.Kind = 'clear' }
    if ($pick) {
        $res.Id = [long]$pick.Id
        $res.Name = "$($pick.Name)"
        $res.Options = @("--$($Options.GlobalId)=$($pick.Id)")
        $res.Note += "replay selection: last $($res.Kind) event Global ID $($pick.Id) '$($pick.Name)' of $($list.Count) event(s)"
        if ($res.Kind -eq 'clear') { $res.Note += '; the capture has no draw call' }
        return $res
    }
    $why = if ($ListReason) { $ListReason } else { "no draw or ClearRenderTargetView event in $($list.Count) event(s)" }
    $res.Note += "replay selection: default ($why)"
    return $res
}

# 回放失败时接在 reason 末尾的一句（英文），帮读者区分两类已知的失败：
# - E_PIX_DEVICE_CREATION_FAILED：回放进程建不出 D3D12 设备，写出本进程的两个开关的取值（回放进程继承它们）；
# - PIXTOOL12：选中的事件没有绑定渲染目标；选的是清除事件时另写帮助里"Saves a resource from a given draw call"
#   一句（事件表里没有绘制调用才会选清除事件，这一点由选事件的说明写出）。
# 其余情况返回空串。
function Get-PixReplayHint {
    param(
        [string[]]$Lines,
        [string]$Kind = 'default',
        [string]$EnvD3d12 = '',
        [string]$EnvLevel = ''
    )
    $text = (@($Lines) -join "`n")
    if ($text -match 'E_PIX_DEVICE_CREATION_FAILED') {
        $a = if ($EnvD3d12) { $EnvD3d12 } else { '<unset>' }
        $b = if ($EnvLevel) { $EnvLevel } else { '<unset>' }
        return "replay could not create a D3D12 device; replay environment RK_D3D12=$a RK_D3D12_LEVEL=$b"
    }
    if ($text -match 'PIXTOOL12') {
        if ($Kind -eq 'clear') {
            return 'the selected ClearRenderTargetView event has no render target bound; save-resource saves from a draw call'
        }
        return "the selected $Kind event has no render target bound"
    }
    return ''
}

# 命令行写成一行供日志阅读；带空白的参数加双引号。
function Format-ArgLine {
    param([string[]]$Words)
    (@($Words | ForEach-Object { if ("$_" -match '\s') { '"' + $_ + '"' } else { "$_" } })) -join ' '
}

# pixtool 输出里的错误行原文：取含错误关键字的行，没有时取最后几行非空行。
# 回放失败时把这段原文写进 reason，读者据此判断是回放本身的问题还是输入文件的问题。
function Get-PixErrorText {
    param([string[]]$Lines, [int]$MaxLines = 3)
    $hit = @(@($Lines) | Where-Object { $_ -match '(?i)error|fail|exception|denied|cannot|unable|hr=0x|0x[89a-f][0-9a-f]{7}' })
    if (-not $hit.Count) {
        $hit = @(@($Lines) | Where-Object { "$_".Trim() } | Select-Object -Last $MaxLines)
    } else {
        $hit = @($hit | Select-Object -First $MaxLines)
    }
    if (-not $hit.Count) { return '' }
    return (@($hit | ForEach-Object { "$_".Trim() }) -join ' | ')
}

# 一行 RESULT。读数与原因里的双引号换成单引号，空白折成一个空格，日志按空白切分时仍是一段。
# -QuoteReason 为假时 reason 的值不加引号，用于没有 PIX 时的固定写法。
function New-PixResultLine {
    param(
        [string]$Item,
        [string]$Status,
        [string]$Readout = '',
        [string]$Reason = '',
        [bool]$QuoteReason = $true
    )
    $text = 'RESULT pix'
    if ($Item) { $text += " $Item" }
    $text += " $Status"
    if ($Readout) { $text += ' ' + (($Readout -replace '\s+', ' ').Trim()) }
    if ($Reason) {
        $r = (($Reason -replace '\s+', ' ').Trim()) -replace '"', "'"
        if ($QuoteReason) { $text += ' reason="' + $r + '"' } else { $text += ' reason=' + $r }
    }
    return $text
}

# 一行汇总。
function New-PixSummaryLine {
    param([hashtable]$Counts)
    return "RESULT pix-capture pass=$($Counts.pass) fail=$($Counts.fail) skip=$($Counts.skip)"
}

# 大端 32 位整数。
function Get-BeUInt32 {
    param([byte[]]$Bytes, [int]$Offset)
    return ([uint32]$Bytes[$Offset] -shl 24) -bor ([uint32]$Bytes[$Offset + 1] -shl 16) -bor ([uint32]$Bytes[$Offset + 2] -shl 8) -bor [uint32]$Bytes[$Offset + 3]
}

# PNG 的 Paeth 预测值。
function Get-PngPaeth {
    param([int]$A, [int]$B, [int]$C)
    $p = $A + $B - $C
    $pa = [Math]::Abs($p - $A)
    $pb = [Math]::Abs($p - $B)
    $pc = [Math]::Abs($p - $C)
    if ($pa -le $pb -and $pa -le $pc) { return $A }
    if ($pb -le $pc) { return $B }
    return $C
}

# 解一张 PNG：返回宽度、高度与逐像素的 RGBA 字节（每像素 4 字节）。
# 只支持 8 位深、非隔行、颜色类型 0、2、4、6（灰度、RGB、灰度带 alpha、RGBA）；其他格式报错，
# 由调用方记 compare 的 fail 并写格式。CRC 不核：比对只看像素，坏 CRC 的文件照样解码。
function Read-PngImage {
    param([byte[]]$Bytes)
    if ($null -eq $Bytes -or $Bytes.Length -lt 8) { throw 'PNG: too short' }
    $sig = @(0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a)
    for ($i = 0; $i -lt 8; $i++) { if ($Bytes[$i] -ne $sig[$i]) { throw 'PNG: bad signature' } }
    $width = 0
    $height = 0
    $bitDepth = 0
    $colorType = -1
    $interlace = -1
    $seenIhdr = $false
    $idat = [Collections.Generic.List[byte]]::new()
    $off = 8
    while ($off + 8 -le $Bytes.Length) {
        $len = [int](Get-BeUInt32 $Bytes $off)
        $type = [Text.Encoding]::ASCII.GetString($Bytes, $off + 4, 4)
        $payload = $off + 8
        if ($len -lt 0 -or $payload + $len + 4 -gt $Bytes.Length) { throw 'PNG: truncated chunk' }
        if ($type -eq 'IHDR') {
            $width = [int](Get-BeUInt32 $Bytes $payload)
            $height = [int](Get-BeUInt32 $Bytes ($payload + 4))
            $bitDepth = $Bytes[$payload + 8]
            $colorType = $Bytes[$payload + 9]
            $interlace = $Bytes[$payload + 12]
            $seenIhdr = $true
        } elseif ($type -eq 'IDAT') {
            for ($i = 0; $i -lt $len; $i++) { $idat.Add($Bytes[$payload + $i]) }
        } elseif ($type -eq 'IEND') {
            break
        }
        $off = $payload + $len + 4
    }
    if (-not $seenIhdr) { throw 'PNG: no IHDR' }
    if ($width -le 0 -or $height -le 0) { throw "PNG: bad size ${width}x${height}" }
    if ($bitDepth -ne 8) { throw "PNG: bit depth $bitDepth is not supported" }
    if ($interlace -ne 0) { throw "PNG: interlace $interlace is not supported" }
    $bpp = switch ($colorType) { 0 { 1 } 2 { 3 } 4 { 2 } 6 { 4 } default { 0 } }
    if ($bpp -eq 0) { throw "PNG: color type $colorType is not supported" }
    if ($idat.Count -eq 0) { throw 'PNG: no IDAT' }
    $stride = $width * $bpp

    $in = [IO.MemoryStream]::new($idat.ToArray())
    $raw = [IO.MemoryStream]::new()
    try {
        $z = [IO.Compression.ZLibStream]::new($in, [IO.Compression.CompressionMode]::Decompress)
        try { $z.CopyTo($raw) } finally { $z.Dispose() }
    } finally { $in.Dispose() }
    $pixels = $raw.ToArray()
    $raw.Dispose()
    if ($pixels.Length -lt $height * ($stride + 1)) {
        throw "PNG: image data $($pixels.Length) bytes, need $($height * ($stride + 1))"
    }

    # 逐行还原过滤器：每行首字节是过滤器类型，其后是改写过的一个扫描行。
    $pix = [byte[]]::new($height * $stride)
    $src = 0
    for ($y = 0; $y -lt $height; $y++) {
        $ft = [int]$pixels[$src]
        $src++
        $row = $y * $stride
        $prev = $row - $stride
        for ($x = 0; $x -lt $stride; $x++) {
            $v = [int]$pixels[$src + $x]
            $a = if ($x -ge $bpp) { [int]$pix[$row + $x - $bpp] } else { 0 }
            $b = if ($y -gt 0) { [int]$pix[$prev + $x] } else { 0 }
            $c = if ($y -gt 0 -and $x -ge $bpp) { [int]$pix[$prev + $x - $bpp] } else { 0 }
            switch ($ft) {
                0 { }
                1 { $v += $a }
                2 { $v += $b }
                3 { $v += [int][Math]::Floor(($a + $b) / 2) }
                4 { $v += (Get-PngPaeth $a $b $c) }
                default { throw "PNG: bad filter type $ft" }
            }
            $pix[$row + $x] = [byte]($v -band 0xFF)
        }
        $src += $stride
    }

    $rgba = [byte[]]::new($width * $height * 4)
    for ($y = 0; $y -lt $height; $y++) {
        for ($x = 0; $x -lt $width; $x++) {
            $p = $y * $stride + $x * $bpp
            $q = ($y * $width + $x) * 4
            switch ($colorType) {
                0 { $rgba[$q] = $pix[$p]; $rgba[$q + 1] = $pix[$p]; $rgba[$q + 2] = $pix[$p]; $rgba[$q + 3] = 255 }
                2 { $rgba[$q] = $pix[$p]; $rgba[$q + 1] = $pix[$p + 1]; $rgba[$q + 2] = $pix[$p + 2]; $rgba[$q + 3] = 255 }
                4 { $rgba[$q] = $pix[$p]; $rgba[$q + 1] = $pix[$p]; $rgba[$q + 2] = $pix[$p]; $rgba[$q + 3] = $pix[$p + 1] }
                6 { $rgba[$q] = $pix[$p]; $rgba[$q + 1] = $pix[$p + 1]; $rgba[$q + 2] = $pix[$p + 2]; $rgba[$q + 3] = $pix[$p + 3] }
            }
        }
    }
    return [pscustomobject]@{ Width = $width; Height = $height; Rgba = $rgba }
}

# 读 PNG 文件。
function Read-PngFile {
    param([string]$Path)
    return Read-PngImage -Bytes ([IO.File]::ReadAllBytes($Path))
}

# 比较两张图中心 Size×Size 的区域，逐像素比 RGBA 四个字节。
# 两张图各自取自己的中心：回放存出的渲染目标与截图应同为交换链的缓冲尺寸。
function Compare-PngRegion {
    param(
        [pscustomobject]$A,
        [pscustomobject]$B,
        [int]$Size = 32
    )
    $res = [pscustomobject]@{
        Ok = $false; Reason = ''; Size = $Size
        X = 0; Y = 0; Same = 0; Diff = 0
        FirstX = -1; FirstY = -1; A = ''; B = ''
    }
    if ($A.Width -lt $Size -or $A.Height -lt $Size -or $B.Width -lt $Size -or $B.Height -lt $Size) {
        $res.Reason = "image smaller than ${Size}x${Size}: rt=$($A.Width)x$($A.Height) shot=$($B.Width)x$($B.Height)"
        return $res
    }
    $ax = [int](($A.Width - $Size) / 2)
    $ay = [int](($A.Height - $Size) / 2)
    $bx = [int](($B.Width - $Size) / 2)
    $by = [int](($B.Height - $Size) / 2)
    $res.X = $ax
    $res.Y = $ay
    for ($dy = 0; $dy -lt $Size; $dy++) {
        for ($dx = 0; $dx -lt $Size; $dx++) {
            $pa = (($ay + $dy) * $A.Width + ($ax + $dx)) * 4
            $pb = (($by + $dy) * $B.Width + ($bx + $dx)) * 4
            $same = ($A.Rgba[$pa] -eq $B.Rgba[$pb]) -and ($A.Rgba[$pa + 1] -eq $B.Rgba[$pb + 1]) -and
                    ($A.Rgba[$pa + 2] -eq $B.Rgba[$pb + 2]) -and ($A.Rgba[$pa + 3] -eq $B.Rgba[$pb + 3])
            if ($same) {
                $res.Same++
            } else {
                $res.Diff++
                if ($res.FirstX -lt 0) {
                    $res.FirstX = $ax + $dx
                    $res.FirstY = $ay + $dy
                    $res.A = "$($A.Rgba[$pa]),$($A.Rgba[$pa + 1]),$($A.Rgba[$pa + 2]),$($A.Rgba[$pa + 3])"
                    $res.B = "$($B.Rgba[$pb]),$($B.Rgba[$pb + 1]),$($B.Rgba[$pb + 2]),$($B.Rgba[$pb + 3])"
                }
            }
        }
    }
    $res.Ok = ($res.Diff -eq 0)
    if (-not $res.Ok) {
        $res.Reason = "diff=$($res.Diff) at=$($res.FirstX),$($res.FirstY) rt=($($res.A)) shot=($($res.B))"
    }
    return $res
}

# 当前是否在控制台会话里：控制台用户的资源管理器进程的会话号与当前进程的相同。
function Test-SameSession {
    param([int]$Current, [int[]]$ShellSessions)
    return ($ShellSessions -contains $Current)
}

# ---- 运行辅助 ----

$script:sayLines = [Collections.Generic.List[string]]::new()
$script:pixCounts = @{ pass = 0; fail = 0; skip = 0 }

# 打一行并留下副本：内部模式结束时把全部行写进输出文件。
# 用 Write-Host 而不是 Write-Output：本脚本的函数有返回值的用法（例如 Invoke-PixTool），
# 输出行不能混进返回值。
function Say {
    param([string]$Text)
    $script:sayLines.Add($Text)
    Write-Host $Text
}

function Add-PixLine {
    param([string]$Line, [string]$Status)
    $script:pixCounts[$Status]++
    Say $Line
}

# 起一条 pixtool 子命令，等它退出或超时；返回退出码、是否超时与合并的输出行。
# 运行输出只转前 10 行；OptionLines 为真（读帮助时）另把全部含 -- 的行以 pix-opt: 转出，
# 帮助里选项多于 10 行时，选参数项所依据的原文仍在运行输出里。
function Invoke-PixTool {
    param(
        [string]$PixTool,
        [string[]]$ToolArgs,
        [string]$LogBase,
        [switch]$OptionLines
    )
    $outFile = "$LogBase-out.txt"
    $errFile = "$LogBase-err.txt"
    $res = [pscustomobject]@{ ExitCode = -1; TimedOut = $false; Lines = @() }
    Say ('pixtool ' + (Format-ArgLine $ToolArgs))
    $proc = Start-Process -FilePath $PixTool -ArgumentList (Format-ArgLine $ToolArgs) -NoNewWindow -PassThru -RedirectStandardOutput $outFile -RedirectStandardError $errFile
    # 先取一次句柄：进程在取句柄之前退出时，ExitCode 读不到。
    $null = $proc.Handle
    if (-not $proc.WaitForExit($PixtoolTimeoutSec * 1000)) {
        $res.TimedOut = $true
        try { $proc.Kill() } catch { }
        $proc.WaitForExit()
    }
    $res.ExitCode = $proc.ExitCode
    $lines = [Collections.Generic.List[string]]::new()
    foreach ($f in @($outFile, $errFile)) {
        if (Test-Path -LiteralPath $f) { foreach ($l in @(Get-Content -LiteralPath $f)) { $lines.Add($l) } }
    }
    $res.Lines = $lines.ToArray()
    Say ("  exit=$($res.ExitCode) timed_out=$($res.TimedOut) lines=$($lines.Count)")
    foreach ($l in @($lines | Select-Object -First 10)) { Say "  pix: $l" }
    if ($OptionLines) {
        foreach ($l in @($lines | Where-Object { "$_" -match '--' })) { Say "  pix-opt: $l" }
    }
    return $res
}

# 文件存在且非空。
function Test-FileBytes {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return 0 }
    return [int](Get-Item -LiteralPath $Path).Length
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
# 从本次会话 0 把脚本转进控制台用户的会话：一次性计划任务、不存密码。
# 内部进程把输出与结束标记写进 -OutFile，本函数等标记出现后逐行转回并返回内部进程的退出码。
function Invoke-InSession1 {
    $user = ''
    try { $user = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { }
    if (-not $user) {
        Add-PixLine (New-PixResultLine -Item '' -Status 'skip' -Reason 'no console user for session 1' -QuoteReason $false) 'skip'
        Say (New-PixSummaryLine $script:pixCounts)
        return 0
    }
    $out = Join-Path $WorkDir 'session1.txt'
    New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
    Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
    $exe = Join-Path $PSHOME 'pwsh.exe'
    $arg = "-NoProfile -File `"$PSCommandPath`" -Inner -OutFile `"$out`" -PixRoot `"$PixRoot`" -ProbeDir `"$ProbeDir`" -ProbeArgs `"$ProbeArgs`" -ProcessName `"$ProcessName`" -WorkDir `"$WorkDir`" -ProbeWaitSec $ProbeWaitSec -PixtoolTimeoutSec $PixtoolTimeoutSec"
    if ($ReplayMarker) { $arg += " -ReplayMarker `"$ReplayMarker`"" }
    $task = 'rock5t-pixcap-' + (Get-Date -Format 'HHmmss')
    # 两段帮助与四条 pixtool 命令行各留一个超时，再加等探针与收尾的余量。
    $timeout = $PixtoolTimeoutSec * 6 + $ProbeWaitSec + 120
    $errorText = ''
    try {
        $a = New-ScheduledTaskAction -Execute $exe -Argument $arg
        $p = New-Session1Principal -UserId $user
        Register-ScheduledTask -TaskName $task -Action $a -Principal $p -ErrorAction Stop | Out-Null
        Start-ScheduledTask -TaskName $task
        $sw = [Diagnostics.Stopwatch]::StartNew()
        while ($sw.Elapsed.TotalSeconds -lt $timeout) {
            if (Test-Path -LiteralPath $out) {
                if ((Get-Content -LiteralPath $out -Raw) -match 'PIXCAPTURE_EXIT_') { break }
            }
            Start-Sleep -Milliseconds 500
        }
    } catch {
        $errorText = $_.Exception.Message
    } finally {
        try { Stop-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue } catch { }
        try { Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction SilentlyContinue } catch { }
    }
    if (-not (Test-Path -LiteralPath $out)) {
        $reason = 'session 1 task produced no output'
        if ($errorText) { $reason = "session 1 task failed: $errorText" }
        Add-PixLine (New-PixResultLine -Item '' -Status 'skip' -Reason $reason -QuoteReason $false) 'skip'
        Say (New-PixSummaryLine $script:pixCounts)
        return 0
    }
    $lines = @(Get-Content -LiteralPath $out)
    $code = 1
    foreach ($l in $lines) {
        if ($l -match '^PIXCAPTURE_EXIT_(-?\d+)$') { $code = [int]$Matches[1]; continue }
        Say $l
    }
    return $code
}

# ---- 主流程 ----

function Invoke-PixCapture {
    # 1. 找 PIX：版本号最大的目录，其中要有 pixtool.exe
    $pixTool = ''
    if (Test-Path -LiteralPath $PixRoot -PathType Container) {
        $names = @(Get-ChildItem -LiteralPath $PixRoot -Directory -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
        $pixTool = Resolve-PixToolPath -Root $PixRoot -Names $names
    }
    if (-not $pixTool) {
        Add-PixLine (New-PixResultLine -Item '' -Status 'skip' -Reason 'PIX not installed' -QuoteReason $false) 'skip'
        Say (New-PixSummaryLine $script:pixCounts)
        return 0
    }
    Say "PIX: $pixTool"

    # 2. 探针必须在场：抓帧的对象是它的 -present
    $probe = Join-Path $ProbeDir "$ProcessName.exe"
    if (-not (Test-Path -LiteralPath $probe -PathType Leaf)) {
        Add-PixLine (New-PixResultLine 'capture' 'skip' '' "probe not found: $probe") 'skip'
        Add-PixLine (New-PixResultLine 'replay' 'skip' '' 'capture did not run') 'skip'
        Add-PixLine (New-PixResultLine 'compare' 'skip' '' 'capture did not run') 'skip'
        Say (New-PixSummaryLine $script:pixCounts)
        return 0
    }

    New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
    $capPath = Join-Path $WorkDir 'cap.wpix'
    $rtPath = Join-Path $WorkDir 'rt.png'
    $shotPath = Join-Path $WorkDir 'shot.png'
    $eventsPath = Join-Path $WorkDir 'events.csv'
    foreach ($f in @($capPath, $rtPath, $shotPath, $eventsPath)) { Remove-Item -LiteralPath $f -Force -ErrorAction SilentlyContinue }
    # launch 传探针参数的选项名按本机 pixtool 的帮助原文定（见文件头"子命令写法"）
    $help = Invoke-PixTool -PixTool $pixTool -ToolArgs @('--help', 'launch') -LogBase (Join-Path $WorkDir 'help-launch') -OptionLines
    $argOpt = Get-PixLaunchArgOption -HelpLines $help.Lines
    $argNote = Get-PixArgOptionNote $argOpt
    Say $argNote
    $cmd = Get-PixCommands -ProbePath $probe -ProbeArgs $ProbeArgs -CapPath $capPath -RtPath $rtPath -ShotPath $shotPath -EventListPath $eventsPath -ArgOption $argOpt.Name

    # 探针要 11_0 的设备与交换链；pixtool 启动的探针继承这两个变量。
    # 回放在 pixtool 的进程里以同一等级重建设备，也靠这两个变量；没有它们时回放报 E_PIX_DEVICE_CREATION_FAILED。
    $env:RK_D3D12 = '1'
    $env:RK_D3D12_LEVEL = '11_0'

    # 3. 抓帧：一个 pixtool 进程依次启动探针、抓一帧、存抓帧文件。
    #    同时看探针进程有没有出现，用于区分"探针没有起来"与"起来了但没抓到"。
    $capStatus = 'fail'
    $capReason = ''
    $capReadout = ''
    $capLog = Join-Path $WorkDir 'capture'
    Say ('pixtool ' + (Format-ArgLine $cmd.Capture))
    $capProc = Start-Process -FilePath $pixTool -ArgumentList (Format-ArgLine $cmd.Capture) -NoNewWindow -PassThru -RedirectStandardOutput "$capLog-out.txt" -RedirectStandardError "$capLog-err.txt"
    $null = $capProc.Handle
    $probeProc = $null
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $ProbeWaitSec -and -not $capProc.HasExited) {
        $found = @(Get-Process -Name $ProcessName -ErrorAction SilentlyContinue)
        if ($found.Count) { $probeProc = $found[0]; break }
        Start-Sleep -Milliseconds 250
    }
    $capTimedOut = $false
    if ($probeProc -and -not $capProc.WaitForExit($PixtoolTimeoutSec * 1000)) { $capTimedOut = $true }
    # 停探针与 pixtool：它们继续运行会一直占着屏幕与 GPU。
    if ($probeProc) { try { if (-not $probeProc.HasExited) { $probeProc.Kill() } } catch { } }
    $capExitedEarly = $capProc.HasExited -and -not $probeProc
    if (-not $capProc.HasExited) { try { $capProc.Kill() } catch { }; $capProc.WaitForExit() }
    $capLines = @()
    foreach ($f in @("$capLog-out.txt", "$capLog-err.txt")) {
        if (Test-Path -LiteralPath $f) { $capLines += @(Get-Content -LiteralPath $f) }
    }
    Say ("  exit=$($capProc.ExitCode) timed_out=$capTimedOut probe_seen=$([bool]$probeProc) lines=$($capLines.Count)")
    foreach ($l in @($capLines | Select-Object -First 10)) { Say "  pix: $l" }
    $bytes = Test-FileBytes $capPath
    if ($bytes -gt 0) {
        $capStatus = 'pass'
        $capReadout = "cap=$capPath bytes=$bytes"
    } else {
        $errText = Get-PixErrorText -Lines $capLines
        if ($capExitedEarly) {
            $capReason = "pixtool exited with code $($capProc.ExitCode) before the probe started; $errText"
        } elseif (-not $probeProc) {
            $capReason = "probe did not start within ${ProbeWaitSec}s; $errText"
        } elseif ($capTimedOut) {
            $capReason = "pixtool did not finish within ${PixtoolTimeoutSec}s; $errText"
        } else {
            $capReason = $errText
            if (-not $capReason) { $capReason = "no capture file: $capPath" }
        }
        $capReason = $capReason.TrimEnd(' ', ';') + "; $argNote"
    }
    Add-PixLine (New-PixResultLine 'capture' $capStatus $capReadout $capReason) $capStatus

    # 4. 回放：先选事件（文件头"回放选哪个事件"），再打开抓帧文件回放，把渲染目标与截图各存一张 PNG
    $replayStatus = 'skip'
    $replayReason = ''
    $replayReadout = ''
    if ($capStatus -eq 'pass') {
        $replayStatus = 'fail'
        $srHelp = Invoke-PixTool -PixTool $pixTool -ToolArgs @('--help', 'save-resource') -LogBase (Join-Path $WorkDir 'help-save-resource') -OptionLines
        $srOpt = Get-PixSaveResourceOptions -HelpLines $srHelp.Lines
        $evRun = Invoke-PixTool -PixTool $pixTool -ToolArgs $cmd.EventList -LogBase (Join-Path $WorkDir 'event-list')
        $evLines = @()
        if (Test-Path -LiteralPath $eventsPath -PathType Leaf) { $evLines = @(Get-Content -LiteralPath $eventsPath) }
        $ev = ConvertFrom-PixEventList -Lines $evLines
        if (-not $evLines.Count) {
            $ev.Reason = "no event list written: $eventsPath; " + (Get-PixErrorText -Lines $evRun.Lines)
        }
        # 事件表转进运行输出：不论解析成败都打表头原文，回放失败时据此看抓帧里有哪些事件、列怎样排
        $hdr = if ($ev.Header) { $ev.Header } else { '(none)' }
        Say "  pix-event-header: $hdr"
        foreach ($e in @($ev.Events | Select-Object -Last 32)) { Say "  pix-event: $($e.Id) $($e.Name)" }
        $sel = Select-PixReplayTarget -Events $ev.Events -Options $srOpt -Marker $ReplayMarker -ListReason $ev.Reason.TrimEnd(' ', ';')
        # 有跳过的行时，这一句进选择说明：被跳过的行里可能有更晚的绘制调用
        if ($ev.Skipped -and $ev.Events.Count) { $sel.Note += "; event list $($ev.Reason)" }
        Say $sel.Note
        $replayCmd = Get-PixCommands -ProbePath $probe -ProbeArgs $ProbeArgs -CapPath $capPath -RtPath $rtPath -ShotPath $shotPath -EventListPath $eventsPath -ReplayOptions $sel.Options -ArgOption $argOpt.Name
        $rep = Invoke-PixTool -PixTool $pixTool -ToolArgs $replayCmd.Replay -LogBase (Join-Path $WorkDir 'replay')
        $shot = Invoke-PixTool -PixTool $pixTool -ToolArgs $cmd.Screenshot -LogBase (Join-Path $WorkDir 'screenshot')
        $rtBytes = Test-FileBytes $rtPath
        $shotBytes = Test-FileBytes $shotPath
        if ($rtBytes -gt 0 -and $shotBytes -gt 0) {
            $replayStatus = 'pass'
            $replayReadout = "rt=$rtPath bytes=$rtBytes shot=$shotPath bytes=$shotBytes event=$($sel.Kind)"
            if ($sel.Id -ge 0) { $replayReadout += " global_id=$($sel.Id)" }
        } else {
            $replayReason = Get-PixErrorText -Lines ($rep.Lines + $shot.Lines)
            if (-not $replayReason) { $replayReason = "missing output: rt=$rtPath bytes=$rtBytes shot=$shotPath bytes=$shotBytes" }
            $hint = Get-PixReplayHint -Lines $rep.Lines -Kind $sel.Kind -EnvD3d12 "$env:RK_D3D12" -EnvLevel "$env:RK_D3D12_LEVEL"
            if ($hint) { $replayReason += "; $hint" }
            $replayReason += "; $($sel.Note)"
        }
    } else {
        $replayReason = 'capture did not produce a capture file'
    }
    Add-PixLine (New-PixResultLine 'replay' $replayStatus $replayReadout $replayReason) $replayStatus

    # 5. 比对：两张 PNG 的中心 32×32 区域逐像素相同
    $cmpStatus = 'skip'
    $cmpReason = ''
    $cmpReadout = ''
    if ($replayStatus -eq 'pass') {
        $cmpStatus = 'fail'
        try {
            $rt = Read-PngFile -Path $rtPath
            $shotImg = Read-PngFile -Path $shotPath
            $cmp = Compare-PngRegion -A $rt -B $shotImg -Size 32
            $cmpReadout = "region=32x32 at=$($cmp.X),$($cmp.Y) same=$($cmp.Same) diff=$($cmp.Diff) rt=$($rt.Width)x$($rt.Height) shot=$($shotImg.Width)x$($shotImg.Height)"
            if ($cmp.Ok) { $cmpStatus = 'pass' } else { $cmpReason = $cmp.Reason }
        } catch {
            $cmpReason = "PNG decode: $($_.Exception.Message)"
        }
    } else {
        $cmpReason = 'replay did not produce both PNG files'
    }
    Add-PixLine (New-PixResultLine 'compare' $cmpStatus $cmpReadout $cmpReason) $cmpStatus

    Say (New-PixSummaryLine $script:pixCounts)
    if ($script:pixCounts.fail -gt 0) { return 1 }
    return 0
}

# 被 tools\test\test-pix-capture.ps1 点源时只加载上面的函数，不抓帧。
if ($MyInvocation.InvocationName -eq '.') { return }

$code = 1
try {
    if (-not $Inner -and -not $NoSession1) {
        $current = [Diagnostics.Process]::GetCurrentProcess().SessionId
        $shell = @(Get-Process -Name explorer -ErrorAction SilentlyContinue | ForEach-Object { $_.SessionId })
        if (-not (Test-SameSession -Current $current -ShellSessions $shell)) {
            $code = Invoke-InSession1
            exit $code
        }
    }
    $code = Invoke-PixCapture
} catch {
    Add-PixLine (New-PixResultLine -Item '' -Status 'fail' -Reason $_.Exception.Message -QuoteReason $false) 'fail'
    Say (New-PixSummaryLine $script:pixCounts)
    $code = 1
}
if ($Inner -and $OutFile) {
    $all = @($script:sayLines) + @("PIXCAPTURE_EXIT_$code")
    Set-Content -LiteralPath $OutFile -Value $all -Encoding utf8
}
exit $code
