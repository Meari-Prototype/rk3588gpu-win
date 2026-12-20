# hiber-diag.ps1：只读收集本板休眠用的系统事实，每项一行 `HIBER <key>=<value>`，末行给判读。
# 为什么单写一个：休眠失败时分不清“映像没写完”和“恢复被拒”，两者要看的系统事件不同。
# 只调用只读命令：powercfg /a、注册表读、Get-WinEvent、bcdedit /enum。不调用会改电源设置或启动项的写命令。
# 用法：pwsh -NoProfile -File tools\board\hiber-diag.ps1 [-Since '<时间>'] [-EventFile <events.xml>]
# -EventFile 用文件里的事件代替系统日志（单测与离线复诊用）：<Events> 根下放若干条 Get-WinEvent 的 ToXml() 原文；
# powercfg、注册表与 BCD 仍读本机当前状态。
# 输出全英文（经 ssh 传回中文会变成乱码）；退出码：0 正常，2 -Since 或 -EventFile 用法不对。
# 文档：TST-HLP-SCRPT
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param(
    [string]$Since = '',
    [string]$EventFile = ''
)
$ErrorActionPreference = 'Stop'
$script:SinceTime = $null
$script:FileEvents = $null

function Out-Hiber([string]$Key, [string]$Value) {
    [Console]::WriteLine("HIBER $Key=$Value")
}

# 事件数据里的值可能带空格（LoadOptions 一类），换成下划线，保证一行里每个字段还能按 key=value 读
function ConvertTo-Token([string]$Value) {
    if ($null -eq $Value) { return 'none' }
    $s = ($Value -replace '\s+', '_').Trim('_')
    if ($s.Length -eq 0) { return 'none' }
    if ($s.Length -gt 80) { $s = $s.Substring(0, 80) }
    return $s
}

# 状态码可能是十进制或 0x 开头，统一成 8 位十六进制
function Format-Status([string]$Value) {
    if ($null -eq $Value -or $Value -eq '') { return 'none' }
    if ($Value -match '^0x[0-9a-fA-F]+$') { return $Value.ToLowerInvariant() }
    $u = [uint64]0
    if ([uint64]::TryParse($Value, [ref]$u)) { return ('0x{0:X8}' -f $u) }
    return (ConvertTo-Token $Value)
}

# 从事件 XML 的 Data 节点取“字段名 -> 原文”。字段名是事件清单里的英文名，不受系统语言影响
function Get-EventData($Event) {
    $map = [ordered]@{}
    try {
        [xml]$doc = $Event.ToXml()
        $nodes = @($doc.SelectNodes('*[local-name()="Event"]/*[local-name()="EventData"]/*[local-name()="Data"]'))
        foreach ($n in $nodes) {
            $name = $n.GetAttribute('Name')
            if (-not $name) { $name = "data$($map.Count)" }
            $map[$name] = [string]$n.InnerText
        }
    } catch {
        return $map
    }
    return $map
}

function Get-EventBase($Events) {
    $last = $Events[-1]
    return ("count={0} last={1}" -f $Events.Count, $last.TimeCreated.ToString('yyyy-MM-dd HH:mm:ss'))
}

# 取事件里的第一个状态类字段；没有就回 unknown
function Get-StatusFromData($Data) {
    foreach ($k in $Data.Keys) {
        if ($k -match '(?i)status|error|result') { return (Format-Status $Data[$k]) }
    }
    return 'unknown'
}

# 只列关心的字段，值过长就截断，保留一行
function Format-Detail($Data, [string[]]$Fields) {
    $parts = @()
    foreach ($f in $Fields) {
        if ($Data.Contains($f)) { $parts += ("{0}={1}" -f $f, (ConvertTo-Token $Data[$f])) }
    }
    if ($parts.Count -eq 0) { return 'none' }
    return ($parts -join ',')
}

# 把事件 XML 文件读成与 Get-WinEvent 结果同形的对象：TimeCreated（本地时间）、Properties[i].Value、ToXml()。
# 后面取字段的代码对两种来源走同一条路径，单测才测得到真代码。
function Import-EventFile([string]$Path) {
    [xml]$doc = Get-Content -LiteralPath $Path -Raw
    $list = [Collections.Generic.List[object]]::new()
    foreach ($n in @($doc.SelectNodes('//*[local-name()="Event"]'))) {
        $sys = $n.SelectSingleNode('*[local-name()="System"]')
        $utc = $sys.SelectSingleNode('*[local-name()="TimeCreated"]').GetAttribute('SystemTime')
        $props = @(foreach ($d in @($n.SelectNodes('*[local-name()="EventData"]/*[local-name()="Data"]'))) { [pscustomobject]@{ Value = $d.InnerText } })
        $ev = [pscustomobject]@{
            ProviderName = $sys.SelectSingleNode('*[local-name()="Provider"]').GetAttribute('Name')
            Id           = [int]$sys.SelectSingleNode('*[local-name()="EventID"]').InnerText
            TimeCreated  = [datetime]::Parse($utc, [Globalization.CultureInfo]::InvariantCulture, [Globalization.DateTimeStyles]::RoundtripKind).ToLocalTime()
            Properties   = $props
            Xml          = $n.OuterXml
        }
        $ev | Add-Member -MemberType ScriptMethod -Name ToXml -Value { $this.Xml }
        $list.Add($ev)
    }
    return $list
}

