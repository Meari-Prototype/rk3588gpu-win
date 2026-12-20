# test-vmon-log.ps1：电脑上验证 idd\vmon-log.ps1（开发板取虚拟显示器驱动日志、按台汇总）、显示器报告的开发板切片
#   docs\virtual-display\driver\monitors\board-checks.psd1 与启用策略的 presence1 切片
#   docs\virtual-display\config\policy\board-checks.psd1。不碰注册表、设备与开发板。
#   第一部分直接调用 vmon-log.ps1：标记之后的行、半行、满 16 MiB 改名、进程号重用、当前宿主、按台汇总、拆除计数、
#   等待与报错、-Order 与 -Count、-From 截取。
#   第二部分回放各切片：每一步按开发板上的写法生成步骤脚本（tools\ci\lib\board-exec.ps1 的 New-BoardStepScript），
#   开发板路径换成临时目录后在本机运行；读注册表、改设备的步骤用开发板证据的原样输出代替；驱动日志由替身按开发板证据的
#   原行追加；拓扑由 ccd-topo.ps1 的替身原样打印开发板输出；最后用 tools\ci\lib\board-checks.ps1 的 Invoke-BoardChecks
#   判定，与上板之后的判定是同一条路。
#   输入在 idd\test\fixture\vmon-board\：开发板实测的步骤输出与日志原行；手写的假设值（不是开发板实测）在文件开头用 # 行写明来由。
#   由 idd\test\run.ps1 调用；单独运行见下例，日志写在 -TempRoot 下新建的目录里。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-DRV-MON、VDP-CFG-POL
<#
.EXAMPLE
  pwsh -NoProfile -File idd\test\test-vmon-log.ps1 -TempRoot $env:TEMP
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory)][string]$TempRoot
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

if (-not [IO.Path]::IsPathFullyQualified($TempRoot) -or -not (Test-Path -LiteralPath $TempRoot -PathType Container)) {
  throw 'TempRoot must be an existing absolute directory'
}
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
. (Join-Path $repo 'tools\ci\lib\board-checks.ps1')
. (Join-Path $repo 'tools\ci\lib\board-exec.ps1')

