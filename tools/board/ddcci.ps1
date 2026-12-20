# ddcci.ps1：对每台显示器只读查询一次 DDC/CI 能力串与 VCP 0x10（亮度），不设任何 VCP。
#   经 dxva2 的显示器配置接口：GetNumberOfPhysicalMonitorsFromHMONITOR、GetPhysicalMonitorsFromHMONITOR、
#   GetCapabilitiesStringLength、CapabilitiesRequestAndCapabilitiesReply、GetVCPFeatureAndVCPFeatureReply、
#   DestroyPhysicalMonitors；HMONITOR 由 user32 的 EnumDisplayMonitors 取得。只读：不调 SetVCPFeature、
#   不改显示模式、不写注册表、不建窗口，没有可见画面。
#   每台显示器一行英文：显示器名、能力串长度与前 60 个字符（读失败时写 Win32 错误码）、VCP 0x10 的当前值与
#   最大值（读失败时写 Win32 错误码）；末行 RESULT。能力串以 "(" 开头表示该显示器支持 DDC/CI。
#   会话 1：GetPhysicalMonitorsFromHMONITOR 只对调用进程所在会话的显示器有效。ssh 落在会话 0，那里列不出
#   桌面上的显示器，所以进程在会话 0 且是开发板时，按 display-mode.ps1 的做法建一次性交互计划任务
#   （principal = 控制台用户、LogonType Interactive、不存密码），把本脚本以 -Session1 再跑一次，输出写文件后
#   原样打印，退出码经 DDCCI_EXIT_<n> 行带回。电脑上没有 rk3588gpu 服务，直接读本机。
#   用法（板上，管理员 pwsh 7；经 ssh 也能运行）：
#     pwsh -NoProfile -File C:\rock5t\tmp\ddcci.ps1
#     pwsh -NoProfile -File C:\rock5t\tmp\ddcci.ps1 -h
#   退出码：0 = 每台的两次查询都读到；1 = EnumDisplayMonitors 失败；2 = 这个会话里没有显示器（或会话 1 不可用）；
#     3 = 有显示器的能力串或 VCP 0x10 读失败（错误码写在那一行）；4 = 用法错误。
#   只支持 pwsh 7：Windows PowerShell 5.1 按 ANSI 代码页读无 BOM 的 UTF-8，中文注释会吃掉换行。
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-SCRPT
[CmdletBinding(PositionalBinding = $false)]
param(
  [Alias('h')][switch]$Help,
  [switch]$Session1,
  [int]$WaitSec = 30
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$BoardKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu'
$TempDir = 'C:\rock5t\tmp'

# 走宿主输出、不进管道：本脚本的函数要返回退出码，日志行混进返回值会把判断搞乱（照 display-mode.ps1）。
function Say([string]$s = '') { Write-Host $s }

if ($Help) {
  Say 'ddcci.ps1: read the DDC/CI capabilities string and VCP 0x10 of every display once (read-only)'
  Say ''
  Say '  For each physical monitor of every HMONITOR this session owns, the script calls the dxva2 monitor'
  Say '  configuration interface once:'
  Say '    GetNumberOfPhysicalMonitorsFromHMONITOR / GetPhysicalMonitorsFromHMONITOR'
  Say '    GetCapabilitiesStringLength / CapabilitiesRequestAndCapabilitiesReply'
  Say '    GetVCPFeatureAndVCPFeatureReply (VCP 0x10, brightness)'
  Say '    DestroyPhysicalMonitors'
  Say ''
  Say '  It never calls SetVCPFeature, never changes a display mode, never writes the registry, opens no'
  Say '  window and draws nothing. One English line per monitor: the monitor name, the capabilities string'
  Say '  length and its first 60 characters (or the Win32 error code), and the VCP 0x10 current and maximum'
  Say '  value (or the Win32 error code). The last line is RESULT. A capabilities string that starts with'
  Say '  "(" means the monitor supports DDC/CI.'
  Say ''
  Say '  Session 1: when this shell is in session 0 on the board, the script registers a one-shot interactive'
  Say '  scheduled task as the console user and runs itself with -Session1, then prints that output and'
  Say '  returns its exit code (same as display-mode.ps1). On a computer it reads the local session directly.'
  Say ''
  Say '  usage: pwsh -NoProfile -File ddcci.ps1 [-h] [-WaitSec N]'
  Say '  exit codes: 0 every monitor read ok; 1 EnumDisplayMonitors failed; 2 no monitor in this session'
  Say '              (or session 1 is unavailable); 3 a capabilities or VCP read failed; 4 usage error'
  exit 0
}

# ---- dxva2 / user32 -------------------------------------------------------------------------------------------------
if (-not ('RkDdcciNative' -as [type])) {
  Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

public static class RkDdcciNative
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct PHYSICAL_MONITOR
    {
        public IntPtr hPhysicalMonitor;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string szPhysicalMonitorDescription;
    }

    public delegate bool MonitorEnumProc(IntPtr hMonitor, IntPtr hdcMonitor, IntPtr lprcMonitor, IntPtr dwData);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool EnumDisplayMonitors(IntPtr hdc, IntPtr lprcClip, MonitorEnumProc lpfnEnum, IntPtr dwData);

    [DllImport("dxva2.dll", SetLastError = true)]
    public static extern bool GetNumberOfPhysicalMonitorsFromHMONITOR(IntPtr hMonitor, out uint pdwNumberOfPhysicalMonitors);

    [DllImport("dxva2.dll", SetLastError = true)]
    public static extern bool GetPhysicalMonitorsFromHMONITOR(IntPtr hMonitor, uint dwPhysicalMonitorArraySize,
        [Out] PHYSICAL_MONITOR[] pPhysicalMonitorArray);

    [DllImport("dxva2.dll", SetLastError = true)]
    public static extern bool DestroyPhysicalMonitors(uint dwPhysicalMonitorArraySize,
        [In] PHYSICAL_MONITOR[] pPhysicalMonitorArray);

    [DllImport("dxva2.dll", SetLastError = true)]
    public static extern bool GetCapabilitiesStringLength(IntPtr hMonitor, out uint pdwCapabilitiesStringLengthInCharacters);

    [DllImport("dxva2.dll", SetLastError = true)]
    public static extern bool CapabilitiesRequestAndCapabilitiesReply(IntPtr hMonitor,
        [Out] byte[] pszASCIICapabilitiesString, uint dwCapabilitiesStringLengthInCharacters);

    [DllImport("dxva2.dll", SetLastError = true)]
    public static extern bool GetVCPFeatureAndVCPFeatureReply(IntPtr hMonitor, byte bVCPCode, out uint pvct,
        out uint pdwCurrentValue, out uint pdwMaximumValue);

    public static IntPtr[] GetMonitors()
    {
        List<IntPtr> list = new List<IntPtr>();
        MonitorEnumProc proc = delegate (IntPtr hMonitor, IntPtr hdcMonitor, IntPtr lprcMonitor, IntPtr dwData)
        {
            list.Add(hMonitor);
            return true;
        };
        if (!EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, proc, IntPtr.Zero))
        {
            return null;
        }
        return list.ToArray();
    }
}
'@
}