# 事件按时间升序返回，空结果不抛错（Get-WinEvent 在无事件时会抛）。给了 -EventFile 时按同样的条件筛文件里的事件
function Get-Events([string]$Provider, [int[]]$Ids) {
    if ($null -ne $script:FileEvents) {
        return @($script:FileEvents | Where-Object {
                $_.ProviderName -eq $Provider -and $_.Id -in $Ids -and (-not $script:SinceTime -or $_.TimeCreated -ge $script:SinceTime)
            } | Sort-Object TimeCreated)
    }
    $filter = @{ LogName = 'System'; ProviderName = $Provider; Id = $Ids }
    if ($script:SinceTime) { $filter['StartTime'] = $script:SinceTime }
    try {
        return @(Get-WinEvent -FilterHashtable $filter -ErrorAction Stop | Sort-Object TimeCreated)
    } catch {
        return @()
    }
}

function Get-RegValue([string]$Path, [string]$Name) {
    try {
        $p = Get-ItemProperty -LiteralPath $Path -Name $Name -ErrorAction Stop
        return [string]$p.$Name
    } catch {
        return $null
    }
}

# ---- 过滤起点 ----
if ($Since) {
    try {
        $script:SinceTime = [datetime]::Parse($Since, [Globalization.CultureInfo]::CurrentCulture)
    } catch {
        Out-Hiber 'error' "bad-since value=$Since"
        exit 2
    }
    Out-Hiber 'since' $script:SinceTime.ToString('yyyy-MM-dd HH:mm:ss')
} else {
    Out-Hiber 'since' 'all'
}
if ($EventFile) {
    try {
        $script:FileEvents = Import-EventFile $EventFile
    } catch {
        Out-Hiber 'error' ("bad-event-file value={0}" -f (ConvertTo-Token $EventFile))
        exit 2
    }
    # 标明事件不是读的本机系统日志，免得把单测输出当成板上结论
    Out-Hiber 'event_file' ("{0} events={1}" -f (ConvertTo-Token (Split-Path -Leaf $EventFile)), $script:FileEvents.Count)
}

# ---- powercfg /a：先按段标题切段，再看段里有没有更深缩进的原因行。没有原因行的段是“可用” ----
# 为什么不按段序：本板没有任何可用状态时只输出一个“不可用”段，S1～S3 后面也不逐个写原因。
$pcfg = @(& powercfg /a 2>&1 | ForEach-Object { "$_" })
$states = [ordered]@{ S1 = 'unknown'; S2 = 'unknown'; S3 = 'unknown'; S0 = 'unknown' }
$sections = [Collections.Generic.List[object]]::new()
$cur = [Collections.Generic.List[string]]::new()
foreach ($line in $pcfg) {
    if ($line -match '^\S.*[:：]\s*$') {
        if ($cur.Count) { $sections.Add($cur.ToArray()); $cur.Clear() }
        continue
    }
    $cur.Add($line)
}
if ($cur.Count) { $sections.Add($cur.ToArray()) }
foreach ($sec in $sections) {
    # 原因行缩进更深：中文版用制表符，英文版用 8 格。条目是 4 格
    $hasReason = $false
    foreach ($line in $sec) {
        if ($line -match '^( +|\t+)') {
            $ind = if ($Matches[1] -match "`t") { 8 } else { $Matches[1].Length }
            if ($ind -gt 4) { $hasReason = $true }
        }
    }
    $available = -not $hasReason
    foreach ($line in $sec) {
        if ($line -notmatch '^ {1,4}(\S.*)$') { continue }
        $entry = $Matches[1].Trim()
        if ($entry -match '\((S[0-3])(?:[^)]*)\)') {
            $states[$Matches[1]] = if ($available) { 'yes' } else { 'no' }
        }
    }
}
Out-Hiber 'powercfg_s1' $states['S1']
Out-Hiber 'powercfg_s2' $states['S2']
Out-Hiber 'powercfg_s3' $states['S3']
Out-Hiber 'powercfg_s0_low_power_idle' $states['S0']