$vmonLog = Join-Path $repo 'idd\vmon-log.ps1'
$fixture = Join-Path $PSScriptRoot 'fixture\vmon-board'
$specPath = Join-Path $repo 'docs\virtual-display\driver\monitors\board-checks.psd1'
$pwsh = [Environment]::ProcessPath
$utf8 = [Text.UTF8Encoding]::new($false)
$work = Join-Path $TempRoot ('vmon-log-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($work)
$env:VMON_TEST_LIB = $work
$script:checks = 0

# ---- 替身 ----------------------------------------------------------------------------------------------------------
# 驱动写日志的替身：整行追加（行尾 \n，同 rk3588idd.cpp 的 IddLogV），再把最后写入时刻设成一个递增的假时钟。
# vmon-log 按最后写入时刻给各份日志排先后；电脑上连着写几次，文件系统记下的时刻可能相同，先后就不确定。
# 日志目录是 $env:VMON_TEST_WORK\logs；测试本身、步骤脚本里的替身都用这一份。
$fakeLog = Join-Path $work 'fake-log.ps1'
[IO.File]::WriteAllText($fakeLog, @'
function Add-TestRaw([string]$Name, [string]$Text) {
  $tickFile = Join-Path $env:VMON_TEST_WORK 'tick.txt'
  $tick = 1
  if (Test-Path -LiteralPath $tickFile) { $tick = [int][IO.File]::ReadAllText($tickFile) + 1 }
  [IO.File]::WriteAllText($tickFile, "$tick")
  $path = Join-Path (Join-Path $env:VMON_TEST_WORK 'logs') $Name
  [IO.File]::AppendAllText($path, $Text, [Text.UTF8Encoding]::new($false))
  [IO.File]::SetLastWriteTimeUtc($path, [datetime]::new(2026, 12, 5, 8, 0, 0, [DateTimeKind]::Utc).AddSeconds($tick))
}
function Add-TestLog([string]$Name, [string[]]$Lines) { Add-TestRaw $Name (-join @($Lines | ForEach-Object { "$_`n" })) }
'@, $utf8)
. $fakeLog

# 设备的替身，放在步骤的 -Command 前面（回放计划写 Mock）。设备状态在 $env:VMON_TEST_WORK\device.json。
# 停用：把 D0 退出的一段日志追加到当前宿主的文件；启用：按开发板实测的进程号次序取下一个号，把一个宿主从启动到
# 第 0 台出首帧的一段日志追加到该号的文件（号重用时接着旧文件写）。两段日志都是开发板实测的原行。
# 显示器：-Class Monitor 时给出一台名为 $env:VMON_TEST_MONITOR_NAME、实例为 $env:VMON_TEST_MONITOR 的显示器（没设时
# 没有显示器）；它的 ContainerId 是 $env:VMON_TEST_CONTAINER，按 Get-PnpDeviceProperty 的写法带花括号。
[IO.File]::WriteAllText((Join-Path $work 'fake-pnp.ps1'), @'
. (Join-Path $env:VMON_TEST_LIB 'fake-log.ps1')
function Read-TestDevice { [IO.File]::ReadAllText((Join-Path $env:VMON_TEST_WORK 'device.json')) | ConvertFrom-Json -AsHashtable }
function Save-TestDevice([hashtable]$S) { [IO.File]::WriteAllText((Join-Path $env:VMON_TEST_WORK 'device.json'), ($S | ConvertTo-Json -Compress)) }
function Get-TestBlock([string]$Name) { @([IO.File]::ReadAllLines((Join-Path $env:VMON_TEST_WORK $Name))) }
function Get-PnpDevice {
  [CmdletBinding()] param([string]$InstanceId = '', [string]$Class = '', [switch]$PresentOnly)
  if ($Class) {
    if ($Class -ceq 'Monitor' -and $env:VMON_TEST_MONITOR) {
      [pscustomobject]@{ InstanceId = $env:VMON_TEST_MONITOR; FriendlyName = $env:VMON_TEST_MONITOR_NAME; Status = 'OK' }
    }
    return
  }
  $s = Read-TestDevice
  if ($InstanceId -and $InstanceId -cne $s.Id) { return }
  [pscustomobject]@{ InstanceId = $s.Id; FriendlyName = 'RK3588 IDD'; Status = $(if ($s.Disabled) { 'Error' } else { 'OK' })
    ConfigManagerErrorCode = $(if ($s.Disabled) { 22 } else { 0 }) }
}
function Get-PnpDeviceProperty {
  [CmdletBinding()] param([string]$InstanceId, [string]$KeyName)
  if ($InstanceId -cne $env:VMON_TEST_MONITOR -or $KeyName -cne 'DEVPKEY_Device_ContainerId') { throw "unexpected property query $InstanceId $KeyName" }
  [pscustomobject]@{ KeyName = $KeyName; Data = "{$env:VMON_TEST_CONTAINER}" }
}
function pnputil.exe {
  $s = Read-TestDevice
  if ($args.Count -ne 2 -or $args[0] -cne '/disable-device' -or $args[1] -cne $s.Id) { throw "unexpected pnputil arguments: $args" }
  Add-TestLog $s.Host (Get-TestBlock 'exit-block.txt')
  $s.Disabled = $true; $s.Disables++
  Save-TestDevice $s
  $global:LASTEXITCODE = 0
  'Device disabled successfully.'
}
function Enable-PnpDevice {
  [CmdletBinding(SupportsShouldProcess)] param([string]$InstanceId)
  $s = Read-TestDevice
  if ($InstanceId -cne $s.Id) { throw "unexpected instance id $InstanceId" }
  $s.Host = "rk3588idd-$($s.Pids[$s.Enables]).log"
  $s.Enables++
  Add-TestLog $s.Host (Get-TestBlock 'host-block.txt')
  $s.Disabled = $false
  Save-TestDevice $s
}
'@, $utf8)
$mockPrefix = '. (Join-Path $env:VMON_TEST_LIB "fake-pnp.ps1")' + "`n"

# ccd-topo.ps1 的替身：原样打印 $env:VMON_TEST_TOPO 指向的开发板输出（跳过 # 说明行），以 $env:VMON_TEST_TOPO_EXIT 退出。
$topoStub = @'
foreach ($l in [IO.File]::ReadAllLines($env:VMON_TEST_TOPO)) { if ($l -and -not $l.StartsWith('#')) { $l } }
exit [int]$env:VMON_TEST_TOPO_EXIT
'@

# ---- 工具 ----------------------------------------------------------------------------------------------------------
function Assert-Equal($Actual, $Expected, [string]$Name) {
  $script:checks++
  if ($Actual -cne $Expected) { throw "$Name`: expected [$Expected], got [$Actual]" }
}

function Assert-Match([string]$Actual, [string]$Pattern, [string]$Name) {
  $script:checks++
  if ($Actual -cnotmatch $Pattern) { throw "$Name`: [$Actual] does not match /$Pattern/" }
}

# 一个用例一个目录：logs（日志目录）、tmp（替换开发板的 C:\rock5t\tmp）、ev（步骤输出）、pkg\idd（替换驱动包）。
function New-Case([string]$Name) {
  $d = Join-Path $work $Name
  foreach ($s in 'logs', 'tmp', 'ev', 'pkg\idd') { [void][IO.Directory]::CreateDirectory((Join-Path $d $s)) }
  $env:VMON_TEST_WORK = $d
  $d
}

# 夹具的有效行：去掉 # 开头的说明行与空行。
function Read-Fixture([string]$Rel) {
  @([IO.File]::ReadAllLines((Join-Path $fixture $Rel), $utf8) | Where-Object { $_ -and -not $_.StartsWith('#') })
}

# 日志夹具每行写作 "VMONLOG <文件名> <原行>"（同 vmon-log 的输出），拆成文件名与原行。
function Read-LogFixture([string]$Name) {
  foreach ($l in (Read-Fixture "logs\$Name")) {
    if ($l -notmatch '^VMONLOG (\S+) (.+)$') { throw "fixture logs\$Name has a line that is not 'VMONLOG <file> <line>': $l" }
    [pscustomobject]@{ File = $Matches[1]; Line = $Matches[2] }
  }
}

# 按原先后把日志行追加进各自的文件；相邻的同一文件的行一次追加。Rename 把文件名换成另一个。
function Add-FixtureLog([object[]]$Entries, [hashtable]$Rename = @{}) {
  $i = 0
  while ($i -lt $Entries.Count) {
    $f = $Entries[$i].File
    $lines = [Collections.Generic.List[string]]::new()
    while ($i -lt $Entries.Count -and $Entries[$i].File -ceq $f) { $lines.Add($Entries[$i].Line); $i++ }
    Add-TestLog $(if ($Rename.ContainsKey($f)) { $Rename[$f] } else { $f }) $lines.ToArray()
  }
}

# 前几天同一进程号写下的旧行（开发板实测：这几份日志在切片开始之前就在，进程号之后又被新宿主重用）。
# 写完把这几份文件的最后写入时刻拨回前一天。
function Add-OldDays {
  $old = @(Read-LogFixture 'old-days.txt')
  Add-FixtureLog $old
  foreach ($f in @($old | ForEach-Object File | Sort-Object -Unique)) {
    [IO.File]::SetLastWriteTimeUtc((Join-Path $env:VMON_TEST_WORK "logs\$f"), [datetime]::new(2026, 12, 4, 8, 0, 0, [DateTimeKind]::Utc))
  }
}

function Invoke-VmonLog([hashtable]$P) {
  $global:LASTEXITCODE = 0
  $o = @(& $vmonLog @P)
  [pscustomobject]@{ Out = [string[]]@($o | ForEach-Object { "$_" }); Exit = $global:LASTEXITCODE }
}

function Get-Line([string[]]$Out, [string]$Head) {
  $l = @($Out | Where-Object { $_.StartsWith($Head) })
  if ($l.Count -ne 1) { throw "expected one line starting with '$Head', got $($l.Count):`n$($Out -join "`n")" }
  $l[0]
}

# 步骤输出夹具里的日志行（"VMONLOG <文件名> <原行>"），拆成文件名与原行；汇总行与退出码行不要。
function Read-StepLogLines([string]$Rel) {
  foreach ($l in (Read-Fixture $Rel)) { if ($l -match '^VMONLOG (\S+) (.+)$') { [pscustomobject]@{ File = $Matches[1]; Line = $Matches[2] } } }
}

function Get-LogLines([string[]]$Out) { @($Out | Where-Object { $_.StartsWith('VMONLOG ') }) }

function Format-Entries([object[]]$Entries) { @($Entries | ForEach-Object { "VMONLOG $($_.File) $($_.Line)" }) -join "`n" }

# 开发板实测的日志原行
$restartLog = @(Read-LogFixture 'restart.txt')            # device-restart：旧宿主 9060 的 D0 退出，新宿主 4308 从启动到首帧
$host4308 = @($restartLog | Where-Object File -ceq 'rk3588idd-4308.log')
$cycleLog = @(Read-LogFixture 'cycle.txt')                # enable-cycle：20 次停用启用（每次只等 3 s）的全部新行
$exitBlock = @($cycleLog | Where-Object File -ceq 'rk3588idd-4308.log' | ForEach-Object Line)   # 停用时 4308 的 D0 退出
$hostBlock = @($cycleLog | Where-Object File -ceq 'rk3588idd-2852.log' | ForEach-Object Line)   # 最后一次启用：2852 到首帧
# 启用后各宿主的进程号，按各自 D0_ENTRY 的时刻排先后（证据里的行按文件归在一起，3564、2396 各出现两次）。
$cyclePids = @($cycleLog | Where-Object Line -cmatch '^\S+ D0_ENTRY$' | Sort-Object Line |
    ForEach-Object { if ($_.File -match '^rk3588idd-(\d+)\.log$') { $Matches[1] } })
Assert-Equal ($cyclePids -join ' ') '6084 4640 8824 9316 3808 2984 2732 936 3564 2396 7084 8140 980 4092 1800 1336 3564 2396 2068 2852' 'board host sequence'
$deviceId = ((Read-Fixture 'enable-cycle\state.txt') | Where-Object { $_ -match '^VMON-DEVICE (\S+) ' } | ForEach-Object { $Matches[1] })
# presence1：开关 HpdForceMask = 3 写下之后宿主 12232 的"待确认"、报台决定、MONITOR_CREATE、MONITOR_ARRIVE 与
# FIRST_FRAME 5 行（开发板实测，取自旧 arrive 切片那次运行的 logs 一步，同一开关、Presence 1）；在那之前的经过按上板
# 一批里的先后造出（假设值，见夹具说明）。
$p1Board = @(Read-StepLogLines 'arrive-board\logs.txt')
Assert-Equal $p1Board.Count 5 'presence1 board lines'
$p1Batch = @(Read-LogFixture 'presence1-batch.txt')
$p1From = 'VMON arrival pending \(connected mask 0x00000000 seq \d+\): confirm on the next check$'
$p1Order = @('pending=VMON arrival pending \(connected mask 0x00000000 seq \d+\): confirm on the next check',
  'decision=VMON arrival \(connected mask 0x00000000\)$', 'arrive=MONITOR_ARRIVE 0x00000000 slot=0 ')

# ==== 第一部分：vmon-log.ps1 ========================================================================================

# 标记与之后的行：只认 rk3588idd-<号>.log；标记之后的行按文件的最后写入时刻排；汇总不受 -Match、-NoLines 影响。
$d = New-Case 'u-mark-since'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
Add-TestLog 'rk3588idd-100.log' @('10:00:00.000 D0_ENTRY', '10:00:00.001 A')
Add-TestLog 'rk3588idd-200.log' @('10:00:01.000 B')
Add-TestLog 'rk3588idd-200.log.1' @('09:00:00.000 OLD')
Add-TestLog 'notes.txt' @('not a driver log')
$r = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
Assert-Equal $r.Exit 0 'mark exit'
Assert-Equal ($r.Out -join "`n") "VMON-MARK files=2 bytes=52 file=$mark" 'mark output'
$m = @([IO.File]::ReadAllLines($mark))
Assert-Equal $m[0].StartsWith('# vmon-log mark ') $true 'mark file head'
Assert-Equal (@($m | Select-Object -Skip 1) -join ',') "rk3588idd-100.log`t37,rk3588idd-200.log`t15" 'mark file entries'
Add-TestLog 'rk3588idd-100.log' @('10:00:02.000 C')
Add-TestLog 'rk3588idd-300.log' @('10:00:03.000 D0_ENTRY', '10:00:03.001 E')
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
Assert-Equal $r.Exit 0 'since exit'
Assert-Equal ((Get-LogLines $r.Out) -join "`n") (@('VMONLOG rk3588idd-100.log 10:00:02.000 C', 'VMONLOG rk3588idd-300.log 10:00:03.000 D0_ENTRY',
    'VMONLOG rk3588idd-300.log 10:00:03.001 E') -join "`n") 'since lines'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') 'VMON-LOGSEL mode=since files=rk3588idd-100.log,rk3588idd-300.log lines=3' 'since selection'
Assert-Equal (Get-Line $r.Out 'VMON-D0-ENTRY ') 'VMON-D0-ENTRY 1' 'since d0 count'
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; Match = 'D0_ENTRY' }
Assert-Equal ((Get-LogLines $r.Out) -join "`n") 'VMONLOG rk3588idd-300.log 10:00:03.000 D0_ENTRY' 'match filters the lines'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') 'VMON-LOGSEL mode=since files=rk3588idd-100.log,rk3588idd-300.log lines=3' 'match keeps the summary'
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true }
Assert-Equal @(Get-LogLines $r.Out).Count 0 'no lines'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') 'VMON-LOGSEL mode=since files=rk3588idd-100.log,rk3588idd-300.log lines=3' 'no lines keeps the summary'
$r = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
Assert-Equal ($r.Out -join "`n") (@('VMON-LOGSEL mode=since files=none lines=0', 'VMON-D0-ENTRY 0', 'VMON-CREATE-SLOTS none', 'VMON-ARRIVE-SLOTS none',
    'VMON-FIRST-SLOTS none', 'VMON-STOP-ORDER none', 'VMON-DEPART-ORDER none', 'VMON-TEARDOWN cleanup=0 handoff=0 wdf=0 watch=0') -join "`n") 'nothing after a fresh mark'
Write-Host 'PASS mark-since'

# 半行：标记记在驱动写一行的中途时，那一行属于标记之前，跳过；末尾没写完的行等写完再取。
$d = New-Case 'u-half-line'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
Add-TestRaw 'rk3588idd-100.log' "10:00:00.000 A`n10:00:00.0"
$null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') 'VMON-LOGSEL mode=since files=none lines=0' 'half line at the mark'
Add-TestRaw 'rk3588idd-100.log' "01 B`n10:00:00.002 C`n10:00:00.003 D"
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
Assert-Equal ((Get-LogLines $r.Out) -join "`n") 'VMONLOG rk3588idd-100.log 10:00:00.002 C' 'half lines at both ends'
Add-TestRaw 'rk3588idd-100.log' "`n"
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
Assert-Equal ((Get-LogLines $r.Out) -join "`n") "VMONLOG rk3588idd-100.log 10:00:00.002 C`nVMONLOG rk3588idd-100.log 10:00:00.003 D" 'tail line completed'
Write-Host 'PASS half-line'

# 满 16 MiB 改名：标记之后旧文件改名为 .1、新文件从头写；先读 .1 里标记之后的部分，再读新文件。
$d = New-Case 'u-rotate'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
Add-TestLog 'rk3588idd-100.log' @('10:00:00.000 A', '10:00:00.001 B')
$null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
Add-TestLog 'rk3588idd-100.log' @('10:00:00.002 X')
Move-Item -LiteralPath (Join-Path $logs 'rk3588idd-100.log') -Destination (Join-Path $logs 'rk3588idd-100.log.1') -Force
Add-TestLog 'rk3588idd-100.log' @('10:00:00.003 Y')
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
Assert-Equal ((Get-LogLines $r.Out) -join "`n") "VMONLOG rk3588idd-100.log.1 10:00:00.002 X`nVMONLOG rk3588idd-100.log 10:00:00.003 Y" 'rotated lines'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') 'VMON-LOGSEL mode=since files=rk3588idd-100.log.1,rk3588idd-100.log lines=2' 'rotated selection'
Write-Host 'PASS rotate'

# 进程号重用（开发板实测）：6084、1336、2396、2852 四份日志里有前几天的行，旧的取日志步骤按行首时刻截取，把 17:53、
# 22:05、23:23、18:44、21:34 的旧行也算了进去。按字节标记只取标记之后的 615 行，次序与证据相同。
# 同一份证据上旧步骤的汇总行是 "VMON-CYCLES-LOG cleanup=1 first=1 arrive=1 handoff=0 wdf=1 watch=1"：wdf=1 是 4308 的
# 线程自己出错退出（没有 by=cleanup 的交接），watch=1 是 2852 自己 D0 里的武装，被别的宿主的停看门狗算了进去。
$d = New-Case 'u-pid-reuse'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
Add-OldDays
$null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
Add-FixtureLog $cycleLog
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
Assert-Equal ((Get-LogLines $r.Out) -join "`n") (Format-Entries $cycleLog) 'board lines after the mark'
Assert-Equal (Get-Line $r.Out 'VMON-D0-ENTRY ') 'VMON-D0-ENTRY 20' 'board d0 entries'
Assert-Equal (Get-Line $r.Out 'VMON-ARRIVE-SLOTS ') 'VMON-ARRIVE-SLOTS 0' 'board arrive slots'
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 0 ') 'VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=3424 running=yes' 'board slot 0'
Assert-Equal (Get-Line $r.Out 'VMON-TEARDOWN ') 'VMON-TEARDOWN cleanup=1 handoff=0 wdf=0 watch=0' 'board teardown'
Write-Host 'PASS pid-reuse'

# 当前宿主（开发板实测）：2852 的文件开头是前几天的 D0_ENTRY，取最后一个 D0_ENTRY 起的行。
$d = New-Case 'u-current-reuse'
$logs = Join-Path $d 'logs'
Add-OldDays
$c2852 = @($cycleLog | Where-Object File -ceq 'rk3588idd-2852.log')
Add-FixtureLog $c2852
$at = @($c2852 | ForEach-Object Line).IndexOf('16:57:58.777 D0_ENTRY')
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs }
Assert-Equal ((Get-LogLines $r.Out) -join "`n") (Format-Entries $c2852[$at..($c2852.Count - 1)]) 'current lines'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') "VMON-LOGSEL mode=current files=rk3588idd-2852.log lines=$($c2852.Count - $at)" 'current selection'
Assert-Equal (Get-Line $r.Out 'VMON-D0-ENTRY ') 'VMON-D0-ENTRY 1' 'current d0 entries'
Write-Host 'PASS current-reuse'

# 当前宿主的文件刚改过名、新文件里没有 D0_ENTRY：连同 .1 一起找（行取开发板实测的 4308）。
$d = New-Case 'u-current-rotated'
$logs = Join-Path $d 'logs'
Add-TestLog 'rk3588idd-500.log.1' @($host4308[0..19] | ForEach-Object Line)
Add-TestLog 'rk3588idd-500.log' @($host4308[20..($host4308.Count - 1)] | ForEach-Object Line)
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs }
$want = @($host4308[2..19] | ForEach-Object { "VMONLOG rk3588idd-500.log.1 $($_.Line)" }) + @($host4308[20..($host4308.Count - 1)] | ForEach-Object { "VMONLOG rk3588idd-500.log $($_.Line)" })
Assert-Equal $host4308[2].Line '16:54:40.679 D0_ENTRY' 'fixture d0 entry position'
Assert-Equal ((Get-LogLines $r.Out) -join "`n") ($want -join "`n") 'current through .1'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') "VMON-LOGSEL mode=current files=rk3588idd-500.log.1,rk3588idd-500.log lines=$($want.Count)" 'current .1 selection'
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 0 ') 'VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=6316 running=yes' 'current .1 slot 0'
Write-Host 'PASS current-rotated'

# 改台数（开发板实测的 Count 4 一段；Count 1 一段是假设值，见夹具说明）：标记之后第 0 台不出现，第 1～3 台建立、到达、
# 出首帧；之后按 3、2、1 停下并离开，线程退出；当前宿主里第 0 台仍在取帧。
$d = New-Case 'u-count'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
Add-FixtureLog $restartLog
$null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
Add-FixtureLog @(Read-LogFixture 'count4.txt')
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true }
$sets = @('VMON-CREATE-SLOTS ', 'VMON-ARRIVE-SLOTS ', 'VMON-FIRST-SLOTS ', 'VMON-STOP-ORDER ', 'VMON-D0-ENTRY ') | ForEach-Object { Get-Line $r.Out $_ }
Assert-Equal ($sets -join ';') 'VMON-CREATE-SLOTS 1,2,3;VMON-ARRIVE-SLOTS 1,2,3;VMON-FIRST-SLOTS 1,2,3;VMON-STOP-ORDER none;VMON-D0-ENTRY 0' 'count 4 sets'
Assert-Equal @($r.Out | Where-Object { $_.StartsWith('VMON-SLOT 0 ') }).Count 0 'count 4 leaves slot 0 alone'
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 1 ') 'VMON-SLOT 1 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=8212 running=yes' 'count 4 slot 1'
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 3 ') 'VMON-SLOT 3 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=7392 running=yes' 'count 4 slot 3'
Add-FixtureLog @(Read-LogFixture 'count1.txt')
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true }
Assert-Equal (Get-Line $r.Out 'VMON-STOP-ORDER ') 'VMON-STOP-ORDER 3,2,1' 'count 1 stop order'
Assert-Equal (Get-Line $r.Out 'VMON-DEPART-ORDER ') 'VMON-DEPART-ORDER 3,2,1' 'count 1 depart order'
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 2 ') 'VMON-SLOT 2 state=departed create=0x00000000 arrive=0x00000000 first=yes thread=2496 running=no' 'count 1 slot 2'
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; NoLines = $true }
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 0 ') 'VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=6316 running=yes' 'count 1 keeps slot 0'
Write-Host 'PASS count'

