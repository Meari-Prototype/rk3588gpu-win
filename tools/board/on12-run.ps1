# tools/board/on12-run.ps1：在开发板上运行 D3D11On12 与 D3D9On12 的各项探针，汇总 D3D12 用户态驱动日志。
# 每项打一行 RESULT，末行汇总；探针输出与每个进程的 d3d12umd-<进程号>.log 复制到 -OutDir。
# 抽取与判定函数只吃文本行；-SelfTest 用脚本里的样例文本核对它们，不上板、不运行探针。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  在开发板上依次运行 d3d12probe -on12、-on12 -share 与 d3d9probe -9on12 的各项，
  每项抽出探针末行、D3D12 用户态驱动日志里的桩与拒绝行。

.DESCRIPTION
  每项用 RK_D3D12=1、RK_D3D12_LEVEL=11_0 运行。9on12 各项经 x8-run1.ps1 在会话 1 运行：
  9on12 与 9on12share 不出窗口，但会话 0 里建不出设备，同样要在会话 1 运行；可见画面的
  项相邻两幅之间至少间隔 2 秒。其余项在本进程直接运行。
  每项一行 "RESULT <项> <pass|fail|skip> result=\"<探针末行>\" stubs=<入口:次数,…> rejects=<行数> log=<日志文件名> [reason=\"<原因>\"]"，
  末行 "RESULT on12-run pass=<n> fail=<n> skip=<n>"。有一项 fail 时退出码 1，其余 0。
  程序输出的字符串用英文：经 ssh 传回的中文会变成乱码。

.PARAMETER Arch
  探针目录按驱动包的布局选：arm64 在包根，x64、x86 在 probe-x64\ 与 probe-x86\。

.PARAMETER Item
  要运行的项，逗号分隔或分开写；缺省全部。x86 只运行 9on12 与 9on12share，其余项记 skip。

.PARAMETER ProbeDir
  基础目录，缺省是脚本所在目录。

.PARAMETER OutDir
  探针输出与驱动日志的存放目录，缺省 C:\rock5t\tmp\on12-run-<架构>。

.PARAMETER LogDir
  D3D12 用户态驱动日志的目录，缺省 C:\rock5t\tmp。

.PARAMETER VerboseFile
  详细日志开关文件，缺省 C:\rock5t\tmp\rk_d3d12_verbose.txt。给了 -Verbose 时运行前建、结束删。

.PARAMETER X8Run1
  会话 1 运行脚本，缺省 C:\rock5t\tmp\x8\x8-run1.ps1。

.PARAMETER TimeoutSec
  单项的超时秒数，缺省 300。会话 0 的项到点杀进程；会话 1 的项交给 x8-run1.ps1 的硬超时。

.PARAMETER SelfTest
  电脑上的自测：只用脚本里的样例文本核对抽取与判定函数，末行 SELFTEST PASS。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Arch arm64

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Arch x64 -Item on12,9on12share -Verbose

.EXAMPLE
  pwsh -NoProfile -File tools\board\on12-run.ps1 -SelfTest
#>
#Requires -Version 7.0
[CmdletBinding()]
param(
    [ValidateSet('arm64', 'x64', 'x86')][string]$Arch = 'arm64',
    [string[]]$Item = @(),
    [string]$ProbeDir = $PSScriptRoot,
    [string]$OutDir = '',
    [string]$LogDir = 'C:\rock5t\tmp',
    [string]$VerboseFile = 'C:\rock5t\tmp\rk_d3d12_verbose.txt',
    [string]$X8Run1 = 'C:\rock5t\tmp\x8\x8-run1.ps1',
    [int]$TimeoutSec = 300,
    [switch]$SelfTest
)
$ErrorActionPreference = 'Stop'
$script:checks = [Collections.Generic.List[object]]::new()   # -SelfTest 的核对结论
$script:results = [Collections.Generic.List[object]]::new()  # 已打出的 RESULT 行

# ---- 项目表与选择：只吃名字，不碰进程与文件 ----

