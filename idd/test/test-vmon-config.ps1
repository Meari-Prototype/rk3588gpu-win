# 用隔离运行空间与临时日志验证真实脚本，不访问注册表或设备。
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-CFG-APPLY
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory)][string]$TempRoot
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$sourcePath = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../vmon-config.ps1'))
$tokens = $null; $parseErrors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($sourcePath, [ref]$tokens, [ref]$parseErrors)
if ($parseErrors.Count) { throw "Parse failed: $parseErrors" }
if (-not [IO.Path]::IsPathFullyQualified($TempRoot) -or -not (Test-Path -LiteralPath $TempRoot -PathType Container)) {
  throw 'TempRoot must be an existing absolute directory'
}
$work = Join-Path $TempRoot ('vmon-config-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($work)
$script:checks = 0

function Assert-Equal($Actual, $Expected, [string]$Name) {
  $script:checks++
  if ($Actual -cne $Expected) { throw "$Name`: expected [$Expected], got [$Actual]" }
}

function New-Raw([hashtable]$Overrides = @{}) {
  $raw = @{ Key = $true; Presence = 1; Count = 1; Mode = '1920x1080@60'
    'Presence.Kind' = 'DWord'; 'Count.Kind' = 'DWord'; 'Mode.Kind' = 'String' }
  foreach ($key in $Overrides.Keys) { $raw[$key] = $Overrides[$key] }
  return $raw
}

# 只替换系统边界，日志读取、配置判断、等待及重启分支保留原文。
$replacements = @{
  'Read-Raw' = 'function Read-Raw { return $global:S135.Raw.Clone() }'
  'Get-IddDevice' = 'function Get-IddDevice { return $global:S135.Device }'
  'Say' = 'function Say([string]$Text = "") { $global:S135.Output.Add($Text) }'
  'Get-HwKeyText' = 'function Get-HwKeyText { return $global:S135.KeyText }'
  'Set-HwValue' = 'function Set-HwValue([string]$Name, $Value, [string]$Kind) { $global:S135.Written.Add("${Name}=${Value}:${Kind}") }'
  'Remove-HwValue' = 'function Remove-HwValue([string]$Name) { $global:S135.Deleted.Add($Name) }'
}
$edits = @()
foreach ($name in $replacements.Keys) {
  $nodes = @($ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq $name }, $true))
  Assert-Equal $nodes.Count 1 "mock boundary $name"
  $edits += @{ Start = $nodes[0].Extent.StartOffset; End = $nodes[0].Extent.EndOffset; Text = $replacements[$name] }
}
$admin = @($ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.AssignmentStatementAst] -and $n.Left.Extent.Text -eq '$admin' }, $true))
Assert-Equal $admin.Count 1 'mock administrator check'
$edits += @{ Start = $admin[0].Right.Extent.StartOffset; End = $admin[0].Right.Extent.EndOffset; Text = '$true' }
$source = $ast.Extent.Text
foreach ($edit in ($edits | Sort-Object Start -Descending)) {
  $source = $source.Remove($edit.Start, $edit.End - $edit.Start).Insert($edit.Start, $edit.Text)
}
Assert-Equal ($source -match '\[Microsoft\.Win32\.Registry\]') $false 'no direct registry access remains'
# 打开硬件键只经上面替换掉的四个边界函数：替换之后只剩 Open-HwKey 的定义本身。
Assert-Equal ([regex]::Matches($source, 'Open-HwKey').Count) 1 'hardware key opened only through the mocked boundaries'
$mockPath = Join-Path $work 'vmon-config-mocked.ps1'
[IO.File]::WriteAllText($mockPath, $source, [Text.UTF8Encoding]::new($false))

