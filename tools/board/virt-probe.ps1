# virt-probe.ps1：虚拟化可行性探针。只读收集板上 Hyper-V 与 VBS 的状态。
# 逐项输出 "PROBE <名字> <值>"，末行 "RESULT hypervisor=<present|absent> pvgpu=<n>"。
# 不写注册表、不改启动项、不启停设备、不装组件。没有 Hyper-V 模块时整段只写一行 PROBE vmhost unavailable。
# 读不到时状态词后跟英文原因：bcd 段 "unreadable exit=<bcdedit 退出码>"，事件段与 vmhost 段是
# "type=<异常类型> hresult=0x<十六进制>"。原因不带本地化的错误文字。
# 用法：pwsh -NoProfile -File C:\rock5t\tmp\virt-probe.ps1
#       pwsh -NoProfile -File tools\board\virt-probe.ps1 -Sample tools\test\virt\board-20261027
#   -Sample：不查系统，只按样例目录里的文件取数，用于在电脑上核对输出格式与自测。
# 每一行的含义、取数方式与判据见 docs\virtualization\platform\hyperv-probe\reference.md。
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VRT-PLAT-PROBE
param(
    [string]$Sample = ''
)
$ErrorActionPreference = 'Stop'

$EventCount = 50                                        # 事件日志最多取几条
$HyperVProvider = 'Microsoft-Windows-Hyper-V-Hypervisor'
$FeatureNames = @(
    'Microsoft-Hyper-V-All'
    'Microsoft-Hyper-V'
    'Microsoft-Hyper-V-Hypervisor'
    'VirtualMachinePlatform'
    'HypervisorPlatform'
    'Containers'
)
# CP 40xx 的值名与 ARM64 标识寄存器的对应按板上取值核对：CP 4020 的十进制 286335522 是
# ID_AA64PFR0_EL1 = 0x11112222，EL2 字段（bits 11:8）为 2；CP 4039 的 270606626 是
# ID_AA64MMFR1_EL1 = 0x10212122，VH 字段（bits 11:8）为 1。
# 按十六进制读这两个数解出的 EL2 是 5，不是合法取值，所以十进制这条读法是对的。
$CpuFields = @{
    'CP 4020' = @{ Register = 'ID_AA64PFR0_EL1'; Field = 'EL2'; Shift = 8; Width = 4 }
    'CP 4039' = @{ Register = 'ID_AA64MMFR1_EL1'; Field = 'VH'; Shift = 8; Width = 4 }
}

# ---- 输出与样例 -------------------------------------------------------------------------------------------------------
# 系统来的文字（事件消息、设备名）只留可打印 ASCII：经 ssh 传回的中文会乱码，输出也要能逐行比对。
function ConvertTo-Ascii([string]$Text) {
    if ([string]::IsNullOrEmpty($Text)) { return '-' }
    $o = [Text.StringBuilder]::new()
    foreach ($ch in $Text.ToCharArray()) {
        if ([int]$ch -ge 32 -and [int]$ch -le 126) { [void]$o.Append($ch) } else { [void]$o.Append('?') }
    }
    $o.ToString()
}
function Write-Probe([string]$Name, [string]$Value) {
    [Console]::WriteLine("PROBE $Name $(ConvertTo-Ascii $Value)")
}
# 读不到的原因：异常类型名与 HRESULT 的十六进制。两者都不随系统语言变化，也不带本地化的错误文字。
# bcdedit 的退出码不是异常，不走这里：它在 Get-BcdText 里由 $LASTEXITCODE 拼成 "exit=<n>"。
function Format-Reason($Err) {
    $ex = if ($null -ne $Err) { $Err.Exception } else { $null }
    if ($null -eq $ex) { return 'type=unknown hresult=0x00000000' }
    'type={0} hresult=0x{1:x8}' -f $ex.GetType().Name, $ex.HResult
}
# Get-WinEvent 在"没有这类记录"时也抛错：提供程序不存在、日志不存在、日志里没有这条提供程序的事件。
# 错误编号不随系统语言变化，按它区分"没有记录"（打 event none）与"读不到"（打 event unreadable）。
$NoEventErrorIds = @('NoMatchingEventsFound', 'NoMatchingProvidersFound', 'NoMatchingLogsFound', 'LogsAndProvidersDontOverlap')
function Test-NoEventsError($Err) {
    if ($null -eq $Err) { return $false }
    $id = ("$($Err.FullyQualifiedErrorId)" -split ',')[0]
    $NoEventErrorIds -contains $id
}
# 样例目录里的一个文件；没有 -Sample 或文件不存在时返回 $null，调用方据此决定查系统还是跳过这一段。
function Get-SampleLines([string]$File) {
    if (-not $Sample) { return $null }
    $p = Join-Path $Sample $File
    if (-not (Test-Path -LiteralPath $p)) { return $null }
    [IO.File]::ReadAllLines($p)
}
# 样例里的 "键=值"：键名一律小写，值到下一个 "键=" 或行尾为止（值里可以有空格，例如 "{5, 7}"）。
function ConvertFrom-KeyValues([string[]]$Text) {
    $h = [ordered]@{}
    $one = (@($Text) -join ' ')
    foreach ($m in [regex]::Matches($one, '([A-Za-z][A-Za-z0-9_]*)=(.+?)(?=\s+[A-Za-z][A-Za-z0-9_]*=|\s*$)')) {
        $h[$m.Groups[1].Value.ToLowerInvariant()] = $m.Groups[2].Value.Trim()
    }
    [pscustomobject]$h
}
# 取一个属性并转成文本；缺属性或为 $null 时给 n/a（旧版本 Hyper-V 没有 TotalCompute 一类属性）。
function Get-PropText($Obj, [string]$Name) {
    if ($null -eq $Obj) { return 'n/a' }
    $p = $Obj.PSObject.Properties[$Name]
    if ($null -eq $p -or $null -eq $p.Value) { return 'n/a' }
    if ($p.Value -is [array]) {
        $items = @(@($p.Value) | ForEach-Object { "$_" })
        if ($items.Count -eq 0) { return 'none' }
        return ($items -join ',')
    }
    "$($p.Value)"
}
# 整数列表："{5, 7}"、"5,7"、"{0}" 一律写成 "5,7"、"0"；没有数字时给 none。
function Format-IntList([string]$Text) {
    $nums = @([regex]::Matches("$Text", '-?\d+') | ForEach-Object { $_.Value })
    if ($nums.Count -eq 0) { return 'none' }
    $nums -join ','
}