# 项与探针参数的对应。Session1 为真时经 x8-run1.ps1 在会话 1 运行；Visible 为真表示该项开
# 可见窗口，相邻两幅之间留间隔。两者分开：9on12 与 9on12share 要在会话 1 运行但不出窗口。
# X86 为真表示 32 位也运行。
# -removed 与 -fs 不在表里：前者要外部触发 GPU 复位，后者要维护者在场。
function Get-On12Items {
    @(
        [pscustomobject]@{ Name = 'on12'; Exe = 'd3d12probe'; Args = '-on12'; Session1 = $false; Visible = $false; X86 = $false },
        [pscustomobject]@{ Name = 'on12share'; Exe = 'd3d12probe'; Args = '-on12 -share'; Session1 = $false; Visible = $false; X86 = $false },
        [pscustomobject]@{ Name = '9on12'; Exe = 'd3d9probe'; Args = '-9on12'; Session1 = $true; Visible = $false; X86 = $true },
        [pscustomobject]@{ Name = '9on12share'; Exe = 'd3d9probe'; Args = '-9on12 -share'; Session1 = $true; Visible = $false; X86 = $true },
        [pscustomobject]@{ Name = '9on12clear'; Exe = 'd3d9probe'; Args = '-9on12 -clear'; Session1 = $true; Visible = $true; X86 = $false },
        [pscustomobject]@{ Name = '9on12tri'; Exe = 'd3d9probe'; Args = '-9on12 -tri'; Session1 = $true; Visible = $true; X86 = $false },
        [pscustomobject]@{ Name = '9on12ff'; Exe = 'd3d9probe'; Args = '-9on12 -ff'; Session1 = $true; Visible = $true; X86 = $false },
        [pscustomobject]@{ Name = '9on12states'; Exe = 'd3d9probe'; Args = '-9on12 -states'; Session1 = $true; Visible = $true; X86 = $false },
        [pscustomobject]@{ Name = '9on12tex'; Exe = 'd3d9probe'; Args = '-9on12 -tex'; Session1 = $true; Visible = $true; X86 = $false },
        [pscustomobject]@{ Name = '9on12const'; Exe = 'd3d9probe'; Args = '-9on12 -const'; Session1 = $true; Visible = $true; X86 = $false },
        [pscustomobject]@{ Name = '9on12query'; Exe = 'd3d9probe'; Args = '-9on12 -query'; Session1 = $true; Visible = $true; X86 = $false }
    )
}

# 按名字与架构选出要运行的项。x86 只运行 9on12 与 9on12share：d3d12probe 没有 x86 的
# -on12 判据，可见窗口的项也只在 arm64 看。未知的名字交给调用方报用法错误，不静默略过。
function Resolve-On12Selection {
    param([object[]]$Table, [string[]]$Names, [string]$Arch)
    $all = @($Table | ForEach-Object { $_.Name })
    $wanted = @(if ($Names -and $Names.Count) { $Names } else { $all })
    $unknown = @($wanted | Where-Object { $all -notcontains $_ })
    $rows = [Collections.Generic.List[object]]::new()
    foreach ($n in $wanted) {
        if ($all -notcontains $n) { continue }
        $it = $Table | Where-Object { $_.Name -eq $n } | Select-Object -First 1
        $skip = ''
        if ($Arch -eq 'x86' -and -not $it.X86) { $skip = 'x86-runs-only-9on12-and-9on12share' }
        $rows.Add([pscustomobject]@{ Item = $it; Skip = $skip })
    }
    [pscustomobject]@{ Rows = $rows.ToArray(); Unknown = $unknown }
}

# 探针目录：驱动包把 ARM64 探针放在包根，x64 与 x86 放在 probe-x64\ 与 probe-x86\。
function Resolve-ProbeDir {
    param([string]$Base, [string]$Arch)
    $sub = switch ($Arch) { 'x64' { 'probe-x64' } 'x86' { 'probe-x86' } default { '' } }
    if (-not $sub) { return $Base }
    $alt = Join-Path $Base $sub
    if (Test-Path -LiteralPath $alt -PathType Container) { return $alt }
    return $Base
}

# ---- 抽取函数：只吃文本行，不碰进程与文件 ----

# 探针末行是最后一个以 "RESULT " 开头的行。d3d12probe 是 "RESULT pass=… fail=… exit=…"，
# d3d9probe 另带 mode= 与 adapters=。
function Get-ProbeResultLine {
    param([string[]]$Lines)
    $found = $null
    foreach ($l in $Lines) { if ($l -match '^RESULT ') { $found = $l.Trim() } }
    return $found
}

# 从 RESULT 行取 pass、fail、exit 三个数。没有 fail= 时不认作探针末行。
function Get-ProbeCounts {
    param([string]$Line)
    if (-not $Line) { return $null }
    $pass = $null; $fail = $null; $exit = $null
    $m = [regex]::Match($Line, '(?<![A-Za-z0-9_])pass=(\d+)'); if ($m.Success) { $pass = [int]$m.Groups[1].Value }
    $m = [regex]::Match($Line, '(?<![A-Za-z0-9_])fail=(\d+)'); if ($m.Success) { $fail = [int]$m.Groups[1].Value }
    $m = [regex]::Match($Line, '(?<![A-Za-z0-9_])exit=(-?\d+)'); if ($m.Success) { $exit = [int]$m.Groups[1].Value }
    if ($null -eq $fail) { return $null }
    [pscustomobject]@{ Pass = $pass; Fail = $fail; Exit = $exit }
}

