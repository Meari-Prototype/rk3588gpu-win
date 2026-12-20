# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-SCRPT

<#
.SYNOPSIS
  会话 1 运行脚本：观测窗口程序在本项目适配器上调用的 DDI。
  板上一份，从 ssh（会话 0, WinRM/ssh 服务）运行；probe 本体跑在控制台用户的会话 1
  里（一次性交互计划任务，principal = 控制台用户、LogonType Interactive、不存密码），
  这样窗口能真的出现、Linkr 才拍得到。

.DESCRIPTION
  参数口径与板上的 x8-run.ps1 一致：
    -Name        任务名（输出文件前缀），必填。
    -ProbeArgs   d3d11probe 的参数（缺省 '-window'）。
    -Probe       probe exe 路径（缺省 C:\rock5t\tmp\x8\d3d11probe.exe）。
    -Sw          加 RK_D3D10_SW=1（走软件档对照）。
    -SetEnv      额外环境变量 K=V，可多个（经 cmd /c set K=V && ... 带进计划任务）。
    -HardTimeoutSec  硬超时（缺省 120 s）：到点杀进程并照样收日志。
    -SettleSec   跑完后等 KMD 落盘的秒数（缺省 14，x8-run 同款）。
    -NoKmd       跳过 KMD 段（只想跑 probe 时）。
  做法（与 tools/run-stage2-t4b.ps1 的 -Session1 同法）：
    1. 计划任务动作 = cmd.exe /d /v:on /c "<env>"<probe>" <args> > "<out>" 2>&1 & echo X8RUN1_EXIT_!ERRORLEVEL! >> "<out>""
       （/v:on + !ERRORLEVEL! 延迟展开，不然退出码恒记 0）。
    2. 环境变量经 cmd 的 set "K=V"&& ... 前缀带进去（前缀在 probe 路径之前；值加引号，免得 && 前的空格进值）。
    3. 注册（一次性、不存密码）→ Start → 轮询到 Running → 等到不再 Running 或硬超时 →
       硬超时先 Stop-ScheduledTask 再按 pid 杀 probe 进程。
    4. 收 C:\rock5t\tmp\d3d10umd-*.log 里本次新增的（LastWriteTime ≥ 开始时间 - 1 s），
       拷到 out\<Name>-d3d10umd-<pid>.log。
    5. 删计划任务（finally 里兜底）。
    6. KMD 日志段：C:\rock5t\gpu\logs\rk3588gpu-kernel.log 从开始时的行数截到跑完 + SettleSec，
       存 out\<Name>-kmd.txt，并统计 E / W / fault / tdr 行数（x8-run 同款口径）。
  用法（板上）：
    pwsh -NoProfile -File C:\rock5t\tmp\x8\x8-run1.ps1 -Name s822-win -ProbeArgs '-window 120 5'
    pwsh -NoProfile -File C:\rock5t\tmp\x8\x8-run1.ps1 -Name s822-win-sw -Sw -ProbeArgs '-window 120 5'
    （-share / -share-loops 不需要会话 1，用会话 0 的 x8-run.ps1 跑；真要在这里跑，-HardTimeoutSec 要大于 probe
     自己抬过的看门狗：-share-loops 1000 时 probe 抬到 245 s，配 -HardTimeoutSec 300）
  验收补：-Sw / -SetEnv 原先拼在 probe 参数后面、完全不生效（见 Get-X8Run1CmdArgs 注释），已改；硬超时按 -Probe 的
  进程名杀；同名旧 out 文件开跑前删掉。
  跑完看：out\<Name>.txt（probe 原文 + X8RUN1_EXIT_N）、out\<Name>-d3d10umd-*.log（UMD
  Present/Blt/观测日志）、out\<Name>-kmd.txt（KMD 段）。Linkr 截图在窗口保持的 holdsec 秒里拍。
#>
param(
    [Parameter(Mandatory)][string]$Name,
    [string]$ProbeArgs = '-window',
    [string]$Probe = 'C:\rock5t\tmp\x8\d3d11probe.exe',
    [switch]$Sw,
    [string[]]$SetEnv = @(),
    [int]$HardTimeoutSec = 120,
    [int]$SettleSec = 14,
    [switch]$NoKmd
)
$ErrorActionPreference = 'Continue'
Set-StrictMode -Version 3.0
$dir = 'C:\rock5t\tmp\x8\out'
New-Item -ItemType Directory -Force $dir | Out-Null
$out = "$dir\$Name.txt"
$kmdLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'