# ---- 系统版本 ---------------------------------------------------------------------------------------------------------
function Format-OsRow($Row) {
    'version={0} build={1} arch={2} edition={3}' -f (Get-PropText $Row 'version'), (Get-PropText $Row 'build'),
        (Get-PropText $Row 'arch'), (Get-PropText $Row 'edition')
}
function Invoke-ProbeOs {
    $s = Get-SampleLines 'os.txt'
    if ($null -ne $s) {
        Write-Probe 'os' (Format-OsRow (ConvertFrom-KeyValues @($s)))
        return
    }
    if ($Sample) { return }
    # 不取 Win32_OperatingSystem.Caption：它随系统语言变化。EditionID 与版本号不随语言变化。
    $kv = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -ErrorAction SilentlyContinue
    $build = 'n/a'
    if ($null -ne $kv) { $build = "$($kv.CurrentBuildNumber).$($kv.UBR)" }
    $row = [pscustomobject]@{
        version = "$([Environment]::OSVersion.Version)"
        build   = $build
        arch    = "$env:PROCESSOR_ARCHITECTURE"
        edition = if ($null -ne $kv) { "$($kv.EditionID)" } else { 'n/a' }
    }
    Write-Probe 'os' (Format-OsRow $row)
}

# ---- Hyper-V 相关可选组件 ---------------------------------------------------------------------------------------------
function Invoke-ProbeFeatures {
    $s = Get-SampleLines 'features.txt'
    if ($null -ne $s) {
        $map = @{}
        foreach ($line in @($s)) {
            if ($line -match '^\s*(\S+)\s+(\S+)\s*$') { $map[$Matches[1]] = $Matches[2].ToLowerInvariant() }
        }
        foreach ($n in $FeatureNames) {
            $v = if ($map.ContainsKey($n)) { $map[$n] } else { 'not-reported' }
            Write-Probe "feature-$n" $v
        }
        return
    }
    if ($Sample) { return }
    # Win32_OptionalFeature 的 Name 是英文标识，不随语言变化。InstallState：1 启用、2 停用、3 不存在。
    $cim = @(Get-CimInstance -ClassName Win32_OptionalFeature -ErrorAction SilentlyContinue)
    foreach ($n in $FeatureNames) {
        $f = @($cim | Where-Object { $_.Name -eq $n } | Select-Object -First 1)
        $state = 'absent'
        if ($f.Count -gt 0) {
            $state = switch ([int]$f[0].InstallState) { 1 { 'enabled' } 2 { 'disabled' } 3 { 'absent' } default { 'unknown' } }
        }
        Write-Probe "feature-$n" $state
    }
}