# 重启设备（开发板实测）：标记之前 9060 已有一段从启动到首帧的经过（借用 4308 的原行，每个宿主的开头相同）；
# 标记之后只有 9060 的 D0 退出与 4308 的新经过。
$d = New-Case 'u-restart'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
Add-FixtureLog $host4308 @{ 'rk3588idd-4308.log' = 'rk3588idd-9060.log' }
$null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
Add-FixtureLog $restartLog
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
Assert-Equal ((Get-LogLines $r.Out) -join "`n") (Format-Entries $restartLog) 'restart lines'
Assert-Equal (Get-Line $r.Out 'VMON-D0-ENTRY ') 'VMON-D0-ENTRY 1' 'restart d0 entries'
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 0 ') 'VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=6316 running=yes' 'restart slot 0'
Assert-Equal (Get-Line $r.Out 'VMON-TEARDOWN ') 'VMON-TEARDOWN cleanup=1 handoff=0 wdf=0 watch=0' 'restart teardown'
Write-Host 'PASS restart'

# 拆除计数：stopped_by=none 只在同一宿主、同一次 D0 内、同一台 by=cleanup 的交接之后才算；武装只在同一宿主、同一次 D0
# 内停看门狗之后才算。行取开发板实测的原行；THREAD_HANDOFF 一行开发板上没有出现过，按 rk3588idd.cpp 的 LogHandOff
# 格式串写（假设值）。
$none = '16:56:12.839 WDF_DELETE before tid=6316 swapchain=FFFFFD14BBE915E8 slot=0 stopped_by=none'
$hand0 = '16:56:12.840 THREAD_HANDOFF slot=0 by=cleanup exited=0: not waited inside the IddCx callback; released=0 pending=1 (pending threads are waited for at D0 exit, or at device cleanup without a D0 exit)'
$hand1 = $hand0.Replace('slot=0', 'slot=1')
$wdStop = '16:56:12.846 D0_EXIT poll timer, work items and watchdog stopped after 0 ms'
$armed = '16:58:03.088 WATCHDOG armed: display path became active, waiting for the first frame (host recycles after 60 s without one)'
$d0 = '16:57:58.777 D0_ENTRY'
$teardown = @(
  @('handoff-then-none', @(@('100', $hand0), @('100', $none)), 'cleanup=0 handoff=1 wdf=1 watch=0'),
  @('handoff-other-slot', @(@('100', $hand1), @('100', $none)), 'cleanup=0 handoff=1 wdf=0 watch=0'),
  @('handoff-other-host', @(@('100', $hand0), @('200', $none)), 'cleanup=0 handoff=1 wdf=0 watch=0'),
  @('handoff-other-d0', @(@('100', $hand0), @('100', $d0), @('100', $none)), 'cleanup=0 handoff=1 wdf=0 watch=0'),
  @('none-before-handoff', @(@('100', $none), @('100', $hand0)), 'cleanup=0 handoff=1 wdf=0 watch=0'),
  @('stop-then-armed', @(@('100', $wdStop), @('100', $armed)), 'cleanup=0 handoff=0 wdf=0 watch=1'),
  @('armed-other-host', @(@('100', $wdStop), @('200', $armed)), 'cleanup=0 handoff=0 wdf=0 watch=0'),
  @('armed-other-d0', @(@('100', $wdStop), @('100', $d0), @('100', $armed)), 'cleanup=0 handoff=0 wdf=0 watch=0'),
  @('cleanup-lines', @(@('100', $exitBlock[-1]), @('200', $exitBlock[-1])), 'cleanup=2 handoff=0 wdf=0 watch=0')
)
foreach ($t in $teardown) {
  $d = New-Case "u-teardown-$($t[0])"
  $logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
  $null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
  Add-FixtureLog @($t[1] | ForEach-Object { [pscustomobject]@{ File = "rk3588idd-$($_[0]).log"; Line = $_[1] } })
  $r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }
  Assert-Equal (Get-Line $r.Out 'VMON-TEARDOWN ') "VMON-TEARDOWN $($t[2])" "teardown $($t[0])"
}
# 同一宿主的 .1 与新文件算一个宿主：停看门狗写在 .1、武装写在新文件时照算。
$d = New-Case 'u-teardown-rotated'
$logs = Join-Path $d 'logs'
Add-TestLog 'rk3588idd-100.log.1' @($d0, $wdStop)
Add-TestLog 'rk3588idd-100.log' @($armed)
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs }
Assert-Equal (Get-Line $r.Out 'VMON-TEARDOWN ') 'VMON-TEARDOWN cleanup=0 handoff=0 wdf=0 watch=1' 'teardown across .1'
Write-Host 'PASS teardown'