# ---- 电源注册表：休眠在 Control\Power，快速启动在 Session Manager\Power ----
$hibernateEnabled = Get-RegValue 'HKLM:\SYSTEM\CurrentControlSet\Control\Power' 'HibernateEnabled'
$hiberbootEnabled = Get-RegValue 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' 'HiberbootEnabled'
Out-Hiber 'hibernate_enabled' $(if ($null -eq $hibernateEnabled) { 'missing' } else { $hibernateEnabled })
Out-Hiber 'hiberboot_enabled' $(if ($null -eq $hiberbootEnabled) { 'missing' } else { $hiberbootEnabled })

# ---- 内核启动事件：16 恢复失败、20 上次关机与启动、27 启动类型、29 快速启动失败 ----
$kb16 = Get-Events 'Microsoft-Windows-Kernel-Boot' @(16)
$kb20 = Get-Events 'Microsoft-Windows-Kernel-Boot' @(20)
$kb27 = Get-Events 'Microsoft-Windows-Kernel-Boot' @(27)
$kb29 = Get-Events 'Microsoft-Windows-Kernel-Boot' @(29)

if ($kb16.Count) {
    $d = Get-EventData $kb16[-1]
    Out-Hiber 'kernel_boot_16' ("{0} status={1} detail={2}" -f (Get-EventBase $kb16), (Get-StatusFromData $d), (Format-Detail $d @($d.Keys)))
} else {
    Out-Hiber 'kernel_boot_16' 'count=0 last=none status=none'
}
if ($kb20.Count) {
    $d = Get-EventData $kb20[-1]
    Out-Hiber 'kernel_boot_20' ("{0} {1}" -f (Get-EventBase $kb20), (Format-Detail $d @('LastShutdownGood', 'LastBootGood', 'BootStatusPolicy')))
} else {
    Out-Hiber 'kernel_boot_20' 'count=0 last=none'
}
if ($kb27.Count) {
    $d = Get-EventData $kb27[-1]
    Out-Hiber 'kernel_boot_27' ("{0} boot_type={1}" -f (Get-EventBase $kb27), (ConvertTo-Token $d['BootType']))
} else {
    Out-Hiber 'kernel_boot_27' 'count=0 last=none boot_type=none'
}
if ($kb29.Count) {
    $d = Get-EventData $kb29[-1]
    Out-Hiber 'kernel_boot_29' ("{0} status={1} detail={2}" -f (Get-EventBase $kb29), (Get-StatusFromData $d), (Format-Detail $d @($d.Keys)))
} else {
    Out-Hiber 'kernel_boot_29' 'count=0 last=none status=none'
}

# ---- 内核电源事件：41 的 SleepInProgress 与 Checkpoint 是判断“掉电时在去 S4 的路上”的关键 ----
$kp40 = Get-Events 'Microsoft-Windows-Kernel-Power' @(40)
$kp41 = Get-Events 'Microsoft-Windows-Kernel-Power' @(41)
$kp42 = Get-Events 'Microsoft-Windows-Kernel-Power' @(42)
$kp107 = Get-Events 'Microsoft-Windows-Kernel-Power' @(107)
$kp109 = Get-Events 'Microsoft-Windows-Kernel-Power' @(109)

if ($kp40.Count) { Out-Hiber 'kernel_power_40' (Get-EventBase $kp40) } else { Out-Hiber 'kernel_power_40' 'count=0 last=none' }
if ($kp41.Count) {
    $d = Get-EventData $kp41[-1]
    $sip = ConvertTo-Token $d['SleepInProgress']
    $ckpt = ConvertTo-Token $d['Checkpoint']
    $bug = Format-Status $d['BugcheckCode']
    Out-Hiber 'kernel_power_41' ("{0} sleep_in_progress={1} checkpoint={2} bugcheck={3}" -f (Get-EventBase $kp41), $sip, $ckpt, $bug)
} else {
    Out-Hiber 'kernel_power_41' 'count=0 last=none sleep_in_progress=none checkpoint=none'
}
if ($kp42.Count) { Out-Hiber 'kernel_power_42' (Get-EventBase $kp42) } else { Out-Hiber 'kernel_power_42' 'count=0 last=none' }
if ($kp107.Count) { Out-Hiber 'kernel_power_107' (Get-EventBase $kp107) } else { Out-Hiber 'kernel_power_107' 'count=0 last=none' }
if ($kp109.Count) {
    $d = Get-EventData $kp109[-1]
    Out-Hiber 'kernel_power_109' ("{0} {1}" -f (Get-EventBase $kp109), (Format-Detail $d @('ShutdownActionType', 'ShutdownEventCode')))
} else {
    Out-Hiber 'kernel_power_109' 'count=0 last=none'
}