# 桩行有两种正文："ddi stub: <表名> <成员名>, not implemented" 与
# "ddi stub: <表名> <成员名>, format <号> not supported, wrote 0"。表名可以有两个词以上
# （"DXGI 1.5"、"extended features 0096"），成员名是第一个逗号前的最后一个词。
# 计数按成员名合并，同一成员的两条格式行算一处。
function Get-StubCounts {
    param([string[]]$Lines)
    $counts = [ordered]@{}
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, 'ddi stub:\s*(.*?)(\S+)\s*,')
        if (-not $m.Success) { continue }
        $entry = $m.Groups[2].Value
        if ($counts.Contains($entry)) { $counts[$entry]++ } else { $counts[$entry] = 1 }
    }
    return $counts
}

# 计数写成 "入口:次数" 按入口名排序，以逗号连接；没有桩行时写 "-"。
function Format-StubCounts {
    param($Counts)
    if ($null -eq $Counts -or $Counts.Count -eq 0) { return '-' }
    (@($Counts.Keys | Sort-Object) | ForEach-Object { "${_}:$($Counts[$_])" }) -join ','
}

# 拒绝行的三种写法：驱动正文里的 "reject"（含 "rejected"）、适配器打开时的 "REFUSE"，
# 以及参数不合格时的 "unsupported:"（对象与字段写在正文里，例如
# "pfnPresent: unsupported: source resource <资源> (...) is not a displayable resource (field ...)"）。
function Get-RejectLines {
    param([string[]]$Lines)
    @($Lines | Where-Object { $_ -match '(?i)reject|refuse|unsupported:' })
}

# 着色器可见视图堆的建成行。被拒的行写 "descriptor heap: … , return 0x…"，
# 内嵌堆失败的行写 "embedded heap create failed"，都不含 " created: "。
function Get-DescriptorHeapLine {
    param([string[]]$Lines)
    foreach ($l in $Lines) {
        if ($l -match 'pfnCreateDescriptorHeap:' -and $l -match ' created: ') { return $l }
    }
    return $null
}

# 会话 1 的 x8-run1.ps1 把探针的退出码写成最后一行 "X8RUN1_EXIT_<码>"。取不到时回 $null。
function Get-X8ExitCode {
    param([string[]]$Lines)
    $code = $null
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^X8RUN1_EXIT_(-?\d+)$')
        if ($m.Success) { $code = [int]$m.Groups[1].Value }
    }
    return $code
}

# 一项的结论。前置不满足（例如会话 1 没有登录用户）记 skip 并写原因；超时、没有探针末行、
# 探针报 fail 或退出码非 0 记 fail。
function Get-ItemVerdict {
    param([string]$ResultLine, $ExitCode, [bool]$TimedOut, [string]$SkipReason = '', [int]$Timeout = 0)
    if ($SkipReason) { return [pscustomobject]@{ Status = 'skip'; Reason = $SkipReason } }
    if ($TimedOut) { return [pscustomobject]@{ Status = 'fail'; Reason = "timeout after ${Timeout}s" } }
    if (-not $ResultLine) {
        return [pscustomobject]@{ Status = 'fail'; Reason = "no RESULT line; exit=$ExitCode" }
    }
    $c = Get-ProbeCounts $ResultLine
    if ($null -eq $c) {
        return [pscustomobject]@{ Status = 'fail'; Reason = "RESULT line has no fail=: $ResultLine" }
    }
    if ($c.Fail -gt 0) {
        return [pscustomobject]@{ Status = 'fail'; Reason = "probe reported fail=$($c.Fail)" }
    }
    if ($null -ne $ExitCode -and $ExitCode -ne 0) {
        return [pscustomobject]@{ Status = 'fail'; Reason = "exit=$ExitCode" }
    }
    return [pscustomobject]@{ Status = 'pass'; Reason = '' }
}

# 写一行 RESULT 并记进汇总。result 与 reason 里的双引号换成单引号，日志按空白切分时仍是一段。
function Add-RunResult {
    param([string]$Name, [string]$Status, [string]$ResultLine = '', [string]$Stubs = '-',
        [string]$RejectCount = '-', [string]$Log = 'none', [string]$Reason = '')
    $safe = '-'
    if ($ResultLine) { $safe = $ResultLine -replace '"', "'" }
    $line = "RESULT $Name $Status result=`"$safe`" stubs=$Stubs rejects=$RejectCount log=$Log"
    if ($Reason) { $line += " reason=`"$($Reason -replace '"', "'")`"" }
    $script:results.Add([pscustomobject]@{ Name = $Name; Status = $Status })
    return $line
}

function Add-SelfCheck {
    param([string]$Name, $Want, $Got)
    $script:checks.Add([pscustomobject]@{ Name = $Name; Ok = ("$Want" -eq "$Got"); Want = "$Want"; Got = "$Got" })
}

# ---- 电脑上的自测 ----