# 一行里的字符串：换行、制表等控制字符换成空格，双引号换成单引号，保证一台显示器只占一行。
function Format-Text([string]$s) {
  if ($null -eq $s) { return '' }
  $t = $s -replace '[\x00-\x1F\x7F]', ' '
  return $t.Replace('"', "'")
}

# 能力串：只取前 60 个字符；caps_len 用 GetCapabilitiesStringLength 的返回值（含结尾 NUL）。
function Format-Caps([byte[]]$Buf, [uint32]$Len) {
  if ($null -eq $Buf -or $Len -eq 0) { return '' }
  $n = [int]$Len
  if ($n -gt $Buf.Length) { $n = $Buf.Length }
  $text = [Text.Encoding]::ASCII.GetString($Buf, 0, $n)
  $z = $text.IndexOf([char]0)
  if ($z -ge 0) { $text = $text.Substring(0, $z) }
  if ($text.Length -gt 60) { $text = $text.Substring(0, 60) }
  return (Format-Text $text)
}

# 对一台物理显示器只读查询一次：能力串与 VCP 0x10。不设任何 VCP。
function Invoke-MonitorQuery([IntPtr]$Handle, [string]$Name) {
  $capsLen = [uint32]0
  $capsOk = [RkDdcciNative]::GetCapabilitiesStringLength($Handle, [ref]$capsLen)
  $capsRc = if ($capsOk) { 0 } else { [Runtime.InteropServices.Marshal]::GetLastWin32Error() }
  $capsText = ''
  $capsChars = 0
  if ($capsOk -and $capsLen -gt 0) {
    $buf = New-Object byte[] ([int]$capsLen)
    $replyOk = [RkDdcciNative]::CapabilitiesRequestAndCapabilitiesReply($Handle, $buf, $capsLen)
    if ($replyOk) {
      $capsText = Format-Caps $buf $capsLen
      $capsChars = [int]$capsLen
    } else {
      $capsRc = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
      $capsOk = $false
    }
  }
  $vcpType = [uint32]0
  $vcpCur = [uint32]0
  $vcpMax = [uint32]0
  $vcpOk = [RkDdcciNative]::GetVCPFeatureAndVCPFeatureReply($Handle, [byte]0x10, [ref]$vcpType, [ref]$vcpCur, [ref]$vcpMax)
  $vcpRc = if ($vcpOk) { 0 } else { [Runtime.InteropServices.Marshal]::GetLastWin32Error() }

  $capsField = if ($capsOk) { ('caps_len={0} caps="{1}"' -f $capsChars, $capsText) } else { ('caps_error={0}' -f $capsRc) }
  $vcpField = if ($vcpOk) { ('vcp10_current={0} vcp10_max={1}' -f $vcpCur, $vcpMax) } else { ('vcp10_error={0}' -f $vcpRc) }
  Say ('monitor "{0}": {1} {2}' -f (Format-Text $Name), $capsField, $vcpField)
  return [pscustomobject]@{ CapsOk = [bool]$capsOk; VcpOk = [bool]$vcpOk }
}