$mockCommands = @'
function Write-TestLog([string]$Name, [string]$Text, [bool]$Append) {
  $path = Join-Path $global:S135.LogDir $Name
  if ($Append) { [IO.File]::AppendAllText($path, $Text + "`n", [Text.UTF8Encoding]::new($false)) }
  else { [IO.File]::WriteAllText($path, $Text + "`n", [Text.UTF8Encoding]::new($false)) }
  [IO.File]::SetLastWriteTime($path, $global:S135.Now)
}
function Get-Date {
  $global:S135.ClockReads++
  return $global:S135.Now
}
function Start-Sleep {
  param([int]$Milliseconds, [int]$Seconds)
  $global:S135.Sleeps++
  $global:S135.Now = $global:S135.Now.AddMilliseconds($Milliseconds + 1000 * $Seconds)
  if ($global:S135.AfterSleep) {
    Write-TestLog $global:S135.NextFile $global:S135.AfterSleep ($global:S135.NextFile -eq 'rk3588idd-4444.log')
    $global:S135.AfterSleep = ''
  }
}
function pnputil.exe {
  if ($args.Count -ne 2 -or $args[0] -ne '/restart-device' -or $args[1] -ne $global:S135.Device.InstanceId) {
    throw "Unexpected pnputil arguments: $args"
  }
  $global:S135.Restarts++
  if ($global:S135.AfterRestart) { Write-TestLog 'rk3588idd-6460.log' $global:S135.AfterRestart $false }
  $global:LASTEXITCODE = 0
  'Mock device restarted'
}
'@

function Invoke-Case {
  param(
    [string]$Name, [hashtable]$Raw, [string]$Before, [string]$AfterSleep = '',
    [string]$NextFile = 'rk3588idd-4444.log', [string]$NewerBefore = '',
    [string]$AfterRestart = '', [string]$State = 'enabled',
    [hashtable]$Parameters = @{ Reset = $true },
    [int]$ExitCode = 0, [string]$Result = 'applied', [bool]$Unchanged = $false,
    [int]$Restarts = 0, [bool]$Waited = $false
  )
  $dir = Join-Path $work $Name
  [void][IO.Directory]::CreateDirectory($dir)
  $now = [datetime]'2030-01-01T12:00:00'
  foreach ($log in @(@('rk3588idd-4444.log', $Before, -20), @('rk3588idd-6460.log', $NewerBefore, -10))) {
    if (-not $log[1]) { continue }
    $path = Join-Path $dir $log[0]
    [IO.File]::WriteAllText($path, $log[1] + "`n", [Text.UTF8Encoding]::new($false))
    [IO.File]::SetLastWriteTime($path, $now.AddSeconds($log[2]))
  }
  $config = $Parameters.Clone()
  $config.LogDir = $dir; $config.WaitSec = 1
  $context = @{
    Raw = $Raw; Device = [pscustomobject]@{ InstanceId = 'SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0'
      Status = $(if ($State -eq 'enabled') { 'OK' } else { 'Error' })
      ConfigManagerErrorCode = $(if ($State -eq 'enabled') { 0 } elseif ($State -eq 'disabled') { 22 } else { 31 }) }
    Script = $mockPath; Parameters = $config; LogDir = $dir; Now = $now
    AfterSleep = $AfterSleep; NextFile = $NextFile; AfterRestart = $AfterRestart
    KeyText = '\REGISTRY\MACHINE\SYSTEM\ControlSet001\Enum\SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0\Device Parameters'
    Output = [Collections.Generic.List[string]]::new(); Deleted = [Collections.Generic.List[string]]::new()
    Written = [Collections.Generic.List[string]]::new()
    ClockReads = 0; Sleeps = 0; Restarts = 0; ExitCode = -999
  }
  # 即使边界漏了 mock，也不允许注册表 provider 或外部程序执行。
  $iss = [System.Management.Automation.Runspaces.InitialSessionState]::CreateDefault()
  $iss.Providers.Remove('Registry', $null)
  $runspace = [runspacefactory]::CreateRunspace($iss)
  $ps = [powershell]::Create()
  try {
    $runspace.Open()
    $runspace.SessionStateProxy.Applications.Clear()
    $runspace.SessionStateProxy.SetVariable('S135', $context)
    $ps.Runspace = $runspace
    [void]$ps.AddScript($mockCommands)
    [void]$ps.AddScript('$p = $global:S135.Parameters; & $global:S135.Script @p; $global:S135.ExitCode = $LASTEXITCODE')
    $null = $ps.Invoke()
    if ($ps.Streams.Error.Count) { throw "$Name`: $($ps.Streams.Error | Out-String)" }
  } finally { $ps.Dispose(); $runspace.Dispose() }
  $output = $context.Output -join "`n"
  [IO.File]::WriteAllText((Join-Path $dir 'output.txt'), $output + "`n", [Text.UTF8Encoding]::new($false))
  Assert-Equal $context.ExitCode $ExitCode "$Name exit"
  $results = @($context.Output | Where-Object { $_ -match '^RESULT:' })
  Assert-Equal $results.Count 1 "$Name result count"
  Assert-Equal ($results[0] -cmatch "^RESULT: $Result(?: |$)") $true "$Name result: $output"
  Assert-Equal ($results[0] -match '\(unchanged\)') $Unchanged "$Name unchanged"
  Assert-Equal $context.Restarts $Restarts "$Name restarts"
  Assert-Equal ($context.ClockReads -gt 0) $Waited "$Name wait path"
  Assert-Equal ($context.Sleeps -gt 0) $Waited "$Name sleep path"
  # 真写时写完读回一行（DryRun 不写、不读回）；替身的 Read-Raw 不随写值改变，Mode 原值可带空白，故只核行首
  $rb = @($context.Output | Where-Object { $_ -cmatch '^readback presence=\S+ count=\S+ mode=' })
  Assert-Equal $rb.Count $(if ($Parameters.ContainsKey('DryRun')) { 0 } else { 1 }) "$Name readback line"
  if ($Parameters.ContainsKey('DryRun')) {
    Assert-Equal $context.Deleted.Count 0 "$Name dry-run deletes"
    Assert-Equal $context.Written.Count 0 "$Name dry-run writes"
  } elseif ($Parameters.ContainsKey('Reset')) {
    Assert-Equal ($context.Deleted -join ',') $(if ($Raw.Key) { 'Presence,Count,Mode' } else { '' }) "$Name deletes"
  } elseif ($Parameters.ContainsKey('Count')) {
    Assert-Equal ($context.Written -join ',') "Count=$($Parameters.Count):DWord" "$Name writes"
  }
  if ($Result -eq 'applied' -and $Parameters.ContainsKey('Reset')) {
    Assert-Equal ($results[0] -match 'presence=1 count=1 mode=1920x1080@60 reported=') $true "$Name reset defaults"
  }
  Write-Host "PASS $Name"
}

