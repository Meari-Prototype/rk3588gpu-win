# new-guest-vm.ps1：来宾虚拟机搭建。三个阶段：
#   Disk    不需要虚拟机监控程序。先核对宿主盘符 S 与 W 空着（Test-Path、Win32_LogicalDisk、
#           Get-Partition 三个信号），用 diskpart 建 40 GB 动态 VHDX（GPT：260 MB EFI、一个 MSR、
#           其余 NTFS；convert gpt 自己建的那个保留分区先删掉）。再按 VHDX 的磁盘号取这块盘的分区，
#           按访问路径（盘符，或 mountvol 按盘符查出的卷 GUID 路径）核对 S 落在 System 分区、
#           W 落在 Basic 分区，挂 ISO，按映像名选 IoT 企业版 LTSC 的索引，
#           dism 应用映像，bcdboot 写启动文件，来宾 BCD 开测试模式，放 unattend（跳过 OOBE、
#           建本地管理员 rkguest、自动登录），把宿主驱动库目录拷到来宾的 HostDriverStore\FileRepository\，
#           卸盘前先移除 S、W，再卸下 VHDX 与 ISO。
#   Vm      要 Hyper-V 在运行。建第 2 代虚拟机 rk-guest（2 个处理器、4 GB），按 GPU 半虚拟化的要求
#           设缓存类型与 MMIO、关安全启动、关检查点，加 GPU 分区适配器，启动，等 PowerShell Direct 可用。
#   Remove  先让来宾自己关机，60 秒不关再断电；再删虚拟机，硬盘保留。
#   Recover 虚拟机停止后再开机来宾卡在启动画面时的重开办法，按板上能开的做法：
#           强制关闭，去掉 GPU 分区适配器，不带 GPU 开机（来宾停在修复界面时发一次回车），
#           正常关机，加回 GPU 分区适配器，再开机。原理与依据见
#           docs\virtualization\kmd-pv\fault-cleanup\design.md 的"已知限制"。
# -DryRun 只打印将执行的命令（CMD 行）与将写的文件（FILE 行加内容），零写入。
# 每一处等都有上限：等 PowerShell Direct 用 -DirectTimeoutSec（缺省 900），每条外部命令（diskpart、dism、
# bcdboot、bcdedit）用 -ExternalTimeoutSec（缺省 900），一条 Stop-VM 用 $StopVmTimeoutSec（60）。
# 外部命令超时按整棵进程树结束；Stop-VM 超时改用 -TurnOff 断电。三种超时各打一行 INFO 写明原因。
# 来宾密码不在仓库里：-GuestPassword 没给时读用户目录里上次生成的值（%LOCALAPPDATA%\gpu-win\guest-password.txt，
# 不入库）；只有 -Stage Disk 会现生成一个并落盘（unattend 要把它建进来宾系统盘的 rkguest 账户）。-Stage Vm /
# Recover 在文件缺失或为空时直接停下：在来宾已建好以后现生成随机密码会与系统盘里的账户密码失配。打印与 -DryRun
# 的 FILE 行把密码换成 &lt;redacted&gt;，只有真正写进来宾系统盘的 unattend.xml 里有明文。取法与切换办法见
# docs\virtualization\platform\guest-vm\reference.md。
# 生成 diskpart 脚本、unattend 文本、驱动库目录名与命令清单的几段是纯函数：
# New-DiskpartScript、New-DiskpartDetachScript、New-DiskpartLettersScript、New-UnattendText、
# Get-DriverStoreDirName、New-DiskMountPlan 与 New-DiskApplyPlan，加上 New-VmPlan、New-RemovePlan、New-RecoverPlan；
# 判定盘符空闲与分区布局的是 Test-LetterFree 与 Test-DiskLayout。自测直接核对它们产出的文本与判定。
# 用法：
#   pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Disk -DryRun
#   pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Disk
#   pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Disk -Recreate
#   pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Vm
#   pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Remove
#   pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Recover
# 参数、每个阶段的每一步、输出行与失败处理见 docs\virtualization\platform\guest-vm\reference.md。
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Disk', 'Vm', 'Remove', 'Recover')]
    [string]$Stage,
    # 只打印将执行的命令与将写的文件，不执行命令、不写文件
    [switch]$DryRun,
    # 已有 rk-guest.vhdx 时先删掉再建；不给就停下，让人决定
    [switch]$Recreate,
    # 只给自测用：用样例文件代替挂上的 VHDX、盘符与分区，只跑盘符空闲与分区布局两条判定。
    # 给了它不查系统、不写文件、不执行任何命令。
    [string]$DiskFacts = '',
    # 来宾硬盘、ISO、diskpart 脚本与虚拟机目录都放在这个目录下
    [string]$GuestRoot = 'C:\rock5t\virt',
    # 自测注入用：宿主的 ImagePath。空表示从注册表读，板上就是这样
    [string]$DriverImagePath = '',
    # 自测注入用：ISO 里的映像名，用逗号分隔，按顺序当作 ImageIndex 1..n。空表示运行时读 ISO
    [string[]]$ImageNames = @(),
    # 来宾本地管理员的密码。不给时读用户目录里的上次值，没有就生成（见本文件开头的说明）
    [string]$GuestPassword = '',
    # 等 PowerShell Direct 可用，秒。板上实测 600 秒不够：新盘第一次开机要跑首次设置并重启两次
    # （docs\virtualization\platform\guest-vm\troubleshooting.md 的 600 秒那一行），按 1.5 倍留余量取 900。
    [ValidateRange(1, 86400)]
    [int]$DirectTimeoutSec = 900,
    # 一条外部命令（diskpart、dism、bcdboot、bcdedit）的上限，秒。映像写不下去、设备被占着时它们不返回。
    [ValidateRange(1, 86400)]
    [int]$ExternalTimeoutSec = 900
)
$ErrorActionPreference = 'Stop'

# -File 传参时数组会被拆成多个位置参数，所以映像名按逗号再切一次，两种写法都收。
$ImageNames = @(@($ImageNames) | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })

$Utf8NoBom = [Text.UTF8Encoding]::new($false)
$VmName = 'rk-guest'
$GuestAccount = 'rkguest'
# 来宾本地管理员 rkguest 的密码只用于这台来宾。仓库里不写明文：$GuestPassword 由参数或用户目录里的
# guest-password.txt 提供，没有时在真正运行前生成（-DryRun 只在内存里生成，不落盘）。取法见
# docs\virtualization\platform\guest-vm\reference.md 的"来宾账户与测试模式"一节。
$GuestComputerName = 'rk-guest'
$DiskSizeMb = 40960                  # 40 GB 动态 VHDX；diskpart 的 maximum 以 MB 计
$EfiSizeMb = 260
$MsrSizeMb = 16
$EfiLetter = 'S'                     # 来宾 EFI 分区在宿主上临时用的盘符
$WindowsLetter = 'W'                 # 来宾系统分区在宿主上临时用的盘符
$ProcessorCount = 2
$StartupMemoryGb = 4
$LowMmioGb = 1                       # GPU 半虚拟化要求 -LowMemoryMappedIoSpace 1GB
$HighMmioGb = 8                      # 要求 -HighMemoryMappedIoSpace 至少 8GB
$StopVmTimeoutSec = 60               # 一条 Stop-VM 的上限；超时按断电处理
$ImagePattern = 'IoT Enterprise LTSC'
# 宿主驱动库目录从服务键的 ImagePath 取，不解析 pnputil 的本地化输出。
$DriverStoreKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu'
$DriverStoreValue = 'ImagePath'
# 目录名必须正好是文档写的 rk3588gpu.inf_arm64_<16 位十六进制>：只取任意一段目录名的话，
# 指向同名前缀的别的目录（例如 FileRepository\foo\rk3588gpu.sys）也会被判合法，随后把 foo 拷进来宾。
$DriverStorePattern = '^\\SystemRoot\\System32\\DriverStore\\FileRepository\\(rk3588gpu\.inf_arm64_[0-9a-fA-F]{16})\\rk3588gpu\.sys$'

# ---- 输出与失败 -------------------------------------------------------------------------------------------------------
# 程序输出一律英文：经 ssh 传回的中文会乱码，自测也要能逐行比对。
function Out-Line([string]$Text) { [Console]::WriteLine($Text) }
# 失败一律走这里：末行是 "FAIL <步骤> <原因>"，退出码 1。原因只写我们自己拼的英文（外部程序的退出码、
# 异常类型名与 HRESULT），不带系统给的错误文字，因为后者随系统语言变化。
function Fail([string]$Step, [string]$Reason) {
    Out-Line "FAIL $Step $Reason"
    exit 1
}
function Format-Reason($ErrorRecord) {
    $ex = if ($null -ne $ErrorRecord) { $ErrorRecord.Exception } else { $null }
    if ($null -eq $ex) { return 'type=unknown hresult=0x00000000' }
    'type={0} hresult=0x{1:x8}' -f $ex.GetType().Name, $ex.HResult
}
# 步骤里的预期失败：原因是我们写的一句英文，执行器照原样打进 FAIL 行。
function Stop-Step([string]$Reason) { throw [System.InvalidOperationException]::new($Reason) }