# 台的状态：建立或到达失败、所取的行之前就建的台（earlier）、线程退出、D0 退出清空、下一次 D0_ENTRY 重新开始。
# 失败行按 rk3588idd.cpp 的格式串写（假设值）；到达与首帧行取开发板实测。
$d = New-Case 'u-slot-state'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
$null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
Add-TestLog 'rk3588idd-100.log' @(
  '16:54:40.679 D0_ENTRY'
  '16:54:44.735 MONITOR_CREATE 0xc000009a slot=1 mode=1920x1080@60 edid=128B'
  '16:54:44.735 MONITOR_CREATE slot=1 failed: IddCxMonitorCreate returned 0xc000009a (the slot stays empty until the next reconcile)'
  '16:54:44.736 MONITOR_CREATE 0x00000000 slot=2 mode=1920x1080@60 edid=128B'
  '16:54:44.737 MONITOR_ARRIVE 0xc0000001 slot=2'
  '16:54:44.737 MONITOR_ARRIVE slot=2 failed: IddCxMonitorArrival returned 0xc0000001 (the monitor never arrived: it is not departed and its object is released with the adapter; the slot stays empty until the next reconcile)'
  '16:54:44.735 MONITOR_CREATE 0x00000000 slot=0 mode=1920x1080@60 edid=128B'
  '16:54:44.744 MONITOR_ARRIVE 0x00000000 slot=0 OsAdapterLuid=00000000:02cbf27a OsTargetId=256'
  '16:54:47.772 RUN enter tid=6316 slot=0'
  '16:54:47.796 FIRST_FRAME mode=dxgi tid=6316 slot=0'
  '16:55:22.516 FIRST_FRAME mode=dxgi tid=7392 slot=3'
)
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true }
Assert-Equal (@($r.Out | Where-Object { $_.StartsWith('VMON-SLOT ') }) -join "`n") (@(
    'VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=6316 running=yes'
    'VMON-SLOT 1 state=failed create=0xc000009a arrive=- first=no thread=none running=no'
    'VMON-SLOT 2 state=failed create=0x00000000 arrive=0xc0000001 first=no thread=none running=no'
    'VMON-SLOT 3 state=earlier create=- arrive=- first=yes thread=none running=no') -join "`n") 'slot states'
Assert-Equal (Get-Line $r.Out 'VMON-CREATE-SLOTS ') 'VMON-CREATE-SLOTS 0,2' 'created slots'
Assert-Equal (Get-Line $r.Out 'VMON-FIRST-SLOTS ') 'VMON-FIRST-SLOTS 0,3' 'first-frame slots'
Add-TestLog 'rk3588idd-100.log' @('16:56:12.868 RUN exit tid=6316')
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true }
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 0 ') 'VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=6316 running=no' 'thread exit'
Add-TestLog 'rk3588idd-100.log' @($exitBlock | Where-Object { $_ -match ' D0_EXIT done: ' })
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true }
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 0 ') 'VMON-SLOT 0 state=cleared create=0x00000000 arrive=0x00000000 first=yes thread=6316 running=no' 'd0 exit clears'
Add-TestLog 'rk3588idd-100.log' @($d0)
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true }
Assert-Equal @($r.Out | Where-Object { $_.StartsWith('VMON-SLOT ') }).Count 0 'd0 entry starts over'
Assert-Equal (Get-Line $r.Out 'VMON-D0-ENTRY ') 'VMON-D0-ENTRY 2' 'two d0 entries'
Write-Host 'PASS slot-state'

# 等待：对日志行（不受 -Match 影响）或汇总行匹配；等不到以 1 退出；等待期间另有写入时等到为止。
$d = New-Case 'u-wait'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
Add-FixtureLog $host4308
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; NoLines = $true; WaitFor = '^VMON-SLOT 0 state=arrived .* first=yes '; WaitSec = 5 }
Assert-Equal $r.Exit 0 'wait on a summary line'
Assert-Match $r.Out[-1] '^VMON-WAIT found=yes ms=\d+$' 'wait found'
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; Match = 'NOTHING'; WaitFor = 'FIRST_FRAME mode=dxgi tid=6316 slot=0$'; WaitSec = 5 }
Assert-Equal $r.Exit 0 'wait on a log line outside -Match'
Assert-Equal @(Get-LogLines $r.Out).Count 0 'wait keeps -Match for the output'
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; WaitFor = '^VMON-SLOT 1 '; WaitSec = 0 }
Assert-Equal $r.Exit 1 'wait not found exit'
Assert-Match $r.Out[-1] '^VMON-WAIT found=no ms=\d+$' 'wait not found'
$null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
$writer = [powershell]::Create()
[void]$writer.AddScript({
    param($Lib, $Dir)
    $env:VMON_TEST_WORK = $Dir
    . (Join-Path $Lib 'fake-log.ps1')
    Start-Sleep -Milliseconds 1200
    Add-TestLog 'rk3588idd-4308.log' @('16:55:20.737 MONITOR_CREATE 0x00000000 slot=1 mode=1920x1080@60 edid=128B')
  }).AddArgument($work).AddArgument($d)
$pending = $writer.BeginInvoke()
try {
  $r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; WaitFor = '^VMON-CREATE-SLOTS 1$'; WaitSec = 20 }
} finally { [void]$writer.EndInvoke($pending); $writer.Dispose() }
Assert-Equal $r.Exit 0 'wait for a later write'
Assert-Match $r.Out[-1] '^VMON-WAIT found=yes ms=\d+$' 'later write found'
Write-Host 'PASS wait'