# ---- 电源疑难解答 1 只在恢复成功后出现，带休眠写入与读取的时长 ----
$pt1 = Get-Events 'Microsoft-Windows-Power-Troubleshooter' @(1)
if ($pt1.Count) {
    $d = Get-EventData $pt1[-1]
    Out-Hiber 'power_troubleshooter_1' ("{0} {1}" -f (Get-EventBase $pt1), (Format-Detail $d @('SleepTime', 'WakeTime')))
} else {
    Out-Hiber 'power_troubleshooter_1' 'count=0 last=none'
}

# ---- volmgr 46：转储栈初始化失败；休眠映像与蓝屏转储走同一条转储栈 ----
$vm46 = Get-Events 'volmgr' @(46)
if ($vm46.Count) { Out-Hiber 'volmgr_46' (Get-EventBase $vm46) } else { Out-Hiber 'volmgr_46' 'count=0 last=none' }

# ---- volmgr 161/162：开机时报上一次转储写盘的结果。161 是写的过程中出错，162 是写成功 ----
# 休眠映像与蓝屏转储共用同一条转储栈。本板实验证实休眠结束时映像完整，开机记的 161 来自恢复尝试里的蓝屏转储。
$vm161 = Get-Events 'volmgr' @(161)
$vm162 = Get-Events 'volmgr' @(162)
$vm161Progress = 'none'
if ($vm161.Count) {
    # BugCheckProgress 是消息里的 %2，即第 2 个插入串；按位置取，不依赖字段名
    $p = @($vm161[-1].Properties)
    if ($p.Count -ge 2) { $vm161Progress = Format-Status ([string]$p[1].Value) }
    Out-Hiber 'volmgr_161' ("{0} progress={1}" -f (Get-EventBase $vm161), $vm161Progress)
} else {
    Out-Hiber 'volmgr_161' 'count=0 last=none progress=none'
}
if ($vm162.Count) { Out-Hiber 'volmgr_162' (Get-EventBase $vm162) } else { Out-Hiber 'volmgr_162' 'count=0 last=none' }

# ---- bcdedit /enum {current} 的恢复对象：resumeobject 指向恢复程序，recoverysequence 是一次性恢复项 ----
$bcdStatus = 'ok'
$bcdText = @()
try {
    $bcdText = @(& bcdedit /enum '{current}' 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { $bcdStatus = 'unavailable' }
} catch {
    $bcdStatus = 'unavailable'
}
$resumeObject = 'none'
$recoverySequence = 'none'
$recoveryEnabled = 'none'
if ($bcdStatus -eq 'ok') {
    foreach ($line in $bcdText) {
        if ($line -match '^\s*resumeobject\s+(\S+)') { $resumeObject = $Matches[1] }
        elseif ($line -match '^\s*recoverysequence\s+(\S+)') { $recoverySequence = $Matches[1] }
        elseif ($line -match '^\s*recoveryenabled\s+(\S+)') { $recoveryEnabled = $Matches[1] }
    }
} else {
    $resumeObject = 'unavailable'
    $recoverySequence = 'unavailable'
    $recoveryEnabled = 'unavailable'
}
Out-Hiber 'bcd_resume_object' $resumeObject
Out-Hiber 'bcd_recovery_sequence' $recoverySequence
Out-Hiber 'bcd_recovery_enabled' $recoveryEnabled
Out-Hiber 'bcd_status' $bcdStatus

# ---- 判读：16 说明恢复程序尝试过；没有 16 且 27 为冷启动，说明没有尝试恢复 ----
$verdict = 'unknown'
if ($kb16.Count) {
    $d = Get-EventData $kb16[-1]
    $verdict = "resume-failed status=$(Get-StatusFromData $d)"
} elseif ($vm161.Count) {
    # 没有 16 而窗口内有 161：恢复尝试失败，失败时的蓝屏转储也没有写成。
    # 这比下面“冷启动 + 41”的间接判断更具体，所以先判
    $verdict = "resume-dump-failed progress=$vm161Progress"
} else {
    # 只认本次启动之后的 41：正常冷启动后没有 41，旧的那条不能拿来判本次
    $imageNotWritten = $false
    if ($kb27.Count) {
        $bootType = ConvertTo-Token (Get-EventData $kb27[-1])['BootType']
        if ($bootType -eq '0') {
            $bootTime = $kb27[-1].TimeCreated
            $after = @($kp41 | Where-Object { $_.TimeCreated -ge $bootTime })
            if ($after.Count) {
                $sip = ConvertTo-Token (Get-EventData $after[-1])['SleepInProgress']
                # SleepInProgress 5 = PowerSystemHibernate；27 的 BootType 0 = 冷启动
                if ($sip -eq '5') { $imageNotWritten = $true }
            }
        }
    }
    if ($imageNotWritten) {
        $verdict = 'image-not-written'
    } elseif ($kp107.Count -or $pt1.Count) {
        $verdict = 'resumed'
    }
}
Out-Hiber 'verdict' $verdict
exit 0