# ---- 一次实际查询（会话 1 里那次也走这里） --------------------------------------------------------------------------
function Invoke-Work {
  $monitors = [RkDdcciNative]::GetMonitors()
  if ($null -eq $monitors) {
    $rc = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
    Say ('ERROR: EnumDisplayMonitors rc={0}' -f $rc)
    Say ('RESULT monitors=0 caps_ok=0 vcp_ok=0 failed=0 rc={0}' -f $rc)
    return 1
  }
  $session = [Diagnostics.Process]::GetCurrentProcess().SessionId
  Say ('session {0} hmonitors={1}' -f $session, $monitors.Count)
  if ($monitors.Count -eq 0) {
    Say 'ERROR: no monitor is listed in this session (run it in the console session)'
    Say 'RESULT monitors=0 caps_ok=0 vcp_ok=0 failed=0'
    return 2
  }

  $total = 0
  $capsOk = 0
  $vcpOk = 0
  $failed = 0
  foreach ($h in $monitors) {
    $count = [uint32]0
    if (-not [RkDdcciNative]::GetNumberOfPhysicalMonitorsFromHMONITOR($h, [ref]$count)) {
      $rc = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
      Say ('monitor "(hmonitor)": physical_monitors_error={0}' -f $rc)
      $failed++
      continue
    }
    if ($count -eq 0) {
      Say 'monitor "(hmonitor)": physical_monitors=0'
      $failed++
      continue
    }
    $arr = New-Object 'RkDdcciNative+PHYSICAL_MONITOR[]' ([int]$count)
    if (-not [RkDdcciNative]::GetPhysicalMonitorsFromHMONITOR($h, $count, $arr)) {
      $rc = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
      Say ('monitor "(hmonitor)": physical_monitors_error={0}' -f $rc)
      $failed++
      continue
    }
    try {
      foreach ($pm in $arr) {
        $total++
        $r = Invoke-MonitorQuery $pm.hPhysicalMonitor $pm.szPhysicalMonitorDescription
        if ($r.CapsOk) { $capsOk++ } else { $failed++ }
        if ($r.VcpOk) { $vcpOk++ } else { $failed++ }
      }
    } finally {
      # 任何返回路径都销毁句柄；销毁失败只写一行，不改查询结果。
      if (-not [RkDdcciNative]::DestroyPhysicalMonitors($count, $arr)) {
        Say ('WARNING: DestroyPhysicalMonitors rc={0}' -f [Runtime.InteropServices.Marshal]::GetLastWin32Error())
      }
    }
  }
  Say ('RESULT monitors={0} caps_ok={1} vcp_ok={2} failed={3}' -f $total, $capsOk, $vcpOk, $failed)
  if ($failed -ne 0) { return 3 }
  return 0
}