# 参数与前提不对：以 2 退出，写一行 ERROR。
$d = New-Case 'u-errors'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
[IO.File]::WriteAllText((Join-Path $d 'tmp\bad-mark.txt'), "hello`n", $utf8)
foreach ($e in @(
    @('bad mode', @{ Mode = 'all'; LogDir = $logs }, '^ERROR: -Mode must be mark, since or current'),
    @('no mode', @{ LogDir = $logs }, '^ERROR: -Mode must be'),
    @('no mark', @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark }, '^ERROR: the mark file .* does not exist; run -Mode mark first$'),
    @('not a mark', @{ Mode = 'since'; LogDir = $logs; MarkFile = (Join-Path $d 'tmp\bad-mark.txt') }, '^ERROR: .* is not a vmon-log mark file'),
    @('no log dir', @{ Mode = 'current'; LogDir = (Join-Path $d 'missing') }, '^ERROR: the log directory .* does not exist$'),
    @('bad match', @{ Mode = 'current'; LogDir = $logs; Match = '(' }, '^ERROR: -Match is not a valid regular expression'),
    @('bad wait', @{ Mode = 'current'; LogDir = $logs; WaitFor = '[' }, '^ERROR: -WaitFor is not a valid regular expression'),
    @('bad from', @{ Mode = 'current'; LogDir = $logs; From = '(' }, '^ERROR: -From is not a valid regular expression'),
    @('negative wait', @{ Mode = 'current'; LogDir = $logs; WaitSec = -1 }, '^ERROR: -WaitSec must be 0 or more')
  )) {
  $r = Invoke-VmonLog $e[1]
  Assert-Equal $r.Exit 2 "$($e[0]) exit"
  Assert-Equal $r.Out.Count 1 "$($e[0]) output lines"
  Assert-Match $r.Out[0] $e[2] "$($e[0]) message"
}
# 日志目录在、还没有任何日志：仍然汇总，不算错。
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs }
Assert-Equal $r.Exit 0 'empty log directory exit'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') 'VMON-LOGSEL mode=current files=none lines=0' 'empty log directory'
Write-Host 'PASS errors'

# -Order 与 -Count：开发板实测的设备重启一段（旧宿主 9060 的 D0 退出，新宿主 4308 从启动到第 0 台首帧，共 84 行）。
$d = New-Case 'u-order'
$logs = Join-Path $d 'logs'; $mark = Join-Path $d 'tmp\mark.txt'
$null = Invoke-VmonLog @{ Mode = 'mark'; LogDir = $logs; MarkFile = $mark }
Add-FixtureLog $restartLog
$ord = @('exit=D0_EXIT target=\d+:', 'stopped=D0_EXIT poll timer, work items and watchdog stopped after \d+ ms',
  'reset=D0_EXIT recovery reset for the next adapter:', 'done=D0_EXIT done: \d+ monitor slots cleared',
  'init=ADAPTER_INIT_FINISHED status=0x00000000', 'create=MONITOR_CREATE 0x00000000 slot=0', 'first=FIRST_FRAME mode=\S+ tid=\d+ slot=0')
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true; Order = $ord }
Assert-Equal $r.Exit 0 'order exit'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') 'VMON-LOGSEL mode=since files=rk3588idd-9060.log,rk3588idd-4308.log lines=84' 'order board lines'
Assert-Equal (Get-Line $r.Out 'VMON-COUNTS ') 'VMON-COUNTS exit=1 stopped=1 reset=1 done=1 init=1 create=1 first=1' 'order counts (board)'
Assert-Equal (Get-Line $r.Out 'VMON-ORDER ') 'VMON-ORDER ok=yes' 'order ok (board)'
Assert-Equal (Get-Line $r.Out 'VMON-ORDER-AT ') 'VMON-ORDER-AT exit=4 stopped=7 reset=11 done=12 init=19 create=39 first=81' 'order positions (board)'
Assert-Equal $r.Out[-1] 'VMON-ORDER-AT exit=4 stopped=7 reset=11 done=12 init=19 create=39 first=81' 'order lines come after the summary'
# 先后颠倒（建台写在 D0 退出之前）判 no；没出现的一项写 -，同样判 no；第一项没出现也判 no。
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true; Order = @('create=MONITOR_CREATE 0x00000000 slot=0', 'exit=D0_EXIT target=\d+:') }
Assert-Equal ((Get-Line $r.Out 'VMON-ORDER ') + ' / ' + (Get-Line $r.Out 'VMON-ORDER-AT ')) 'VMON-ORDER ok=no / VMON-ORDER-AT create=39 exit=4' 'order reversed'
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true; Order = @('exit=D0_EXIT target=\d+:', 'gone=MONITOR_DEPART ', 'first=FIRST_FRAME ') }
Assert-Equal ((Get-Line $r.Out 'VMON-ORDER ') + ' / ' + (Get-Line $r.Out 'VMON-ORDER-AT ')) 'VMON-ORDER ok=no / VMON-ORDER-AT exit=4 gone=- first=81' 'order missing step'
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true; Order = @('gone=MONITOR_DEPART ') }
Assert-Equal (Get-Line $r.Out 'VMON-ORDER ') 'VMON-ORDER ok=no' 'order first step missing'
# -Count 只计数，不写 VMON-ORDER；与 -Order 同给时先列 -Order 的名字；计数不受 -Match 与 -NoLines 影响。
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; Match = 'FIRST_FRAME'; Count = @('d0=^\S+ D0_ENTRY$', 'mode=MODE_LIST count=28 ') }
Assert-Equal (Get-Line $r.Out 'VMON-COUNTS ') 'VMON-COUNTS d0=1 mode=4' 'count only'
Assert-Equal @($r.Out | Where-Object { $_.StartsWith('VMON-ORDER') }).Count 0 'count writes no order line'
Assert-Equal (@(Get-LogLines $r.Out) -join "`n") 'VMONLOG rk3588idd-4308.log 16:54:47.796 FIRST_FRAME mode=dxgi tid=6316 slot=0' 'count keeps the match filter for lines'
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true; Count = @('d0=^\S+ D0_ENTRY$'); Order = @('init=ADAPTER_INIT_FINISHED ', 'first=FIRST_FRAME ') }
Assert-Equal (Get-Line $r.Out 'VMON-COUNTS ') 'VMON-COUNTS init=1 first=1 d0=1' 'order names first'
# 等待时汇总行也算：等到 VMON-ORDER ok=yes。
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; NoLines = $true; Order = $ord; WaitFor = '^VMON-ORDER ok=yes$'; WaitSec = 1 }
Assert-Equal "$($r.Exit) $(Get-Line $r.Out 'VMON-WAIT found=')".Substring(0, 23) '0 VMON-WAIT found=yes m' 'wait for the order line'
# 写错的项：退出码 2，写出哪个选项的哪一项。
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; Order = @('Exit=D0_EXIT') }
Assert-Equal "$($r.Exit) $($r.Out -join ' ')" "2 ERROR: -Order item 'Exit=D0_EXIT' is not <name>=<regex> (name: lower-case letters, digits and -, starting with a letter)" 'order bad name'
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; Order = @('a=D0'); Count = @('a=D0') }
Assert-Equal "$($r.Exit) $($r.Out -join ' ')" "2 ERROR: -Count item 'a=D0' repeats the name 'a'" 'count repeats an order name'
$r = Invoke-VmonLog @{ Mode = 'since'; LogDir = $logs; MarkFile = $mark; Count = @('a=(') }
Assert-Equal $r.Exit 2 'count bad regex exit'
Assert-Match ($r.Out -join ' ') "^ERROR: -Count item 'a' is not a valid regular expression: " 'count bad regex'
Write-Host 'PASS order'

