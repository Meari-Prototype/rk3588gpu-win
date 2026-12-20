# hv-boot.ps1：用一次性启动项开一次虚拟机监控程序，这次启动之后自动回到原启动项。
# 子命令：status、prepare、arm、disarm、cleanup。
# 每一步写之前先读启动项存储、写之后再读核对；读不到或对不上就打 FAIL <步骤> <原因>，退出码 1。
# 不改固件的启动项（{fwbootmgr}），也不启停 Hyper-V 组件。
# {current} 在探针那次开机里指的是探针启动项自己，原启动项变成 {default}。
# 所以状态文件记原启动项的 GUID（originalId），prepare、arm、status、cleanup 读写原启动项都用它，
# 不用 {current}。标识符靠 /enum ... /v 打成真实 GUID。
# status 只读：组件已启用而原启动项的 hypervisorlaunchtype 不是 Off 时多打一行 HVBOOT warn，
# 说明下次开机会打开虚拟机监控程序（组件安装会把启动项改回 Auto，开发板实测）。
# 用法：
#   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status
#   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 prepare
#   pwsh -NoProfile -File tools\board\hv-boot.ps1 -WhatIf arm
#   pwsh -NoProfile -File tools\board\hv-boot.ps1 status -StateFile tmp\state.json -BcdeditCommand tools\test\virt\fake-bcdedit.ps1
# 每个子命令做什么、状态文件的字段、每个核对点与 -WhatIf 的行为见
# docs\virtualization\platform\hv-boot\reference.md；启动失败时怎么恢复见同目录 troubleshooting.md。
# 文档：TST-HLP-SCRPT
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Position = 0)]
    [ValidateSet('status', 'prepare', 'arm', 'disarm', 'cleanup')]
    [string]$Command = 'status',
    [switch]$WhatIf,
    # 状态文件记原启动项的 GUID 与它的 hypervisorlaunchtype 原值
    [string]$StateFile = 'C:\rock5t\virt\hv-boot-state.json',
    # 自测注入假实现用；空表示调本机的 bcdedit.exe
    [string]$BcdeditCommand = '',
    # 只给自测用：代替 Win32_OptionalFeature 的组件状态，保证自测不依赖本机装没装 Hyper-V。
    # 空表示查系统。
    [ValidateSet('', 'enabled', 'disabled', 'absent', 'unknown')]
    [string]$FeatureState = ''
)
$ErrorActionPreference = 'Stop'

$CurrentId = '{current}'
$BootMgrId = '{bootmgr}'
$ProbeDescription = 'rk-hv-probe'                 # 自己建的启动项只按这个描述值找
$LaunchTypes = @('Off', 'Auto', 'Detect')         # hypervisorlaunchtype 的三个取值，不随系统语言变化
# 真实 GUID 的形状。bcdedit /enum ... /v 把标识符打成这个形状；不加 /v 时是 {current} 这类别名。
# /v 的作用见 bcdedit 文档："Specifying /v as a command-line option displays all identifiers in full"
# [网页: https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/bcdedit]
# 没有取到 /v 的输出原文，这条按文档当推断 [推断]。
$GuidPattern = '^\{[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\}$'

# ---- 输出与停下 -------------------------------------------------------------------------------------------------------
# 程序输出一律英文：经 ssh 传回的中文会乱码，自测也要能逐行比对。
function Write-Row([string]$Text) { [Console]::WriteLine($Text) }
function Stop-Fail([string]$Step, [string]$Reason) {
    Write-Row "FAIL $Step $Reason"
    exit 1
}
# 写前读、写后读都要用：核对读到的值与期望值，对不上就停下。
function Check-Value([string]$Step, [string]$Name, [string]$Actual, [string]$Expected) {
    if ($Actual -cne $Expected) { Stop-Fail $Step "$Name=$Actual expected=$Expected" }
    Write-Row "CHECK $Name=$Actual ok"
}
# GUID 的大小写取决于 bcdedit 怎么写：同一个启动项在两次查询里可能一大一小。GUID 的取值不区分大小写。
function Check-Guid([string]$Step, [string]$Name, [string]$Actual, [string]$Expected) {
    if ($Actual -ine $Expected) { Stop-Fail $Step "$Name=$Actual expected=$Expected" }
    Write-Row "CHECK $Name=$Actual ok"
}
# 标识符是不是真实 GUID。别名 {current} 一类不算：/v 没生效时读到的就是别名，记下来没有意义。
function Test-Guid([string]$Text) { "$Text" -match $GuidPattern }