# ---- 启动项 -----------------------------------------------------------------------------------------------------------
# bcdedit 的字段名会被本地化：每个 "-----" 分隔线后第一行是标识符，描述只按值匹配，不按字段名读。
function ConvertFrom-BcdOutput([string[]]$Lines) {
    $entries = [Collections.Generic.List[object]]::new()
    $cur = $null
    $afterSep = $false
    foreach ($line in @($Lines)) {
        if ($line -match '^-{3,}\s*$') { $afterSep = $true; continue }
        if ($afterSep) {
            if ($line -match '(\{[^}]+\})\s*$') {
                $cur = [pscustomobject]@{ Id = $Matches[1]; Lines = [Collections.Generic.List[string]]::new() }
                $entries.Add($cur)
            }
            $afterSep = $false
            continue
        }
        if ($null -ne $cur) { $cur.Lines.Add($line) }
    }
    $entries.ToArray()
}
# 元素名（hypervisorlaunchtype、bootsequence）是 BCD 的元素标识，不随系统语言变化。
# 找不到元素名时按取值兜底：hypervisorlaunchtype 只有 Off、Auto、Detect 三个词，这三个词也不随语言变化。
function Get-BcdElement($Entry, [string]$Element) {
    if ($null -eq $Entry) { return $null }
    foreach ($line in @($Entry.Lines)) {
        if ($line -match '^\s*(\S+)\s{2,}(\S+)\s*$' -and $Matches[1] -ieq $Element) { return $Matches[2] }
    }
    $null
}
function Get-BcdLaunchType($Entry) {
    if ($null -eq $Entry) { return 'no-entry' }
    $v = Get-BcdElement $Entry 'hypervisorlaunchtype'
    if ($v) { return $v }
    $cand = @(@($Entry.Lines) | ForEach-Object { if ($_ -match '^\s*\S+\s{2,}(Off|Auto|Detect)\s*$') { $Matches[1] } })
    $uniq = @($cand | Select-Object -Unique)
    if ($uniq.Count -eq 1) { return $uniq[0] }
    'none'
}
function Test-BcdDescription($Entry, [string]$Text) {
    if ($null -eq $Entry) { return $false }
    foreach ($line in @($Entry.Lines)) {
        if ($line -match '^\S+\s{2,}(.+?)\s*$' -and $Matches[1] -eq $Text) { return $true }
    }
    $false
}
# 一段 bcdedit 输出：样例目录里有同名文件时读文件，没有 -Sample 时运行 bcdedit。
# Lines 为空表示这一段读不到，Reason 是英文原因；Skip 为真表示样例里没有这个文件，这一段不打。
function Get-BcdText([string]$File, [string[]]$Options) {
    $s = Get-SampleLines $File
    if ($null -ne $s) {
        # 样例也可以写一行 "unreadable <原因>"，用于在电脑上核对读不到时的输出。
        $one = @(@($s) | Where-Object { $_.Trim() })
        if ($one.Count -eq 1 -and $one[0] -match '^\s*unreadable\s+(\S.*?)\s*$') {
            return [pscustomobject]@{ Lines = $null; Skip = $false; Reason = $Matches[1] }
        }
        return [pscustomobject]@{ Lines = @($s); Skip = $false; Reason = '' }
    }
    if ($Sample) { return [pscustomobject]@{ Lines = $null; Skip = $true; Reason = '' } }
    try {
        $out = @(& bcdedit.exe @Options 2>$null | ForEach-Object { "$_" })
        $code = $LASTEXITCODE
    } catch {
        return [pscustomobject]@{ Lines = $null; Skip = $false; Reason = (Format-Reason $_) }
    }
    # 不是管理员时 bcdedit 拒绝执行。退出码是判这一点的唯一依据，写进原因里。
    if ($code -ne 0) { return [pscustomobject]@{ Lines = $null; Skip = $false; Reason = "exit=$code" } }
    [pscustomobject]@{ Lines = @($out); Skip = $false; Reason = '' }
}
# 按标识符找一项，不区分大小写（bcdedit 两次查询里 GUID 的大小写不一定相同）。
function Get-BcdEntryById($Entries, [string]$Id) {
    if (-not $Id) { return $null }
    foreach ($e in @($Entries)) {
        if ("$($e.Id)" -ieq $Id) { return $e }
    }
    $null
}
# 这次开机用的是哪一项：当前项的标识符等于探针项 → probe，等于 {bootmgr} 的 default → original，
# 其余 other；当前项取不到 → unknown。
# 探针那次开机里当前项就是探针项，原启动项变成 {default}：前者描述是 rk-hv-probe，
# 后者描述是 Windows 11。
function Get-BootEntryName($Current, $Probe, [string]$DefaultId) {
    if ($null -eq $Current -or -not "$($Current.Id)") { return 'unknown' }
    $id = "$($Current.Id)"
    if ($null -ne $Probe -and "$($Probe.Id)" -ieq $id) { return 'probe' }
    if ($DefaultId -and $id -ieq $DefaultId) { return 'original' }
    'other'
}
# bcd 段：一次取三份文本，再按固定顺序打五行。每段自己判读不到与缺文件，缺文件的段不打。
# 这一段不加 /v：本脚本不打印标识符，只比标识符是否相等，别名够用——从探针项开机时当前项与探针项
# 的标识符都是 {current}，两个别名相等。hv-boot.ps1 要记 GUID，所以它加 /v。
function Invoke-ProbeBcd {
    $cur = Get-BcdText 'bcd-current.txt' @('/enum', '{current}')
    $all = Get-BcdText 'bcd-all.txt' @('/enum', 'all')
    $bm = Get-BcdText 'bcd-bootmgr.txt' @('/enum', '{bootmgr}')
    $entries = @()
    $curEntry = $null
    $probeEntry = $null
    $mgr = $null
    $defaultId = ''
    if ($null -ne $all.Lines) { $entries = @(ConvertFrom-BcdOutput $all.Lines) }
    if ($null -ne $cur.Lines) {
        $e = @(ConvertFrom-BcdOutput $cur.Lines)
        $curEntry = if ($e.Count -gt 0) { $e[0] } else { $null }
    }
    if ($null -ne $all.Lines) {
        # 本工作流自己建的启动项用固定描述 rk-hv-probe 找（与 hv-boot.ps1 相同）。
        $hit = @($entries | Where-Object { Test-BcdDescription $_ 'rk-hv-probe' })
        $probeEntry = if ($hit.Count -gt 0) { $hit[0] } else { $null }
    }
    if ($null -ne $bm.Lines) {
        $e = @(ConvertFrom-BcdOutput $bm.Lines)
        $mgr = if ($e.Count -gt 0) { $e[0] } else { $null }
        $v = Get-BcdElement $mgr 'default'
        if ($v) { $defaultId = $v }
    }
    # 当前项的 hypervisorlaunchtype
    if (-not $cur.Skip) {
        if ($null -eq $cur.Lines) { Write-Probe 'bcd-current-launchtype' "unreadable $($cur.Reason)" }
        else { Write-Probe 'bcd-current-launchtype' (Get-BcdLaunchType $curEntry) }
    }
    # 本次开机用的是哪一项
    if (-not ($cur.Skip -or $all.Skip)) {
        if ($null -eq $cur.Lines) { Write-Probe 'bcd-boot-entry' "unreadable $($cur.Reason)" }
        elseif ($null -eq $all.Lines) { Write-Probe 'bcd-boot-entry' "unreadable $($all.Reason)" }
        else { Write-Probe 'bcd-boot-entry' (Get-BootEntryName $curEntry $probeEntry $defaultId) }
    }
    # 原启动项（{bootmgr} 的 default 那一项）的 hypervisorlaunchtype：没有这一项或没有这个元素都写 none
    if (-not ($all.Skip -or $bm.Skip)) {
        if ($null -eq $all.Lines) { Write-Probe 'bcd-original-launchtype' "unreadable $($all.Reason)" }
        elseif ($null -eq $bm.Lines) { Write-Probe 'bcd-original-launchtype' "unreadable $($bm.Reason)" }
        else {
            $orig = Get-BcdEntryById $entries $defaultId
            $value = if ($null -eq $orig) { 'none' } else { Get-BcdLaunchType $orig }
            Write-Probe 'bcd-original-launchtype' $value
        }
    }
    if (-not $all.Skip) {
        if ($null -eq $all.Lines) { Write-Probe 'bcd-probe-launchtype' "unreadable $($all.Reason)" }
        else { Write-Probe 'bcd-probe-launchtype' (Get-BcdLaunchType $probeEntry) }
    }
    if (-not $bm.Skip) {
        if ($null -eq $bm.Lines) { Write-Probe 'bcd-bootsequence' "unreadable $($bm.Reason)" }
        else {
            $seq = Get-BcdElement $mgr 'bootsequence'
            $value = if ($seq) { $seq } else { 'none' }
            Write-Probe 'bcd-bootsequence' $value
        }
    }
}

