# host-stub.ps1：host-run 与 host-agent 的 L2 单测桩程序（仅操作调用方指定的临时目录文件，不改系统设置）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [ValidateSet('echo', 'agent', 'stop', 'crash', 'hang', 'fail')]
  [string]$Mode = 'echo',
  [string]$Token = '',
  [string]$Evidence = '',
  [string]$StateFile = '',
  [string]$ChildPidFile = '',
  [int]$HoldSec = 30,
  [int]$CrashAfterMs = 200,
  [string]$Tag = '',
  [switch]$IgnoreStop
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

switch -CaseSensitive ($Mode) {
  'echo' {
    [Console]::WriteLine("HOST-STUB mode=echo token=$Token evidence=$Evidence tag=$Tag")
    if ($StateFile) {
      New-Item -ItemType Directory -Force (Split-Path -Path $StateFile -Parent) | Out-Null
      [IO.File]::WriteAllText($StateFile, "echo token=$Token`n")
    }
    [Console]::WriteLine('RESULT pass=1 fail=0 skip=0 exit=0')
    exit 0
  }
  'fail' {
    [Console]::WriteLine("ERR host-stub case=fail obj=stub field=check want=ok got=bad ctx=`"token=$Token`"")
    [Console]::WriteLine('RESULT pass=0 fail=1 skip=0 exit=1')
    exit 1
  }
  'hang' {
    [Console]::WriteLine("HOST-STUB mode=hang pid=$PID token=$Token")
    [Console]::Out.Flush()
    Start-Sleep -Seconds ([Math]::Max(5, $HoldSec))
    exit 0
  }
  'agent' {
    # 模拟后台代理改写临时设置并派生一个睡眠子进程，用于验证 stop 与 finally 路径既恢复设置又杀净整棵进程树。
    if ($StateFile) {
      New-Item -ItemType Directory -Force (Split-Path -Path $StateFile -Parent) | Out-Null
      [IO.File]::WriteAllText($StateFile, "modified token=$Token pid=$PID`n")
    }
    $child = $null
    if ($ChildPidFile) {
      New-Item -ItemType Directory -Force (Split-Path -Path $ChildPidFile -Parent) | Out-Null
      $psi = [Diagnostics.ProcessStartInfo]::new('ping.exe')
      $psi.ArgumentList.Add('-n')
      $psi.ArgumentList.Add("$([Math]::Max(15, $HoldSec + 15))")
      $psi.ArgumentList.Add('127.0.0.1')
      $psi.UseShellExecute = $false
      $psi.CreateNoWindow = $true
      $psi.RedirectStandardOutput = $true
      $psi.RedirectStandardError = $true
      $child = [Diagnostics.Process]::Start($psi)
      [IO.File]::WriteAllText($ChildPidFile, "$($child.Id)")
    }
    [Console]::WriteLine("AGENT-READY pid=$PID token=$Token child=$(if ($null -ne $child) { $child.Id } else { 0 })")
    [Console]::Out.Flush()
    $stopMarker = if ($StateFile) { "$StateFile.stop" } else { '' }
    $deadline = [DateTime]::UtcNow.AddSeconds([Math]::Max(1, $HoldSec))
    while ([DateTime]::UtcNow -lt $deadline) {
      if (-not $IgnoreStop -and $stopMarker -and (Test-Path -LiteralPath $stopMarker -PathType Leaf)) {
        [Console]::WriteLine("AGENT-BYE pid=$PID token=$Token reason=stop-marker")
        [Console]::Out.Flush()
        if ($null -ne $child -and -not $child.HasExited) { try { $child.Kill($true) } catch { } }
        exit 0
      }
      Start-Sleep -Milliseconds 30
    }
    [Console]::WriteLine("AGENT-DONE pid=$PID token=$Token")
    [Console]::Out.Flush()
    if ($null -ne $child -and -not $child.HasExited) { try { $child.Kill($true) } catch { } }
    exit 0
  }
  'crash' {
    if ($StateFile) {
      New-Item -ItemType Directory -Force (Split-Path -Path $StateFile -Parent) | Out-Null
      [IO.File]::WriteAllText($StateFile, "modified-before-crash token=$Token pid=$PID`n")
    }
    [Console]::WriteLine("AGENT-READY pid=$PID token=$Token")
    [Console]::Out.Flush()
    Start-Sleep -Milliseconds ([Math]::Max(50, $CrashAfterMs))
    [Console]::WriteLine("ERR host-stub case=agent obj=process field=state want=alive got=crashed rc=13 ctx=`"token=$Token`"")
    [Console]::Out.Flush()
    exit 13
  }
  'stop' {
    if ($StateFile) {
      New-Item -ItemType Directory -Force (Split-Path -Path $StateFile -Parent) | Out-Null
      [IO.File]::WriteAllText("$StateFile.stop", "stop token=$Token`n")
      [IO.File]::WriteAllText($StateFile, "restored token=$Token`n")
    }
    [Console]::WriteLine("AGENT-RESTORE ok=yes token=$Token state=$StateFile")
    [Console]::Out.Flush()
    exit 0
  }
}
