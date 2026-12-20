# monitor-power.ps1：在开发板上让显示器关闭与唤醒，并查询各端口的电源状态。
# 三种形态互斥：-Off | -On | -Query。-Off 与 -On 的顺序是：会话 0 读一次状态（before）→ 会话 1 做动作 → 会话 0 再读一次（after）。
# 为什么关显示器用 WM_SYSCOMMAND 的 SC_MONITORPOWER 广播：
#   Windows 的"关闭显示器"就是这条系统命令（电源设置里的超时也走它）。发 WM_SYSCOMMAND(0xF170) 加参数 2（关）
#   之后，系统向驱动送关显示器的请求，驱动停掉各口的输出。请求有两个来源：缺省配置下系统经时序提交把每条路径的
#   Active 位置 0；注册表 SetTimings 写 0 时系统给每个显示目标的子设备发 SetPowerState(D3)。
#   参数 -1 是"开"，但那一条不可靠（系统只在真正开着的时候认），唤醒一律改用鼠标输入。
# 为什么唤醒用 SendInput 移动鼠标：显示器待机时系统把"收到真实输入"当作唤醒条件。SetCursorPos 改的是光标位置，
#   系统不算输入（开发板实测：SendInput 移动才让光标出来）；发一次相对移动就够了。
# 为什么动作要进会话 1：SendMessageTimeout 的广播与 SendInput 只作用于调用进程所在的会话。ssh 与 WinRM 在会话 0，
#   那里没有交互窗口站：广播发不到桌面窗口，SendInput 也被丢掉，上板判据就落空。做法照 display-mode.ps1：
#   建一次性交互计划任务（principal = 控制台用户、LogonType Interactive、不存密码），把本脚本以 -Session1 再跑一次，
#   输出重定向到临时文件，回来后原样打印；退出码经 MONITORPOWER_EXIT_<n> 行带回来。
# 为什么状态查询不进会话 1：0xE03 要管理员令牌（0x800 段 / ENGINE_CTL），计划任务以普通令牌运行，回
#   `ERROR: get_state: driver status 0xC0000022 (STATUS_ACCESS_DENIED, EACCES)`（开发板实测）。
#   ssh 进来的会话 0 拿的是管理员令牌，所以 0xE03 与驱动日志里的显示器电源请求都在会话 0 读。
#   会话 1 只做广播（SC_MONITORPOWER）与 SendInput，不跑 gpudiag、不读状态。
# 为什么 -Query 全在会话 0：查询不需要交互窗口站，也不必绕计划任务。
# 为什么 -Query 要读内核日志：0xE03 DISP_STATE 没有电源字段（driver\rk3588gpu_wddm.h 的 rkgpu_disp_state），
#   各口的关开只在驱动日志里：驱动每次请求写一行结果，开头按来源是 `disp.mode: set timings: power: target N
#   active A -> B`（时序提交的 Active 位，缺省配置）或 `disp.child: power: uid N -> D0|D3`（子设备电源请求）。
#   所以 -Query 打印 0xE03 的显示侧字段，再按日志取每个目标最后一次电源请求，并写明来源。
#   -KernelLog 可以指向取回电脑的日志文件：不在开发板上时 -Query 照样解析它（gpudiag 不在就跳过 0xE03）。
# 用法（板上，管理员 pwsh 7；经 ssh 也能跑）：
#   pwsh -NoProfile -File C:\rock5t\tmp\monitor-power.ps1 -Off
#   pwsh -NoProfile -File C:\rock5t\tmp\monitor-power.ps1 -On
#   pwsh -NoProfile -File C:\rock5t\tmp\monitor-power.ps1 -Query
#   pwsh -NoProfile -File C:\rock5t\tmp\monitor-power.ps1 -Off -DryRun
#   ssh $env:RK3588GPU_BOARD_HOST "pwsh -NoProfile -File C:\rock5t\tmp\monitor-power.ps1 -Query"
# -DryRun 只打印计划：状态查询在会话 0、动作在会话 1；不跑 gpudiag、不注册计划任务、不发消息。
# -Session1 是内部开关：它只做动作，不做状态查询；人在会话 1 的控制台窗口里也能直接跑。
# RESULT 只有一行：会话 1 那份的输出被会话 0 原样回显到 `-- session 1 output --`，所以它的动作失败行只打 ERROR:，
#   最终的 RESULT（成功与失败都算）由会话 0 那侧打一行；失败信息与退出码照旧回传。
# 管理员只在会话 0 核（入口）。板上的控制台窗口里用非提升的 pwsh 跑 -Query 时 gpudiag 仍回 0xC0000022，
#   这时 -Query 多打一行提示（0xE03 要提升的 pwsh），退出码不变。
# 退出码：0 = 成功；2 = 会话 1 不可用（控制台没人登录、计划任务建不起来、缺管理员）或这台机器不是开发板；
#   4 = 用法错误（三种形态互斥）；5 = SendMessageTimeout 或 SendInput 失败；6 = -DryRun 之外还有参数冲突。
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding()]
param(
    [switch]$Off,
    [switch]$On,
    [switch]$Query,
    [switch]$DryRun,
    [switch]$Session1,
    [int]$WaitSec = 30,
    [string]$GpuDiag = 'C:\rock5t\gpu\tools\gpudiag.ps1',
    [string]$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
)
$ErrorActionPreference = 'Stop'
$BoardKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu'
$TempDir = 'C:\rock5t\tmp'
$LogTailBytes = 2000000