# ---- Win32_ComputerSystem ---------------------------------------------------------------------------------------------
# 返回 HypervisorPresent 是否为真，RESULT 行用它。
function Invoke-ProbeComputer {
    $s = Get-SampleLines 'computer.txt'
    if ($null -eq $s -and $Sample) { return $false }         # 样例里没有这个文件：这一段不打
    $row = if ($null -ne $s) { ConvertFrom-KeyValues @($s) } else { $null }
    if ($null -eq $row) {
        $cs = Get-CimInstance -ClassName Win32_ComputerSystem -ErrorAction SilentlyContinue
        $row = [pscustomobject]@{ hypervisorpresent = if ($null -ne $cs) { "$($cs.HypervisorPresent)" } else { 'unknown' } }
    }
    $present = switch (Get-PropText $row 'hypervisorpresent') { 'True' { 'present' } 'False' { 'absent' } default { 'unknown' } }
    Write-Probe 'hypervisor' $present
    ($present -eq 'present')
}

# ---- Win32_Processor --------------------------------------------------------------------------------------------------
function Invoke-ProbeProcessor {
    $props = @('VMMonitorModeExtensions', 'VirtualizationFirmwareEnabled', 'SecondLevelAddressTranslationExtensions')
    $s = Get-SampleLines 'processor.txt'
    $row = if ($null -ne $s) { ConvertFrom-KeyValues @($s) } else { $null }
    if ($null -eq $row) {
        if ($Sample) { return }
        $cpus = @(Get-CimInstance -ClassName Win32_Processor -ErrorAction SilentlyContinue | Select-Object -First 1)
        $cpu = if ($cpus.Count -gt 0) { $cpus[0] } else { $null }
        $row = [pscustomobject]@{}
        foreach ($n in $props) { $row | Add-Member -NotePropertyName $n.ToLowerInvariant() -NotePropertyValue (Get-PropText $cpu $n) }
    }
    $parts = foreach ($n in $props) { "$n=$(Get-PropText $row $n.ToLowerInvariant())" }
    Write-Probe 'processor' ($parts -join ' ')
}