# 样例按日志模块与各调用模块 reference.md 的行格式手写，其中一条拒绝行与建堆行取自开发板
# 日志原文：时刻、线程、级别、正文。桩行两种正文与拒绝行三种写法都在里面，另有建堆行与两种探针末行。
function Invoke-SelfTest {
    $log = @(
        '10:12:33.001 t4108 K ddi stub: device core pfnQueryNodeMap, not implemented',
        '10:12:33.002 t4108 K ddi stub: device core pfnCheckFormatSupport, format 0 not supported, wrote 0',
        '10:12:33.003 t4108 K ddi stub: device core pfnCheckFormatSupport, format 28 not supported, wrote 0',
        '10:12:33.004 t4108 K ddi stub: DXGI 1.5 pfnOfferResources, not implemented',
        '06:57:58.352 t5520 K pfnCreateDescriptorHeap: descriptor heap 00000225ABE00120 created: type CBV_SRV_UAV, 1000000 descriptors, flags 0x3, node mask 0x1, increment 64, cpu start 0x225abe002d8, gpu start 0x1f35f0000, descriptor sets 2, embedded heap 00000225ABE001D0',
        '06:57:58.710 t10200 K pfnPresent: unsupported: source resource 000002259B1D8A20 (ResourceType=3, heap Flags=0x26) is not a displayable resource (field phSurfacesToPresent[0].hSurface)',
        '10:12:33.006 t4108 K pfnDrawInstanced: command list 000002259B6A21D0 was not created (magic 0x0), the call is rejected',
        '10:12:33.007 t4108 K OpenAdapter12: REFUSE process notepad.exe (d3d12 off)'
    )
    $stubs = Get-StubCounts $log
    Add-SelfCheck 'stub.entries' 3 $stubs.Count
    Add-SelfCheck 'stub.format-support-count' 2 $stubs['pfnCheckFormatSupport']
    Add-SelfCheck 'stub.not-implemented' 1 $stubs['pfnQueryNodeMap']
    Add-SelfCheck 'stub.table-two-words' 1 $stubs['pfnOfferResources']
    Add-SelfCheck 'stub.formatted' 'pfnCheckFormatSupport:2,pfnOfferResources:1,pfnQueryNodeMap:1' (Format-StubCounts $stubs)
    Add-SelfCheck 'stub.none' '-' (Format-StubCounts (Get-StubCounts @('no stubs here')))

    $rejects = @(Get-RejectLines $log)
    Add-SelfCheck 'reject.count' 3 $rejects.Count
    Add-SelfCheck 'reject.unsupported' $true ($rejects[0] -match 'unsupported: source resource')
    Add-SelfCheck 'reject.field' $true ($rejects[0] -match '\(field phSurfacesToPresent\[0\]\.hSurface\)')
    Add-SelfCheck 'reject.rejected' $true ($rejects[1] -match 'the call is rejected')
    Add-SelfCheck 'reject.upper' $true ($rejects[2] -match 'REFUSE process notepad.exe')

    $heap = Get-DescriptorHeapLine $log
    Add-SelfCheck 'heap.found' $true ($null -ne $heap)
    Add-SelfCheck 'heap.count' $true ($heap -match '1000000 descriptors')
    Add-SelfCheck 'heap.real' $true ($heap -match 'descriptor sets 2, embedded heap 00000225ABE001D0')
    Add-SelfCheck 'heap.not-a-reject' '' (Get-DescriptorHeapLine @($log[6]))

    $d12 = @(
        'D12P-ON12 adapter=0:97d3 test=on12_device PASS',
        'TEST on12_device PASS',
        'RESULT pass=6 fail=0 exit=0'
    )
    $d9 = @(
        'TEST d3d12_device PASS',
        'RESULT pass=6 fail=0 exit=0 mode=9on12 adapters=2'
    )
    $bad = @('TEST q_event FAIL hr=0x88760827', 'RESULT pass=6 fail=2 exit=1 mode=9on12 adapters=2')
    Add-SelfCheck 'result.d12' 'RESULT pass=6 fail=0 exit=0' (Get-ProbeResultLine $d12)
    Add-SelfCheck 'result.d9' 'RESULT pass=6 fail=0 exit=0 mode=9on12 adapters=2' (Get-ProbeResultLine $d9)
    Add-SelfCheck 'result.none' '' (Get-ProbeResultLine @('no result here'))
    Add-SelfCheck 'counts.d9.fail' 0 (Get-ProbeCounts (Get-ProbeResultLine $d9)).Fail
    Add-SelfCheck 'counts.d9.exit' 0 (Get-ProbeCounts (Get-ProbeResultLine $d9)).Exit
    Add-SelfCheck 'counts.bad.fail' 2 (Get-ProbeCounts (Get-ProbeResultLine $bad)).Fail
    Add-SelfCheck 'counts.no-fail' '' (Get-ProbeCounts 'RESULT pass=3')

    Add-SelfCheck 'verdict.d12' 'pass' (Get-ItemVerdict -ResultLine (Get-ProbeResultLine $d12) -ExitCode 0 -TimedOut $false).Status
    Add-SelfCheck 'verdict.bad' 'fail' (Get-ItemVerdict -ResultLine (Get-ProbeResultLine $bad) -ExitCode 1 -TimedOut $false).Status
    Add-SelfCheck 'verdict.bad-reason' 'probe reported fail=2' (Get-ItemVerdict -ResultLine (Get-ProbeResultLine $bad) -ExitCode 1 -TimedOut $false).Reason
    Add-SelfCheck 'verdict.no-result' 'fail' (Get-ItemVerdict -ResultLine '' -ExitCode 4 -TimedOut $false).Status
    Add-SelfCheck 'verdict.timeout' 'fail' (Get-ItemVerdict -ResultLine (Get-ProbeResultLine $d9) -ExitCode -1 -TimedOut $true).Status
    Add-SelfCheck 'verdict.skip' 'skip' (Get-ItemVerdict -ResultLine '' -ExitCode $null -TimedOut $false -SkipReason 'no console user for session 1').Status
    Add-SelfCheck 'verdict.skip-reason' 'no console user for session 1' (Get-ItemVerdict -ResultLine '' -ExitCode $null -TimedOut $false -SkipReason 'no console user for session 1').Reason

    Add-SelfCheck 'x8.exit-0' 0 (Get-X8ExitCode @('probe line', 'X8RUN1_EXIT_0'))
    Add-SelfCheck 'x8.exit-4' 4 (Get-X8ExitCode @('X8RUN1_EXIT_4'))
    Add-SelfCheck 'x8.exit-none' '' (Get-X8ExitCode @('no exit line'))

    $table = Get-On12Items
    Add-SelfCheck 'items.count' 11 $table.Count
    Add-SelfCheck 'items.session1-count' 9 @($table | Where-Object { $_.Session1 }).Count
    Add-SelfCheck 'items.visible-count' 7 @($table | Where-Object { $_.Visible }).Count
    $nine = $table | Where-Object { $_.Name -eq '9on12' } | Select-Object -First 1
    $nineShare = $table | Where-Object { $_.Name -eq '9on12share' } | Select-Object -First 1
    Add-SelfCheck 'items.9on12-session1' $true $nine.Session1
    Add-SelfCheck 'items.9on12-not-visible' $false $nine.Visible
    Add-SelfCheck 'items.9on12share-session1' $true $nineShare.Session1
    Add-SelfCheck 'items.9on12share-not-visible' $false $nineShare.Visible
    $arm = Resolve-On12Selection -Table $table -Names @() -Arch 'arm64'
    Add-SelfCheck 'select.arm64-all' 11 $arm.Rows.Count
    Add-SelfCheck 'select.arm64-skips' 0 @($arm.Rows | Where-Object { $_.Skip }).Count
    $x86 = Resolve-On12Selection -Table $table -Names @() -Arch 'x86'
    Add-SelfCheck 'select.x86-runs' 2 @($x86.Rows | Where-Object { -not $_.Skip }).Count
    Add-SelfCheck 'select.x86-skips' 9 @($x86.Rows | Where-Object { $_.Skip }).Count
    # x86 只运行的两项都在会话 1：核对选中的项与拼出的命令行都指向 x86 探针。
    $x86two = Resolve-On12Selection -Table $table -Names @('9on12', '9on12share') -Arch 'x86'
    Add-SelfCheck 'select.x86-two-runs' 2 @($x86two.Rows | Where-Object { -not $_.Skip }).Count
    Add-SelfCheck 'select.x86-two-session1' 2 @($x86two.Rows | Where-Object { -not $_.Skip -and $_.Item.Session1 }).Count
    $x86cmd = Get-Session1Command -X8Run1 'C:\rock5t\tmp\x8\x8-run1.ps1' -Name 'on12run-x86-9on12' `
        -Probe 'C:\rock5t\tmp\probe-x86\d3d9probe.exe' -ProbeArgs '-9on12' -SetEnv @('RK_D3D12=1', 'RK_D3D12_LEVEL=11_0') -TimeoutSec 300
    Add-SelfCheck 'x86.session1-probe' $true ($x86cmd -like "*-Probe 'C:\rock5t\tmp\probe-x86\d3d9probe.exe'*")
    Add-SelfCheck 'x86.session1-args' $true ($x86cmd -like "*-ProbeArgs '-9on12'*")
    $two = Resolve-On12Selection -Table $table -Names @('on12', '9on12share') -Arch 'arm64'
    Add-SelfCheck 'select.named' 2 $two.Rows.Count
    Add-SelfCheck 'select.named-second' '9on12share' $two.Rows[1].Item.Name
    $typo = Resolve-On12Selection -Table $table -Names @('on12x') -Arch 'arm64'
    Add-SelfCheck 'select.unknown' 'on12x' ($typo.Unknown -join ',')

    $line = Add-RunResult -Name 'sample' -Status 'fail' -ResultLine 'RESULT pass=6 fail=2 exit=1' -Stubs 'pfnA:1' -RejectCount 1 -Log 'd3d12umd-1.log' -Reason 'probe reported fail=2'
    Add-SelfCheck 'result-line.fields' $true ($line -match '^RESULT sample fail result="RESULT pass=6 fail=2 exit=1" stubs=pfnA:1 rejects=1 log=d3d12umd-1\.log reason="probe reported fail=2"$')
    $script:results.Clear()

    # 会话 1 的命令行：-SetEnv 的逗号列表必须原样留下，由子进程的表达式拆成两个元素；
    # -ProbeArgs 带空格时留在单引号里。
    $cmd = Get-Session1Command -X8Run1 'C:\rock5t\tmp\x8\x8-run1.ps1' -Name 'on12run-arm64-9on12clear' `
        -Probe 'C:\rock5t\tmp\d3d9probe.exe' -ProbeArgs '-9on12 -clear' -SetEnv @('RK_D3D12=1', 'RK_D3D12_LEVEL=11_0') -TimeoutSec 300
    Add-SelfCheck 'session1.setenv' $true ($cmd -match '-SetEnv RK_D3D12=1,RK_D3D12_LEVEL=11_0')
    Add-SelfCheck 'session1.probe-args' $true ($cmd -match "-ProbeArgs '-9on12 -clear'")
    Add-SelfCheck 'session1.quoted-name' $true ($cmd -match "-Name 'on12run-arm64-9on12clear'")
    Add-SelfCheck 'quote.single' "'it''s'" (ConvertTo-SingleQuoted "it's")

    foreach ($c in $script:checks) {
        if ($c.Ok) { "SELFTEST $($c.Name) PASS" } else { "SELFTEST $($c.Name) FAIL want=$($c.Want) got=$($c.Got)" }
    }
    $badCount = @($script:checks | Where-Object { -not $_.Ok }).Count
    $script:selfTestCode = $(if ($badCount -eq 0) { 0 } else { 1 })
    if ($badCount -eq 0) { 'SELFTEST PASS' } else { "SELFTEST FAIL checks=$($script:checks.Count) fail=$badCount" }
}