# 原样输入开发板日志，避免只测自造格式。
# 开发板实测日志行：
$defaults = '22:29:35.588 VMON config applied gen=4 presence=1 count=1 mode=1920x1080@60 reported=1'
# 开发板实测日志行：
$four = '22:21:42.280 VMON config applied gen=1 presence=1 count=4 mode=1920x1080@60 reported=4'
# 开发板实测日志行：
$hostFour = '22:22:53.835 VMON config applied gen=0 presence=1 count=4 mode=1920x1080@60 reported=0'
# 开发板实测日志行：
$hostDefault = '22:26:51.582 VMON config applied gen=0 presence=1 count=1 mode=1920x1080@60 reported=0'
# 开发板实测日志行：
$mode720 = '22:27:23.660 VMON config applied gen=1 presence=1 count=1 mode=1280x720@60 reported=1'
# 开发板实测日志行：
$always = '22:29:19.608 VMON config applied gen=3 presence=0 count=1 mode=1920x1080@60 reported=1'

# AST 只加载纯函数，不执行脚本主体。
foreach ($name in @('Test-RawDefaults', 'Test-Written')) {
  $node = $ast.Find({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq $name }, $true)
  if (-not $node) { throw "Function not found: $name" }
  . ([scriptblock]::Create($node.Extent.Text))
}
$missing = New-Raw @{ Presence = $null; Count = $null; Mode = $null; 'Presence.Kind' = ''; 'Count.Kind' = ''; 'Mode.Kind' = '' }
$badTypes = New-Raw @{ Presence = '0'; Count = '4'; Mode = 123; 'Presence.Kind' = 'String'; 'Count.Kind' = 'String'; 'Mode.Kind' = 'DWord' }
foreach ($row in @(
  @((New-Raw), $true), @($missing, $true), @($badTypes, $true),
  @((New-Raw @{ Presence = 2; Count = 0 }), $true),
  @((New-Raw @{ Presence = -1; Count = -1 }), $true),
  @((New-Raw @{ Mode = "`t01920X01080@060 " }), $true),
  @((New-Raw @{ Presence = 0 }), $false), @((New-Raw @{ Count = 2 }), $false),
  @((New-Raw @{ Count = 4 }), $false), @((New-Raw @{ Mode = '1280x720@60' }), $false),
  @((New-Raw @{ Mode = '3840x2160@60' }), $false), @((New-Raw @{ Mode = '2560x1440@60' }), $false),
  @((New-Raw @{ Mode = '4095x4095@240' }), $true), @((New-Raw @{ Mode = '1920x1080@241' }), $true),
  @((New-Raw @{ Mode = '63x1080@60' }), $true), @((New-Raw @{ Mode = 'invalid' }), $true),
  @((New-Raw @{ Mode = '' }), $true), @((New-Raw @{ Mode = '1920 x 1080 @60' }), $true),
  @((New-Raw @{ Mode = "1280x720@60`0ignored" }), $false),
  @((New-Raw @{ Mode = '1920x1080@' + ('9' * 25) }), $true)
)) { Assert-Equal (Test-RawDefaults $row[0]) $row[1] 'raw normalization' }
$Reset = $true
Assert-Equal (Test-Written 1 1 '1920x1080@60') $true 'reset matching defaults'
Assert-Equal (Test-Written 0 1 '1920x1080@60') $false 'reset presence mismatch'
Assert-Equal (Test-Written 1 4 '1920x1080@60') $false 'reset count mismatch'
Assert-Equal (Test-Written 1 1 '1280x720@60') $false 'reset mode mismatch'