# -From：当前宿主按上板一批里的先后（夹具 presence1-batch.txt，假设值）：Presence 0 启动即报第 0 台并出首帧，还原成
# Presence 1 后离开；之后是开关写下之后开发板实测的 5 行。不截取时 -Order 取到前面的到达（第 4 行），判 no；
# 从最后一行"待确认"截起只看这次开关引起的经过，判 yes，汇总、日志行与计数都只算截取之后的行。
$d = New-Case 'u-from'
$logs = Join-Path $d 'logs'
Add-OldDays
Add-FixtureLog ($p1Batch + $p1Board)
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; NoLines = $true; Order = $p1Order }
Assert-Equal ((Get-Line $r.Out 'VMON-ORDER ') + ' / ' + (Get-Line $r.Out 'VMON-ORDER-AT ')) 'VMON-ORDER ok=no / VMON-ORDER-AT pending=17 decision=18 arrive=4' 'whole host takes the earlier arrival'
Assert-Equal @($r.Out | Where-Object { $_.StartsWith('VMON-FROM ') }).Count 0 'no from line without -From'
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; From = $p1From; Order = $p1Order }
Assert-Equal $r.Exit 0 'from exit'
Assert-Equal ((Get-LogLines $r.Out) -join "`n") (Format-Entries $p1Board) 'from lines'
$sum = @($r.Out | Where-Object { -not $_.StartsWith('VMONLOG ') })
Assert-Equal $sum[0] 'VMON-FROM found=yes skipped=17' 'from line comes first'
Assert-Equal (Get-Line $r.Out 'VMON-LOGSEL ') 'VMON-LOGSEL mode=current files=rk3588idd-12232.log lines=5' 'from selection'
Assert-Equal (Get-Line $r.Out 'VMON-D0-ENTRY ') 'VMON-D0-ENTRY 0' 'from d0 entries'
Assert-Equal (Get-Line $r.Out 'VMON-SLOT 0 ') 'VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=none running=no' 'from slot 0'
Assert-Equal (Get-Line $r.Out 'VMON-COUNTS ') 'VMON-COUNTS pending=1 decision=1 arrive=1' 'from counts'
Assert-Equal ((Get-Line $r.Out 'VMON-ORDER ') + ' / ' + (Get-Line $r.Out 'VMON-ORDER-AT ')) 'VMON-ORDER ok=yes / VMON-ORDER-AT pending=0 decision=1 arrive=3' 'from order'
# 截起之后的先后照样判：到达写在报台决定之前（假设值：把开发板实测的建台与到达两行挪到决定之前）判 no。
$d = New-Case 'u-from-early'
$logs = Join-Path $d 'logs'
Add-FixtureLog ($p1Batch + @($p1Board[0], $p1Board[2], $p1Board[3], $p1Board[1], $p1Board[4]))
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; NoLines = $true; From = $p1From; Order = $p1Order }
Assert-Equal ((Get-Line $r.Out 'VMON-ORDER ') + ' / ' + (Get-Line $r.Out 'VMON-ORDER-AT ')) 'VMON-ORDER ok=no / VMON-ORDER-AT pending=0 decision=3 arrive=2' 'from early arrival'
# 有几行"待确认"时从最后一行截起（假设值：第一次待确认之后掩码又回到 0x3，确认时作废；掩码再变 0 时序号加到 4，
# 其后接开发板实测的报台决定、建台、到达与首帧。行按 rk3588idd.cpp 对账的格式串写）。
$d = New-Case 'u-from-last'
$logs = Join-Path $d 'logs'
$p1Again = @(
  [pscustomobject]@{ File = 'rk3588idd-12232.log'; Line = '03:11:24.950 VMON arrival pending (connected mask 0x00000000 seq 2): confirm on the next check' }
  [pscustomobject]@{ File = 'rk3588idd-12232.log'; Line = '03:11:26.950 VMON 0xE03 connected mask 0x00000003 seq 3: no change (not reported)' }
  [pscustomobject]@{ File = 'rk3588idd-12232.log'; Line = $p1Board[0].Line.Replace('seq 2)', 'seq 4)') }
)
Add-FixtureLog ($p1Batch + $p1Again + $p1Board[1..4])
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; NoLines = $true; From = $p1From; Order = $p1Order }
Assert-Equal "$(Get-Line $r.Out 'VMON-FROM ') / $(Get-Line $r.Out 'VMON-ORDER-AT ')" 'VMON-FROM found=yes skipped=19 / VMON-ORDER-AT pending=0 decision=1 arrive=3' 'from the last match'
# 没有匹配行：一行不留，不退回全部行；等待只看截取之后的行，等不到以 1 退出。
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; From = 'NO SUCH LINE'; Order = $p1Order; WaitFor = '^VMON-SLOT 0 state=arrived '; WaitSec = 0 }
Assert-Equal $r.Exit 1 'from not found exit'
Assert-Equal @(Get-LogLines $r.Out).Count 0 'from not found: no lines'
Assert-Equal "$(Get-Line $r.Out 'VMON-FROM ') / $(Get-Line $r.Out 'VMON-LOGSEL ') / $(Get-Line $r.Out 'VMON-ORDER ')" 'VMON-FROM found=no skipped=24 / VMON-LOGSEL mode=current files=none lines=0 / VMON-ORDER ok=no' 'from not found'
# 等待期间才写下"待确认"：宿主里第 0 台已是 arrived、first=yes（前面切片在 Presence 0 下的到达，夹具的前 9 行），
# 不截取时立刻等到；截起之后要等到开关引起的到达与首帧写下。
$d = New-Case 'u-from-wait'
$logs = Join-Path $d 'logs'
Add-FixtureLog $p1Batch[0..8]
$r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; NoLines = $true; WaitFor = '^VMON-SLOT 0 state=arrived .* first=yes '; WaitSec = 0 }
Assert-Equal $r.Exit 0 'stale arrival satisfies the wait without -From'
$writer = [powershell]::Create()
[void]$writer.AddScript({
    param($Lib, $Dir, $Lines)
    $env:VMON_TEST_WORK = $Dir
    . (Join-Path $Lib 'fake-log.ps1')
    Start-Sleep -Milliseconds 1200
    Add-TestLog 'rk3588idd-12232.log' $Lines
  }).AddArgument($work).AddArgument($d).AddArgument([string[]]@(@($p1Batch[9..($p1Batch.Count - 1)]) + $p1Board | ForEach-Object Line))
$pending = $writer.BeginInvoke()
try {
  $r = Invoke-VmonLog @{ Mode = 'current'; LogDir = $logs; NoLines = $true; From = $p1From; Order = $p1Order; WaitFor = '^VMON-SLOT 0 state=arrived .* first=yes '; WaitSec = 20 }
} finally { [void]$writer.EndInvoke($pending); $writer.Dispose() }
Assert-Equal $r.Exit 0 'from wait exit'
Assert-Equal "$(Get-Line $r.Out 'VMON-FROM ') / $(Get-Line $r.Out 'VMON-ORDER ')" 'VMON-FROM found=yes skipped=17 / VMON-ORDER ok=yes' 'from waits for the switch'
Write-Host 'PASS from'

# ==== 第二部分：切片回放 ============================================================================================

$spec = Import-BoardSpec -Path $specPath
$slices = @{}
foreach ($s in $spec.Slices) { $slices[$s.Slice] = $s }
Assert-Equal (@($spec.Slices | ForEach-Object Slice) -join ',') 'arrive,count,device-restart,enable-cycle,two-paths' 'slices of the module'
$polSpec = Import-BoardSpec -Path (Join-Path $repo 'docs\virtual-display\config\policy\board-checks.psd1')
$polSlices = @{}
foreach ($s in $polSpec.Slices) { $polSlices[$s.Slice] = $s }
Assert-Equal (@($polSpec.Slices | ForEach-Object Slice) -join ',') 'notify,presence1,dp-holds' 'slices of the policy module'

# 开发板路径换成用例目录；pwsh 换成运行本测试的 pwsh。
function Convert-BoardText([string]$Text, [string]$Dir) {
  $Text.Replace('C:\Program Files\PowerShell\7\pwsh.exe', $pwsh).Replace('C:\rock5t\idd\logs', (Join-Path $Dir 'logs')).Replace('C:\rock5t\tmp', (Join-Path $Dir 'tmp'))
}