# ---- 运行 ----

# 读日志文件，与驱动共享读：驱动仍持有文件时也能读。读不到时回空数组。
function Get-SharedTextLines {
    param([string]$Path)
    try {
        $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
        $sr = [IO.StreamReader]::new($fs)
        $t = $sr.ReadToEnd()
        $sr.Close()
        return @($t -split "`r?`n" | Where-Object { $_ -ne '' })
    } catch {
        return @()
    }
}

# 会话 0 的一项：直接起进程，到点杀。探针的进程号用来定位它的驱动日志。
function Invoke-DirectRun {
    param([string]$Exe, [string]$Arguments, [int]$TimeoutSec, [string]$OutFile, [string]$ErrFile)
    $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -NoNewWindow -PassThru `
        -RedirectStandardOutput $OutFile -RedirectStandardError $ErrFile
    $timedOut = $false
    if (-not $p.WaitForExit($TimeoutSec * 1000)) {
        $timedOut = $true
        try { $p.Kill($true) } catch { }
        $p.WaitForExit()
    }
    [pscustomobject]@{
        TimedOut = $timedOut
        ExitCode = $(if ($timedOut) { -1 } else { $p.ExitCode })
        ProcessId = $p.Id
        Lines = @(if (Test-Path -LiteralPath $OutFile) { Get-SharedTextLines $OutFile } else { @() })
    }
}

# 会话 1 的一项：交给 x8-run1.ps1，它的输出文件带探针原文与 X8RUN1_EXIT_<码>。
# 环境变量经 -Command 的表达式形式传：-SetEnv 的逗号列表只在表达式里拆成多个元素；
# pwsh -File 既不接受重复的 -SetEnv，也不按逗号拆。不直接调用 x8-run1.ps1，因为它的
# exit 会结束本脚本。
function ConvertTo-SingleQuoted {
    param([string]$Text)
    "'" + ($Text -replace "'", "''") + "'"
}

# 会话 1 的 pwsh 子进程要执行的命令行。单独成函数以便 -SelfTest 核对引号与 -SetEnv 的写法。
function Get-Session1Command {
    param([string]$X8Run1, [string]$Name, [string]$Probe, [string]$ProbeArgs, [string[]]$SetEnv, [int]$TimeoutSec)
    $cmd = '& ' + (ConvertTo-SingleQuoted $X8Run1) + ' -Name ' + (ConvertTo-SingleQuoted $Name) +
        ' -Probe ' + (ConvertTo-SingleQuoted $Probe) + ' -ProbeArgs ' + (ConvertTo-SingleQuoted $ProbeArgs) +
        " -HardTimeoutSec $TimeoutSec -NoKmd"
    if ($SetEnv -and $SetEnv.Count) { $cmd += ' -SetEnv ' + ($SetEnv -join ',') }
    return $cmd
}

function Invoke-Session1Run {
    param([string]$X8Run1, [string]$Name, [string]$Probe, [string]$ProbeArgs, [string[]]$SetEnv,
        [int]$TimeoutSec, [string]$X8Log, [string]$OutFile)
    Remove-Item -LiteralPath $OutFile -Force -ErrorAction SilentlyContinue
    $cmd = Get-Session1Command -X8Run1 $X8Run1 -Name $Name -Probe $Probe -ProbeArgs $ProbeArgs -SetEnv $SetEnv -TimeoutSec $TimeoutSec
    & (Join-Path $PSHOME 'pwsh.exe') -NoProfile -Command $cmd *> $X8Log
    $x8Lines = @(if (Test-Path -LiteralPath $X8Log) { Get-SharedTextLines $X8Log } else { @() })
    $probeLines = @(if (Test-Path -LiteralPath $OutFile) { Get-SharedTextLines $OutFile } else { @() })
    [pscustomobject]@{
        X8Lines = $x8Lines
        ProbeLines = $probeLines
        ExitCode = (Get-X8ExitCode $probeLines)
    }
}

# 本次运行新出现的驱动日志。按修改时间取运行期间写过的日志（会话 1 的进程号由计划任务
# 分配的 cmd 决定，调用方拿不到；D3D9On12 的共享一项另有子进程，也需要一并取）；
# 给了进程号时另外补上它自己那一份。
function Get-D3d12LogFiles {
    param([string]$LogDir, [datetime]$Since, [int]$ProcessId = 0)
    $list = [Collections.Generic.List[object]]::new()
    $seen = [Collections.Generic.HashSet[string]]::new()
    $cut = $Since.AddSeconds(-1)
    foreach ($f in @(Get-ChildItem -LiteralPath $LogDir -Filter 'd3d12umd-*.log' -File -ErrorAction SilentlyContinue |
            Where-Object { $_.LastWriteTime -ge $cut } | Sort-Object LastWriteTime)) {
        if ($seen.Add($f.FullName)) { $list.Add($f) }
    }
    if ($ProcessId -gt 0) {
        $p = Join-Path $LogDir "d3d12umd-$ProcessId.log"
        if ((Test-Path -LiteralPath $p) -and $seen.Add($p)) { $list.Add((Get-Item -LiteralPath $p)) }
    }
    return $list.ToArray()
}

# ---- 主流程 ----

if ($SelfTest) {
    Invoke-SelfTest
    exit $script:selfTestCode
}

$table = Get-On12Items
$names = @($Item | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$sel = Resolve-On12Selection -Table $table -Names $names -Arch $Arch
if ($sel.Unknown.Count) {
    "ON12-RUN: unknown item(s): $($sel.Unknown -join ', ')"
    "ON12-RUN: items are: $(($table | ForEach-Object { $_.Name }) -join ', ')"
    exit 64
}

if (-not $OutDir) { $OutDir = Join-Path 'C:\rock5t\tmp' "on12-run-$Arch" }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$probeRoot = Resolve-ProbeDir -Base $ProbeDir -Arch $Arch
"ON12-RUN: arch $Arch probes $probeRoot"
"ON12-RUN: out $OutDir"

# -Verbose 是公共参数：给了就按它的存在与否决定详细日志开关文件，不改动 VerbosePreference 之外的设置。
$verboseOn = $PSBoundParameters.ContainsKey('Verbose')
$oldEnv = @{}
foreach ($n in @('RK_D3D12', 'RK_D3D12_LEVEL')) {
    $oldEnv[$n] = [Environment]::GetEnvironmentVariable($n, 'Process')
}
$env:RK_D3D12 = '1'
$env:RK_D3D12_LEVEL = '11_0'
$setEnv = @('RK_D3D12=1', 'RK_D3D12_LEVEL=11_0')
$lastVisibleEnd = $null

try {
    if ($verboseOn) {
        New-Item -ItemType Directory -Force (Split-Path -Parent $VerboseFile) | Out-Null
        New-Item -ItemType File -Force $VerboseFile | Out-Null
        "ON12-RUN: verbose on ($VerboseFile)"
    }

    foreach ($row in $sel.Rows) {
        $it = $row.Item
        if ($row.Skip) {
            Add-RunResult -Name $it.Name -Status 'skip' -Reason $row.Skip
            continue
        }
        $exe = Join-Path $probeRoot ($it.Exe + '.exe')
        if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
            Add-RunResult -Name $it.Name -Status 'fail' -Reason "not found: $exe"
            continue
        }
        $started = Get-Date
        $stdout = Join-Path $OutDir ($it.Name + '.txt')
        $stderr = Join-Path $OutDir ($it.Name + '.err.txt')
        $resultLine = $null
        $exit = $null
        $timedOut = $false
        $skipReason = ''
        $logs = @()
        if ($it.Session1) {
            if (-not (Test-Path -LiteralPath $X8Run1 -PathType Leaf)) {
                Add-RunResult -Name $it.Name -Status 'skip' -Reason "not found: $X8Run1"
                continue
            }
            # 可见画面的项相邻两幅之间至少 2 秒：每一项都换一幅画面，间隔让上一幅保持住、
            # 也让读日志的人分得清。不出窗口的项没有画面可保持，不等待。
            if ($it.Visible -and $null -ne $lastVisibleEnd) {
                $gap = ((Get-Date) - $lastVisibleEnd).TotalSeconds
                if ($gap -lt 2) { Start-Sleep -Milliseconds ([int]((2 - $gap) * 1000)) }
            }
            $x8Out = Join-Path 'C:\rock5t\tmp\x8\out' "on12run-$Arch-$($it.Name).txt"
            $r = Invoke-Session1Run -X8Run1 $X8Run1 -Name "on12run-$Arch-$($it.Name)" -Probe $exe `
                -ProbeArgs $it.Args -SetEnv $setEnv -TimeoutSec $TimeoutSec `
                -X8Log (Join-Path $OutDir ($it.Name + '-x8run1.txt')) -OutFile $x8Out
            if (Test-Path -LiteralPath $x8Out) {
                Copy-Item -LiteralPath $x8Out -Destination $stdout -Force -ErrorAction SilentlyContinue
            }
            $resultLine = Get-ProbeResultLine $r.ProbeLines
            $exit = $r.ExitCode
            $x8Text = $r.X8Lines -join "`n"
            if ($x8Text -match 'NO CONSOLE USER') {
                $skipReason = 'no console user for session 1'
            } elseif ($x8Text -match 'HARD TIMEOUT') {
                $timedOut = $true
            }
            $logs = Get-D3d12LogFiles -LogDir $LogDir -Since $started
            if ($it.Visible) { $lastVisibleEnd = Get-Date }
        } else {
            $r = Invoke-DirectRun -Exe $exe -Arguments $it.Args -TimeoutSec $TimeoutSec -OutFile $stdout -ErrFile $stderr
            $resultLine = Get-ProbeResultLine $r.Lines
            $exit = $r.ExitCode
            $timedOut = $r.TimedOut
            $logs = Get-D3d12LogFiles -LogDir $LogDir -Since $started -ProcessId $r.ProcessId
        }

        # 日志合起来抽：同一个进程通常只有一份，会话 1 的按时间挑不到多份。
        $logLines = [Collections.Generic.List[string]]::new()
        $logNames = [Collections.Generic.List[string]]::new()
        foreach ($f in $logs) {
            foreach ($l in (Get-SharedTextLines $f.FullName)) { $logLines.Add($l) }
            Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $OutDir ($it.Name + '-' + $f.Name)) -Force `
                -ErrorAction SilentlyContinue
            $logNames.Add($f.Name)
        }
        $stubs = '-'
        $rejectCount = '-'
        if ($logLines.Count) {
            $stubs = Format-StubCounts (Get-StubCounts $logLines.ToArray())
            $rejects = @(Get-RejectLines $logLines.ToArray())
            $rejectCount = $rejects.Count
            $heap = Get-DescriptorHeapLine $logLines.ToArray()
            if ($heap) { "ON12-RUN: $($it.Name) $heap" }
            foreach ($l in @($rejects | Select-Object -First 10)) { "ON12-RUN: $($it.Name) reject: $l" }
        }

        $v = Get-ItemVerdict -ResultLine $resultLine -ExitCode $exit -TimedOut $timedOut -SkipReason $skipReason -Timeout $TimeoutSec
        $logField = $(if ($logNames.Count) { $logNames -join ';' } else { 'none' })
        Add-RunResult -Name $it.Name -Status $v.Status -ResultLine $resultLine -Stubs $stubs `
            -RejectCount $rejectCount -Log $logField -Reason $v.Reason
    }
} finally {
    if ($verboseOn) { Remove-Item -LiteralPath $VerboseFile -Force -ErrorAction SilentlyContinue }
    foreach ($n in $oldEnv.Keys) {
        [Environment]::SetEnvironmentVariable($n, $oldEnv[$n], 'Process')
    }
}

# ---- 汇总 ----
$pass = @($script:results | Where-Object { $_.Status -eq 'pass' }).Count
$fail = @($script:results | Where-Object { $_.Status -eq 'fail' }).Count
$skip = @($script:results | Where-Object { $_.Status -eq 'skip' }).Count
$code = $(if ($fail -gt 0) { 1 } else { 0 })
# 末行留给汇总行：读日志的人按末行判成败。存放位置的说明写在它前面。
"ON12-RUN: probe output and driver logs in $OutDir"
"RESULT on12-run pass=$pass fail=$fail skip=$skip"
exit $code