# ---- Win32_DeviceGuard ------------------------------------------------------------------------------------------------
function Invoke-ProbeDeviceGuard {
    $s = Get-SampleLines 'deviceguard.txt'
    $row = if ($null -ne $s) { ConvertFrom-KeyValues @($s) } else { $null }
    if ($null -eq $row) {
        if ($Sample) { return }
        # 这个类不在默认命名空间里；类名与属性名都不随语言变化。
        $dgs = @(Get-CimInstance -Namespace 'root\Microsoft\Windows\DeviceGuard' -ClassName Win32_DeviceGuard -ErrorAction SilentlyContinue | Select-Object -First 1)
        $dg = if ($dgs.Count -gt 0) { $dgs[0] } else { $null }
        $row = [pscustomobject]@{
            virtualizationbasedsecuritystatus = Get-PropText $dg 'VirtualizationBasedSecurityStatus'
            availablesecurityproperties       = Get-PropText $dg 'AvailableSecurityProperties'
            securityservicesrunning           = Get-PropText $dg 'SecurityServicesRunning'
        }
    }
    Write-Probe 'deviceguard-status' (Format-IntList (Get-PropText $row 'virtualizationbasedsecuritystatus'))
    Write-Probe 'deviceguard-properties' (Format-IntList (Get-PropText $row 'availablesecurityproperties'))
    Write-Probe 'deviceguard-services' (Format-IntList (Get-PropText $row 'securityservicesrunning'))
}

# ---- 每个处理器的 CP 40xx ---------------------------------------------------------------------------------------------
# 注册表里的值是十进制数，不是十六进制：板上读到 CP 4020 为 0x286335522，前面的 0x 是旧代码加的，
# 按十进制读才是 0x11112222。
# 三种输入形式都收：十进制数字（板上就是这样）、"0x" 前缀的十六进制、REG_BINARY 转成的十六进制字符串。
# 输出一律 0x 加 16 位小写十六进制：十进制没有字节长度信息，补零到 16 位才好逐次比对。
# 都解析不出时打 unparsable，不崩、不打非 ASCII。
function ConvertFrom-CpuValue([string]$Text) {
    $t = "$Text".Trim()
    if ($t -match '^0[xX]([0-9A-Fa-f]{1,16})$') {
        return [Convert]::ToUInt64($Matches[1], 16)
    }
    if ($t -match '^\d{1,20}$') {
        # 板上 cpu4 的 1224979098931106066 超过 Int64，必须按 UInt64 解析。
        $v = [uint64]0
        if ([uint64]::TryParse($t, [ref]$v)) { return $v }
        return $null
    }
    if ($t -match '^[0-9A-Fa-f]{1,16}$') {
        return [Convert]::ToUInt64($t, 16)
    }
    $null
}
# 一个 CP 值打成一行或两行：第一行是名字与原值，表内的名字再解一个字段，单独一行紧跟其后。
function Format-CpuValue([string]$Name, [string]$Text) {
    $value = ConvertFrom-CpuValue $Text
    if ($null -eq $value) { return @("$Name unparsable") }
    $lines = [Collections.Generic.List[string]]::new()
    $lines.Add(('{0} 0x{1:x16}' -f $Name, $value))
    $f = $CpuFields[$Name]
    if ($null -ne $f) {
        $mask = [uint64]((1 -shl [int]$f.Width) - 1)
        $field = [int](($value -shr [int]$f.Shift) -band $mask)
        $lines.Add("$($f.Field) $field")
    }
    $lines.ToArray()
}
function Invoke-ProbeCpu {
    $rows = [Collections.Generic.List[object]]::new()
    $s = Get-SampleLines 'cp.txt'
    if ($null -ne $s) {
        foreach ($line in @($s)) {
            if ($line -match '^\s*(\d+)\s+(CP\s+40[0-9A-Fa-f]{2})\s+(\S+)\s*$') {
                $rows.Add([pscustomobject]@{ Cpu = [int]$Matches[1]; Name = $Matches[2]; Text = $Matches[3] })
            }
        }
    } elseif (-not $Sample) {
        # 每个处理器一个子键，值名形如 "CP 4000"。值可能是 8 字节 REG_BINARY，也可能是十六进制字符串。
        $root = 'HKLM:\HARDWARE\DESCRIPTION\System\CentralProcessor'
        foreach ($key in @(Get-ChildItem -LiteralPath $root -ErrorAction SilentlyContinue)) {
            $cpu = 0
            if (-not [int]::TryParse($key.PSChildName, [ref]$cpu)) { continue }
            $item = Get-ItemProperty -LiteralPath $key.PSPath -ErrorAction SilentlyContinue
            if ($null -eq $item) { continue }
            foreach ($p in @($item.PSObject.Properties)) {
                if ($p.Name -notmatch '^CP 40[0-9A-Fa-f]{2}$') { continue }
                $text = if ($p.Value -is [byte[]]) { '0x' + (($p.Value | ForEach-Object { $_.ToString('x2') }) -join '') } else { "$($p.Value)" }
                $rows.Add([pscustomobject]@{ Cpu = $cpu; Name = $p.Name; Text = $text })
            }
        }
    }
    # 字段行紧跟该 CPU 该 CP 行之后：PROBE cpu0 EL2 2 在 PROBE cpu0 CP 4020 0x… 的下一行。
    foreach ($r in $rows) {
        foreach ($line in @(Format-CpuValue $r.Name $r.Text)) { Write-Probe "cpu$($r.Cpu)" $line }
    }
}