function Get-KmdLines {
    if (-not (Test-Path $kmdLog)) { return @() }
    $fs = [System.IO.File]::Open($kmdLog, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
    $sr = New-Object System.IO.StreamReader($fs)
    $t = $sr.ReadToEnd(); $sr.Close()
    , ($t -split "`r?`n" | Where-Object { $_ -ne '' })
}

# 退出码一并进文件：cmd /d /v:on /c "<env>"exe" args > "out" 2>&1 & echo X8RUN1_EXIT_!ERRORLEVEL! >> "out""
# （照 tools/run-stage2-t4b.ps1 的 Get-Session1CmdArgs；/d 不跑用户 AutoRun，/v:on 延迟展开）
# 验收修：环境变量前缀 <env> = set "K=V"&& …要放在 exe 前面（原写法拼在 ProbeArgs 里、落到 exe 之后，成了 probe 的
# 参数，-Sw / -SetEnv 全失效，连 stdout 重定向都挂到了下一条命令上）；值用 set "K=V" 加引号——不加引号时
# set K=V && 会把 && 前的空格算进值里（"1 "），UMD 的 RK_D3D10_SW 判的是长度恰为 1（targets/d3d10umd/d3d10_gdi.c）。
# cmd 对 /c 后的串：首字符是引号且整串引号多于两个时只去掉首尾各一个，内层的 "K=V" / "exe" / "out" 原样保留。
function Get-X8Run1CmdArgs([string]$EnvPrefix, [string]$Exe, [string]$ExeArgs, [string]$OutFile) {
    return "/d /v:on /c `"$EnvPrefix`"$Exe`" $ExeArgs > `"$OutFile`" 2>&1 & echo X8RUN1_EXIT_!ERRORLEVEL! >> `"$OutFile`"`""
}

$before = Get-KmdLines
$from = $before.Count
$t0 = Get-Date

# 环境变量：Sw 与 -SetEnv 都经 cmd 的 set 前缀带进计划任务（计划任务的动作是 cmd.exe）
$envPairs = @()
if ($Sw) { $envPairs += 'RK_D3D10_SW=1' }
foreach ($kv in $SetEnv) { $envPairs += $kv }
$envPrefix = ''
foreach ($kv in $envPairs) { $envPrefix += "set `"$kv`"&& " }

$stamp = Get-Date -Format 'HHmmss'
$taskName = "rock5t-x8run1-$Name-$stamp"
$consoleUser = ''
try { $consoleUser = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { }

"=== $Name : d3d11probe $ProbeArgs  RK_D3D10_SW=$($Sw.IsPresent)  setenv=[$($envPairs -join ', ')]"
"start $(Get-Date -Format HH:mm:ss.fff) kmd_line $from"
if (-not $consoleUser) {
    "NO CONSOLE USER (Win32_ComputerSystem.UserName empty) - session 1 needs a user logged on at the board console; not starting the task"
    "hint: log in at the board console (Linkr/RDP counts only if it is a console session), then re-run"
    exit 2
}
"console user: $consoleUser; task: $taskName"

if (-not (Test-Path $Probe)) { "ERROR: probe not found: $Probe"; exit 3 }

$registered = $false
$s1err = ''
$lastRes = $null
$lines = @()
$exitCode = '?'
# 计时器在 try 里才建：注册或启动计划任务失败时下面还要读它（StrictMode 3.0 下未赋值的变量取值即报错）
$runSw = $null
$probeProc = [IO.Path]::GetFileNameWithoutExtension($Probe)   # 硬超时按这个进程名杀（-Probe 换了名也杀得到）
# 同名旧输出先删：任务没跑起来时不能把上一次的 out 当成这一次的结果读
Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
try {
    $actArgs = @{ Execute = 'cmd.exe'; Argument = (Get-X8Run1CmdArgs $envPrefix $Probe $ProbeArgs $out) }
    $action = New-ScheduledTaskAction @actArgs
    $principal = New-ScheduledTaskPrincipal -UserId $consoleUser -LogonType Interactive
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($HardTimeoutSec + 60))
    Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
    $registered = $true
    Start-ScheduledTask -TaskName $taskName
    $runSw = [Diagnostics.Stopwatch]::StartNew()
    $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
    while ($st -ne 'Running' -and $runSw.Elapsed.TotalSeconds -lt 10) { Start-Sleep -Milliseconds 200; $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State }
    "task state after start: $st"
    while ($st -eq 'Running' -and $runSw.Elapsed.TotalSeconds -lt $HardTimeoutSec) { Start-Sleep -Milliseconds 500; $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State }
    if ($st -eq 'Running') {
        "HARD TIMEOUT ${HardTimeoutSec}s -> stop the task and kill probe processes"
        try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
        foreach ($p in @(Get-Process -Name $probeProc -ErrorAction SilentlyContinue)) {
            "  killing pid $($p.Id)"
            try { $p.Kill() } catch { }
        }
        $s1err = "still running after ${HardTimeoutSec}s (killed)"
    }
    # 等文件收尾（被杀的进程可能还差最后几行）
    $tries = 0
    while (-not (Test-Path -LiteralPath $out) -and $tries -lt 10) { Start-Sleep -Milliseconds 300; $tries++ }
    # 硬超时杀掉后给 cmd 一点时间把 echo 行写进去
    Start-Sleep -Milliseconds 500
    if (Test-Path -LiteralPath $out) { $lines = @(Get-Content -LiteralPath $out) }
    try { $lastRes = (Get-ScheduledTaskInfo -TaskName $taskName -ErrorAction Stop).LastTaskResult } catch { }
} catch {
    $s1err = $_.Exception.Message
} finally {
    if ($registered) {
        try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
        try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { "unregister failed: $($_.Exception.Message)" }
    }
}
# LastTaskResult 是 UInt32（0x800710E0 = 用户没登录 / 拒绝、0x41303 = 没跑过）：原写法 [int] 强转大于 0x7FFFFFFF 的值会抛错、
# 整行不打——恰好丢掉最需要的那个诊断
$lastResTxt = if ($null -ne $lastRes) { '0x{0:X8}' -f [uint32]$lastRes } else { 'n/a' }
$runMs = if ($null -ne $runSw) { [int]$runSw.Elapsed.TotalMilliseconds } else { 0 }
"task done after $runMs ms; LastTaskResult=$lastResTxt  err=[$s1err]"
foreach ($l in @($lines | Where-Object { $_ -match '^X8RUN1_EXIT_' })) { $exitCode = ($l -replace '^X8RUN1_EXIT_', '') }
"exit $exitCode  (probe stdout in $out)"
$lines | ForEach-Object { '  out: ' + $_ }

# UMD 日志：本次新增的 d3d10umd-<pid>.log（含子进程的），拷回 out\
$umd = @(Get-ChildItem 'C:\rock5t\tmp\d3d10umd-*.log' -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $t0.AddSeconds(-1) } | Sort-Object LastWriteTime)
"umd logs since start: $($umd.Count)"
foreach ($f in $umd) {
    $c = @(Get-Content $f.FullName)
    Copy-Item $f.FullName "$dir\$Name-$($f.Name)" -Force
    "  -- $($f.Name) lines=$($c.Count) -> $dir\$Name-$($f.Name)"
    $c | Select-String -Pattern 'Present|Blt|Rotate|CreateResource|CreateDevice|DestroyDevice|panfrost|failed|FAIL|ACCEPT|REJECT' | Select-Object -First 40 | ForEach-Object { '    umd: ' + $_.Line.Substring(0, [Math]::Min(220, $_.Line.Length)) }
}

if (-not $NoKmd) {
    Start-Sleep -Seconds $SettleSec
    $after = Get-KmdLines
    $seg = @(if ($after.Count -gt $from) { $after[$from..($after.Count - 1)] } else { @() })
    $seg | Set-Content "$dir\$Name-kmd.txt" -Encoding utf8
    "kmd segment $($seg.Count) lines -> $dir\$Name-kmd.txt"
    "  E lines   " + @($seg | Where-Object { $_ -match '\] E ' }).Count
    "  W lines   " + @($seg | Where-Object { $_ -match '\] W ' }).Count
    "  fault     " + @($seg | Where-Object { $_ -notmatch 'sched counts' -and $_ -match '(?i)mmu fault|page ?fault|DMA_PAGE_FAULTED' }).Count
    "  tdr/reset " + @($seg | Where-Object { $_ -notmatch 'sched counts' -and $_ -match 'ResetFromTimeout|pre-reset' }).Count
    $seg | Where-Object { $_ -match '\] [EW] ' } | Select-Object -First 12 | ForEach-Object { '  kmd: ' + $_.Substring(0, [Math]::Min(220, $_.Length)) }
}
$d = Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0' -ErrorAction SilentlyContinue
if ($d) { "device {0} class={1} status={2} problem={3}" -f $d.InstanceId, $d.Class, $d.Status, $d.Problem }