# 回放一个切片。Plan 按步骤名给出这一步怎么做，每一步都要有：
#   Logs = '<日志夹具>'   这一步运行之前（驱动在这一步期间写的）把这些行追加进日志目录
#   Entries = @(…)        同上，行已读好（Read-LogFixture、Read-StepLogLines 的写法）
#   Out  = '<步骤夹具>'   不运行，用开发板证据的原样输出作这一步的输出（读注册表、改设备、改配置的步骤）
#   Skip = $true          不运行、没有输出（整板重启等动作）
#   Topo = '<拓扑夹具>'、TopoExit = <退出码>   运行，ccd-topo.ps1 的替身打印它
#   Mock = $true          运行，-Command 之前加上设备与显示器的替身
#   Env = @{ 名 = 值 }     运行这一步之前设这些环境变量（显示器替身的实例、名字与 ContainerId）
#   其余（空表）          照开发板上的写法运行
# Expect 按判据号给出期望的结论；没写的 match、absent 期望 PASS，info 期望 INFO。Partial 时只核对 Expect 里的。
# Table 是切片名到切片的表，缺省是显示器报告的；启用策略的切片传 $polSlices。
function Invoke-SliceReplay {
  param([string]$Case, [string]$Slice, [hashtable]$Plan, [scriptblock]$Seed, [hashtable]$Expect = @{}, [switch]$Partial,
    [hashtable]$Table = $slices)
  $d = New-Case $Case
  $sl = $Table[$Slice]
  $pkg = Join-Path $d 'pkg'; $ev = Join-Path $d 'ev'
  Copy-Item -LiteralPath $vmonLog -Destination (Join-Path $pkg 'idd\vmon-log.ps1')
  [IO.File]::WriteAllText((Join-Path $pkg 'idd\ccd-topo.ps1'), $topoStub, $utf8)
  & $Seed
  foreach ($st in @($sl.Steps)) {
    $n = "$($st.Name)"
    if (-not $Plan.ContainsKey($n)) { throw "$Case`: no replay plan for step '$n' of slice $Slice" }
    $p = $Plan[$n]
    if ($p['Logs']) { Add-FixtureLog @(Read-LogFixture $p.Logs) }
    if ($p['Entries']) { Add-FixtureLog @($p.Entries) }
    if ($p['Env']) { foreach ($k in $p.Env.Keys) { [Environment]::SetEnvironmentVariable($k, "$($p.Env[$k])") } }
    if ($p['Out']) { Copy-Item -LiteralPath (Join-Path $fixture $p.Out) -Destination (Join-Path $ev "$n.txt"); continue }
    if ($p['Skip']) { continue }
    if ($st['Action'] -and "$($st.Action)" -cne 'run') { throw "$Case`: step '$n' is an action ($($st.Action)); give it Skip or Out" }
    $s2 = @{} + $st
    $s2.Exe = Convert-BoardText "$($st.Exe)" $d
    $argv = @(@($st.Args) | ForEach-Object { Convert-BoardText "$_" $d })
    if ($p['Mock']) { $k = [Array]::IndexOf($argv, '-Command'); $argv[$k + 1] = $mockPrefix + $argv[$k + 1] }
    $s2.Args = $argv
    $lines = @(New-BoardStepScript -Step $s2 -Vars @{ pkg = $pkg })
    Assert-Equal (($lines -join "`n").Contains('C:\rock5t')) $false "$Case $n leaves no board path"
    $file = Join-Path $ev "step-$n.ps1"
    [IO.File]::WriteAllLines($file, [string[]]$lines, $utf8)
    $env:VMON_TEST_TOPO = if ($p['Topo']) { Join-Path $fixture $p.Topo } else { 'none' }
    $env:VMON_TEST_TOPO_EXIT = if ($p['TopoExit']) { "$($p.TopoExit)" } else { '0' }
    $out = @(& $pwsh -NoProfile -File $file 2>&1 | ForEach-Object { "$_" })
    [IO.File]::WriteAllLines((Join-Path $ev "$n.txt"), [string[]]$out, $utf8)
  }
  $resolve = { param($inst, $kind) Join-Path $ev "$inst.txt" }.GetNewClosure()
  # Invoke-BoardChecks 以逗号前置返回整张表，直接赋值拿到的就是结果行的数组。
  $res = Invoke-BoardChecks -Spec $sl -Facts @{ 'session.console' = 'yes' } -Resolve $resolve
  $res = @($res)
  $got = @{}
  foreach ($x in $res) { $got[$x.Id] = $x }
  $n = 0
  foreach ($c in @($sl.Checks)) {
    $want = ''
    if ($Expect.ContainsKey($c.Id)) { $want = $Expect[$c.Id] }
    elseif (-not $Partial) { $want = $(if ($c.Kind -ceq 'info') { 'INFO' } else { 'PASS' }) }
    if (-not $want) { continue }
    $id = "$($sl.Prefix).$($c.Id)"
    if (-not $got.ContainsKey($id)) { throw "$Case`: no result line for $id" }
    Assert-Equal $got[$id].Verdict $want "$Case $id ($($got[$id].Text))"
    $n++
  }
  if (-not $Partial) { Assert-Equal $res.Count @($sl.Checks).Count "$Case result lines" }
  Write-Host "PASS $Case`: $n checks"
  $d
}

# 切片开始时各宿主的日志：前几天的旧行，再加 device-restart 留下的 9060（D0 退出）与当前宿主 4308（启动到首帧）。
$seedBoard = { Add-OldDays; Add-FixtureLog $restartLog }

# 显示器替身取开发板实测的第 0 台：实例取 DISPLAY\RKT0E04\4&<设备实例哈希>&0&UID256（见下方 $vmon0）、名字 Generic Monitor (RK3588 VMon)、
# ContainerId b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a50（整板重启前后 ccd-topo 读到的同一个值）。
$vmon0 = @{ VMON_TEST_MONITOR = 'DISPLAY\RKT0E04\4&c4d6c53&0&UID256'; VMON_TEST_MONITOR_NAME = 'Generic Monitor (RK3588 VMon)'
  VMON_TEST_CONTAINER = 'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a50' }

# 当前宿主 12232 启动时 Presence 1、HDMI 口接着显示器（没有报台），运行中设为 Presence 0 后报第 0 台（夹具说明来由）。
$null = Invoke-SliceReplay -Case 'slice-arrive' -Slice 'arrive' -Seed { Add-OldDays; Add-FixtureLog @(Read-LogFixture 'arrive-p0.txt') } -Plan @{
  before = @{ Out = 'arrive\before.txt' }; logs = @{ Mock = $true; Env = $vmon0 }; topo = @{ Topo = 'arrive\ccd-topo.txt' }
  restore = @{ Out = 'count\restore.txt' }
}

# 开发板实测（arrive-board\ 是原样的步骤输出，开关 HpdForceMask 3、Presence 1）：报台决定是连读两次掩码的那一行，
# 没有 Presence 0 的决定；旧的取日志步骤不读标识。新判据判出这两项，其余到达、首帧与拓扑判 PASS。
$null = Invoke-SliceReplay -Case 'slice-arrive-board' -Slice 'arrive' -Seed {} -Plan @{
  before = @{ Out = 'arrive-board\wait.txt' }; logs = @{ Out = 'arrive-board\logs.txt' }; topo = @{ Out = 'arrive-board\topo.txt' }
  restore = @{ Skip = $true }
} -Expect @{
  device = 'PASS'; config = 'FAIL'; apply0 = 'FAIL'; monitors = 'PASS'; name = 'PASS'; decision = 'FAIL'; create = 'PASS'; arrive = 'PASS'
  first = 'PASS'; slots = 'PASS'; slot0 = 'PASS'; identity = 'FAIL'; idd = 'PASS'; 'topo-name' = 'INFO'
  reset = 'INVALID'; 'reset-exit' = 'INVALID'; restored = 'INVALID'
}

$null = Invoke-SliceReplay -Case 'slice-count' -Slice 'count' -Seed $seedBoard -Plan @{
  before = @{ Out = 'count\before.txt' }; ready = @{}; logmark = @{}
  count4 = @{ Logs = 'count4.txt'; Out = 'count\count4.txt' }; logs4 = @{}
  count1 = @{ Logs = 'count1.txt'; Out = 'count\count1.txt' }; logs1 = @{}; now1 = @{}
  restore = @{ Out = 'count\restore.txt' }
}

# 开发板实测（count-board\ 是原样的步骤输出）：vmon-config.ps1 把 Count 写在设备实例键上，驱动读的是它下面的
# Device Parameters，20 s 内没有 applied 行（RESULT: TIMEOUT），标记之后宿主只写了 1 行（VMON-LOGSEL … lines=1）。
# 新判据在这份证据上判出配置没有生效与没有建台；那次运行没有 before 步，用同一位置的 prep 步输出代替。
$null = Invoke-SliceReplay -Case 'slice-count-board' -Slice 'count' -Seed $seedBoard -Plan @{
  before = @{ Out = 'count-board\prep.txt' }; ready = @{ Out = 'count-board\ready.txt' }; logmark = @{ Out = 'count-board\logmark.txt' }
  count4 = @{ Out = 'count-board\count4.txt' }; logs4 = @{ Out = 'count-board\logs4.txt' }
  count1 = @{ Out = 'count-board\count1.txt' }; logs1 = @{ Out = 'count-board\logs1.txt' }; now1 = @{ Out = 'count-board\now1.txt' }
  restore = @{ Out = 'count-board\restore.txt' }
} -Expect @{
  device = 'PASS'; config = 'FAIL'; apply0 = 'FAIL'; ready = 'PASS'
  apply4 = 'FAIL'; key4 = 'FAIL'; monitors4 = 'FAIL'; name0 = 'PASS'; name1 = 'FAIL'; name2 = 'FAIL'; name3 = 'FAIL'
  'create-slots' = 'FAIL'; 'arrive-slots' = 'FAIL'; 'first-slots' = 'FAIL'; 'no-stop' = 'PASS'
  apply1 = 'FAIL'; monitors1 = 'PASS'; stop = 'FAIL'; depart = 'FAIL'; logname = 'PASS'; 'no-d0' = 'PASS'; slot0 = 'PASS'
  reset = 'PASS'; 'reset-exit' = 'PASS'; restored = 'FAIL'
}

# 9060 在标记之前已有一段从启动到首帧的经过（借用 4308 的原行）：标记若不起作用，D0_ENTRY 与建台会早于 D0 退出，次序判错。
# 重启前后显示器替身给同一台（开发板实测的实例与 ContainerId）：same=yes；LUID 由 9060 与 4308 各自的到达行取。
$null = Invoke-SliceReplay -Case 'slice-device-restart' -Slice 'device-restart' -Plan @{
  before = @{ Out = 'count\before.txt' }; ident = @{ Mock = $true; Env = $vmon0 }; logmark = @{}
  restart = @{ Logs = 'restart.txt'; Out = 'device-restart\restart.txt' }; logs = @{ Mock = $true }
  restore = @{ Out = 'count\restore.txt' }
} -Seed { Add-OldDays; Add-FixtureLog $host4308 @{ 'rk3588idd-4308.log' = 'rk3588idd-9060.log' } }
$x = @([IO.File]::ReadAllLines((Join-Path $work 'slice-device-restart\ev\logs.txt')))
Assert-Equal (Get-Line $x 'VMON-LUID ') 'VMON-LUID before=00000000:02cbf27a after=00000000:02cbf27a changed=no' 'device-restart luid line'
Assert-Equal (Get-Line $x 'VMON-ORDER-AT ') 'VMON-ORDER-AT exit=4 stopped=7 reset=11 done=12 init=19 create=39 first=81' 'device-restart order positions'