# ---- 会话 1（计划任务） ----------------------------------------------------------------------------------------------
function Get-ConsoleUser {
  try { return (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { return '' }
}
function Test-Admin {
  $id = [Security.Principal.WindowsIdentity]::GetCurrent()
  return ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}
# 计划任务的动作是 cmd.exe：/v:on + !ERRORLEVEL! 延迟展开，不然退出码恒记 0（照 display-mode.ps1）。
function Get-TaskCmdArgs([string]$Exe, [string]$ExeArgs, [string]$OutFile) {
  return "/d /v:on /c `"`"$Exe`" $ExeArgs > `"$OutFile`" 2>&1 & echo DDCCI_EXIT_!ERRORLEVEL! >> `"$OutFile`"`""
}
function Get-PwshExe {
  try { $p = [Environment]::ProcessPath; if ($p -and (Test-Path -LiteralPath $p)) { return $p } } catch { }
  foreach ($n in @('pwsh.exe', 'powershell.exe')) { $c = Join-Path $PSHOME $n; if (Test-Path -LiteralPath $c) { return $c } }
  return 'pwsh.exe'
}
# >>> session1-principal
# 会话 1 一次性计划任务的 principal：交互登录的控制台用户，缺省以最高权限运行（RunLevel Highest）。
# 不写 RunLevel 时任务以最低权限的用户账户（LUA）运行 [网页: https://learn.microsoft.com/powershell/module/scheduledtasks/new-scheduledtaskprincipal?view=windowsserver2025-ps]：
# 子进程不带 Administrators 组，读写不了只许 SYSTEM 与 Administrators 访问的位置，例如内核日志目录 C:\rock5t\gpu\logs
# （开发板实测：capture-check.ps1 的子进程读日志时 Access ... is denied）与 gpudiag 的管理员级 Escape（返回 0xC0000022）。
# 缺省与会话 1 常驻代理（tools\board\lc\lc-agent-run.ps1 的 ensure）同为 Highest：同一份脚本经代理或经计划任务进会话 1，
# 权限相同。给 -Limited 时必须给 -Reason，写明为何要受限令牌，例如第三方应用要按控制台用户平常的样子不提升运行。
function New-Session1Principal {
    param([Parameter(Mandatory)][string]$UserId, [switch]$Limited, [string]$Reason = '')
    if ($Limited -and -not $Reason.Trim()) {
        throw 'New-Session1Principal -Limited needs -Reason: say why the session 1 child must not get the admin token'
    }
    $level = if ($Limited) { 'Limited' } else { 'Highest' }
    return New-ScheduledTaskPrincipal -UserId $UserId -LogonType Interactive -RunLevel $level
}
# <<< session1-principal
function Invoke-InSession1 {
  $user = Get-ConsoleUser
  if (-not $user) {
    Say 'ERROR: no console user: session 1 needs a user logged on at the board console (Linkr/RDP counts only as a console session)'
    Say '       log in at the board console, then re-run'
    Say 'RESULT: FAILED (no console user: log in at the board console, then re-run)'
    return 2
  }
  $script = $PSCommandPath
  if (-not $script) { $script = $MyInvocation.MyCommand.Path }
  $exe = Get-PwshExe
  $inner = @('-NoProfile', '-File', "`"$script`"", '-Session1')
  $innerText = ($inner -join ' ')

  if (-not (Test-Path -LiteralPath $TempDir)) { New-Item -ItemType Directory -Force $TempDir | Out-Null }
  $stamp = Get-Date -Format 'HHmmss'
  $out = Join-Path $TempDir "ddcci-$stamp.txt"
  $taskName = "rock5t-ddcci-$stamp"
  Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
  Say ("  console user {0}: task {1} runs the script once in session 1" -f $user, $taskName)
  Say ("  command: {0} {1}" -f $exe, $innerText)

  $code = '?'
  $err = ''
  $registered = $false
  try {
    $action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument (Get-TaskCmdArgs $exe $innerText $out)
    $principal = New-Session1Principal -UserId $user
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($WaitSec + 30))
    Register-ScheduledTask -TaskName $taskName -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
    $registered = $true
    Start-ScheduledTask -TaskName $taskName
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
    while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) {
      Start-Sleep -Milliseconds 200
      $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
    }
    while ($st -eq 'Running' -and $sw.Elapsed.TotalSeconds -lt $WaitSec) {
      Start-Sleep -Milliseconds 300
      $st = (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue).State
    }
    if ($st -eq 'Running') {
      Say ("ERROR: the session 1 task is still running after {0} s: stopped it, no result" -f $WaitSec)
      try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
      $err = 'still running'
    }
    $waitFile = [Diagnostics.Stopwatch]::StartNew()
    while ($waitFile.Elapsed.TotalSeconds -lt 10) {
      if (Test-Path -LiteralPath $out) {
        if ((Get-Content -LiteralPath $out -Raw -ErrorAction SilentlyContinue) -match 'DDCCI_EXIT_') { break }
      }
      Start-Sleep -Milliseconds 250
    }
  } catch {
    $err = $_.Exception.Message
    Say ("ERROR: the session 1 task could not run: {0}" -f $err)
    Say '       run this from an elevated pwsh 7 as the board console user'
  } finally {
    if ($registered) {
      try { Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue } catch { }
      try { Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction Stop } catch { Say "WARNING: could not delete the task $taskName" }
    }
  }

  $lines = @()
  if (Test-Path -LiteralPath $out) { $lines = @(Get-Content -LiteralPath $out) }
  Say '-- session 1 output --'
  foreach ($l in $lines) { if ("$l".Trim()) { Say "  $(("$l").TrimEnd())" } }
  foreach ($l in $lines) { if ($l -match '^DDCCI_EXIT_') { $code = ($l -replace '^DDCCI_EXIT_', '').Trim() } }
  Say ("  session 1 exit {0}" -f $code)
  if ($code -eq '?') {
    Say 'RESULT: FAILED (the session 1 task wrote no exit code; see the ERROR line above)'
    return 2
  }
  Say ("  output kept: {0}" -f $out)
  return [int]$code
}

# ---- 主流程 ----------------------------------------------------------------------------------------------------------
if ($WaitSec -lt 1) {
  Say 'ERROR: WaitSec must be at least 1'
  Say 'RESULT: FAILED (usage error)'
  exit 4
}
if ($Session1) { exit (Invoke-Work) }

$psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
$board = Test-Path -LiteralPath $BoardKey
if (-not $board) {
  Say ("NOTE: {0} is not the board (no rk3588gpu service): reading this session's monitors" -f $env:COMPUTERNAME)
  exit (Invoke-Work)
}
if ($psid -ne 0) {
  Say ("NOTE: already in session {0}: no scheduled task needed" -f $psid)
  exit (Invoke-Work)
}
if (-not (Test-Admin)) {
  Say 'ERROR: run ddcci.ps1 from an elevated pwsh 7 on the board (the session 1 task needs it)'
  Say 'RESULT: FAILED (not elevated)'
  exit 2
}
Say 'ddcci: mapping the call into session 1 (this shell is in session 0)'
exit (Invoke-InSession1)
