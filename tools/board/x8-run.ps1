# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param(
    [Parameter(Mandatory)][string]$Name,
    [string]$ProbeArgs = '-t 60000',
    [switch]$Sw,
    [string]$Probe = 'C:\rock5t\tmp\x8\d3d11probe.exe',
    [int]$HardTimeoutSec = 120,
    [int]$SettleSec = 14,
    [string[]]$SetEnv = @()
)
$ErrorActionPreference = 'Continue'
# 段内页错误与超时恢复的行数按 kernel-faults.ps1 的 Get-KernelEventKind 计（与 capture-check.ps1 等板上脚本共用）：
# 板上放在本脚本所在目录的 lib\ 下（C:\rock5t\tmp\x8\lib\），仓库里在 tools\lib\。找不到时在运行程序之前停下。
$kernelFaultsLib = @((Join-Path $PSScriptRoot 'lib\kernel-faults.ps1'), (Join-Path $PSScriptRoot '..\lib\kernel-faults.ps1'))
$kernelFaultsFound = @($kernelFaultsLib | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf })
if (-not $kernelFaultsFound.Count) {
    throw ("kernel-faults.ps1 not found, tried: {0} (copy tools\lib\kernel-faults.ps1 to lib\ next to this script)" -f
        ($kernelFaultsLib -join ', '))
}
. $kernelFaultsFound[0]
$dir = 'C:\rock5t\tmp\x8\out'
New-Item -ItemType Directory -Force $dir | Out-Null
$log = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
function Get-Lines {
    $fs = [System.IO.File]::Open($log, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
    $sr = New-Object System.IO.StreamReader($fs)
    $t = $sr.ReadToEnd(); $sr.Close()
    , ($t -split "`r?`n" | Where-Object { $_ -ne '' })
}
$before = Get-Lines
$from = $before.Count
$t0 = Get-Date
if ($Sw) { $env:RK_D3D10_SW = '1' } else { Remove-Item Env:RK_D3D10_SW -ErrorAction SilentlyContinue }
foreach ($kv in $SetEnv) { $k, $v = $kv -split '=', 2; [Environment]::SetEnvironmentVariable($k, $v, 'Process'); "env $k=[$v]" }
"=== $Name : d3d11probe $ProbeArgs  RK_D3D10_SW=[$env:RK_D3D10_SW]"
"start $(Get-Date -Format HH:mm:ss.fff) kmd_line $from"
$out = "$dir\$Name-stdout.txt"; $err = "$dir\$Name-stderr.txt"
$sw2 = [Diagnostics.Stopwatch]::StartNew()
$p = Start-Process -FilePath $Probe -ArgumentList $ProbeArgs -NoNewWindow -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
if (-not $p.WaitForExit($HardTimeoutSec * 1000)) { "HARD TIMEOUT ${HardTimeoutSec}s -> kill"; $p.Kill(); $p.WaitForExit() }
$sw2.Stop()
"exit $($p.ExitCode) after $([int]$sw2.Elapsed.TotalMilliseconds) ms"
Get-Content $out | ForEach-Object { '  out: ' + $_ }
Get-Content $err | Select-Object -First 60 | ForEach-Object { '  err: ' + $_ }
$umd = @(Get-ChildItem 'C:\rock5t\tmp\d3d10umd-*.log' -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $t0.AddSeconds(-1) } | Sort-Object LastWriteTime)
"umd logs since start: $($umd.Count)"
foreach ($f in $umd) {
    $c = @(Get-Content $f.FullName)
    Copy-Item $f.FullName "$dir\$Name-$($f.Name)" -Force
    "  -- $($f.Name) lines=$($c.Count)"
    $c | Select-String -Pattern 'ACCEPT|REJECT|CreateDevice|DestroyDevice|panfrost|failed|FAIL|screen|Present|X3 RESULT' | Select-Object -First 30 | ForEach-Object { '    umd: ' + $_.Line.Substring(0, [Math]::Min(220, $_.Line.Length)) }
}
Start-Sleep -Seconds $SettleSec
$after = Get-Lines
$seg = if ($after.Count -gt $from) { $after[$from..($after.Count - 1)] } else { @() }
$seg | Set-Content "$dir\$Name-kmd.txt" -Encoding utf8
"kmd segment $($seg.Count) lines -> $dir\$Name-kmd.txt"
"  E lines   " + @($seg | Where-Object { $_ -match '\] E ' }).Count
"  W lines   " + @($seg | Where-Object { $_ -match '\] W ' }).Count
$segKinds = @($seg | ForEach-Object { Get-KernelEventKind $_ })
"  fault     " + @($segKinds | Where-Object { $_ -eq 'fault' }).Count
"  tdr/reset " + @($segKinds | Where-Object { $_ -eq 'tdr' }).Count
$seg | Where-Object { $_ -match '\] [EW] ' } | Select-Object -First 12 | ForEach-Object { '  kmd: ' + $_.Substring(0, [Math]::Min(220, $_.Length)) }
$sc = @($seg | Where-Object { $_ -match 'sched counts' })
if ($sc.Count) { '  first: ' + $sc[0].Substring(0, [Math]::Min(200, $sc[0].Length)); '  last:  ' + $sc[-1].Substring(0, [Math]::Min(200, $sc[-1].Length)) }
$d = Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0' -ErrorAction SilentlyContinue
if ($d) { "device {0} class={1} status={2} problem={3}" -f $d.InstanceId, $d.Class, $d.Status, $d.Problem }