# 走宿主输出，不进管道：本脚本的函数要返回退出码，日志行混进返回值会把判断搞乱（照 display-mode.ps1 的做法）。
function Say([string]$s) { Write-Host $s }
function Fail-Usage([string]$Why) {
    Say "ERROR: $Why"
    # 会话 1 那份不打 RESULT：它的输出被会话 0 原样回显，再加会话 0 自己那行，stdout 就有两行 RESULT。
    if (-not $Session1) { Say "RESULT: FAILED (usage error, nothing changed: $Why)" }
    exit 4
}

# ---- Win32 -----------------------------------------------------------------------------------------------------------
# SendInput 的 INPUT 在 64 位下是 40 字节：type 4 + 对齐 4 + 联合体里最大的 MOUSEINPUT 32。
# 传入的大小不是 40 字节时 SendInput 返回 0。
if (-not ('MonPower' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class MonPower {
    [StructLayout(LayoutKind.Sequential)] public struct MOUSEINPUT { public int dx, dy; public uint data, flags, time; public IntPtr extra; }
    [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public MOUSEINPUT mi; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam, uint flags, uint timeout,
        out IntPtr result);
    [DllImport("user32.dll")] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
'@
}

# ---- 状态（只在会话 0 或交互会话里跑，会话 1 那份不调这些） ------------------------------------------------------------
# 0xE03 DISP_STATE：显示侧字段与翻页计数。要管理员令牌，普通令牌回 0xC0000022。gpudiag 不在时跳过，不当作失败。
function Show-DispState {
    if (-not (Test-Path -LiteralPath $GpuDiag)) {
        Say "  gpudiag not found: $GpuDiag (0xE03 not read)"
        return
    }
    $o = @(& pwsh -NoProfile -File $GpuDiag disp 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
    Say '-- 0xE03 DISP_STATE --'
    foreach ($l in $o) { if ("$l".Trim()) { Say "  $($l.TrimEnd())" } }
    if ($code -ne 0) { Say "  gpudiag disp exit $code" }
    # 入口只在会话 0 核管理员。板上的控制台窗口（会话 1）里用非提升的 pwsh 跑 -Query 时 gpudiag 仍回 0xC0000022，
    # 这里补一行提示；只加提示，不动退出码（-Query 照旧回 0）。
    if (@($o) -match '0xC0000022' -and -not (Test-Admin)) {
        Say '      0xE03 needs an elevated pwsh: this shell has a normal token (STATUS_ACCESS_DENIED) - re-run from an elevated pwsh 7'
    }
}

# 驱动日志尾部：只读、共享读写打开（驱动的落盘线程还在写，独占打开会失败）。
function Read-LogTail {
    if (-not (Test-Path -LiteralPath $KernelLog)) { return '' }
    $fs = [IO.FileStream]::new($KernelLog, [IO.FileMode]::Open, [IO.FileAccess]::Read,
        ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
    try {
        $from = [Math]::Max([long]0, $fs.Length - $LogTailBytes)
        $fs.Seek($from, [IO.SeekOrigin]::Begin) | Out-Null
        $sr = [IO.StreamReader]::new($fs)
        try { return $sr.ReadToEnd() } finally { $sr.Dispose() }
    } finally { $fs.Dispose() }
}

# 从驱动日志的文本里取每个目标最后一次显示器电源请求的结果行。系统的请求有两个来源，两种行都认：
#   子设备电源请求（注册表 SetTimings 写 0 时）：`disp.child: power: uid N -> D0|D3 <结果>`；
#   时序提交的 Active 位（缺省配置）：`disp.mode: set timings: power: target N active A -> B <结果>`。
# 两种行的开头之后是同一组结果词（driver\dispout_child.c 的 RkgDispPortPowerRequest）：stopped、NOT stopped、
# woken、NOT woken、recorded, no hardware action；时序来源另有 not applied（driver\dispout_vidpn.c）。
# 开头之后紧跟冒号的是说明行，不是结果，跳过；其中 `: port 1 woken|NOT woken after port 0` 是第一个口的请求顺带
# 唤醒第二个口，记到目标 1。时序来源的 `target N update 3 active A: …` 一行没有"A -> B"，不是请求，不取。
# 纯文本处理：不读文件、不访问设备，取回电脑的日志也能用 -Query -KernelLog <文件> 核对。
# 返回哈希表：键是目标号，值有 Target、On（请求的方向）、Outcome（结果词）、Source（child / timing）、
# Request（D3 或 active 1 -> 0 这样的原文）与 Line（整行）。
function Get-PowerRequests([string]$Text) {
    $seen = @{}
    foreach ($line in ($Text -split "`r?`n")) {
        if ($line -match 'disp\.child: power: uid (\d+) -> D(\d)(.*)$') {
            $tgt = [int]$Matches[1]
            $on = ([int]$Matches[2] -eq 0)
            $request = "D$($Matches[2])"
            $rest = $Matches[3]
            $source = 'child'
        } elseif ($line -match 'disp\.mode: set timings: power: target (\d+) active (\d+) -> (\d+)(.*)$') {
            $tgt = [int]$Matches[1]
            $on = ([int]$Matches[3] -ne 0)
            $request = "active $($Matches[2]) -> $($Matches[3])"
            $rest = $Matches[4]
            $source = 'timing'
        } else {
            continue
        }
        # Active 没变而口的状态对不上时，驱动在开头之后多写一个括号说明，结果词在它后面。
        $rest = $rest -replace '^ \(active unchanged, the port state did not match\)', ''
        if ($rest -match '^: port 1 (NOT woken|woken) after port 0') {
            $tgt = 1
            $on = $true
            $outcome = $Matches[1]
        } elseif ($rest -match '^ (NOT stopped|stopped|NOT woken|woken|recorded|not applied)\b') {
            $outcome = $Matches[1]
        } else {
            continue
        }
        $seen[$tgt] = [pscustomobject]@{
            Target = $tgt; On = $on; Outcome = $outcome; Source = $source; Request = $request; Line = $line.Trim()
        }
    }
    return $seen
}

# 一条结果行换成这个口现在的状态。recorded 是门槛为 0 时只记录、口保持出图；not applied 是提交没被收下，
# 口的状态没有变，这两种都写不出"开"或"关"，原样写出结果词。
function Get-PowerStateText($Entry) {
    switch ($Entry.Outcome) {
        'stopped'     { return 'off (stopped)' }
        'NOT stopped' { return 'still on (the stop FAILED)' }
        'woken'       { return 'on (woken)' }
        'NOT woken'   { return 'wake-up FAILED' }
        'recorded'    { return ("{0} requested, recorded only (the port keeps its output)" -f $(if ($Entry.On) { 'on' } else { 'off' })) }
        default       { return ("{0} requested, not applied (the port state is unchanged)" -f $(if ($Entry.On) { 'on' } else { 'off' })) }
    }
}

# 每个目标最后一次显示器电源请求与它的来源。读不到日志时写"日志里没有"，不猜。
function Show-PowerState {
    Say '-- display power (last request per target, from the driver log) --'
    $text = ''
    try { $text = Read-LogTail } catch { Say ("  log not readable: {0} ({1})" -f $KernelLog, $_.Exception.Message); return }
    if (-not $text) { Say "  log empty or missing: $KernelLog"; return }
    $seen = Get-PowerRequests $text
    if (-not $seen.Count) {
        Say '  no display power line in the log tail: neither "disp.mode: set timings: power:" nor "disp.child: power:" (no request since the driver loaded)'
        return
    }
    foreach ($tgt in ($seen.Keys | Sort-Object)) {
        $e = $seen[$tgt]
        $name = if ($tgt -eq 0) { 'port 0 (linkr)' } else { 'port 1 (pixio)' }
        $from = if ($e.Source -eq 'timing') {
            "set timings Active ($($e.Request))"
        } else {
            "child power request ($($e.Request))"
        }
        Say ("  tgt[{0}] {1}: {2}; source: {3}" -f $e.Target, $name, (Get-PowerStateText $e), $from)
        Say ("    {0}" -f $e.Line)
    }
}
function Show-State([string]$Tag) {
    Say "-- state $Tag --"
    Show-PowerState
    Show-DispState
}

# ---- 实际动作（会话 1 里那份只做这些） ------------------------------------------------------------------------------
# SC_MONITORPOWER 是 WM_SYSCOMMAND(0x0112) 的一个 wParam(0xF170)：lParam = 2 关、1 省电、-1 开。
$WM_SYSCOMMAND = 0x0112
$SC_MONITORPOWER = 0xF170
$HWND_BROADCAST = [IntPtr]0xFFFF
$SMTO_ABORTIFHUNG = 0x2

# 发一次广播。回 $true / $false，原因由调用方拼。
function Send-MonitorPower([int]$Param) {
    $result = [IntPtr]::Zero
    $h = [MonPower]::SendMessageTimeout($HWND_BROADCAST, $WM_SYSCOMMAND, [IntPtr]$SC_MONITORPOWER, [IntPtr]$Param,
        $SMTO_ABORTIFHUNG, 5000, [ref]$result)
    if ($h -eq [IntPtr]::Zero) {
        $err = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
        Say ("ERROR: SendMessageTimeout WM_SYSCOMMAND 0x{0:x} lParam {1} failed (Win32 error {2})" -f $SC_MONITORPOWER, $Param, $err)
        return $false
    }
    return $true
}

# 相对移动一次鼠标：绝对坐标要算虚拟桌面，相对移动不用，跨会话也只是把指针挪 8 像素。
function Send-MouseWake {
    $p0 = New-Object MonPower+POINT
    [void][MonPower]::GetCursorPos([ref]$p0)
    $moves = @(8, -8)
    foreach ($d in $moves) {
        $in = New-Object MonPower+INPUT
        $in.type = 0
        $in.mi.dx = $d
        $in.mi.dy = 0
        $in.mi.flags = 0x1                       # MOUSEEVENTF_MOVE（相对）
        $sent = [MonPower]::SendInput(1, @($in), [Runtime.InteropServices.Marshal]::SizeOf([type][MonPower+INPUT]))
        if ($sent -ne 1) {
            $err = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
            Say ("ERROR: SendInput mouse move (dx {0}) failed (sent {1}, Win32 error {2})" -f $d, $sent, $err)
            return $false
        }
        Start-Sleep -Milliseconds 50
    }
    $p1 = New-Object MonPower+POINT
    [void][MonPower]::GetCursorPos([ref]$p1)
    Say ("  mouse moved from ({0},{1}) to ({2},{3}): the input is what wakes the display" -f $p0.x, $p0.y, $p1.x, $p1.y)
    return $true
}

# 只做动作，不读状态：会话 1 那份就是这一段。返回退出码。
# 这一段在会话 1 里跑，输出被会话 0 原样回显到 `-- session 1 output --`，所以失败行只打 ERROR:，
# 不打 RESULT：最终的 RESULT（成功那行或 `RESULT: FAILED (…)`）一律由会话 0 那侧打一行，stdout 才不会有两行。
function Invoke-Action {
    $psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
    Say ("monitor-power action={0} host={1} session={2} (action only: the state queries run in session 0)" -f
        $Action, $env:COMPUTERNAME, $psid)
    if ($DryRun) {
        Show-ActionPlan
        return 0
    }

    if ($Action -eq 'off') {
        if (-not (Send-MonitorPower 2)) {
            Say 'ERROR: SC_MONITORPOWER 2 not delivered'
            return 5
        }
        Say '  SC_MONITORPOWER 2 broadcast: the system should turn every display target off (set timings with Active 0, or SetPowerState(D3) when SetTimings is 0)'
        # 系统送来关显示器的请求、驱动把日志落盘都要一会儿：等 2 秒再看，没有也照样往下打印。
        Start-Sleep -Seconds 2
        return 0
    }

    if ($Action -eq 'on') {
        if (-not (Send-MouseWake)) {
            Say 'ERROR: SendInput mouse move not delivered'
            return 5
        }
        Start-Sleep -Seconds 2
        return 0
    }

    Say ("ERROR: action={0} has nothing to do here (the action part handles -Off and -On only)" -f $Action)
    Say 'ERROR: usage error, the action part handles -Off and -On only'
    return 4
}

# 只打印动作那一半的计划，不发消息。
function Show-ActionPlan {
    if ($Action -eq 'off') {
        Say ("      would broadcast: HWND_BROADCAST, WM_SYSCOMMAND 0x{0:x}, wParam SC_MONITORPOWER 0x{1:x}, lParam 2" -f
            $WM_SYSCOMMAND, $SC_MONITORPOWER)
    } elseif ($Action -eq 'on') {
        Say '      would send: one relative mouse move (MOUSEEVENTF_MOVE +8 then -8), no SC_MONITORPOWER -1'
    }
}

# ---- 两种跑法：本会话里全做，或会话 0 读状态 + 会话 1 做动作 --------------------------------------------------------
# 本机（不是开发板）与"已经在交互会话里"的那份：状态与动作都在本会话。
function Invoke-Local {
    $psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
    Say ("monitor-power action={0} host={1} session={2}" -f $Action, $env:COMPUTERNAME, $psid)
    $where = if ($Action -eq 'query') {
        "the state query runs in this session ({0}): no scheduled task, 0xE03 needs the admin token" -f $psid
    } else {
        "state queries and the action both run in this session ({0}): no scheduled task" -f $psid
    }
    Say "  $where"
    if ($Action -eq 'query') {
        Show-State 'now'
        Say ("RESULT action=query session={0} dry_run=no changed=no failed=no" -f $psid)
        return 0
    }

    Show-State "before $Action"
    $code = Invoke-Action
    Show-State "after $Action"
    if ($code -ne 0) {
        Say ("RESULT: FAILED (the action returned exit {0}; the state above is after it)" -f $code)
        return $code
    }
    Say ("RESULT action={0} session={1} dry_run=no changed=yes failed=no" -f $Action, $psid)
    return 0
}

# 会话 0（ssh / WinRM 的管理员令牌）：先读状态，再让会话 1 做动作，回来再读一次状态。
function Invoke-Mapped {
    $psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
    Say ("monitor-power action={0} host={1} session={2}" -f $Action, $env:COMPUTERNAME, $psid)
    Say ("  state queries: session {0} (the admin token: gpudiag disp 0xE03 needs it); action: session 1" -f $psid)
    Show-State "before $Action"
    $code = Invoke-InSession1
    Show-State "after $Action"
    if ($code -ne 0) {
        Say ("RESULT: FAILED (the session 1 action returned exit {0}; the state above is after it)" -f $code)
        return $code
    }
    Say ("RESULT action={0} session={1} dry_run=no changed=yes failed=no" -f $Action, $psid)
    return 0
}

# -DryRun 的计划：说清哪一半在哪个会话，不跑 gpudiag、不注册计划任务、不发消息。
function Show-Plan {
    $psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
    Say ("monitor-power action={0} host={1} session={2} (dry run: nothing is sent, gpudiag is not run)" -f
        $Action, $env:COMPUTERNAME, $psid)
    Say '  plan on the board, started over ssh or WinRM:'
    if ($Action -eq 'query') {
        Say '    state query: session 0 (this process): gpudiag disp (0xE03) and the last display power request per target from the driver log'
        Say '    no scheduled task: the query runs in session 0 only'
    } else {
        Say '    state query before the action: session 0 (this process): gpudiag disp (0xE03) and the last display power request per target from the driver log'
        Say '    action: session 1, one-shot scheduled task with the console user''s interactive token'
        Show-ActionPlan
        Say '    state query after the action: session 0 again, the same two reads'
    }
    if (-not (Test-Path -LiteralPath $BoardKey)) {
        Say '  this machine is not the board: only this plan is printed'
    }
    Say ("RESULT action={0} session={1} dry_run=yes changed=no failed=no" -f $Action, $psid)
}

# ---- 会话 1（计划任务） ----------------------------------------------------------------------------------------------
function Get-ConsoleUser {
    try { return (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { return '' }
}
function Test-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    return ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}
# 计划任务的动作是 cmd.exe：/v:on + !ERRORLEVEL! 延迟展开，否则退出码恒记 0（照 display-mode.ps1 的写法）。
function Get-TaskCmdArgs([string]$Exe, [string]$ExeArgs, [string]$OutFile) {
    return "/d /v:on /c `"`"$Exe`" $ExeArgs > `"$OutFile`" 2>&1 & echo MONITORPOWER_EXIT_!ERRORLEVEL! >> `"$OutFile`"`""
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
    # 会话 1 只做动作：形态只有 -Off / -On，查询不进来。
    $inner = @('-NoProfile', '-File', "`"$script`"", '-Session1')
    if ($Action -eq 'off') { $inner += '-Off' } else { $inner += '-On' }
    $innerText = ($inner -join ' ')

    if (-not (Test-Path -LiteralPath $TempDir)) { New-Item -ItemType Directory -Force $TempDir | Out-Null }
    $stamp = Get-Date -Format 'HHmmss'
    $out = Join-Path $TempDir "monitor-power-$stamp.txt"
    $taskName = "rock5t-monpower-$stamp"
    Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
    Say ("  console user {0}: task {1} runs the action once in session 1" -f $user, $taskName)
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
        # 先等它进 Running（不然刚注册时读到 Ready 就直接判成功），再等它跑完。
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
        # 退出码行是 cmd 的最后一句：见到它才算跑完。
        $waitFile = [Diagnostics.Stopwatch]::StartNew()
        while ($waitFile.Elapsed.TotalSeconds -lt 10) {
            if (Test-Path -LiteralPath $out) {
                if ((Get-Content -LiteralPath $out -Raw -ErrorAction SilentlyContinue) -match 'MONITORPOWER_EXIT_') { break }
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
    foreach ($l in $lines) { if ($l -match '^MONITORPOWER_EXIT_') { $code = ($l -replace '^MONITORPOWER_EXIT_', '').Trim() } }
    Say ("  session 1 exit {0}" -f $code)
    if ($code -eq '?') {
        Say 'RESULT: FAILED (the session 1 task wrote no exit code; see the ERROR line above)'
        return 2
    }
    # 输出文件留着：上板判据要把它当证据，与内核日志一起取回电脑。
    Say ("  output kept: {0}" -f $out)
    return [int]$code
}

# ---- 主流程 ----------------------------------------------------------------------------------------------------------
$forms = @($Off.IsPresent, $On.IsPresent, $Query.IsPresent) | Where-Object { $_ }
if (@($forms).Count -ne 1) {
    Fail-Usage 'pick exactly one of -Off, -On, -Query'
}
$Action = if ($Off) { 'off' } elseif ($On) { 'on' } else { 'query' }

if ($Session1) {
    # 计划任务里那份：只做动作。-Query 不进会话 1。
    if ($Action -eq 'query') { Fail-Usage '-Session1 is the action part: -Query runs in session 0' }
    exit (Invoke-Action)
}

# 为什么按规定顺序判：这台机器不是开发板时只允许 -Query（-Off/-On 加 -DryRun 只打印计划）。关显示器、发鼠标
# 输入改的是别人正在用的桌面，而且上板判据说的不是这台机器。
$psid = [Diagnostics.Process]::GetCurrentProcess().SessionId
$board = Test-Path -LiteralPath $BoardKey
if (-not $board) {
    Say ("NOTE: {0} is not the board (no rk3588gpu service)" -f $env:COMPUTERNAME)
    if ($Action -ne 'query' -and -not $DryRun) {
        Say 'ERROR: not the board: only -Query, or -Off/-On with -DryRun, runs here'
        Say 'RESULT: FAILED (not the board)'
        exit 2
    }
} elseif ($psid -eq 0 -and -not $DryRun -and -not (Test-Admin)) {
    Say 'ERROR: run monitor-power.ps1 from an elevated pwsh 7 on the board (0xE03 needs the admin token; the session 1 task needs it too)'
    Say 'RESULT: FAILED (not elevated)'
    exit 2
}

if ($DryRun) { Show-Plan; exit 0 }

# 已经在桌面会话里（控制台窗口）：不用再绕计划任务，状态与动作都在这里。
if ($board -and $psid -ne 0) {
    Say ("NOTE: already in session {0}: no scheduled task needed" -f $psid)
}

# -Query 全在会话 0：不需要交互窗口站。
if ($Action -eq 'query') { exit (Invoke-Local) }

if (-not $board -or $psid -ne 0) { exit (Invoke-Local) }
exit (Invoke-Mapped)