# ---- 有上限的等待 -----------------------------------------------------------------------------------------------------
# 来宾不响应（过载、蓝屏、卡在装设备中间状态）时 Invoke-Command -VMName 与 Stop-VM 都不会自己返回，
# 脚本就会一直等。这两类命令交给一个线程作业跑，主线程只等到时限；外部命令（diskpart、dism、bcdboot、
# bcdedit）按进程等，超时结束整棵进程树。每种超时都打一行 INFO 写明是什么超时、等了多久。
function Invoke-BoundedJob([string]$Label, [scriptblock]$Block, [object[]]$Arguments, [int]$TimeoutSec) {
    $job = Start-ThreadJob -ScriptBlock $Block -ArgumentList $Arguments
    $timedOut = $null -eq (Wait-Job -Job $job -Timeout $TimeoutSec)
    $out = @()
    if (-not $timedOut) { $out = @(Receive-Job -Job $job -ErrorAction SilentlyContinue) }
    # 先 Stop-Job 再 Remove-Job：作业在跑时 Remove 会失败，留下一个完成不了的作业。
    try { Stop-Job -Job $job -ErrorAction SilentlyContinue } catch { }
    try { Remove-Job -Job $job -Force -ErrorAction SilentlyContinue } catch { }
    if ($timedOut) { Out-Line "INFO $Label timeout=$($TimeoutSec)s" }
    [pscustomobject]@{ TimedOut = $timedOut; Output = $out }
}
# 结束一个进程与它起的整棵进程树。Process.Kill($true) 由系统先枚举子进程再逐个结束，
# 只杀父进程会把 dism 起的 worker 留在宿主上。结束不掉时按 pid 再发一次。
function Stop-ProcessTree([Diagnostics.Process]$Process) {
    try { $Process.Kill($true) } catch { try { $Process.Kill() } catch { } }
    if (-not $Process.WaitForExit(10000)) {
        try { Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue } catch { }
        [void]$Process.WaitForExit(5000)
    }
}
# 起一条外部命令，两个输出流一路读空（不读会把子进程堵在管道上），最多等 $TimeoutSec 秒。
# 返回退出码（超时给 -1）、有没有超时与是否还活着。参数按 ArgumentList 逐条传，不拼命令行。
function Invoke-ProcessBounded([string]$Exe, [string[]]$Arguments, [int]$TimeoutSec) {
    $psi = [Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $Exe
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    foreach ($a in @($Arguments)) { [void]$psi.ArgumentList.Add("$a") }
    $p = [Diagnostics.Process]::new()
    $p.StartInfo = $psi
    $null = $p.Start()
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    $timedOut = -not $p.WaitForExit($TimeoutSec * 1000)
    if ($timedOut) { Stop-ProcessTree $p } else { $p.WaitForExit() }
    $code = if ($timedOut) { -1 } else { $p.ExitCode }
    $exited = $p.HasExited
    # 两个输出流都必须读空再关进程，免得留下挂着的读取任务；返回 stdout 行供 Get-LetterVolume 解析 mountvol 输出。
    $outText = ''
    try { $outText = $outTask.GetAwaiter().GetResult(); [void]$errTask.GetAwaiter().GetResult() } catch { }
    $p.Dispose()
    $lines = if ($timedOut -or -not $outText) { @() } else { @($outText -split "`r?`n" | Where-Object { $_ -ne '' }) }
    [pscustomobject]@{ ExitCode = $code; TimedOut = $timedOut; Exited = $exited; Lines = $lines }
}
# 调外部程序（diskpart、dism、bcdboot、bcdedit）：它们的输出会被本地化，一律丢弃，只看退出码。
# 返回退出码；超时或结束进程树后进程还在时打一行 INFO 并返回 -1。
function Invoke-ExternalCode([string]$Exe, [string[]]$Arguments) {
    $r = Invoke-ProcessBounded $Exe $Arguments $ExternalTimeoutSec
    if ($r.TimedOut) {
        Out-Line "INFO external-timeout exe=$Exe timeout=$($ExternalTimeoutSec)s tree-killed exited=$([int]$r.Exited)"
        return -1
    }
    $r.ExitCode
}
function Invoke-External([string]$Exe, [string[]]$Arguments) {
    $code = Invoke-ExternalCode $Exe $Arguments
    if ($code -eq -1) { Stop-Step "$Exe timeout=$($ExternalTimeoutSec)s" }
    if ($code -ne 0) { Stop-Step "$Exe exit=$code" }
}

# ---- 纯函数：取值 -----------------------------------------------------------------------------------------------------
# 宿主驱动库目录名：从 ImagePath 的目录段取。形如
# \SystemRoot\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_<16 位十六进制>\rk3588gpu.sys
# 目录段不合这个形式时返回 $null。不按 pnputil 的本地化输出解析。
function Get-DriverStoreDirName([string]$ImagePath) {
    if (-not $ImagePath) { return $null }
    if ($ImagePath -notmatch $DriverStorePattern) { return $null }
    $Matches[1]
}
# ImagePath 的取值与来源。Reason 为空表示解析成功；给不出的原因用英文词：
# empty（值为空）、format（形式不合）、value-missing（键在但值不在）、key-missing（键不在）、read-failed（读不了）。
function Get-DriverStoreInfo([string]$Injected) {
    $path = $Injected
    if (-not $path) {
        if (-not (Test-Path -LiteralPath $DriverStoreKey)) {
            return [pscustomobject]@{ Dir = $null; ImagePath = ''; Reason = 'key-missing' }
        }
        try {
            $item = Get-ItemProperty -LiteralPath $DriverStoreKey -ErrorAction Stop
        } catch {
            return [pscustomobject]@{ Dir = $null; ImagePath = ''; Reason = 'read-failed' }
        }
        $p = $item.PSObject.Properties[$DriverStoreValue]
        if ($null -eq $p) { return [pscustomobject]@{ Dir = $null; ImagePath = ''; Reason = 'value-missing' } }
        $path = "$($p.Value)"
        if (-not $path) { return [pscustomobject]@{ Dir = $null; ImagePath = ''; Reason = 'empty' } }
    }
    $dir = Get-DriverStoreDirName $path
    if (-not $dir) { return [pscustomobject]@{ Dir = $null; ImagePath = $path; Reason = 'format' } }
    [pscustomobject]@{ Dir = $dir; ImagePath = $path; Reason = '' }
}
# 按映像名选索引：名字里含 $Pattern 的映像必须恰好一个。选不出时返回 $null（调用方决定是停下还是打占位符）。
# $Images 的元素要有 ImageIndex 与 ImageName，与 Get-WindowsImage 的输出同形。
function Select-GuestImage($Images, [string]$Pattern) {
    $hits = @(@($Images) | Where-Object { $null -ne $_ -and "$($_.ImageName)" -like "*$Pattern*" })
    if ($hits.Count -ne 1) { return $null }
    $hits[0]
}
# 自测注入的映像名列表：按顺序当作 ImageIndex 1..n，与 install.wim 里的编号一致。
function New-ImageTable([string[]]$Names) {
    $list = [Collections.Generic.List[object]]::new()
    for ($i = 0; $i -lt @($Names).Count; $i++) {
        $list.Add([pscustomobject]@{ ImageIndex = $i + 1; ImageName = "$($Names[$i])" })
    }
    $list.ToArray()
}

# ---- 纯函数：文件内容 -------------------------------------------------------------------------------------------------
# 建盘脚本。convert gpt 自己就建一个 15 MB 的保留（MSR）分区，旧脚本又建一个 16 MB 的，盘上有两个 MSR
# [板上: logs/board/20261028-2340-virt/5b-vhdx-inspect.txt:18-21]。所以先删掉自动建的那个（分区 1），
# 再按 EFI、一个 MSR、其余 NTFS 建，最终三个分区。delete partition override 用来删掉非空的保留分区。
function New-DiskpartScript($Config) {
    $v = $Config.VhdxPath
    @(
        "create vdisk file=`"$v`" maximum=$($Config.DiskSizeMb) type=expandable"
        "select vdisk file=`"$v`""
        'attach vdisk'
        'convert gpt'
        'select partition 1'
        'delete partition override'
        "create partition efi size=$($Config.EfiSizeMb)"
        'format quick fs=fat32 label="System"'
        "assign letter=$($Config.EfiLetter)"
        "create partition msr size=$($Config.MsrSizeMb)"
        'create partition primary'
        'format quick fs=ntfs label="Windows"'
        "assign letter=$($Config.WindowsLetter)"
        'exit'
    )
}
# 卸下 VHDX 也用 diskpart：挂上是 diskpart 做的，卸下用同一个工具，免得两边对"挂上"的认定不一致。
function New-DiskpartDetachScript($Config) {
    $v = $Config.VhdxPath
    @(
        "select vdisk file=`"$v`""
        'detach vdisk'
        'exit'
    )
}
# 卸盘之前移除 S、W。移除失败不能拦住 detach：diskpart 的 /s 脚本在一条命令出错后不再执行后面的命令
# [板上: logs/board/20261028-2340-virt/5c-vhdx-assign-s.txt:16-19]，所以移除盘符与卸盘分成两份脚本。
# 先 detach 会把 S 留成残留盘符，重启之前它一直占着 S，下一次 assign 会报盘符不空闲
# [板上: logs/board/20261028-2340-virt/8-vhdx-letter-experiment.txt:61-66，移除之后的 Win32_LogicalDisk S: 为 0]。
function New-DiskpartLettersScript($Config) {
    $v = $Config.VhdxPath
    @(
        "select vdisk file=`"$v`""
        "select volume=$($Config.EfiLetter)"
        "remove letter=$($Config.EfiLetter)"
        "select volume=$($Config.WindowsLetter)"
        "remove letter=$($Config.WindowsLetter)"
        'exit'
    )
}
# XML 文本转义：账户名与密码要填进元素，含 & < > 时不转义就不是合法 XML。
function ConvertTo-XmlText([string]$Text) {
    "$Text" -replace '&', '&amp;' -replace '<', '&lt;' -replace '>', '&gt;'
}
# ---- 来宾密码的存放与生成 ---------------------------------------------------------------------------------------------
# 密码不写进仓库：生成的值存到用户目录（%LOCALAPPDATA%\gpu-win\guest-password.txt），run-in-guest.ps1、guest-hang-dump.ps1
# 与 new-guest-vm.ps1 三份脚本都从这里读；给了 -GuestPassword 就以参数为准，真实运行时写回同一个文件。
function Get-GuestPasswordPath {
    if ($env:LOCALAPPDATA) { return (Join-Path $env:LOCALAPPDATA 'gpu-win\guest-password.txt') }
    return (Join-Path $HOME '.gpu-win\guest-password.txt')
}
function Read-GuestPassword {
    $p = Get-GuestPasswordPath
    if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { return $null }
    $v = (Get-Content -LiteralPath $p -Raw).Trim()
    if ($v -eq '') { return $null }
    return $v
}
function Write-GuestPassword([string]$Password) {
    $p = Get-GuestPasswordPath
    $d = Split-Path -Parent $p
    if (-not (Test-Path -LiteralPath $d)) { New-Item -ItemType Directory -Force -Path $d | Out-Null }
    [IO.File]::WriteAllText($p, $Password + "`n", [Text.UTF8Encoding]::new($false))
    # 只留当前用户、Administrators（S-1-5-32-544）与 SYSTEM（S-1-5-18）完全控制，去掉继承来的其它 ACE。
    # 组用 SID，不依赖账户名与系统语言（照 tools\board\sdwin\write-sd.ps1 的 Set-AdminOnlyAcl）。
    $sid = [System.Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $code = Invoke-ExternalCode 'icacls.exe' @($p, '/inheritance:r', '/grant:r', "*${sid}:F", '/grant:r',
        '*S-1-5-32-544:F', '/grant:r', '*S-1-5-18:F')
    if ($code -ne 0) { throw "icacls failed on $p" }
}
# 20 位，取自去掉易混字符的字母数字；加密随机源，不用 Get-Random。
function New-GuestPassword {
    $chars = 'ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789'
    $bytes = [byte[]]::new(20)
    [System.Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($bytes)
    return (-join @($bytes | ForEach-Object { $chars[$_ % $chars.Length] }))
}
# 打印文件内容时把密码换成 &lt;redacted&gt;：日志、-DryRun 与自测都不出现明文。样例
# tools\virt\unattend-guest.xml 与 tools\test\virt\guest-vm\unattend.xml 写同一个转义形式，逐行比对。
function Protect-GuestPassword([string]$Line, [string]$Password) {
    if ([string]::IsNullOrEmpty($Password)) { return $Line }
    $escaped = ConvertTo-XmlText $Password
    $line = $Line.Replace($escaped, '&lt;redacted&gt;')
    if ($escaped -ne $Password) { $line = $line.Replace($Password, '&lt;redacted&gt;') }
    return $line
}
# 来宾的 unattend：跳过 OOBE 的联网与账户页、建本地管理员 rkguest、自动登录、设计算机名。
# 放到来宾系统盘 Windows\Panther\unattend.xml，首次启动时由 oobeSystem 与 specialize 两个 pass 读。
function New-UnattendText($Config) {
    $acct = ConvertTo-XmlText $Config.GuestAccount
    $pw = ConvertTo-XmlText $Config.Password
    $name = ConvertTo-XmlText $Config.ComputerName
    $armset = 'processorArchitecture="arm64" publicKeyToken="31bf3856ad364e35" language="neutral" versionScope="nonSxS"'
    $wcm = 'xmlns:wcm="http://schemas.microsoft.com/WMIConfig/2002/State" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance"'
    @(
        '<?xml version="1.0" encoding="utf-8"?>'
        '<!-- SPDX-License-Identifier: MIT -->'
        '<!-- Copyright (c) 2026 Meari -->'
        '<unattend xmlns="urn:schemas-microsoft-com:unattend">'
        '  <settings pass="specialize">'
        "    <component name=`"Microsoft-Windows-Shell-Setup`" $armset $wcm>"
        "      <ComputerName>$name</ComputerName>"
        '    </component>'
        '  </settings>'
        '  <settings pass="oobeSystem">'
        "    <component name=`"Microsoft-Windows-Shell-Setup`" $armset $wcm>"
        '      <OOBE>'
        '        <HideEULAPage>true</HideEULAPage>'
        '        <HideOnlineAccountScreens>true</HideOnlineAccountScreens>'
        '        <HideWirelessSetupInOOBE>true</HideWirelessSetupInOOBE>'
        '        <ProtectYourPC>3</ProtectYourPC>'
        '        <HideLocalAccountScreen>true</HideLocalAccountScreen>'
        '        <HideOEMRegistrationScreen>true</HideOEMRegistrationScreen>'
        '        <SkipMachineOOBE>true</SkipMachineOOBE>'
        '        <SkipUserOOBE>true</SkipUserOOBE>'
        '      </OOBE>'
        '      <UserAccounts>'
        '        <LocalAccounts>'
        '          <LocalAccount wcm:action="add">'
        "            <Name>$acct</Name>"
        "            <DisplayName>$acct</DisplayName>"
        '            <Group>Administrators</Group>'
        '            <Password>'
        "              <Value>$pw</Value>"
        '              <PlainText>true</PlainText>'
        '            </Password>'
        '          </LocalAccount>'
        '        </LocalAccounts>'
        '      </UserAccounts>'
        '      <AutoLogon>'
        '        <Enabled>true</Enabled>'
        '        <LogonCount>999999</LogonCount>'
        "        <Username>$acct</Username>"
        '        <Password>'
        "          <Value>$pw</Value>"
        '          <PlainText>true</PlainText>'
        '        </Password>'
        '      </AutoLogon>'
        '    </component>'
        '  </settings>'
        '</unattend>'
    )
}

# ---- 事实与判定：盘符空闲、分区布局 -----------------------------------------------------------------------------------
# 两条判定都只吃"事实对象"，live 与样例文件两条路径装配成同一个形状，判定只有一套。
# 事实对象的字段：
#   Attached    这块 VHDX 挂着没有
#   DiskNumber  它的磁盘号；没挂上时为 -1
#   Partitions  分区数组，每项 Number、Type、SizeMb、Access（访问路径数组）
#   Letters     盘符到事实的哈希表，每项 TestPath、LogicalDisk 与 Partition 三个布尔
#   Volumes     盘符到卷 GUID 路径（\\?\Volume{…}\）的哈希表，盘挂上、分配盘符之后由 mountvol 取；查不到的不放
function Format-FactBool([string]$Text) { "$Text" -ieq 'true' }
function New-DiskFactsObject {
    [pscustomobject]@{ Attached = $false; DiskNumber = -1; Partitions = @(); Letters = @{}; Volumes = @{} }
}
# 盘符空闲判定。三个信号任一命中就算占用：Test-Path、Win32_LogicalDisk、Get-Partition。
# FAIL 行只写前两个值：盘上残留盘符的样子就是这两个一假一真
# [板上: logs/board/20261028-2340-virt/5e-vhdx-assign-s2.txt:10-11，Test-Path S:\ 为 False、
# Win32_LogicalDisk S: 为 1]。第三个信号只参与判定，不写进 FAIL 行。
function Test-LetterFree([string]$Letter, $Facts) {
    $f = $null
    if ($null -ne $Facts -and $null -ne $Facts.Letters -and $Facts.Letters.ContainsKey($Letter)) {
        $f = $Facts.Letters[$Letter]
    }
    $testPath = if ($null -ne $f) { [bool]$f.TestPath } else { $false }
    $logicalDisk = if ($null -ne $f) { [bool]$f.LogicalDisk } else { $false }
    $partition = if ($null -ne $f -and $null -ne $f.PSObject.Properties['Partition']) { [bool]$f.Partition } else { $false }
    [pscustomobject]@{
        Free   = -not ($testPath -or $logicalDisk -or $partition)
        Reason = "letter=$Letter in use testpath=$testPath logicaldisk=$logicalDisk"
    }
}
# 分区布局判定：3 个分区、恰好一个 MSR、S 在 System 分区、W 在 Basic 分区，盘符按分区的访问路径认。
# 不用 Get-Partition -DriveLetter / Get-Volume -DriveLetter：EFI 分区分配了 S 之后这两条都报找不到对象，
# 按它们核对会把正确的盘判成失败 [板上: logs/board/20261028-2340-virt/5b-vhdx-inspect.txt:36-37、
# 8-vhdx-letter-experiment.txt:39-41]。
# 访问路径里也不一定有 "S:\"：板上盘挂着、S 已分配时，EFI 分区的访问路径只有一条卷 GUID 路径
# [板上: logs/board/20261029-virt/5-guest-disk-rework.txt:40]。所以盘符先用 mountvol 换成卷 GUID 路径
# （Get-LetterVolume），分区的访问路径含 "S:\" 或含这条卷 GUID 路径都算 S 在这个分区。
# 判据没有放宽：分区仍只取这块 VHDX 的，卷 GUID 路径一卷一条，对不上这块盘的分区就是 type=none。
function New-DiskLayoutResult([bool]$Ok, [string]$Reason, [string[]]$Checks) {
    [pscustomobject]@{ Ok = $Ok; Checks = @($Checks); Reason = $Reason }
}
function Test-PartitionHasLetter($Partition, [string]$Letter, [string]$Volume) {
    foreach ($a in @($Partition.Access)) {
        $s = "$a"
        if ($s -like "$($Letter):\*") { return $true }
        if ($Volume -and $s -ieq $Volume) { return $true }
    }
    $false
}
# 失败时把这块盘每个分区的类型与访问路径打出来：type=none 时要靠它看盘符为什么对不上。
function Format-PartitionLines($Facts) {
    foreach ($p in @($Facts.Partitions)) {
        $access = if (@($p.Access).Count -gt 0) { @($p.Access) -join ',' } else { '-' }
        "INFO partition number=$($p.Number) type=$($p.Type) size_mb=$($p.SizeMb) access=$access"
    }
}
function Test-DiskLayout($Facts) {
    $parts = @()
    if ($null -ne $Facts -and $null -ne $Facts.Partitions) { $parts = @($Facts.Partitions) }
    $checks = [Collections.Generic.List[string]]::new()
    if ($parts.Count -ne 3) {
        return (New-DiskLayoutResult $false "partition count=$($parts.Count) expected=3" @())
    }
    $msr = @($parts | Where-Object { "$($_.Type)" -eq 'Reserved' }).Count
    if ($msr -ne 1) { return (New-DiskLayoutResult $false "msr-count=$msr expected=1" @()) }
    $checks.Add('partition count=3 ok')
    $checks.Add('msr count=1 ok')
    foreach ($want in @([pscustomobject]@{ Letter = 'S'; Type = 'System' }, [pscustomobject]@{ Letter = 'W'; Type = 'Basic' })) {
        $vol = ''
        if ($null -ne $Facts -and $null -ne $Facts.Volumes -and $Facts.Volumes.ContainsKey($want.Letter)) {
            $vol = "$($Facts.Volumes[$want.Letter])"
        }
        $hit = @($parts | Where-Object { Test-PartitionHasLetter $_ $want.Letter $vol })
        $type = if ($hit.Count -gt 0) { "$($hit[0].Type)" } else { 'none' }
        if ($hit.Count -eq 0 -or $type -ne $want.Type) {
            # 带上盘符换到的卷 GUID 路径：type=none 时分得清是卷层没查到（none），还是查到了却不在这块盘上。
            $volText = if ($vol) { $vol } else { 'none' }
            return (New-DiskLayoutResult $false "letter=$($want.Letter) type=$type expected=$($want.Type) volume=$volText" $checks.ToArray())
        }
        $checks.Add("letter $($want.Letter) type=$($want.Type) ok")
    }
    New-DiskLayoutResult $true '' $checks.ToArray()
}
# 盘符的三个信号，live 用。Get-CimInstance 的 DeviceID 带冒号；-Filter 是 WQL，只能用单引号。
function Get-LetterFacts([string]$Letter) {
    [pscustomobject]@{
        TestPath    = [bool](Test-Path -LiteralPath "$($Letter):\")
        LogicalDisk = @(Get-CimInstance -ClassName Win32_LogicalDisk -Filter "DeviceID='$($Letter):'" -ErrorAction SilentlyContinue).Count -gt 0
        Partition   = @(Get-Partition -DriveLetter $Letter -ErrorAction SilentlyContinue).Count -gt 0
    }
}
# mountvol <盘符>: /L 的结果换成卷 GUID 路径，live 与事实文件共用这一份解析。
# 有挂载点时输出一行卷 GUID 路径，前面带空格；没有挂载点时退出码非零，输出一行本地化的错误文字。
# 除"退出码 0 且只有一行卷 GUID 路径"以外一律返回空串，判定按 volume=none 报。
function ConvertFrom-MountvolOutput([int]$ExitCode, [string[]]$Output) {
    if ($ExitCode -ne 0) { return '' }
    $lines = @(@($Output) | ForEach-Object { "$_".Trim() } | Where-Object { $_ })
    if ($lines.Count -eq 1 -and $lines[0] -match '^\\\\\?\\Volume\{[0-9A-Fa-f-]{36}\}\\$') { return $lines[0] }
    ''
}
# 盘符所在卷的卷 GUID 路径，live 用。只认 mountvol：板上 EFI 分区分配了 S 之后，Win32_Volume 列出这个卷但
# DriveLetter 为空，Get-Partition 与 Get-Volume 按 S 都查不到，刷新存储缓存也一样；mountvol S: /L 给出的
# 路径与分区 1 的 AccessPaths 逐字相同 [板上: logs/board/20261029-virt/6-letter-experiment.txt:9-15、:19-29]。
# 不用 Win32_LogicalDiskToPartition：它的分区序号从 0 起，且 Win32_DiskPartition 不数 MSR，换成
# PartitionNumber 还要再加一条规则 [推断：开发电脑上 Win32_DiskPartition 不列 MSR，板上未验证]。
function Get-LetterVolume([string]$Letter) {
    $r = Invoke-ProcessBounded 'mountvol.exe' @("$($Letter):", '/L') $ExternalTimeoutSec
    # 超时与退出码非零一样按查不到处理（volume=none）：这个函数只负责把这个卷的路径取回来。
    if ($r.TimedOut) { return '' }
    ConvertFrom-MountvolOutput $r.ExitCode $r.Lines
}
# 这块 VHDX 的分区事实，live 用：按磁盘号取全部分区，每个分区带访问路径。
# 磁盘号由调用方先核对再传进来：0 是系统盘，拿 0 去 Get-Partition 会把系统盘的分区当成来宾盘。
function Get-DiskFactsFromImage($Image) {
    $facts = New-DiskFactsObject
    $facts.Attached = [bool]$Image.Attached
    if (-not $facts.Attached) { return $facts }
    $facts.DiskNumber = [int]$Image.Number
    $facts.Partitions = @(Get-Partition -DiskNumber $facts.DiskNumber -ErrorAction Stop | ForEach-Object {
            [pscustomobject]@{
                Number = [int]$_.PartitionNumber
                Type   = "$($_.Type)"
                SizeMb = [int][math]::Round([double]$_.Size / 1MB)
                # MSR 没有访问路径时这里会取出一个空串，不滤掉就打成 "access="，与事实文件的 "access=-" 对不上
                # [板上: logs/board/20261029-virt/5-guest-disk-rework.txt:41]。
                Access = @(@($_.AccessPaths) | ForEach-Object { "$_" } | Where-Object { $_ })
            }
        })
    $facts
}
# 事实文件，只给自测用：每行一条，"#" 开头是注释，键值用空格分隔，值里没有空格（mountvol 的 out 除外）。
#   disk attached=<True|False> number=<磁盘号>
#   partition number=<号> type=<System|Reserved|Basic> size_mb=<MB> access=<访问路径，逗号分隔，没有写 ->
#   letter <S|W> testpath=<True|False> logicaldisk=<True|False>
#   mountvol <S|W> exit=<退出码> out=<输出原文>
#       盘挂上、分配盘符之后 mountvol <盘符>: /L 的结果。out 取到行尾：错误文字带空格，路径前面也带空格。
# 一个文件就是一次现场快照，写法见 tools\test\virt\README.md。认不出的行跳过，不让样例拼错导致脚本崩。
function Read-DiskFacts([string]$Path) {
    $facts = New-DiskFactsObject
    $parts = [Collections.Generic.List[object]]::new()
    foreach ($line in [IO.File]::ReadAllLines($Path)) {
        $t = $line.Trim()
        if (-not $t -or $t.StartsWith('#')) { continue }
        $m = [regex]::Match($t, '^(disk|partition|letter|mountvol)\s+(.*)$')
        if (-not $m.Success) { continue }
        $kind = $m.Groups[1].Value
        $rest = $m.Groups[2].Value
        # letter 与 mountvol 记录的盘符是一个裸值，不是键值对：letter S testpath=False logicaldisk=False
        $letter = ''
        if ($kind -eq 'letter' -or $kind -eq 'mountvol') {
            $lm = [regex]::Match($rest, '^(\S+)\s+(.*)$')
            if ($lm.Success) {
                $letter = $lm.Groups[1].Value.ToUpperInvariant()
                $rest = $lm.Groups[2].Value
            }
        }
        $kv = [ordered]@{}
        foreach ($p in [regex]::Matches($rest, '([A-Za-z_]+)=(\S+)')) {
            $kv[$p.Groups[1].Value.ToLowerInvariant()] = $p.Groups[2].Value
        }
        switch ($kind) {
            'disk' {
                if ($kv.Contains('attached')) { $facts.Attached = Format-FactBool $kv['attached'] }
                $n = 0
                if ($kv.Contains('number') -and [int]::TryParse($kv['number'], [ref]$n)) { $facts.DiskNumber = $n }
            }
            'partition' {
                $n = 0
                $size = 0
                if ($kv.Contains('number')) { [void][int]::TryParse($kv['number'], [ref]$n) }
                if ($kv.Contains('size_mb')) { [void][int]::TryParse($kv['size_mb'], [ref]$size) }
                $access = @()
                if ($kv.Contains('access') -and $kv['access'] -ne '-') { $access = @($kv['access'] -split ',') }
                $parts.Add([pscustomobject]@{
                        Number = $n
                        Type   = if ($kv.Contains('type')) { $kv['type'] } else { '' }
                        SizeMb = $size
                        Access = $access
                    })
            }
            'letter' {
                if (-not $letter) { continue }
                $facts.Letters[$letter] = [pscustomobject]@{
                    TestPath    = if ($kv.Contains('testpath')) { Format-FactBool $kv['testpath'] } else { $false }
                    LogicalDisk = if ($kv.Contains('logicaldisk')) { Format-FactBool $kv['logicaldisk'] } else { $false }
                    Partition   = if ($kv.Contains('partition')) { Format-FactBool $kv['partition'] } else { $false }
                }
            }
            'mountvol' {
                # 输出原文交给 live 用的同一个解析函数，样例因此也核对了去空白与报错时的处理。
                $mm = [regex]::Match($rest, '^exit=(-?\d+)(?:\s+out=(.*))?$')
                $code = 0
                if ($letter -and $mm.Success -and [int]::TryParse($mm.Groups[1].Value, [ref]$code)) {
                    $v = ConvertFrom-MountvolOutput $code @($mm.Groups[2].Value)
                    if ($v) { $facts.Volumes[$letter] = $v }
                }
            }
        }
    }
    $facts.Partitions = $parts.ToArray()
    $facts
}

# ---- 计划：命令清单。每一项是 "命令" 或 "写一个文件"，执行时按顺序走 ----
# 命令项带两行命令文本：Text 给 -DryRun 打，带 <iso-drive> 与 <index> 这类占位符；LiveText 给真实运行打，
# 用执行到这里才取到的值。真实运行打带占位符的那一行会误导人，照着它手工重跑就找不到盘符。
function New-CmdStep([string]$Name, [string]$Text, [scriptblock]$Run, [scriptblock]$LiveText = $null) {
    [pscustomobject]@{ Name = $Name; Kind = 'cmd'; Text = $Text; Path = ''; Content = @(); Run = $Run; LiveText = $LiveText }
}
function New-FileStep([string]$Name, [string]$Path, [string[]]$Content) {
    [pscustomobject]@{ Name = $Name; Kind = 'file'; Text = "write $Path"; Path = $Path; Content = @($Content); Run = $null }
}
# Disk 的前半段：核对盘符空着、建硬盘、挂 ISO、取映像列表。挂上 ISO 之后才知道盘符，所以命令清单里写
# <iso-drive>，真实运行打的是当场的盘符。
function New-DiskMountPlan($Config) {
    $letters = "$($Config.EfiLetter),$($Config.WindowsLetter)"
    $steps = [Collections.Generic.List[object]]::new()
    # 盘符核对放在 diskpart 之前、写任何文件之前：S 或 W 已被别的卷占用时，assign letter 会把那个卷的
    # 盘符改掉，之后 dism 就写到别人的卷上。停下时什么都还没挂、也还没写。
    # 三个信号都查：残留盘符在 Win32_LogicalDisk 里有、Test-Path 可能是 False。
    $steps.Add((New-CmdStep 'check-letters' "Test-LetterFree $letters" {
                param($c, $s)
                $want = @($c.EfiLetter, $c.WindowsLetter)
                $facts = New-DiskFactsObject
                foreach ($l in $want) { $facts.Letters[$l] = Get-LetterFacts $l }
                foreach ($l in $want) {
                    $free = Test-LetterFree $l $facts
                    if (-not $free.Free) { Stop-Step $free.Reason }
                }
                Out-Line "CHECK letters $($want -join ',') free ok"
            }))
    $steps.Add((New-FileStep 'write-diskpart' $Config.DiskpartPath (New-DiskpartScript $Config)))
    # 卸盘与移除盘符用的两份 diskpart 脚本先于 attach 写好：attach 之后任何一步失败都要用它们收尾，
    # 不必等走到最后一步。
    $steps.Add((New-FileStep 'write-diskpart-detach' $Config.DiskpartDetachPath (New-DiskpartDetachScript $Config)))
    $steps.Add((New-FileStep 'write-diskpart-letters' $Config.DiskpartLettersPath (New-DiskpartLettersScript $Config)))
    $steps.Add((New-CmdStep 'diskpart' "diskpart.exe /s $($Config.DiskpartPath)" {
                param($c, $s)
                Invoke-External 'diskpart.exe' @('/s', $c.DiskpartPath)
            }))
    # attach 之后、盘符还在时核对分区布局：3 个分区、一个 MSR、S 在 System、W 在 Basic。
    # 盘符按分区的访问路径认，不用 Get-Partition -DriveLetter：EFI 分区的盘符它查不到。
    # 访问路径里没有 "S:\" 时按卷 GUID 路径认，所以先用 mountvol 按盘符取两个卷的卷 GUID 路径。
    $steps.Add((New-CmdStep 'check-partition' 'Get-Partition -DiskNumber <vhdx-disk> | Select-Object PartitionNumber, Type, Size, AccessPaths' {
                param($c, $s)
                $img = Get-DiskImage -ImagePath $c.VhdxPath -ErrorAction Stop
                if (-not $img.Attached) { Stop-Step "vhdx not attached path=$($c.VhdxPath)" }
                # 磁盘号必须是正整数：0 是系统盘，写错会把系统盘的分区当来宾盘核。
                if ("$($img.Number)" -notmatch '^[1-9][0-9]*$') {
                    Invoke-DiskCleanup $c $s
                    Fail 'disk-disknumber' "number=$($img.Number) path=$($c.VhdxPath)"
                }
                $facts = Get-DiskFactsFromImage $img
                foreach ($l in @($c.EfiLetter, $c.WindowsLetter)) {
                    $v = Get-LetterVolume $l
                    if ($v) { $facts.Volumes[$l] = $v }
                }
                $layout = Test-DiskLayout $facts
                foreach ($x in @($layout.Checks)) { Out-Line "CHECK $x" }
                if (-not $layout.Ok) {
                    foreach ($x in @(Format-PartitionLines $facts)) { Out-Line $x }
                    Stop-Step $layout.Reason
                }
            }))
    $steps.Add((New-CmdStep 'mount-iso' "Mount-DiskImage -ImagePath $($Config.IsoPath)" {
                param($c, $s)
                Mount-DiskImage -ImagePath $c.IsoPath -ErrorAction Stop | Out-Null
                $s.IsoMounted = $true
            }))
    $steps.Add((New-CmdStep 'iso-drive' "Get-DiskImage -ImagePath $($Config.IsoPath) | Get-Volume | Select-Object -ExpandProperty DriveLetter" {
                param($c, $s)
                $letter = @(Get-DiskImage -ImagePath $c.IsoPath -ErrorAction Stop | Get-Volume -ErrorAction Stop |
                    Select-Object -ExpandProperty DriveLetter)
                if ($letter.Count -ne 1 -or -not "$($letter[0])") {
                    Stop-Step "iso-drive count=$($letter.Count) for $($c.IsoPath)"
                }
                $s.IsoDrive = "$($letter[0])"
                Out-Line "CHECK iso-drive=$($s.IsoDrive) ok"
            }))
    $steps.Add((New-CmdStep 'image-list' 'Get-WindowsImage -ImagePath <iso-drive>:\sources\install.wim' {
                param($c, $s)
                $wim = "$($s.IsoDrive):\sources\install.wim"
                $s.Images = @(Get-WindowsImage -ImagePath $wim -ErrorAction Stop)
                Out-Line "CHECK install-wim count=$($s.Images.Count) ok"
            } {
                param($c, $s)
                "Get-WindowsImage -ImagePath $($s.IsoDrive):\sources\install.wim"
            }))
    $steps.ToArray()
}
# Disk 的后半段：应用映像、写启动文件、开来宾测试模式、放 unattend、拷驱动库、卸下 VHDX 与 ISO。
# $ImageIndex 为 0 表示还没选出来（-DryRun 没给 -ImageNames），命令清单里写 <index>。
function New-DiskApplyPlan($Config, [int]$ImageIndex) {
    $indexText = if ($ImageIndex -gt 0) { "$ImageIndex" } else { '<index>' }
    $storeDir = if ($Config.DriverStoreDir) { "$($Config.DriverStoreDir)" } else { '<driver-store-dir>' }
    $win = "$($Config.WindowsLetter):"
    $efi = "$($Config.EfiLetter):"
    $destRoot = "$win\Windows\System32\HostDriverStore\FileRepository"
    $steps = [Collections.Generic.List[object]]::new()
    $steps.Add((New-CmdStep 'apply-image' ('dism.exe /Apply-Image /ImageFile:<iso-drive>:\sources\install.wim /Index={0} /ApplyDir:{1}\' -f $indexText, $win) {
                param($c, $s)
                Invoke-External 'dism.exe' @('/Apply-Image', "/ImageFile:$($s.IsoDrive):\sources\install.wim",
                    "/Index=$($s.ImageIndex)", "/ApplyDir:$($c.WindowsLetter):\")
            } {
                param($c, $s)
                "dism.exe /Apply-Image /ImageFile:$($s.IsoDrive):\sources\install.wim /Index=$($s.ImageIndex) /ApplyDir:$($c.WindowsLetter):\"
            }))
    $steps.Add((New-CmdStep 'bcdboot' "bcdboot.exe $win\Windows /s $efi /f UEFI" {
                param($c, $s)
                Invoke-External 'bcdboot.exe' @("$($c.WindowsLetter):\Windows", '/s', "$($c.EfiLetter):", '/f', 'UEFI')
            }))
    $steps.Add((New-CmdStep 'testsigning' "bcdedit.exe /store $efi\EFI\Microsoft\Boot\BCD /set {default} testsigning on" {
                param($c, $s)
                Invoke-External 'bcdedit.exe' @('/store', "$($c.EfiLetter):\EFI\Microsoft\Boot\BCD", '/set', '{default}',
                    'testsigning', 'on')
            }))
    $steps.Add((New-FileStep 'write-unattend' "$win\Windows\Panther\unattend.xml" (New-UnattendText $Config)))
    $steps.Add((New-CmdStep 'driverstore-dir' "New-Item -ItemType Directory -Force -Path $destRoot" {
                param($c, $s)
                New-Item -ItemType Directory -Force -Path "$($c.WindowsLetter):\Windows\System32\HostDriverStore\FileRepository" |
                    Out-Null
            }))
    $steps.Add((New-CmdStep 'driverstore-copy' "Copy-Item -Path C:\Windows\System32\DriverStore\FileRepository\$storeDir -Destination $destRoot -Recurse -Force" {
                param($c, $s)
                $src = Join-Path 'C:\Windows\System32\DriverStore\FileRepository' $c.DriverStoreDir
                $dest = "$($c.WindowsLetter):\Windows\System32\HostDriverStore\FileRepository"
                if (-not (Test-Path -LiteralPath $src)) { Stop-Step "driver-store missing $src" }
                Copy-Item -LiteralPath $src -Destination $dest -Recurse -Force -ErrorAction Stop
            }))
    # 来宾里的固定路径 C:\rock5t 与 C:\rock5t\tmp：D3D 用户态驱动只在后者存在时写日志，
    # 开关文件也放在这两处（来宾里不改位置）。建盘时建好，运行时不由驱动自己建——
    # dwm 之类的进程提不了权，建目录会失败。写 W: 盘上的 rock5t\tmp，父目录一并建。
    $steps.Add((New-CmdStep 'guest-rock5t-dir' "New-Item -ItemType Directory -Force -Path $win\rock5t\tmp" {
                param($c, $s)
                New-Item -ItemType Directory -Force -Path "$($c.WindowsLetter):\rock5t\tmp" | Out-Null
            }))
    # 先移除 S、W 再卸盘：先 detach 会把 S 留成残留盘符。移除失败只打 INFO，不拦住卸盘：
    # diskpart 的 /s 脚本一条命令出错后，后面的命令都不执行，所以两份脚本分开。
    $steps.Add((New-CmdStep 'diskpart-letters' "diskpart.exe /s $($Config.DiskpartLettersPath)" {
                param($c, $s)
                $code = Invoke-ExternalCode 'diskpart.exe' @('/s', $c.DiskpartLettersPath)
                if ($code -ne 0) {
                    Out-Line "INFO letter-remove failed letters=$($c.EfiLetter),$($c.WindowsLetter) exit=$code"
                }
            }))
    $steps.Add((New-CmdStep 'diskpart-detach' "diskpart.exe /s $($Config.DiskpartDetachPath)" {
                param($c, $s)
                Invoke-External 'diskpart.exe' @('/s', $c.DiskpartDetachPath)
            }))
    $steps.Add((New-CmdStep 'dismount-iso' "Dismount-DiskImage -ImagePath $($Config.IsoPath)" {
                param($c, $s)
                Dismount-DiskImage -ImagePath $c.IsoPath -ErrorAction Stop | Out-Null
                $s.IsoMounted = $false
            }))
    $steps.ToArray()
}
# Vm：第 2 代虚拟机，按 GPU 半虚拟化的来宾要求设一遍，再启动、等 PowerShell Direct。
function New-VmPlan($Config) {
    $n = $Config.VmName
    @(
        New-CmdStep 'new-vm' ("New-VM -Name {0} -Generation 2 -MemoryStartupBytes {1}GB -VHDPath {2} -Path {3}" -f
            $n, $Config.StartupMemoryGb, $Config.VhdxPath, $Config.VmDir) {
            param($c, $s)
            New-VM -Name $c.VmName -Generation 2 -MemoryStartupBytes "$($c.StartupMemoryGb)GB" -VHDPath $c.VhdxPath `
                -Path $c.VmDir -ErrorAction Stop | Out-Null
        }
        New-CmdStep 'processor-count' "Set-VM -Name $n -ProcessorCount $($Config.ProcessorCount)" {
            param($c, $s)
            Set-VM -Name $c.VmName -ProcessorCount $c.ProcessorCount -ErrorAction Stop
        }
        New-CmdStep 'guest-controlled-cache' "Set-VM -Name $n -GuestControlledCacheTypes `$true" {
            param($c, $s)
            Set-VM -Name $c.VmName -GuestControlledCacheTypes $true -ErrorAction Stop
        }
        New-CmdStep 'low-mmio' "Set-VM -Name $n -LowMemoryMappedIoSpace $($Config.LowMmioGb)GB" {
            param($c, $s)
            Set-VM -Name $c.VmName -LowMemoryMappedIoSpace "$($c.LowMmioGb)GB" -ErrorAction Stop
        }
        New-CmdStep 'high-mmio' "Set-VM -Name $n -HighMemoryMappedIoSpace $($Config.HighMmioGb)GB" {
            param($c, $s)
            Set-VM -Name $c.VmName -HighMemoryMappedIoSpace "$($c.HighMmioGb)GB" -ErrorAction Stop
        }
        New-CmdStep 'checkpoint-type' "Set-VM -Name $n -CheckpointType Disabled" {
            param($c, $s)
            Set-VM -Name $c.VmName -CheckpointType Disabled -ErrorAction Stop
        }
        New-CmdStep 'secure-boot' "Set-VMFirmware -VMName $n -EnableSecureBoot Off" {
            param($c, $s)
            Set-VMFirmware -VMName $c.VmName -EnableSecureBoot Off -ErrorAction Stop
        }
        New-CmdStep 'gpu-partition' "Add-VMGpuPartitionAdapter -VMName $n" {
            param($c, $s)
            Add-VMGpuPartitionAdapter -VMName $c.VmName -ErrorAction Stop | Out-Null
        }
        New-CmdStep 'start-vm' "Start-VM -Name $n" {
            param($c, $s)
            Start-VM -Name $c.VmName -ErrorAction Stop | Out-Null
        }
        New-CmdStep 'powershell-direct' ("Wait-PowerShellDirect -VMName {0} -Account {1} -TimeoutSeconds {2}" -f
            $n, $Config.GuestAccount, $Config.DirectTimeoutSec) {
            param($c, $s)
            # 来宾首次启动要装设备、重启一次，起来之前 Invoke-Command 会失败。每 15 秒试一次，直到超时。
            # 每一次尝试本身也有上限（15 秒，或到时限前剩的秒数）：来宾整体不响应时 Invoke-Command -VMName
            # 不会自己返回，只有外层循环的时限是拦不住它的。
            $deadline = (Get-Date).AddSeconds($c.DirectTimeoutSec)
            $attempts = 0
            $lastError = 'none'
            while ((Get-Date) -lt $deadline) {
                $attempts++
                $left = [int][Math]::Floor(($deadline - (Get-Date)).TotalSeconds)
                if ($left -lt 1) { break }
                $limit = [Math]::Min(15, $left)
                $r = Invoke-BoundedJob 'powershell-direct' {
                    param($vmName, $account, $password)
                    # 失败原因带回主线程：一条单行 [direct-error]，字段与 run-in-guest.ps1 的 [rk-error] 相同。
                    # 消息里的空白折成单空格、非 ASCII 换成 ?：输出要能逐行比对，经 ssh 传回的中文会乱码。
                    try {
                        $cred = [pscredential]::new($account, (ConvertTo-SecureString $password -AsPlainText -Force))
                        @(Invoke-Command -VMName $vmName -Credential $cred -ScriptBlock { $env:COMPUTERNAME } -ErrorAction Stop)
                    } catch {
                        $ex = $_.Exception
                        $inner = if ($null -ne $ex.InnerException) { "$($ex.InnerException.Message)" } else { '-' }
                        $inner = (($inner -replace '\s+', ' ').Trim() -replace '[^ -~]', '?')
                        if ($inner.Length -gt 200) { $inner = $inner.Substring(0, 200) }
                        $fq = ("$($_.FullyQualifiedErrorId)" -replace '\s+', ' ').Trim() -replace '[^ -~]', '?'
                        "[direct-error] type=$($ex.GetType().Name) hresult=0x$($ex.HResult.ToString('x8')) fq=$fq inner=$inner"
                    }
                } @($c.VmName, $c.GuestAccount, $c.Password) $limit
                $out = @($r.Output)
                $name = @($out | Where-Object { -not ($_ -is [string] -and $_ -match '^\[direct-error\] ') -and "$_".Trim() })
                if (-not $r.TimedOut -and $name.Count -ge 1 -and "$($name[0])".Trim()) {
                    Out-Line "CHECK powershell-direct name=$("$($name[0])".Trim()) ok"
                    return
                }
                # 每轮一行 WARN 记下这一轮为什么没取到名字；超时时的 FAIL 行带上最后一次。
                $errLine = @($out | Where-Object { $_ -is [string] -and $_ -match '^\[direct-error\] ' }) | Select-Object -First 1
                if ($errLine) { $lastError = $errLine -replace '^\[direct-error\] ', '' }
                elseif ($r.TimedOut) { $lastError = "job-timeout=$limit" }
                else { $lastError = 'no-output' }
                Out-Line "WARN powershell-direct attempt=$attempts reason=$lastError"
                # 等待放在每次尝试之后：取回空名字时也要等，不然这个循环会紧转到时限。
                Start-Sleep -Seconds 15
            }
            Stop-Step "powershell-direct timeout=$($c.DirectTimeoutSec)s vm=$($c.VmName) attempts=$attempts last=$lastError"
        }
    )
}
# 等虚拟机变成 Off：每 2 秒看一次，最多 $TimeoutSec 秒，返回最后看到的状态。
# 虚拟机已经不在了也按 Off 返回：随后就删它，这一步不区分。
function Wait-VmOff($Config, [int]$TimeoutSec) {
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ($true) {
        $vm = @(Get-VM -Name $Config.VmName -ErrorAction SilentlyContinue)
        if ($vm.Count -eq 0) { return 'Off' }
        if ("$($vm[0].State)" -eq 'Off') { return 'Off' }
        if ((Get-Date) -ge $deadline) { return "$($vm[0].State)" }
        Start-Sleep -Seconds 2
    }
}
# 关机：Stop-VM 发集成服务的关机请求并等来宾关完；请求发不出只记 INFO 不拦住（删虚拟机与重开
# 都不关心来宾是怎么关的），60 秒还不关再断电。虚拟机已经是 Off 或不存在时直接回 Off，方便重复跑。
# Stop-VM 没有 -NoWait 这个参数（板上实测会 ParameterBindingException），来宾没应答时它就一直在等；
# 因此这一条也按 $StopVmTimeoutSec 限时，超时就打一行原因改走 -TurnOff 断电。
function Invoke-GracefulStop($Config) {
    $vm = @(Get-VM -Name $Config.VmName -ErrorAction SilentlyContinue)
    if ($vm.Count -eq 0) { return 'Off' }
    if ("$($vm[0].State)" -eq 'Off') { return 'Off' }
    $r = Invoke-BoundedJob 'stop-vm' {
        param($vmName)
        try {
            Stop-VM -Name $vmName -ErrorAction Stop
            'ok'
        } catch {
            'failed type=' + $_.Exception.GetType().Name
        }
    } @($Config.VmName) $StopVmTimeoutSec
    if (-not $r.TimedOut) {
        $text = "$(@($r.Output)[0])"
        if ($text -ne 'ok') { Out-Line "INFO stop-vm request failed $text" }
    }
    $state = Wait-VmOff $Config 60
    if ($state -ne 'Off') {
        Out-Line "INFO vm-state=$state stop=force"
        $f = Invoke-BoundedJob 'stop-vm-turnoff' {
            param($vmName)
            Stop-VM -Name $vmName -TurnOff -Force -ErrorAction Stop
        } @($Config.VmName) $StopVmTimeoutSec
        if ($f.TimedOut) { Out-Line "INFO vm-state=$state stop=force timeout=$($StopVmTimeoutSec)s" }
        $state = Wait-VmOff $Config 60
    }
    $state
}
# 等虚拟机心跳变 Ok：每 2 秒看一次，最多 $TimeoutSec 秒，返回最后看到的心跳值。
# Get-VM 的 Heartbeat 属性：NoContact = 集成服务没有应答（来宾没起来或停在修复界面），
# Ok 开头（如 OkApplicationsUnknown）= 来宾在运行。
function Wait-VmHeartbeatOk($Config, [int]$TimeoutSec) {
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $last = 'NoContact'
    while ($true) {
        $vm = @(Get-VM -Name $Config.VmName -ErrorAction SilentlyContinue)
        if ($vm.Count -gt 0) {
            $last = "$($vm[0].Heartbeat)"
            if ($last -like 'Ok*') { return $last }
        }
        if ((Get-Date) -ge $deadline) { return $last }
        Start-Sleep -Seconds 2
    }
}
# 给来宾发一次回车（键码 13，板上 19c-repair-enter.txt 的 KEY 13）：不带 GPU 开机时来宾常停在
# 修复界面，心跳一直 NoContact，回车让修复界面按默认项继续启动。经 Hyper-V 的 Msvm_Keyboard 注入；
# 拿不到键盘实例或注入失败只打 INFO——来宾不在修复界面时不需要回车，这一步不因此失败。
function Send-GuestEnter($Config) {
    try {
        $cs = @(Get-CimInstance -Namespace root/virtualization/v2 -ClassName Msvm_ComputerSystem `
            -Filter "ElementName='$($Config.VmName)'" -ErrorAction Stop)
        if ($cs.Count -eq 0) { Out-Line 'INFO key vm-not-found'; return }
        $kb = @(Get-CimAssociatedInstance -InputObject $cs[0] -ResultClassName Msvm_Keyboard -ErrorAction Stop)
        if ($kb.Count -eq 0) { Out-Line 'INFO key keyboard-not-found'; return }
        $r = Invoke-CimMethod -InputObject $kb[0] -MethodName PressKey -Arguments @{ keyCode = 13 } -ErrorAction Stop
        Out-Line "INFO key enter return=$($r.ReturnValue)"
    } catch {
        Out-Line "INFO key failed type=$($_.Exception.GetType().Name)"
    }
}
# Remove：关机、删虚拟机，硬盘留着。
function New-RemovePlan($Config) {
    $n = $Config.VmName
    @(
        New-CmdStep 'stop-vm' "Stop-VM -Name $n" {
            param($c, $s)
            # 顺序表里的"关机"走 Invoke-GracefulStop：Stop-VM 没有 -NoWait 这个参数，带上它
            # ParameterBindingException，来宾运行时整步就失败 [板上: logs/board/20261030-vrt/26-cleanup.txt]。
            # 虚拟机不存在时也算关好：这一步之后就删，上面已按 not found 处理。
            $state = Invoke-GracefulStop $c
            if ($state -ne 'Off') { Stop-Step "vm-state=$state expected=Off" }
            Out-Line 'CHECK vm-state=Off ok'
        }
        New-CmdStep 'remove-vm' "Remove-VM -Name $n -Force" {
            param($c, $s)
            Remove-VM -Name $c.VmName -Force -ErrorAction Stop
        }
    )
}

# Recover：虚拟机停止后再开机来宾卡在启动画面时的重开办法。按板上能开的做法（依据与现场见
# docs\virtualization\kmd-pv\fault-cleanup\design.md 的"已知限制"，板上 18/19/20/34/35 号证据）：
# 强制关闭，去掉 GPU 分区适配器，不带 GPU 开机（来宾停在修复界面时发一次回车），正常关机，
# 加回 GPU 分区适配器，再开机。
function New-RecoverPlan($Config) {
    $n = $Config.VmName
    @(
        New-CmdStep 'stop-vm-turnoff' "Stop-VM -Name $n -TurnOff -Force" {
            param($c, $s)
            # 卡住的来宾对关机请求没有应答，按板上的做法直接断电。虚拟机已经是 Off 时不做。
            $vm = @(Get-VM -Name $c.VmName -ErrorAction SilentlyContinue)
            if ($vm.Count -eq 0) { Stop-Step "vm $($c.VmName) not found" }
            if ("$($vm[0].State)" -ne 'Off') {
                # 断电也按 $StopVmTimeoutSec 限时：vmms 卡住时它同样可能不返回。
                $f = Invoke-BoundedJob 'stop-vm-turnoff' {
                    param($vmName)
                    Stop-VM -Name $vmName -TurnOff -Force -ErrorAction Stop
                } @($c.VmName) $StopVmTimeoutSec
                if ($f.TimedOut) { Stop-Step "vm-state=$("$($vm[0].State)") expected=Off timeout=$($StopVmTimeoutSec)s" }
                $state = Wait-VmOff $c 60
                if ($state -ne 'Off') { Stop-Step "vm-state=$state expected=Off" }
            }
            Out-Line 'CHECK vm-state=Off ok'
        }
        New-CmdStep 'remove-gpup' "Remove-VMGpuPartitionAdapter -VMName $n" {
            param($c, $s)
            # AdapterId 省略时删掉这台虚拟机的 GPU 分区适配器（板上现场只有 1 个）。
            $before = @(Get-VMGpuPartitionAdapter -VMName $c.VmName -ErrorAction Stop)
            Out-Line "CHECK gpup-count-before=$($before.Count)"
            if ($before.Count -gt 0) {
                Remove-VMGpuPartitionAdapter -VMName $c.VmName -ErrorAction Stop | Out-Null
            }
            $after = @(Get-VMGpuPartitionAdapter -VMName $c.VmName -ErrorAction Stop)
            if ($after.Count -ne 0) { Stop-Step "gpup-count=$($after.Count) expected=0" }
            Out-Line 'CHECK gpup-count=0 ok'
        }
        New-CmdStep 'start-nogpu' "Start-VM -Name $n" {
            param($c, $s)
            Start-VM -Name $c.VmName -ErrorAction Stop | Out-Null
        }
        New-CmdStep 'boot-nogpu' "Wait-VmHeartbeat -VMName $n -KeyIfNoContact 13 -TimeoutSeconds 210" {
            param($c, $s)
            # 板上的做法：不带 GPU 开机 90 秒心跳还是 NoContact（来宾停在修复界面）就发一次回车，
            # 再等 120 秒。来宾直接开机时第一步就等到，不发回车。
            $hb = Wait-VmHeartbeatOk $c 90
            if ($hb -notlike 'Ok*') {
                Send-GuestEnter $c
                $hb = Wait-VmHeartbeatOk $c 120
            }
            if ($hb -notlike 'Ok*') { Stop-Step "heartbeat=$hb timeout=210s" }
            Out-Line "CHECK heartbeat=$hb ok"
        }
        New-CmdStep 'stop-vm-graceful' "Stop-VM -Name $n" {
            param($c, $s)
            # 来宾已起来，集成服务有应答：走与 Remove 相同的"关机 60 秒不关再断电"。
            $state = Invoke-GracefulStop $c
            if ($state -ne 'Off') { Stop-Step "vm-state=$state expected=Off" }
            Out-Line 'CHECK vm-state=Off ok'
        }
        New-CmdStep 'add-gpup' "Add-VMGpuPartitionAdapter -VMName $n" {
            param($c, $s)
            Add-VMGpuPartitionAdapter -VMName $c.VmName -ErrorAction Stop | Out-Null
            $after = @(Get-VMGpuPartitionAdapter -VMName $c.VmName -ErrorAction Stop)
            if ($after.Count -eq 0) { Stop-Step 'gpup-count=0 expected=1' }
            Out-Line "CHECK gpup-count=$($after.Count) ok"
        }
        New-CmdStep 'start-vm' "Start-VM -Name $n" {
            param($c, $s)
            Start-VM -Name $c.VmName -ErrorAction Stop | Out-Null
        }
        New-CmdStep 'boot-gpu' "Wait-VmHeartbeat -VMName $n -TimeoutSeconds 180" {
            param($c, $s)
            # 板上带 GPU 的开机 18～32 秒能到心跳。
            $hb = Wait-VmHeartbeatOk $c 180
            if ($hb -notlike 'Ok*') { Stop-Step "heartbeat=$hb timeout=180s" }
            Out-Line "CHECK heartbeat=$hb ok"
        }
    )
}

# ---- 执行一条计划项 ---------------------------------------------------------------------------------------------------
# 文件项先打 FILE 行与内容，再写文件；命令项先打 CMD 行，再执行。$DryRun 时只打不执行。
function Invoke-PlanStep($Step, $Config, $State, [switch]$DryRun) {
    if ($Step.Kind -eq 'file') {
        Out-Line "FILE $($Step.Path)"
        foreach ($line in $Step.Content) { Out-Line "| $(Protect-GuestPassword $line $Config.Password)" }
        Out-Line 'END FILE'
        if ($DryRun) { return }
        $dir = Split-Path -Parent $Step.Path
        if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
        [IO.File]::WriteAllLines($Step.Path, [string[]]$Step.Content, $Utf8NoBom)
        return
    }
    # 真实运行打 LiveText 那一行（带当场的盘符与索引）；-DryRun 打带占位符的 Text。
    if ($DryRun -or $null -eq $Step.LiveText) {
        Out-Line "CMD $($Step.Text)"
    } else {
        $live = & $Step.LiveText $Config $State
        Out-Line "CMD $live"
    }
    if ($DryRun) { return }
    & $Step.Run $Config $State
}

# ---- 三个阶段的执行 ---------------------------------------------------------------------------------------------------
# 只给自测用：用样例文件代替挂上的 VHDX、盘符与分区，跑与 live 同一对判定函数。
# 不查系统、不写文件、不执行命令；输出逐行固定，自测直接比对。
function Invoke-DiskFactsMode($Config, [string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { Fail 'disk-facts' "missing $Path" }
    Out-Line "INFO disk-facts $Path"
    $facts = Read-DiskFacts $Path
    $want = @($Config.EfiLetter, $Config.WindowsLetter)
    foreach ($l in $want) {
        $free = Test-LetterFree $l $facts
        if (-not $free.Free) { Fail 'disk' $free.Reason }
    }
    Out-Line "CHECK letters $($want -join ',') free ok"
    $layout = Test-DiskLayout $facts
    foreach ($x in @($layout.Checks)) { Out-Line "CHECK $x" }
    if (-not $layout.Ok) {
        foreach ($x in @(Format-PartitionLines $facts)) { Out-Line $x }
        Fail 'disk' $layout.Reason
    }
    Out-Line 'DONE Disk facts'
}
# 已有的 rk-guest.vhdx：挂着的停下并说明，不自动动别人的挂载；没挂的按 -Recreate 删掉，
# 不给 -Recreate 时停下，让人自己决定要不要删。
function Invoke-DiskRecreate($Config) {
    if (-not (Test-Path -LiteralPath $Config.VhdxPath -PathType Leaf)) { return }
    $attached = $false
    try { $attached = [bool](Get-DiskImage -ImagePath $Config.VhdxPath -ErrorAction Stop).Attached } catch { $attached = $false }
    if ($attached) { Fail 'disk-vhdx' "attached $($Config.VhdxPath), detach it first" }
    if (-not $Recreate) { Fail 'disk-vhdx' "exists $($Config.VhdxPath), remove it or pass -Recreate" }
    Out-Line "INFO vhdx remove $($Config.VhdxPath)"
    try {
        Remove-Item -LiteralPath $Config.VhdxPath -Force -ErrorAction Stop
    } catch {
        Fail 'disk-vhdx' "remove failed $($Config.VhdxPath) $(Format-Reason $_)"
    }
}
function Invoke-DiskStage($Config, [switch]$DryRun) {
    if ($DiskFacts) { Invoke-DiskFactsMode $Config $DiskFacts; return }
    # -DryRun 不查文件系统，所以只按参数说明"会先删掉已有的硬盘"。
    if ($DryRun -and $Recreate) { Out-Line 'INFO recreate: an existing vhdx is removed before creating' }
    $state = @{ IsoDrive = ''; IsoMounted = $false; Images = @(); ImageIndex = 0; ImageName = '' }
    if (-not $DryRun) {
        if (-not (Test-Path -LiteralPath $Config.IsoPath -PathType Leaf)) { Fail 'disk-iso' "missing $($Config.IsoPath)" }
        if (-not $Config.DriverStoreDir) {
            Fail 'disk-driverstore' "dir=none reason=$($Config.DriverStoreReason) imagepath=$($Config.DriverStoreImagePath)"
        }
        Invoke-DiskRecreate $Config
    }
    # 自测注入的映像名列表：给了就当场选，命令清单里能看到具体索引。
    $image = $null
    if (@($ImageNames).Count -gt 0) { $image = Select-GuestImage (New-ImageTable $ImageNames) $Config.ImagePattern }
    if ($null -ne $image) {
        $state.ImageIndex = $image.ImageIndex
        $state.ImageName = $image.ImageName
    }
    $failed = $null
    $step = $null
    try {
        foreach ($step in (New-DiskMountPlan $Config)) {
            Invoke-PlanStep $step $Config $state -DryRun:$DryRun
            if ($step.Name -ne 'image-list') { continue }
            if ($DryRun) {
                # 没挂 ISO 就没有映像列表：给出 -ImageNames 时打具体索引，否则打占位符。
                Write-ImageLine $state.ImageIndex $state.ImageName
                continue
            }
            $image = Select-GuestImage $state.Images $Config.ImagePattern
            if ($null -eq $image) {
                $names = @($state.Images | ForEach-Object { "$($_.ImageIndex):$($_.ImageName)" }) -join ';'
                Stop-Step "image-match pattern='$($Config.ImagePattern)' count=$(@($state.Images | Where-Object { "$($_.ImageName)" -like "*$($Config.ImagePattern)*" }).Count) images=$names"
            }
            $state.ImageIndex = $image.ImageIndex
            $state.ImageName = $image.ImageName
            Write-ImageLine $state.ImageIndex $state.ImageName
        }
        foreach ($step in (New-DiskApplyPlan $Config $state.ImageIndex)) {
            Invoke-PlanStep $step $Config $state -DryRun:$DryRun
        }
    } catch {
        $failed = $_
        # 这一步之后可能还挂着 VHDX 与 ISO：不卸下，下一次 diskpart attach 会失败。
        # 收尾的 CMD 行打在 FAIL 行之前，先写明是哪一步失败、后面是收尾，免得把核对读成排在卸盘之后。
        if (-not $DryRun) {
            $stepName = if ($null -ne $step) { "$($step.Name)" } else { 'none' }
            Out-Line "INFO step $stepName failed, cleanup follows"
            Invoke-DiskCleanup $Config $state
        }
    }
    if ($null -ne $failed) {
        $ex = $failed.Exception
        $reason = if ($ex -is [System.InvalidOperationException]) { $ex.Message } else { Format-Reason $failed }
        Fail 'disk' $reason
    }
    if ($DryRun) { Out-Line 'DONE Disk dry-run'; return }
    Out-Line "DONE Disk vhdx=$($Config.VhdxPath)"
}
# 中途失败时的收尾：挂着的先移除 S、W 再卸下，卸不下只打 INFO，不掩盖先前的失败原因。
# 挂没挂上按 Get-DiskImage 的 Attached 判断，不用运行时置的标记：diskpart /s 中途出错时那一步还没返回，
# 标记置不上，按它判断会漏掉收尾。
function Invoke-DiskCleanup($Config, $State) {
    $attached = $false
    if (Test-Path -LiteralPath $Config.VhdxPath) {
        try { $attached = [bool](Get-DiskImage -ImagePath $Config.VhdxPath -ErrorAction Stop).Attached } catch { $attached = $false }
    }
    if ($attached) {
        # 先移除盘符：先 detach 会把 S 留成残留盘符，下一次 assign 报盘符不空闲。
        if (Test-Path -LiteralPath $Config.DiskpartLettersPath) {
            Out-Line "CMD diskpart.exe /s $($Config.DiskpartLettersPath)"
            $code = Invoke-ExternalCode 'diskpart.exe' @('/s', $Config.DiskpartLettersPath)
            if ($code -ne 0) {
                Out-Line "INFO letter-remove failed letters=$($Config.EfiLetter),$($Config.WindowsLetter) exit=$code"
            }
        }
        if (Test-Path -LiteralPath $Config.DiskpartDetachPath) {
            Out-Line "CMD diskpart.exe /s $($Config.DiskpartDetachPath)"
            $code = Invoke-ExternalCode 'diskpart.exe' @('/s', $Config.DiskpartDetachPath)
            # INFO 行带对象：收尾失败时要知道是哪块盘还挂着。
            if ($code -ne 0) { Out-Line "INFO detach-vdisk failed path=$($Config.VhdxPath) exit=$code" }
        }
    }
    if ($State.IsoMounted) {
        Out-Line "CMD Dismount-DiskImage -ImagePath $($Config.IsoPath)"
        try { Dismount-DiskImage -ImagePath $Config.IsoPath -ErrorAction Stop | Out-Null; $State.IsoMounted = $false } catch { Out-Line "INFO dismount-iso failed path=$($Config.IsoPath)" }
    }
}
function Write-ImageLine([int]$Index, [string]$Name) {
    if ($Index -gt 0 -and $Name) { Out-Line "IMAGE index=$Index name=$Name" }
    else { Out-Line 'IMAGE index=<index> name=<name>' }
}
function Invoke-VmStage($Config, [switch]$DryRun) {
    if (-not $DryRun) {
        if (-not (Test-Path -LiteralPath $Config.VhdxPath -PathType Leaf)) {
            Fail 'vm-vhdx' "missing $($Config.VhdxPath), run -Stage Disk first"
        }
        # 密码是建来宾账户时写进系统盘的那个：没有它 PowerShell Direct 的 -Credential 只能失败，先停下。
        if (-not "$($Config.Password)") {
            Fail 'vm-credentials' "missing guest password file $(Get-GuestPasswordPath), stage=Vm; run -Stage Disk first or pass -GuestPassword"
        }
        try {
            Import-Module -Name Hyper-V -ErrorAction Stop
        } catch {
            Fail 'vm-module' "Hyper-V module unavailable $(Format-Reason $_)"
        }
        $existing = @(Get-VM -Name $Config.VmName -ErrorAction SilentlyContinue)
        if ($existing.Count -gt 0) { Fail 'vm-exists' "vm $($Config.VmName) exists, run -Stage Remove first" }
    }
    $state = @{}
    $row = 0
    try {
        foreach ($step in (New-VmPlan $Config)) {
            $row++
            Invoke-PlanStep $step $Config $state -DryRun:$DryRun
        }
    } catch {
        $ex = $_.Exception
        $reason = if ($ex -is [System.InvalidOperationException]) { $ex.Message } else { Format-Reason $_ }
        Fail "vm-step$row" $reason
    }
    if ($DryRun) { Out-Line 'DONE Vm dry-run'; return }
    Out-Line "DONE Vm name=$($Config.VmName) direct=ok"
}
function Invoke-RemoveStage($Config, [switch]$DryRun) {
    if (-not $DryRun) {
        try {
            Import-Module -Name Hyper-V -ErrorAction Stop
        } catch {
            Fail 'remove-module' "Hyper-V module unavailable $(Format-Reason $_)"
        }
        $existing = @(Get-VM -Name $Config.VmName -ErrorAction SilentlyContinue)
        if ($existing.Count -eq 0) {
            $vhdx = if (Test-Path -LiteralPath $Config.VhdxPath) { 'kept' } else { 'missing' }
            Out-Line "INFO vm $($Config.VmName) not found"
            Out-Line "DONE Remove name=$($Config.VmName) vm=none vhdx=$vhdx"
            return
        }
    }
    $state = @{}
    $row = 0
    try {
        foreach ($step in (New-RemovePlan $Config)) {
            $row++
            Invoke-PlanStep $step $Config $state -DryRun:$DryRun
        }
    } catch {
        $ex = $_.Exception
        $reason = if ($ex -is [System.InvalidOperationException]) { $ex.Message } else { Format-Reason $_ }
        Fail "remove-step$row" $reason
    }
    if ($DryRun) { Out-Line 'DONE Remove dry-run'; return }
    $vhdx = if (Test-Path -LiteralPath $Config.VhdxPath) { 'kept' } else { 'missing' }
    Out-Line "DONE Remove name=$($Config.VmName) vm=removed vhdx=$vhdx"
}
# Recover：来宾卡在启动画面后的重开（命令清单见 New-RecoverPlan）。虚拟机必须已按 -Stage Vm 建好。
function Invoke-RecoverStage($Config, [switch]$DryRun) {
    if (-not $DryRun) {
        # Recover 的命令不用凭据，但恢复完要用它进系统：缺文件时先停下，免得随后的 PowerShell Direct 失配。
        if (-not "$($Config.Password)") {
            Fail 'recover-credentials' "missing guest password file $(Get-GuestPasswordPath), stage=Recover; run -Stage Disk first or pass -GuestPassword"
        }
        try {
            Import-Module -Name Hyper-V -ErrorAction Stop
        } catch {
            Fail 'recover-module' "Hyper-V module unavailable $(Format-Reason $_)"
        }
        $existing = @(Get-VM -Name $Config.VmName -ErrorAction SilentlyContinue)
        if ($existing.Count -eq 0) {
            Fail 'recover-vm' "vm $($Config.VmName) not found, run -Stage Vm first"
        }
    }
    $state = @{}
    $row = 0
    try {
        foreach ($step in (New-RecoverPlan $Config)) {
            $row++
            Invoke-PlanStep $step $Config $state -DryRun:$DryRun
        }
    } catch {
        $ex = $_.Exception
        $reason = if ($ex -is [System.InvalidOperationException]) { $ex.Message } else { Format-Reason $_ }
        Fail "recover-step$row" $reason
    }
    if ($DryRun) { Out-Line 'DONE Recover dry-run'; return }
    $vm = @(Get-VM -Name $Config.VmName -ErrorAction SilentlyContinue)
    $beat = if ($vm.Count -gt 0) { "$($vm[0].Heartbeat)" } else { 'NoContact' }
    Out-Line "DONE Recover name=$($Config.VmName) heartbeat=$beat"
}

# ---- 主流程 -----------------------------------------------------------------------------------------------------------
if (-not [IO.Path]::IsPathRooted($GuestRoot)) { Fail 'usage' "GuestRoot must be an absolute path: $GuestRoot" }
if ($GuestRoot -match '["<>|]') { Fail 'usage' "GuestRoot has a character that diskpart cannot use: $GuestRoot" }

# 来宾密码：-GuestPassword > 用户目录里的上次值；只有 -Stage Disk 可以现生成（unattend 要把它建进来宾系统盘的
# rkguest 账户）。-Stage Vm / Recover 只认已有的值：来宾已建好以后再生成随机密码会与系统盘里的账户密码失配，
# run-in-guest.ps1 拿着新值进不去。缺值时 Vm / Recover 在各自的真跑入口停下（见 Invoke-VmStage、
# Invoke-RecoverStage）；-DiskFacts 是只读样例模式，不生成也不写。
$passwordFromArgument = $GuestPassword -ne ''
$passwordGenerated = $false
if (-not $passwordFromArgument) {
    $storedPassword = Read-GuestPassword
    if ($storedPassword) {
        $GuestPassword = $storedPassword
    } elseif ($Stage -eq 'Disk' -and -not $DiskFacts) {
        $GuestPassword = New-GuestPassword
        $passwordGenerated = $true
    } else {
        $GuestPassword = ''
    }
}
# 写回只发生在值会跟着 unattend 写进来宾系统盘（Disk 生成）或调用者显式给了 -GuestPassword 时；读到的上次值不再重写。
if (-not $DryRun -and -not $DiskFacts -and ($passwordFromArgument -or $passwordGenerated)) { Write-GuestPassword $GuestPassword }

$Config = [ordered]@{
    VmName            = $VmName
    GuestRoot         = $GuestRoot
    VhdxPath          = Join-Path $GuestRoot 'rk-guest.vhdx'
    IsoPath           = Join-Path $GuestRoot 'iot-ltsc-arm64.iso'
    DiskpartPath      = Join-Path $GuestRoot 'diskpart-disk.txt'
    DiskpartDetachPath = Join-Path $GuestRoot 'diskpart-detach.txt'
    DiskpartLettersPath = Join-Path $GuestRoot 'diskpart-letters.txt'
    VmDir             = Join-Path $GuestRoot 'guest'
    GuestAccount      = $GuestAccount
    Password          = $GuestPassword
    ComputerName      = $GuestComputerName
    EfiLetter         = $EfiLetter
    WindowsLetter     = $WindowsLetter
    ImagePattern      = $ImagePattern
    DiskSizeMb        = $DiskSizeMb
    EfiSizeMb         = $EfiSizeMb
    MsrSizeMb         = $MsrSizeMb
    ProcessorCount    = $ProcessorCount
    StartupMemoryGb   = $StartupMemoryGb
    LowMmioGb         = $LowMmioGb
    HighMmioGb        = $HighMmioGb
    DirectTimeoutSec  = $DirectTimeoutSec
    DriverStoreDir    = ''
    DriverStoreReason = ''
    DriverStoreImagePath = ''
}

# -DiskFacts 只读样例文件：不查注册表、不打 DRIVERSTORE 段，输出只留判定结果。
if (-not $DiskFacts) {
    $store = Get-DriverStoreInfo $DriverImagePath
    $Config.DriverStoreDir = $store.Dir
    $Config.DriverStoreReason = $store.Reason
    $Config.DriverStoreImagePath = $store.ImagePath
}

Out-Line "STAGE $Stage"
if ($DryRun -and -not $DiskFacts) { Out-Line 'INFO dry-run: no command runs, no file is written' }
if ($Stage -eq 'Disk' -and -not $DiskFacts) {
    $path = if ($store.ImagePath) { $store.ImagePath } else { '-' }
    if ($store.Dir) { Out-Line "DRIVERSTORE dir=$($store.Dir)" }
    else { Out-Line "DRIVERSTORE dir=none reason=$($store.Reason) imagepath=$path" }
}

switch ($Stage) {
    'Disk' { Invoke-DiskStage $Config -DryRun:$DryRun }
    'Vm' { Invoke-VmStage $Config -DryRun:$DryRun }
    'Remove' { Invoke-RemoveStage $Config -DryRun:$DryRun }
    'Recover' { Invoke-RecoverStage $Config -DryRun:$DryRun }
}
exit 0