# ---- bcdedit 包装 -----------------------------------------------------------------------------------------------------
# 所有启动项读写都经这个函数。真实运行时调 bcdedit.exe；自测用 -BcdeditCommand 换成假实现
# （tools\test\virt\fake-bcdedit.ps1），这样自测能模拟启动项存储而不碰本机的 BCD。
# -WhatIf 只打印将执行的命令，不执行。
function Invoke-Bcdedit {
    param([string[]]$Arguments)
    $exe = if ($BcdeditCommand) { $BcdeditCommand } else { 'bcdedit.exe' }
    $text = "$exe $($Arguments -join ' ')"
    if ($WhatIf) {
        Write-Row "WHATIF $text"
        return [pscustomobject]@{ Code = 0; Lines = @() }
    }
    Write-Row "RUN $text"
    try {
        $lines = @(& $exe @Arguments 2>&1 | ForEach-Object { "$_" })
        $code = [int]$LASTEXITCODE
    } catch {
        # 调用本身失败（命令不存在一类）：只说异常类型，不带本地化的错误文字。
        return [pscustomobject]@{ Code = -1; Lines = @("type=$($_.Exception.GetType().Name)") }
    }
    [pscustomobject]@{ Code = $code; Lines = $lines }
}

# ---- 读启动项 ---------------------------------------------------------------------------------------------------------
# bcdedit 的字段名会被本地化：标识符取每个 "-----" 分隔线后的第一行，其余只按值匹配。
# 做法同 tools\board\virt-probe.ps1：标识符取每个 "-----" 分隔线后的第一行，其余只按值匹配。
function ConvertFrom-BcdOutput([string[]]$Lines) {
    $entries = [Collections.Generic.List[object]]::new()
    $id = $null
    $body = $null
    $afterSep = $false
    foreach ($line in @($Lines)) {
        if ($line -match '^-{3,}\s*$') {
            if ($null -ne $id) {
                $entries.Add([pscustomobject]@{ Id = $id; Elements = (Get-BcdElements $body) })
            }
            $afterSep = $true
            $id = $null
            $body = $null
            continue
        }
        if ($afterSep) {
            if ($line -match '(\{[^}]+\})\s*$') {
                $id = $Matches[1]
                $body = [Collections.Generic.List[string]]::new()
            }
            $afterSep = $false
            continue
        }
        if ($null -ne $body) { $body.Add($line) }
    }
    if ($null -ne $id) { $entries.Add([pscustomobject]@{ Id = $id; Elements = (Get-BcdElements $body) }) }
    $entries.ToArray()
}
# 一个块里的元素：名字在第一列、值与名字之间至少两个空格；后续行缩进，是同一个元素的下一个值
# （displayorder 有多项时这样换行）。
function Get-BcdElements([string[]]$Lines) {
    $h = [ordered]@{}
    $name = $null
    foreach ($line in @($Lines)) {
        if ($line -match '^\s*(\S+)\s{2,}(\S.*?)\s*$') {
            $name = $Matches[1]
            $h[$name] = @($Matches[2])
            continue
        }
        if ($null -ne $name -and $line -match '^\s{2,}(\S.*?)\s*$') {
            $h[$name] += $Matches[1]
            continue
        }
        $name = $null
    }
    $h
}
# 元素名是 BCD 的元素标识（hypervisorlaunchtype、displayorder、bootsequence），不随系统语言变化。
function Get-BcdValues($Entry, [string]$Name) {
    if ($null -eq $Entry) { return @() }
    foreach ($k in @($Entry.Elements.Keys)) {
        if ($k -ieq $Name) { return @($Entry.Elements[$k]) }
    }
    @()
}
# 启动项的 hypervisorlaunchtype 取值。没有这个元素时看能不能按值兜底：Off、Auto、Detect
# 三个词不随系统语言变化。都取不到写 none；没有这个启动项写 no-entry。
function Get-LaunchType($Entry) {
    if ($null -eq $Entry) { return 'no-entry' }
    $v = @(Get-BcdValues $Entry 'hypervisorlaunchtype')
    if ($v.Count -gt 0) { return "$($v[0])" }
    $found = [Collections.Generic.List[string]]::new()
    foreach ($vals in $Entry.Elements.Values) {
        foreach ($x in @($vals)) {
            if ($LaunchTypes -contains $x -and -not $found.Contains($x)) { $found.Add($x) }
        }
    }
    if ($found.Count -eq 1) { return $found[0] }
    'none'
}
# 只按值匹配：元素名会被本地化，所以任何元素的取值等于 Text 就算，做法同 tools\board\virt-probe.ps1 的 Test-BcdDescription。
function Test-EntryDescription($Entry, [string]$Text) {
    if ($null -eq $Entry) { return $false }
    foreach ($vals in $Entry.Elements.Values) {
        foreach ($v in @($vals)) {
            if ($v -eq $Text) { return $true }
        }
    }
    $false
}
# 按标识符在全部项里找一项（不区分大小写），找不到给 $null。要按状态文件里的 originalId 读写，
# 而从探针项开机时 {current} 是探针项，只能按 GUID 找原启动项。
function Get-StoreEntry($Store, [string]$Id) {
    if (-not $Id -or $null -eq $Store -or $null -eq $Store.All) { return $null }
    $hit = @(@($Store.All) | Where-Object { "$($_.Id)" -ieq $Id })
    if ($hit.Count -eq 0) { return $null }
    $hit[0]
}
# 这次开机用的是哪一项：探针项（描述 rk-hv-probe）、原启动项（{bootmgr} 的 default），还是别的。
# 从探针项开机时 {current} 就是探针项，原启动项变成 {default}（开发板实测：{default} 那项是 Windows 11、
# {current} 那项是 rk-hv-probe）。
function Get-BootSource($Store) {
    if ($null -eq $Store.Current -or -not "$($Store.Current.Id)") { return 'unknown' }
    $id = "$($Store.Current.Id)"
    foreach ($p in @($Store.Probe)) {
        if ("$($p.Id)" -ieq $id) { return 'probe' }
    }
    if ($Store.DefaultId -and $id -ieq $Store.DefaultId) { return 'original' }
    'other'
}
# 读一次启动项存储。原因只写退出码：不是管理员时 bcdedit 拒绝执行，错误文字是本地化的。
# 三次都加 /v：标识符要打成真实 GUID，才比得出当前项与原启动项是不是同一项。
# 只有 /enum all 与 /enum {bootmgr} 失败才算整份读不到：原启动项、探针项、一次性启动项都靠这两份。
# /enum {current} 失败时不算读不到：cleanup 删掉本次开机项之后它就解析不到了，
# 而它只用来判这次开机用的是哪一项 [推断: 删掉本次开机的项之后 {current} 还能不能解析没有板上原文]。
function Get-BootStore {
    $r = [pscustomobject]@{
        Ok = $false; Reason = ''; Current = $null; CurrentLaunch = 'no-entry'; CurrentReason = ''
        DefaultId = ''; Default = $null; All = @(); BootSource = 'unknown'
        Probe = @(); BootSequence = 'none'; DisplayOrder = @()
    }
    $c = Invoke-Bcdedit @('/enum', $CurrentId, '/v')
    $currentOk = ($c.Code -eq 0)
    if (-not $currentOk) { $r.CurrentReason = "exit=$($c.Code)" }
    $a = Invoke-Bcdedit @('/enum', 'all', '/v')
    if ($a.Code -ne 0) { $r.Reason = "exit=$($a.Code)"; return $r }
    $b = Invoke-Bcdedit @('/enum', $BootMgrId, '/v')
    if ($b.Code -ne 0) { $r.Reason = "exit=$($b.Code)"; return $r }
    $all = @(ConvertFrom-BcdOutput $a.Lines)
    $bm = @(ConvertFrom-BcdOutput $b.Lines)
    $r.All = $all
    if ($currentOk) {
        $cur = @(ConvertFrom-BcdOutput $c.Lines)
        $r.Current = if ($cur.Count -gt 0) { $cur[0] } else { $null }
        $r.CurrentLaunch = Get-LaunchType $r.Current
    } else {
        $r.Current = $null
        $r.CurrentLaunch = 'unreadable'
    }
    $r.Probe = @($all | Where-Object { Test-EntryDescription $_ $ProbeDescription })
    $mgr = if ($bm.Count -gt 0) { $bm[0] } else { $null }
    $seq = @(Get-BcdValues $mgr 'bootsequence')
    $r.BootSequence = if ($seq.Count -gt 0) { "$($seq[0])" } else { 'none' }
    $r.DisplayOrder = @(Get-BcdValues $mgr 'displayorder')
    # 原启动项 = {bootmgr} 的 default 指的那一项。
    $def = @(Get-BcdValues $mgr 'default')
    $r.DefaultId = if ($def.Count -gt 0) { "$($def[0])" } else { '' }
    $r.Default = Get-StoreEntry $r $r.DefaultId
    $r.BootSource = Get-BootSource $r
    $r.Ok = $true
    $r
}
# 写之后必须再读一次：读不到就停下，不拿上一次的结果当核对依据。
function Get-VerifiedStore([string]$Step) {
    $s = Get-BootStore
    if (-not $s.Ok) { Stop-Fail $Step "store unreadable $($s.Reason)" }
    $s
}