# ---- Hyper-V 虚拟机监控程序事件 ---------------------------------------------------------------------------------------
function Format-EventLine([string]$Time, [string]$Id, [string]$Provider, [string]$Message) {
    $msg = ConvertTo-Ascii $Message
    if ($msg.Length -gt 200) { $msg = $msg.Substring(0, 200) }
    "time=$Time id=$Id provider=$Provider msg=$msg"
}
function Invoke-ProbeEvents {
    $rows = [Collections.Generic.List[object]]::new()
    $failures = [Collections.Generic.List[string]]::new()
    $s = Get-SampleLines 'events.txt'
    if ($null -ne $s) {
        # 样例也可以写一行 "unreadable <原因>"，用于在电脑上核对读不到时的输出。
        $one = @(@($s) | Where-Object { $_.Trim() })
        if ($one.Count -eq 1 -and $one[0] -match '^\s*unreadable\s+(\S.*?)\s*$') {
            Write-Probe 'event' "unreadable $($Matches[1])"
            return
        }
        if (@(@($s) | Where-Object { $_ -match '^\s*none\s*$' }).Count -eq 0) {
            foreach ($line in @($s)) {
                # 样例格式：<时间> <事件号> <提供程序> <消息>
                if ($line -match '^\s*(\S+)\s+(\d+)\s+(\S+)\s+(.*)$') {
                    $rows.Add([pscustomobject]@{ Time = $Matches[1]; Id = $Matches[2]; Provider = $Matches[3]; Message = $Matches[4] })
                }
            }
        }
    } elseif (-not $Sample) {
        # 提供程序名不随语言变化。没装 Hyper-V 时这类事件不存在，Get-WinEvent 也会抛错，但错误文字是本地化的。
        # 所以按错误编号区分：没有记录（Test-NoEventsError）算 none，其余算读不到，原因只写类型与 HRESULT。
        $logs = @('System', 'Application')
        try {
            $logs += @((Get-WinEvent -ListLog * -ErrorAction SilentlyContinue) | Where-Object { $_.LogName -like '*Hyper-V*' } | ForEach-Object { $_.LogName })
        } catch { }
        foreach ($log in @($logs | Select-Object -Unique)) {
            try {
                $events = @(Get-WinEvent -FilterHashtable @{ LogName = $log; ProviderName = $HyperVProvider } -MaxEvents $EventCount -ErrorAction Stop)
            } catch {
                $events = @()
                if (-not (Test-NoEventsError $_)) { $failures.Add("$log $(Format-Reason $_)") }
            }
            foreach ($e in $events) {
                $rows.Add([pscustomobject]@{
                        Time     = $e.TimeCreated.ToString('yyyy-MM-ddTHH:mm:ss')
                        Id       = "$($e.Id)"
                        Provider = "$($e.ProviderName)"
                        Message  = "$($e.Message)"
                    })
            }
        }
    } else {
        return                                              # 样例里没有这个文件：这一段不打
    }
    # 板上判据靠这一行区分"起不来"与"没记录"：读不到时先打一行原因，能读到的日志照常打事件行。
    if ($failures.Count -gt 0) { Write-Probe 'event' "unreadable $($failures[0])" }
    if ($rows.Count -eq 0) {
        if ($failures.Count -eq 0) { Write-Probe 'event' 'none' }
        return
    }
    foreach ($r in @($rows | Sort-Object Time -Descending | Select-Object -First $EventCount)) {
        Write-Probe 'event' (Format-EventLine $r.Time $r.Id $r.Provider $r.Message)
    }
}