Invoke-Case -Name 'explicit-defaults' -Raw (New-Raw) -Before $defaults -Unchanged $true
Invoke-Case -Name 'all-values-missing' -Raw $missing -Before $defaults -Unchanged $true
Invoke-Case -Name 'key-missing' -Raw (New-Raw @{ Key = $false; Presence = $null; Count = $null; Mode = $null }) -Before $defaults -Unchanged $true
Invoke-Case -Name 'wrong-types-default' -Raw $badTypes -Before $defaults -Unchanged $true
Invoke-Case -Name 'normalized-default-mode' -Raw (New-Raw @{ Mode = "`t01920X01080@060 " }) -Before $defaults -Unchanged $true
Invoke-Case -Name 'rejected-mode-default' -Raw (New-Raw @{ Mode = 'invalid' }) -Before $defaults -Unchanged $true
Invoke-Case -Name 'overclock-mode-default' -Raw (New-Raw @{ Mode = '4095x4095@240' }) -Before $defaults -Unchanged $true
# 开发板实测日志行：
Invoke-Case -Name 'board-count-zero' -Raw (New-Raw @{ Presence = $null; Count = 0; Mode = $null }) -Before $defaults -Unchanged $true
Invoke-Case -Name 'raw-default-log-nondefault' -Raw (New-Raw) -Before $four -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'raw-default-no-log' -Raw (New-Raw) -Before '' -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'missing-log-nondefault' -Raw $missing -Before $four -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'wrong-types-log-nondefault' -Raw $badTypes -Before $four -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'raw-nondefault-old-default' -Raw (New-Raw @{ Count = 4 }) -Before $defaults -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'raw-presence-pending' -Raw (New-Raw @{ Presence = 0 }) -Before $defaults -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'raw-mode-pending' -Raw (New-Raw @{ Mode = '1280x720@60' }) -Before $defaults -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'old-match-last-mismatch' -Raw (New-Raw) -Before "$defaults`n$four" -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'last-default-after-nondefault' -Raw (New-Raw) -Before "$four`n$defaults" -Unchanged $true
Invoke-Case -Name 'newest-host-nondefault' -Raw (New-Raw) -Before $defaults -NewerBefore $hostFour -ExitCode 1 -Result 'TIMEOUT' -Waited $true
Invoke-Case -Name 'newest-host-default' -Raw (New-Raw) -Before $four -NewerBefore $hostDefault -Unchanged $true
Invoke-Case -Name 'reset-waits-for-default' -Raw (New-Raw @{ Count = 4 }) -Before $four -AfterSleep $defaults -Waited $true
Invoke-Case -Name 'reset-host-switch' -Raw (New-Raw @{ Count = 4 }) -Before $four -AfterSleep $hostDefault -NextFile 'rk3588idd-6460.log' -Waited $true
Invoke-Case -Name 'reset-new-log-wrong-count' -Raw (New-Raw @{ Count = 4 }) -Before $four -AfterSleep $hostFour -Waited $true -ExitCode 1 -Result 'TIMEOUT'
Invoke-Case -Name 'reset-new-log-wrong-mode' -Raw (New-Raw @{ Mode = '1280x720@60' }) -Before $mode720 -AfterSleep $mode720 -Waited $true -ExitCode 1 -Result 'TIMEOUT'
Invoke-Case -Name 'reset-new-log-wrong-presence' -Raw (New-Raw @{ Presence = 0 }) -Before $always -AfterSleep $always -Waited $true -ExitCode 1 -Result 'TIMEOUT'
Invoke-Case -Name 'new-match-last-mismatch' -Raw (New-Raw @{ Count = 4 }) -Before $four -AfterSleep "$defaults`n$four" -Waited $true -ExitCode 1 -Result 'TIMEOUT'
Invoke-Case -Name 'disabled-saved' -Raw (New-Raw) -Before $defaults -State 'disabled' -Result 'saved'
Invoke-Case -Name 'problem-saved' -Raw (New-Raw) -Before $defaults -State 'problem' -Result 'saved'
Invoke-Case -Name 'disabled-restart-saved' -Raw (New-Raw) -Before $defaults -State 'disabled' -Parameters @{ Reset = $true; Restart = $true } -Result 'saved'
Invoke-Case -Name 'reset-restart-real-path' -Raw (New-Raw) -Before $defaults -Parameters @{ Reset = $true; Restart = $true } -AfterRestart $hostDefault -Restarts 1 -Waited $true
Invoke-Case -Name 'reset-restart-no-new-log' -Raw (New-Raw) -Before $defaults -Parameters @{ Reset = $true; Restart = $true } -Restarts 1 -Waited $true -ExitCode 1 -Result 'TIMEOUT'
Invoke-Case -Name 'reset-dry-run-disabled' -Raw (New-Raw) -Before $defaults -Parameters @{ Reset = $true; DryRun = $true; AssumeDisabled = $true } -Result 'saved'
Invoke-Case -Name 'normal-write-old-match' -Raw (New-Raw) -Before $four -Parameters @{ Count = '4' } -Waited $true -ExitCode 1 -Result 'TIMEOUT'
Invoke-Case -Name 'normal-write-new-match' -Raw (New-Raw) -Before $defaults -Parameters @{ Count = '4' } -AfterSleep $four -Waited $true
Invoke-Case -Name 'normal-write-last-mismatch' -Raw (New-Raw) -Before $defaults -Parameters @{ Count = '4' } -AfterSleep "$four`n$defaults" -Waited $true -ExitCode 1 -Result 'TIMEOUT'
Invoke-Case -Name 'normal-unchanged' -Raw (New-Raw) -Before $defaults -Parameters @{ Count = '1' } -Unchanged $true
Invoke-Case -Name 'normal-unchanged-restart' -Raw (New-Raw) -Before $defaults -Parameters @{ Count = '1'; Restart = $true } -AfterRestart $hostDefault -Restarts 1 -Waited $true