# ---- 状态文件 ---------------------------------------------------------------------------------------------------------
# version 2 记原启动项的标识符（originalId，真实 GUID）与它的 hypervisorlaunchtype 原值。
# version 1 没有 originalId（它记的是 {current} 这个别名），读的时候按 {bootmgr} 的 default 认原启动项：
# 开发板上已有的状态文件是 version 1，直接判失败会让 cleanup 无法进行，要人工删文件。
# originalLaunchType 写 "none" 表示本就没有这个值，cleanup 时删掉这个值，不写 Off。
function Read-StateFile {
    if (-not (Test-Path -LiteralPath $StateFile)) { return $null }
    try {
        $o = Get-Content -LiteralPath $StateFile -Raw | ConvertFrom-Json
    } catch {
        Stop-Fail 'state-file' "unreadable $StateFile type=$($_.Exception.GetType().Name)"
    }
    $version = "$($o.version)"
    if ($version -cnotin @('1', '2')) {
        $shown = if ($version) { $version } else { 'none' }
        Stop-Fail 'state-file' "version=$shown expected=1 or 2"
    }
    $orig = "$($o.originalLaunchType)"
    if (@('none', 'Off', 'Auto', 'Detect') -cnotcontains $orig) {
        Stop-Fail 'state-file' "originalLaunchType=$orig in $StateFile"
    }
    $id = ''
    if ($version -eq '2') {
        $id = if ("$($o.originalId)") { "$($o.originalId)" } else { 'none' }
        if (-not (Test-Guid $id)) { Stop-Fail 'state-file' "originalId=$id in $StateFile" }
    }
    [pscustomobject]@{ Id = $id; Version = [int]$version; LaunchType = $orig }
}
# 原启动项的标识符，按状态文件的版本定：version 2 用记下来的 originalId；
# version 1 没有 originalId，用 {bootmgr} 的 default 那一项，并打一行说明是从哪里取的。
# 每次运行只调一次，所以这一行只打一次。
function Get-OriginalIdForState($Store, $State) {
    if ($State.Version -eq 2) { return $State.Id }
    $id = "$($Store.DefaultId)"
    if (-not (Test-Guid $id)) { Stop-Fail 'state-file' 'version=1 original-id=none' }
    Write-Row "INFO state-file version=1 original-id=$id from=bootmgr-default"
    $id
}
# 状态文件的现状，status 用。读不出来只写 unreadable，不因此退出码非 0。
function Get-StateText {
    if (-not (Test-Path -LiteralPath $StateFile)) { return 'state-file missing' }
    try {
        $o = Get-Content -LiteralPath $StateFile -Raw | ConvertFrom-Json
        # 时间按固定格式写：ConvertFrom-Json 把它变成 DateTime，ToString 的格式随系统区域变化。
        $updated = if ($o.updated -is [datetime]) { $o.updated.ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ') } else { "$($o.updated)" }
        $id = if ("$($o.originalId)") { "$($o.originalId)" } else { 'none' }
        $version = if ("$($o.version)") { "$($o.version)" } else { 'none' }
        "state-file original=$($o.originalLaunchType) id=$id version=$version updated=$updated"
    } catch {
        'state-file unreadable'
    }
}
function Write-StateFile([string]$OriginalId, [string]$Original) {
    $body = [ordered]@{
        version            = 2
        updated            = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
        originalId         = $OriginalId
        originalLaunchType = $Original
        probeDescription   = $ProbeDescription
    }
    $text = ($body | ConvertTo-Json) + "`n"
    # 建目录与写文件都会抛异常。$ErrorActionPreference 是 Stop，异常会直接终止进程，末行就成了异常文字，
    # 不是 FAIL；所以包在这里，失败时按统一的 FAIL 行停下。原因只说异常类型，错误文字随系统语言变化。
    try {
        $dir = Split-Path -Parent $StateFile
        if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
        [IO.File]::WriteAllText($StateFile, $text, [Text.UTF8Encoding]::new($false))
    } catch {
        # [IO.File] 的方法抛出的异常被 PowerShell 包成 MethodInvocationException，真正的原因在内层异常，两个都写。
        $e = $_.Exception
        $type = if ($e.InnerException) { "$($e.GetType().Name) inner=$($e.InnerException.GetType().Name)" } else { $e.GetType().Name }
        Stop-Fail 'prepare-state' "write failed $StateFile type=$type"
    }
    if (-not (Test-Path -LiteralPath $StateFile)) { Stop-Fail 'prepare-state' "write failed $StateFile" }
    Write-Row "STATE original=$Original id=$OriginalId file=$StateFile"
}

# ---- Hyper-V 组件状态 -------------------------------------------------------------------------------------------------
# 三个组件名与 tools\board\virt-probe.ps1 的 Invoke-ProbeFeatures 相同，InstallState：1 启用、2 停用、3 不存在。
# 组件状态只用来给 status 加警告，读失败一律当 unknown：命令不存在或 CIM 查询失败时不能崩。
$HyperVFeatures = @('Microsoft-Hyper-V-All', 'Microsoft-Hyper-V', 'Microsoft-Hyper-V-Hypervisor')
function Get-HyperVFeatureState {
    if ($FeatureState) { return $FeatureState }
    try {
        $cim = @(Get-CimInstance -ClassName Win32_OptionalFeature -ErrorAction Stop)
    } catch {
        return 'unknown'
    }
    $states = [Collections.Generic.List[int]]::new()
    foreach ($n in $HyperVFeatures) {
        $f = @($cim | Where-Object { $_.Name -eq $n } | Select-Object -First 1)
        if ($f.Count -gt 0) { $states.Add([int]$f[0].InstallState) }
    }
    if ($states.Count -eq 0) { return 'absent' }
    if (@($states | Where-Object { $_ -eq 1 }).Count -gt 0) { return 'enabled' }
    if (@($states | Where-Object { $_ -eq 2 }).Count -gt 0) { return 'disabled' }
    'absent'
}

# ---- status -----------------------------------------------------------------------------------------------------------
# 只读：打印这次开机用的是哪一项、当前项、原启动项、rk-hv-probe、{bootmgr} 的一次性启动项与状态文件的现状。
# 读不到时打 unreadable 与原因，退出码仍是 0（与探针一致）：这些行是诊断输出，不是失败。
# 警告按原启动项判：从探针项开机时 {current} 是 Auto，按它判会误报（开发板实测）。
# RESULT 把原启动项与当前项分开报：只写 current 一个名字会有两种含义。
function Invoke-Status {
    $s = Get-BootStore
    if (-not $s.Ok) {
        Write-Row "HVBOOT current id=none launchtype=unreadable $($s.Reason)"
        Write-Row 'HVBOOT probe entries=unreadable id=none launchtype=unreadable'
        Write-Row 'HVBOOT bootmgr bootsequence=unreadable'
        Write-Row "HVBOOT $(Get-StateText)"
        Write-Row 'RESULT original=unreadable current=unreadable probe=none bootsequence=unreadable from=unknown'
        return
    }
    $curLaunch = $s.CurrentLaunch
    $curId = if ($null -ne $s.Current -and "$($s.Current.Id)") { "$($s.Current.Id)" } else { 'none' }
    $origId = if ($s.DefaultId) { $s.DefaultId } else { 'none' }
    $origLaunch = if ($null -ne $s.Default) { Get-LaunchType $s.Default } else { 'none' }
    Write-Row "HVBOOT boot from=$($s.BootSource) current-id=$curId original-id=$origId"
    if ($curLaunch -eq 'unreadable') {
        # {current} 解析不到时只报这一行，其余照常：它只用来判这次开机用的是哪一项。
        Write-Row "HVBOOT current id=none launchtype=unreadable $($s.CurrentReason)"
    } else {
        Write-Row "HVBOOT current id=$curId launchtype=$curLaunch"
    }
    Write-Row "HVBOOT original id=$origId launchtype=$origLaunch"
    if ($s.Probe.Count -eq 0) {
        Write-Row 'HVBOOT probe entries=0 id=none launchtype=none'
    } else {
        foreach ($p in @($s.Probe)) {
            Write-Row "HVBOOT probe id=$($p.Id) launchtype=$(Get-LaunchType $p)"
        }
    }
    Write-Row "HVBOOT bootmgr bootsequence=$($s.BootSequence)"
    Write-Row "HVBOOT $(Get-StateText)"
    # version 1 的状态文件：原启动项按 {bootmgr} 的 default 认，这一行说明是从哪里取的。
    $st = Read-StateFile
    if ($null -ne $st) { [void](Get-OriginalIdForState $s $st) }
    # 原启动项找不到时不判：说不出下次开机会怎样，不打警告。组件状态为 unknown 时同样不打。
    if ($null -ne $s.Default -and $origLaunch -ne 'Off' -and (Get-HyperVFeatureState) -eq 'enabled') {
        Write-Row "HVBOOT warn next-boot=hypervisor original=$origLaunch feature=enabled"
    }
    $seq = if ($s.BootSequence -eq 'none') { 'none' } else { 'set' }
    Write-Row "RESULT original=$origLaunch current=$curLaunch probe=$($s.Probe.Count) bootsequence=$seq from=$($s.BootSource)"
}

# ---- prepare ----------------------------------------------------------------------------------------------------------
# 先把原启动项的标识符与原值记进状态文件，再把它设成 Off。顺序不能反：中途掉电时还能按记录恢复。
# 记的是 {current} 解析出来的 GUID：之后从探针项开机时 {current} 会变成探针项，只有 GUID 不变。
function Invoke-Prepare {
    if ($WhatIf) {
        Write-Row "WHATIF state-file $StateFile write"
        [void](Invoke-Bcdedit @('/set', '<original-guid>', 'hypervisorlaunchtype', 'Off'))
        return
    }
    $step = 'prepare'
    if (Test-Path -LiteralPath $StateFile) {
        Stop-Fail "$step-state" "state-file exists $StateFile, run cleanup first"
    }
    $s = Get-BootStore
    if (-not $s.Ok) { Stop-Fail "$step-read" "store unreadable $($s.Reason)" }
    if ($s.CurrentLaunch -eq 'no-entry') { Stop-Fail "$step-read" 'no current entry in the store' }
    # {current} 解析不到（cleanup 删掉本次开机项之后就是这样）：说不出是哪一个启动项，不能记。
    if ($s.CurrentLaunch -eq 'unreadable') {
        Stop-Fail "$step-read" "current-id=none reason=unreadable $($s.CurrentReason)"
    }
    $currentId = "$($s.Current.Id)"
    # /v 没生效时标识符还是 {current} 这类别名：记下来没有意义，先让人看 bcdedit 的版本。
    if (-not (Test-Guid $currentId)) { Stop-Fail "$step-read" "current-id=$currentId expected=guid" }
    # 从探针项开机时 {current} 是探针项：记下来会把原值记在探针项上，必须先 cleanup。
    if ($s.BootSource -eq 'probe') {
        Stop-Fail "$step-read" "boot-from=probe current-id=$currentId, run cleanup first"
    }
    $original = $s.CurrentLaunch
    Write-StateFile $currentId $original
    if ($original -ne 'Off') {
        $r = Invoke-Bcdedit @('/set', $currentId, 'hypervisorlaunchtype', 'Off')
        if ($r.Code -ne 0) { Stop-Fail "$step-set" "bcdedit exit=$($r.Code)" }
    }
    $s = Get-VerifiedStore "$step-verify"
    Check-Value "$step-verify" 'original-launchtype' (Get-LaunchType (Get-StoreEntry $s $currentId)) 'Off'
    Write-Row "DONE prepare original=$original id=$currentId original-launchtype=Off"
}

# ---- arm --------------------------------------------------------------------------------------------------------------
# 按状态文件里的 originalId 复制（或复用）rk-hv-probe 启动项，设 Auto，从显示顺序里去掉，设为一次性启动项。
# 五个前提写在开头核对里：状态文件在、这次不是从探针项开的机、原启动项是 Off
# （否则每次启动都会开虚拟机监控程序）、描述为 rk-hv-probe 的启动项不超过一个、
# 没有别人设的一次性启动项。
function Invoke-Arm {
    if ($WhatIf) {
        # -WhatIf 不读存储，所以这里按"尚未建启动项"打命令，GUID 用占位符。
        Write-Row 'NOTE whatif does not read the store, guids are placeholders'
        [void](Invoke-Bcdedit @('/copy', '<original-guid>', '/d', $ProbeDescription))
        [void](Invoke-Bcdedit @('/set', '<probe-guid>', 'hypervisorlaunchtype', 'Auto'))
        [void](Invoke-Bcdedit @('/displayorder', '<probe-guid>', '/remove'))
        [void](Invoke-Bcdedit @('/bootsequence', '<probe-guid>'))
        return
    }
    $step = 'arm'
    $st = Read-StateFile
    if ($null -eq $st) {
        Stop-Fail "$step-state" "state-file missing $StateFile, run prepare first"
    }
    $s = Get-BootStore
    if (-not $s.Ok) { Stop-Fail "$step-read" "store unreadable $($s.Reason)" }
    # 原启动项的标识符：version 2 用状态文件记的，version 1 用 {bootmgr} 的 default（会打一行说明）。
    $origId = Get-OriginalIdForState $s $st
    # 从探针项开机时 {current} 是探针项，再 arm 一次没有意义，先把这次开机收尾。
    if ($s.BootSource -eq 'probe') {
        Stop-Fail "$step-read" 'boot-from=probe, already booted from the probe entry'
    }
    # 原启动项用来复制：它必须是 Off，否则复制出来的项不只是这一次开机用。
    $origLaunch = Get-LaunchType (Get-StoreEntry $s $origId)
    if ($origLaunch -ne 'Off') {
        Stop-Fail "$step-read" "original-launchtype=$origLaunch expected=Off, run prepare"
    }
    if ($s.Probe.Count -gt 1) { Stop-Fail "$step-read" "probe-entries=$($s.Probe.Count) expected=1" }
    $probeId = if ($s.Probe.Count -eq 1) { $s.Probe[0].Id } else { '' }
    if ($s.BootSequence -ne 'none' -and $s.BootSequence -ne $probeId) {
        Stop-Fail "$step-read" "bootsequence=$($s.BootSequence) is not the rk-hv-probe entry"
    }
    if ($probeId -eq '') {
        $r = Invoke-Bcdedit @('/copy', $origId, '/d', $ProbeDescription)
        if ($r.Code -ne 0) { Stop-Fail "$step-copy" "bcdedit exit=$($r.Code)" }
        # 复制成功的回显文字是本地化的，只取里面的 GUID。
        $m = [regex]::Match((@($r.Lines) -join ' '), '\{[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\}')
        if (-not $m.Success) { Stop-Fail "$step-copy" 'no guid in bcdedit output' }
        $probeId = $m.Value
        $s = Get-VerifiedStore "$step-verify"
        Check-Value "$step-verify" 'probe-entries' "$($s.Probe.Count)" '1'
        Check-Guid "$step-verify" 'probe-id' $s.Probe[0].Id $probeId
    }
    if ((Get-LaunchType $s.Probe[0]) -ne 'Auto') {
        $r = Invoke-Bcdedit @('/set', $probeId, 'hypervisorlaunchtype', 'Auto')
        if ($r.Code -ne 0) { Stop-Fail "$step-set" "bcdedit exit=$($r.Code)" }
        $s = Get-VerifiedStore "$step-verify"
        Check-Value "$step-verify" 'probe-launchtype' (Get-LaunchType $s.Probe[0]) 'Auto'
    }
    # 复制出来的启动项不进显示顺序时这一步不做：bcdedit 对不在显示顺序里的项回错误退出码。
    if (@($s.DisplayOrder) -contains $probeId) {
        $r = Invoke-Bcdedit @('/displayorder', $probeId, '/remove')
        if ($r.Code -ne 0) { Stop-Fail "$step-order" "bcdedit exit=$($r.Code)" }
        $s = Get-VerifiedStore "$step-verify"
    }
    if (@($s.DisplayOrder) -contains $probeId) {
        Stop-Fail "$step-verify" "displayorder=$(@($s.DisplayOrder) -join ',') still has $probeId"
    }
    Write-Row 'CHECK displayorder-no-probe ok'
    if ($s.BootSequence -ne $probeId) {
        $r = Invoke-Bcdedit @('/bootsequence', $probeId)
        if ($r.Code -ne 0) { Stop-Fail "$step-sequence" "bcdedit exit=$($r.Code)" }
        $s = Get-VerifiedStore "$step-verify"
    }
    Check-Guid "$step-verify" 'bootsequence' $s.BootSequence $probeId
    Check-Value "$step-verify" 'original-launchtype' (Get-LaunchType (Get-StoreEntry $s $origId)) 'Off'
    Write-Row "DONE arm probe=$probeId launchtype=Auto bootsequence=$probeId"
}

# ---- disarm -----------------------------------------------------------------------------------------------------------
# 去掉一次性启动项，启动项本身留着（还可能要再 arm 一次）。
function Invoke-Disarm {
    if ($WhatIf) {
        [void](Invoke-Bcdedit @('/deletevalue', $BootMgrId, 'bootsequence'))
        return
    }
    $step = 'disarm'
    $s = Get-BootStore
    if (-not $s.Ok) { Stop-Fail "$step-read" "store unreadable $($s.Reason)" }
    if ($s.BootSequence -eq 'none') {
        Write-Row 'DONE disarm bootsequence=none'
        return
    }
    $probeId = if ($s.Probe.Count -eq 1) { $s.Probe[0].Id } else { '' }
    if ($s.BootSequence -ne $probeId) {
        Stop-Fail "$step-read" "bootsequence=$($s.BootSequence) is not the rk-hv-probe entry"
    }
    $r = Invoke-Bcdedit @('/deletevalue', $BootMgrId, 'bootsequence')
    if ($r.Code -ne 0) { Stop-Fail "$step-clear" "bcdedit exit=$($r.Code)" }
    $s = Get-VerifiedStore "$step-verify"
    Check-Value "$step-verify" 'bootsequence' $s.BootSequence 'none'
    Write-Row 'DONE disarm bootsequence=none'
}

# ---- cleanup ----------------------------------------------------------------------------------------------------------
# 先清一次性启动项再删启动项，避免 bootsequence 指向已删的项；然后按状态文件把原值写回原启动项。
# 状态文件不在就停下：不知道原值，写回什么都会改掉别人设的值，先让操作者看 troubleshooting.md。
# 写回、删值、核对都针对 originalId：从探针项开机时 {current} 是探针项，写它会改错项（开发板实测）。
function Invoke-Cleanup {
    if ($WhatIf) {
        $st = Read-StateFile
        [void](Invoke-Bcdedit @('/deletevalue', $BootMgrId, 'bootsequence'))
        [void](Invoke-Bcdedit @('/displayorder', '<probe-guid>', '/remove'))
        [void](Invoke-Bcdedit @('/delete', '<probe-guid>', '/f'))
        if ($null -eq $st) {
            Write-Row 'NOTE state-file missing, current value is not restored'
        } elseif ($st.LaunchType -eq 'none') {
            [void](Invoke-Bcdedit @('/deletevalue', '<original-guid>', 'hypervisorlaunchtype'))
        } else {
            [void](Invoke-Bcdedit @('/set', '<original-guid>', 'hypervisorlaunchtype', $st.LaunchType))
        }
        Write-Row "WHATIF state-file $StateFile delete"
        return
    }
    $step = 'cleanup'
    $st = Read-StateFile
    if ($null -eq $st) {
        Stop-Fail "$step-state" "state-file missing $StateFile, current value unknown"
    }
    $orig = $st.LaunchType
    $s = Get-BootStore
    if (-not $s.Ok) { Stop-Fail "$step-read" "store unreadable $($s.Reason)" }
    # 原启动项的标识符：version 2 用状态文件记的，version 1 用 {bootmgr} 的 default（会打一行说明）。
    $origId = Get-OriginalIdForState $s $st
    if ($s.Probe.Count -gt 1) { Stop-Fail "$step-read" "probe-entries=$($s.Probe.Count) expected=1" }
    $probeId = if ($s.Probe.Count -eq 1) { $s.Probe[0].Id } else { '' }
    if ($s.BootSequence -ne 'none') {
        if ($s.BootSequence -ne $probeId) {
            Stop-Fail "$step-read" "bootsequence=$($s.BootSequence) is not the rk-hv-probe entry"
        }
        $r = Invoke-Bcdedit @('/deletevalue', $BootMgrId, 'bootsequence')
        if ($r.Code -ne 0) { Stop-Fail "$step-clear" "bcdedit exit=$($r.Code)" }
        $s = Get-VerifiedStore "$step-verify"
        Check-Value "$step-verify" 'bootsequence' $s.BootSequence 'none'
    }
    if ($probeId -ne '') {
        # 删启动项之前先把它从显示顺序里去掉：显示顺序里留着指向已删项的 GUID，启动菜单就指向不存在的项。
        if (@($s.DisplayOrder) -contains $probeId) {
            $r = Invoke-Bcdedit @('/displayorder', $probeId, '/remove')
            if ($r.Code -ne 0) { Stop-Fail "$step-order" "bcdedit exit=$($r.Code)" }
            $s = Get-VerifiedStore "$step-verify"
            if (@($s.DisplayOrder) -contains $probeId) {
                Stop-Fail "$step-verify" "displayorder=$(@($s.DisplayOrder) -join ',') still has $probeId"
            }
            Write-Row 'CHECK displayorder-no-probe ok'
        }
        $r = Invoke-Bcdedit @('/delete', $probeId, '/f')
        if ($r.Code -ne 0) { Stop-Fail "$step-delete" "bcdedit exit=$($r.Code)" }
        $s = Get-VerifiedStore "$step-verify"
        Check-Value "$step-verify" 'probe-entries' "$($s.Probe.Count)" '0'
    }
    # 原值不存在时删掉这个值，不写 Off：写 Off 会把"组件启用时系统设的 Auto"改为永不打开。
    $cur = Get-LaunchType (Get-StoreEntry $s $origId)
    if ($orig -eq 'none') {
        if ($cur -ne 'none') {
            $r = Invoke-Bcdedit @('/deletevalue', $origId, 'hypervisorlaunchtype')
            if ($r.Code -ne 0) { Stop-Fail "$step-restore" "bcdedit exit=$($r.Code)" }
            $s = Get-VerifiedStore "$step-verify"
        }
    } elseif ($cur -ne $orig) {
        $r = Invoke-Bcdedit @('/set', $origId, 'hypervisorlaunchtype', $orig)
        if ($r.Code -ne 0) { Stop-Fail "$step-restore" "bcdedit exit=$($r.Code)" }
        $s = Get-VerifiedStore "$step-verify"
    }
    Check-Value "$step-verify" 'original-launchtype' (Get-LaunchType (Get-StoreEntry $s $origId)) $orig
    # 删不掉时同样要落到 FAIL：$ErrorActionPreference 是 Stop，异常会直接终止进程，末行就成了异常文字。
    try {
        Remove-Item -LiteralPath $StateFile -Force
    } catch {
        Stop-Fail "$step-state" "delete failed $StateFile type=$($_.Exception.GetType().Name)"
    }
    if (Test-Path -LiteralPath $StateFile) { Stop-Fail "$step-state" "state-file still exists $StateFile" }
    Write-Row 'CHECK state-file=missing ok'
    Write-Row "DONE cleanup current=$orig probe=none"
}

# ---- 主流程 -----------------------------------------------------------------------------------------------------------
switch ($Command) {
    # status 只读，-WhatIf 对它不起作用：演练命令时也要能看到启动项的现状。
    'status' { $WhatIf = [switch]$false; Invoke-Status }
    'prepare' { Invoke-Prepare }
    'arm' { Invoke-Arm }
    'disarm' { Invoke-Disarm }
    'cleanup' { Invoke-Cleanup }
}
exit 0