# ---- Get-VMHost 与 Get-VMHostPartitionableGpu -------------------------------------------------------------------------
function Format-VmHostLine($Row) {
    'name={0} state={1} logical_processors={2} memory_gb={3} vm_path={4} vhd_path={5}' -f (Get-PropText $Row 'name'),
        (Get-PropText $Row 'state'), (Get-PropText $Row 'logical_processors'), (Get-PropText $Row 'memory_gb'),
        (Get-PropText $Row 'vm_path'), (Get-PropText $Row 'vhd_path')
}
# 六类资源的数值指显存、编码、解码三类各一对 Total/Available。计算的两对在旧版本没有，缺就给 n/a，
# 并在这一行之后另打一行 pvgpu<n>-not-reported 写明缺的是哪几个。
function Format-GpuLine($Row) {
    $format = 'name={0} valid_partition_counts={1} partition_count={2} total_video_memory={3} ' +
        'available_video_memory={4} total_encode={5} available_encode={6} total_decode={7} ' +
        'available_decode={8} total_compute={9} available_compute={10}'
    $format -f (Get-PropText $Row 'name'), (Get-PropText $Row 'valid_partition_counts'), (Get-PropText $Row 'partition_count'),
    (Get-PropText $Row 'total_video_memory'), (Get-PropText $Row 'available_video_memory'),
    (Get-PropText $Row 'total_encode'), (Get-PropText $Row 'available_encode'),
    (Get-PropText $Row 'total_decode'), (Get-PropText $Row 'available_decode'),
    (Get-PropText $Row 'total_compute'), (Get-PropText $Row 'available_compute')
}
# 字节数转 GB。文档里的样例带千位分隔符（TotalVRAM : 1,000,000,000），先去掉逗号与空格再解析。
function Format-GbText($Text) {
    $v = 0.0
    $plain = "$Text" -replace '[,\s]', ''
    if ([double]::TryParse($plain, [ref]$v) -and $v -gt 0) { return [string][math]::Round($v / 1GB) }
    'n/a'
}
# 六类资源里要记的八个数：显存取 TotalVRAM/AvailableVRAM，旧命令 Get-VMPartitionableGpu 没有这两个字段
# （开发板上恒 n/a，A10.2），Get-VMHostPartitionableGpu 才有。字段名与取值见
# ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-paravirtualization.md 的
# "Get-VMHostPartitionableGpu" 一节（TotalVRAM、AvailableVRAM、TotalEncode 一类，八个都在），
# 板上实测值见 docs/virtualization/partition/sw-partition/platform.md 的"TotalVRAM 为 1000000000"。
$GpuFieldNames = @('total_video_memory', 'available_video_memory', 'total_encode', 'available_encode',
    'total_decode', 'available_decode', 'total_compute', 'available_compute')
function ConvertTo-GpuRow($G) {
    [pscustomobject]@{
        name                   = Get-PropText $G 'Name'
        valid_partition_counts = Get-PropText $G 'ValidPartitionCounts'
        partition_count        = Get-PropText $G 'PartitionCount'
        total_video_memory     = Get-PropText $G 'TotalVRAM'
        available_video_memory = Get-PropText $G 'AvailableVRAM'
        total_encode           = Get-PropText $G 'TotalEncode'
        available_encode       = Get-PropText $G 'AvailableEncode'
        total_decode           = Get-PropText $G 'TotalDecode'
        available_decode       = Get-PropText $G 'AvailableDecode'
        total_compute          = Get-PropText $G 'TotalCompute'
        available_compute      = Get-PropText $G 'AvailableCompute'
    }
}
# 这一行里缺了哪几个资源字段。值照 reference.md 写 n/a，但缺字段与"值为 0"必须分开：
# 虚拟机平台版本不同时命令少几个属性，缺的那几个要单独打一行原因，不能静默变成 n/a。
function Get-GpuMissingFields($Row) {
    if ($null -eq $Row) { return @() }
    @($GpuFieldNames | Where-Object { $null -eq $Row.PSObject.Properties[$_] })
}
# 返回可分区 GPU 的个数，RESULT 行用它。
function Invoke-ProbeVmHost {
    $s = Get-SampleLines 'vmhost.txt'
    $hostRow = $null
    $gpuRows = [Collections.Generic.List[object]]::new()
    # 命令本身不在（旧版本 Hyper-V 模块只有已废弃的 Get-VMPartitionableGpu）：清单这一段改打一行原因，
    # 不再补一行 pvgpu none——"命令没有"与"清单为空"是两件事。
    $gpuCmdMissing = $false
    if ($null -ne $s) {
        if (@(@($s) | Where-Object { $_ -match '^\s*unavailable\s*$' }).Count -gt 0) {
            Write-Probe 'vmhost' 'unavailable'
            return 0
        }
        # 样例也可以写一行 "failed <原因>"，用于在电脑上核对读不到时的输出。
        $one = @(@($s) | Where-Object { $_.Trim() })
        if ($one.Count -eq 1 -and $one[0] -match '^\s*failed\s+(\S.*?)\s*$') {
            Write-Probe 'vmhost' "failed $($Matches[1])"
            return 0
        }
        foreach ($line in @($s)) {
            if ($line -match '^\s*host\s+(.*)$') { $hostRow = ConvertFrom-KeyValues @($Matches[1]) }
            if ($line -match '^\s*pvgpu\s+(.*)$') { $gpuRows.Add((ConvertFrom-KeyValues @($Matches[1]))) }
        }
    } elseif ($Sample) {
        return 0                                            # 样例里没有这个文件：这一段不打
    } else {
        # 没有 Hyper-V 模块时整段只写一行 unavailable：电脑上默认如此，不算错误。
        if (-not (Get-Module -ListAvailable -Name Hyper-V -ErrorAction SilentlyContinue)) {
            Write-Probe 'vmhost' 'unavailable'
            return 0
        }
        try {
            Import-Module -Name Hyper-V -ErrorAction Stop -WarningAction SilentlyContinue
        } catch {
            Write-Probe 'vmhost' 'unavailable'
            return 0
        }
        try {
            # 两条命令都关警告：旧命令已弃用时会打一条本地化警告，它会混进 PROBE 输出、变成非 ASCII
            # （开发板上出现过 "??: ??" 行）。Get-VMHostPartitionableGpu 不打印这类警告，仍一并关掉。
            $h = Get-VMHost -WarningAction SilentlyContinue -ErrorAction Stop
            $hostRow = [pscustomobject]@{
                name               = Get-PropText $h 'ComputerName'
                state              = Get-PropText $h 'State'
                logical_processors = Get-PropText $h 'LogicalProcessorCount'
                memory_gb          = Format-GbText (Get-PropText $h 'MemoryCapacity')
                vm_path            = Get-PropText $h 'VirtualMachinePath'
                vhd_path           = Get-PropText $h 'VirtualHardDiskPath'
            }
            # 可分区 GPU 用 Get-VMHostPartitionableGpu：旧命令 Get-VMPartitionableGpu 已废弃，也不返回显存字段
            # （开发板实测恒 n/a）。命令在旧版本 Hyper-V 模块里没有，这时打一行 not-reported，不判 failed。
            if ($null -eq (Get-Command -Name Get-VMHostPartitionableGpu -ErrorAction SilentlyContinue)) {
                Write-Probe 'pvgpu' 'not-reported reason=cmdlet-missing cmdlet=Get-VMHostPartitionableGpu'
                $gpuCmdMissing = $true
            } else {
                foreach ($g in @(Get-VMHostPartitionableGpu -WarningAction SilentlyContinue -ErrorAction Stop)) {
                    $gpuRows.Add((ConvertTo-GpuRow $g))
                }
            }
        } catch {
            # 模块在但服务没起来时这两条命令会失败：只报一行原因（异常类型与 HRESULT），不写本地化的错误文字。
            Write-Probe 'vmhost' "failed $(Format-Reason $_)"
            return 0
        }
    }
    if ($null -ne $hostRow) { Write-Probe 'vmhost' (Format-VmHostLine $hostRow) }
    $i = 0
    foreach ($g in $gpuRows) {
        Write-Probe "pvgpu$i" (Format-GpuLine $g)
        # 缺字段的那几个在行里是 n/a：紧跟一行原因，这一行不随平台版本变化而消失。
        $missing = @(Get-GpuMissingFields $g)
        if ($missing.Count -gt 0) {
            Write-Probe "pvgpu$i-not-reported" ("reason=property-missing fields=" + ($missing -join ','))
        }
        $i++
    }
    if ($i -eq 0 -and -not $gpuCmdMissing) { Write-Probe 'pvgpu' 'none' }
    $i
}