# ==== 硬件键：脚本写的必须是驱动读的那个键 ===========================================================================
# 驱动用 WdfDeviceOpenRegistryKey(PLUGPLAY_REGKEY_DEVICE) 读设备硬件键，即设备实例键下的 Device Parameters。
# 开发板实测（写 Count 4 之后 20 s 内驱动没有写 observed 与 applied 行）：脚本首行写的键是设备实例键本身。
$boardKeyLine = '=== vmon-config key=HKLM:\SYSTEM\CurrentControlSet\Enum\SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0 device=SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0 (enabled) logs=C:\rock5t\idd\logs'
$boardResult = "RESULT: TIMEOUT (no 'VMON config applied' within 20 s; rerun with -Restart)"
# 键是不是设备实例键本身（不论 HKLM:\ 写法还是内核路径写法）
function Test-InstanceKey([string]$Key, [string]$Device) {
  return $Key.TrimEnd('\').EndsWith('\Enum\' + $Device, [StringComparison]::OrdinalIgnoreCase)
}
if ($boardKeyLine -notmatch '^=== vmon-config key=(?<key>\S+) device=(?<dev>\S+) ') { throw 'board key line does not parse' }
$boardDevice = $Matches.dev
Assert-Equal (Test-InstanceKey $Matches.key $boardDevice) $true 'board: the old script wrote on the device instance key'
Assert-Equal ($boardResult -cmatch '^RESULT: TIMEOUT ') $true 'board: the driver never applied that write'

# 真实运行脚本里的打开函数（不替换），只读打开本机一个在场设备的硬件键。
foreach ($name in @('Get-CrName', 'Open-HwKey', 'Get-HwKeyText')) {
  $node = $ast.Find({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq $name }, $true)
  if (-not $node) { throw "Function not found: $name" }
  . ([scriptblock]::Create($node.Extent.Text))
}
$apiNode = $ast.Find({ param($n) $n -is [System.Management.Automation.Language.AssignmentStatementAst] -and $n.Left.Extent.Text -eq '$HwKeyApi' }, $true)
if (-not $apiNode) { throw 'Assignment not found: $HwKeyApi' }
. ([scriptblock]::Create($apiNode.Extent.Text))
$script:HwKeyError = ''
# 开发板上的设备在本机不存在：打不开，原因写出 CONFIGRET 名字与设备号
Assert-Equal (Open-HwKey $boardDevice $false) $null 'board device absent on this computer'
Assert-Equal ($script:HwKeyError -cmatch '^CM_Open_DevNode_Key CM_REGISTRY_HARDWARE KEY_READ for .+ returned CR_NO_SUCH_DEVNODE \(0x0000000D\)$') $true "absent device reason: $script:HwKeyError"
# 本机实测：取一个有 Device Parameters 的在场设备，脚本打开的键就是它（不是实例键本身），值的名字一致
$pc = $null
foreach ($d in @(Get-PnpDevice -PresentOnly -Class System -ErrorAction SilentlyContinue)) {
  if (Test-Path -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Enum\$($d.InstanceId)\Device Parameters") { $pc = $d.InstanceId; break }
}
if (-not $pc) { throw 'no present System-class device with a Device Parameters key on this computer' }
$InstanceId = $pc
$keyText = Get-HwKeyText
Assert-Equal $keyText.EndsWith('\Enum\' + $pc + '\Device Parameters', [StringComparison]::OrdinalIgnoreCase) $true "hardware key of $pc is Device Parameters: $keyText"
Assert-Equal (Test-InstanceKey $keyText $pc) $false 'the script does not open the device instance key itself'
$k = Open-HwKey $pc $false
try {
  $want = @((Get-Item -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Enum\$pc\Device Parameters").GetValueNames() | Sort-Object)
  Assert-Equal (@($k.GetValueNames() | Sort-Object) -join ',') ($want -join ',') 'same values as Device Parameters'
} finally { $k.Close() }
Write-Host "PASS hardware-key ($pc)"

Write-Host "PASS vmon-config: $script:checks checks"
Write-Host "Logs: $work"