# 重启之后第 0 台换了 ContainerId（假设值：末字节 0x51，即第 1 台的标识）：same 判 FAIL，其余三项仍然 PASS。
$null = Invoke-SliceReplay -Case 'slice-device-restart-ident' -Slice 'device-restart' -Partial -Plan @{
  before = @{ Out = 'count\before.txt' }; ident = @{ Mock = $true; Env = $vmon0 }; logmark = @{}
  restart = @{ Logs = 'restart.txt'; Out = 'device-restart\restart.txt' }
  logs = @{ Mock = $true; Env = @{ VMON_TEST_CONTAINER = 'b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a51' } }
  restore = @{ Out = 'count\restore.txt' }
} -Seed { Add-OldDays; Add-FixtureLog $host4308 @{ 'rk3588idd-4308.log' = 'rk3588idd-9060.log' } } -Expect @{
  'ident-before' = 'PASS'; same = 'FAIL'; order = 'PASS'; monitors2 = 'PASS'
}

# 停用启用 3 次：替身按开发板实测的进程号次序起新宿主（前 3 个号 6084、4640、8824，6084 接着前几天的旧文件写）。
$seedCycle = {
  & $seedBoard
  $dev = @{ Id = $deviceId; Disabled = $false; Host = 'rk3588idd-4308.log'; Pids = $cyclePids; Enables = 0; Disables = 0 }
  [IO.File]::WriteAllText((Join-Path $env:VMON_TEST_WORK 'device.json'), ($dev | ConvertTo-Json -Compress), $utf8)
  [IO.File]::WriteAllLines((Join-Path $env:VMON_TEST_WORK 'exit-block.txt'), [string[]]$exitBlock, $utf8)
  [IO.File]::WriteAllLines((Join-Path $env:VMON_TEST_WORK 'host-block.txt'), [string[]]$hostBlock, $utf8)
}
$d = Invoke-SliceReplay -Case 'slice-enable-cycle' -Slice 'enable-cycle' -Seed $seedCycle -Plan @{
  before = @{ Out = 'count\before.txt' }; ready = @{}; logmark = @{}; cycles = @{ Mock = $true }; logs = @{}
  restore = @{ Out = 'count\restore.txt' }
}
$dev = [IO.File]::ReadAllText((Join-Path $d 'device.json')) | ConvertFrom-Json -AsHashtable
Assert-Equal "$($dev.Disables)/$($dev.Enables)" '3/3' 'enable-cycle disables and enables'
$cyc = @([IO.File]::ReadAllLines((Join-Path $d 'ev\cycles.txt')) | Where-Object { $_ -cmatch '^VMON-CYCLE \d+ disable=0 enable=ok status=OK problem=0 first=yes$' })
Assert-Equal $cyc.Count 3 'enable-cycle cycle lines'
$x = @([IO.File]::ReadAllLines((Join-Path $d 'ev\logs.txt')))
Assert-Equal (Get-Line $x 'VMON-TEARDOWN ') 'VMON-TEARDOWN cleanup=3 handoff=0 wdf=0 watch=0' 'enable-cycle teardown'
Assert-Equal (Get-Line $x 'VMON-COUNTS ') 'VMON-COUNTS d0=3 cleanup=3 first=3 arrive=3' 'enable-cycle counts'

# 开发板证据原样回放（20 次，每次启用后只等 3 s 就停用，第 1～19 次都没有到达；cycles 一步的输出是开发板原样的
# VMON-CYCLES 20 ok=20）：下限取读出的 20 次，判出没有到达与首帧；次数不是 3 次，cycles 判 FAIL。
$null = Invoke-SliceReplay -Case 'slice-enable-cycle-board' -Slice 'enable-cycle' -Seed $seedBoard -Partial -Plan @{
  before = @{ Out = 'enable-cycle\state.txt' }; ready = @{}; logmark = @{}
  cycles = @{ Logs = 'cycle.txt'; Out = 'enable-cycle\cycles-board.txt' }; logs = @{}; restore = @{ Skip = $true }
} -Expect @{
  cycles = 'FAIL'; d0 = 'PASS'; cleanup = 'FAIL'; first = 'FAIL'; arrive = 'FAIL'; 'no-handoff' = 'PASS'; teardown = 'PASS'; 'wdf-none' = 'INFO'
}

# 两条路径：配置读写与拓扑夹具都是假设值（这一片还没有在开发板上运行过），写法照 count、arrive 两片的开发板输出与
# ccd-topo.ps1 的格式串，见夹具说明。before/restore 改设备与配置、运行 vmon-config.ps1，用 Out 代替；
# extend/query/after 运行 ccd-topo.ps1，用 Topo 代替；idd 用两条活动路径的报错输出并以 2 退出。
$null = Invoke-SliceReplay -Case 'slice-two-paths' -Slice 'two-paths' -Seed {} -Plan @{
  before = @{ Out = 'two-paths\before.txt' }
  extend = @{ Topo = 'two-paths\ccd-topo-extend.txt' }; query = @{ Topo = 'two-paths\ccd-topo-query.txt' }
  idd = @{ Topo = 'two-paths\ccd-topo-idd.txt'; TopoExit = 2 }
  restore = @{ Out = 'two-paths\restore.txt' }; after = @{ Topo = 'two-paths\ccd-topo-query-after.txt' }
}

# 启用策略的 presence1（开关 HpdForceMask = 7，组首由运行器写下，回放不经过开关）。
# 按上板一批里的先后：当前宿主里已有前面切片在 Presence 0 下的到达与还原之后的离开（夹具 presence1-batch.txt，假设值），
# 开关写下之后驱动写开发板实测的 5 行。从最后一行"待确认"截起，四项判 PASS，先后取的是这次开关引起的到达。
$d = Invoke-SliceReplay -Case 'slice-presence1-batch' -Slice 'presence1' -Table $polSlices -Seed { Add-OldDays; Add-FixtureLog $p1Batch } -Plan @{
  logs = @{ Entries = $p1Board }
}
$x = @([IO.File]::ReadAllLines((Join-Path $d 'ev\logs.txt')))
Assert-Equal "$(Get-Line $x 'VMON-FROM ') / $(Get-Line $x 'VMON-ORDER-AT ')" 'VMON-FROM found=yes skipped=17 / VMON-ORDER-AT pending=0 decision=1 arrive=3' 'presence1 batch positions'

# 开发板证据（旧 arrive 切片那次运行，同一开关、Presence 1）的 5 行原样作这一步期间的日志，前面没有别的经过：四项判 PASS。
$null = Invoke-SliceReplay -Case 'slice-presence1-board' -Slice 'presence1' -Table $polSlices -Seed {} -Plan @{
  logs = @{ Entries = $p1Board }
}

# 到达写在报台决定之前（假设值：把开发板实测的建台与到达两行挪到决定之前）：order 判 FAIL，其余三项仍然 PASS。
$null = Invoke-SliceReplay -Case 'slice-presence1-early' -Slice 'presence1' -Table $polSlices -Seed { Add-FixtureLog $p1Batch } -Plan @{
  logs = @{ Entries = @($p1Board[0], $p1Board[2], $p1Board[3], $p1Board[1], $p1Board[4]) }
} -Expect @{ order = 'FAIL' }

# 启用策略的 dp-holds（开关 HpdForceMask = 3，只盖两个 HDMI 口）。hold 一步读 display-topo、gpudiag 与 vmon-config，要开发板，
# 回放用 dp-holds\ 的原样输出（三份都是假设值，来由写在夹具开头）。DP 接着、掩码留 0x4、虚拟显示器不出现：三项判 PASS。
$null = Invoke-SliceReplay -Case 'slice-dp-holds' -Slice 'dp-holds' -Table $polSlices -Seed {} -Plan @{
  hold = @{ Out = 'dp-holds\pass.txt' }
}

# 掩码不算 DP 的驱动：两次都读到 0，虚拟显示器到达，三项判 FAIL。
$null = Invoke-SliceReplay -Case 'slice-dp-holds-fail' -Slice 'dp-holds' -Table $polSlices -Seed {} -Plan @{
  hold = @{ Out = 'dp-holds\fail.txt' }
} -Expect @{ 'mask-before' = 'FAIL'; 'mask-after' = 'FAIL'; 'no-vmon' = 'FAIL'; readings = 'INFO' }

# Type-C 口上没有显示器：整片只出一行 SKIP（no-dp），不判掩码。
$d = New-Case 'slice-dp-holds-no-dp'
$ev = Join-Path $d 'ev'
Copy-Item -LiteralPath (Join-Path $fixture 'dp-holds\no-dp.txt') -Destination (Join-Path $ev 'hold.txt')
$resolve = { param($inst, $kind) Join-Path $ev "$inst.txt" }.GetNewClosure()
$res = @(Invoke-BoardChecks -Spec $polSlices['dp-holds'] -Facts @{ 'session.console' = 'yes' } -Resolve $resolve)
Assert-Equal "$($res.Count) $($res[0].Verdict) $($res[0].Id)" "1 SKIP $($polSlices['dp-holds'].Prefix).no-dp" 'dp-holds without a dp display'
Write-Host 'PASS slice-dp-holds-no-dp'

Write-Host "PASS vmon-log: $script:checks checks"
Write-Host "Logs: $work"