# ---- 两个注册表值 -----------------------------------------------------------------------------------------------------
# 键不存在给 key-missing，值不存在给 none，整数打成 0x 十六进制。
function Get-RegText([string]$Path, [string]$Name) {
    if (-not (Test-Path -LiteralPath $Path)) { return 'key-missing' }
    $item = Get-ItemProperty -LiteralPath $Path -ErrorAction SilentlyContinue
    if ($null -eq $item) { return 'key-missing' }
    $p = $item.PSObject.Properties[$Name]
    if ($null -eq $p) { return 'none' }
    if ($p.Value -is [int] -or $p.Value -is [long] -or $p.Value -is [uint32]) { return ('0x{0:x}' -f [uint64]$p.Value) }
    "$($p.Value)"
}
function Invoke-ProbeRegistry {
    $s = Get-SampleLines 'registry.txt'
    $row = if ($null -ne $s) { ConvertFrom-KeyValues @($s) } else { $null }
    if ($null -eq $row) {
        if ($Sample) { return }
        $row = [pscustomobject]@{
            gpu_virtualization_flags = Get-RegText 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers' 'GpuVirtualizationFlags'
            gpu_pv                   = Get-RegText 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters' 'GpuPv'
        }
    }
    Write-Probe 'registry-gpu-virtualization-flags' (Get-PropText $row 'gpu_virtualization_flags')
    Write-Probe 'registry-gpu-pv' (Get-PropText $row 'gpu_pv')
}

# ---- 主流程 -----------------------------------------------------------------------------------------------------------
if ($Sample -and -not (Test-Path -LiteralPath $Sample -PathType Container)) {
    [Console]::WriteLine("FAIL sample-dir $Sample")
    exit 2
}
Invoke-ProbeOs
Invoke-ProbeFeatures
Invoke-ProbeBcd
$hv = Invoke-ProbeComputer
Invoke-ProbeProcessor
Invoke-ProbeDeviceGuard
Invoke-ProbeCpu
Invoke-ProbeEvents
$pvGpu = Invoke-ProbeVmHost
Invoke-ProbeRegistry
[Console]::WriteLine("RESULT hypervisor=$(if ($hv) { 'present' } else { 'absent' }) pvgpu=$pvGpu")
exit 0
