# shell-redraw-capture.ps1：反复重启 GPU 设备，每次前后采齐桌面外壳的现场，判外壳有没有重画。
# 为什么要这个脚本：重启 GPU 设备或超时恢复后，桌面偶发只剩深灰底或没有任务栏，而现有证据里没有外壳进程自己的
#   用户态驱动日志与窗口状态，定不了是驱动拒了外壳、外壳建设备失败，还是外壳根本没重建。
# 每次重启采什么（存进 <OutDir>\r<n>\）：
#   - 外壳相关进程的 pid、启动时刻、会话号、加载的本驱动 DLL 路径（前后各一份）；
#   - 重启时刻之后写过的用户态驱动日志 C:\rock5t\tmp\d3d10umd-<pid>.log 的副本（所有进程，外壳进程另计关键行）；
#   - 应用程序日志里提到这些进程的错误；系统日志的 4101、4102；
#   - 内核日志从重启前标记点起的增量；
#   - 会话 1 里的窗口状态（Progman、WorkerW、SHELLDLL_DefView、Shell_TrayWnd、Shell_SecondaryTrayWnd）与每块屏的取样色。
# 窗口与屏幕为什么要进会话 1：ssh 落在会话 0，看不到控制台桌面的窗口。照 display-topo.ps1，建一次性交互计划任务把
#   本脚本以 -Probe 再跑一遍，结果写文件带回，任务随即删除。
# 判定（每次重启后一行 RESULT restart <n> shell=...）：
#   notaskbar：会话 1 里没有可见的 Shell_TrayWnd（不存在、不可见或高度不足 8 像素），或没有 explorer 进程。
#   gray：任务栏在，但满足任一条：Progman 不存在或不可见；Progman 与各 WorkerW 下都没有可见的 SHELLDLL_DefView
#     （桌面图标层）；任一块屏除底部 80 像素外的 48 个取样点颜色一致（各通道差不超过 4）且各通道都不超过 48。
#     最后一条对应板上见过的纯色 (21,21,21)：板上壁纸是多色图，正常时取样点不会一致。桌面被全屏窗口盖住时会误判，
#     采集期间不要开窗口。
#   ok：以上都不满足。会话 1 取不到结果时记 shell=unknown。
#   任务栏只剩几个图标、没有托盘和时钟时，窗口状态看不出，只记 tray=<0|1>（TrayNotifyWnd 是否可见）
#   备查，不参与判定。
# 判为 gray 或 notaskbar 时另采两样，用来分"资源管理器卡住了"与"活着却没重建"：
#   - 会话 1 的同一次探测里，对 Progman 与 Shell_TrayWnd 调 IsHungAppWindow，再发 SendMessageTimeout(WM_NULL,
#     SMTO_ABORTIFHUNG, 2000 ms)，各写一行 HUNG。从会话 0 看 Get-Process 的 Responding 没有意义：会话 0 找不到
#     它的主窗口，恒为 True。
#   - 资源管理器的完整用户态转储 r<n>\explorer-<pid>.dmp（dbghelp.dll 的 MiniDumpWriteDump），同一个 pid 只存一次。
#     脚本只写转储大小，不分析。
# 不改注册表与系统设置，不结束任何进程。动作只有两样：pnputil /restart-device 重启 GPU 设备；灰屏时存转储
#   （转储期间资源管理器的线程被挂起几秒，之后照常运行）。
# 用法（板上，管理员 pwsh 7；经 ssh 也能跑；控制台要有用户登录）：
#   pwsh -NoProfile -File C:\rock5t\tmp\shell-redraw-capture.ps1 -OutDir C:\rock5t\tmp\shellcap -Restarts 5
#   pwsh -NoProfile -File tools\board\shell-redraw-capture.ps1 -OutDir tmp\x -WhatIf     # 只打印每一步要执行的命令
# 输出全英文（经 ssh 传回的中文会乱码）；末行是 RESULT summary。
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(SupportsShouldProcess = $true, PositionalBinding = $false)]
param(
  [string]$OutDir = '',
  [ValidateRange(1, 50)][int]$Restarts = 3,
  [ValidateRange(5, 600)][int]$Interval = 20,
  [switch]$Probe,
  [string]$ProbeOut = ''
)
$ErrorActionPreference = 'Stop'
$GpuDevice = 'ACPI\RKCP3005\0'
$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$UmdLogDir = 'C:\rock5t\tmp'
$ShellNames = @('explorer', 'dwm', 'ShellExperienceHost', 'StartMenuExperienceHost', 'SearchHost', 'TextInputHost', 'ShellHost')
# 外壳进程日志里要数的行：区分"被拒""建设备失败""判丢""中止"几条路（docs/d3d-umd/gallium/device-lost/troubleshooting.md）。
$KeyLines = [ordered]@{
  refuse   = 'REFUSE process'
  reject   = 'CreateDevice: REJECT Interface'
  screen   = 'd3d10_create_device_screen failed|pan_wddm_kmod_dev_create_from_rt failed|PANTHOR_DEV_QUERY failed'
  ctx      = 'CreateDevice: context_create failed'
  devlost  = 'device lost at '
  abort    = 'ABORT hook'
  kitoff   = 'every present of this process keeps gdi_readback'
}

Add-Type -TypeDefinition @'
using System; using System.Text; using System.Collections.Generic; using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class RkShellDump {
  [DllImport("dbghelp.dll", SetLastError = true)]
  public static extern bool MiniDumpWriteDump(IntPtr hProcess, uint pid, SafeFileHandle hFile, uint type, IntPtr exc, IntPtr user, IntPtr cb);
}
public static class RkShellWin {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr after, string cls, string title);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr h);
  [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr h, IntPtr dc);
  [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc, int x, int y);
  [DllImport("user32.dll")] public static extern IntPtr SetProcessDpiAwarenessContext(IntPtr v);
  [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
  [DllImport("user32.dll", SetLastError = true)] static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, UIntPtr w, IntPtr l, uint flags, uint ms, out UIntPtr res);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  public static List<IntPtr> TopLevel() { var l = new List<IntPtr>(); EnumWindows((h, p) => { l.Add(h); return true; }, IntPtr.Zero); return l; }
  public static string Cls(IntPtr h) { var sb = new StringBuilder(256); GetClassName(h, sb, 256); return sb.ToString(); }
  public static string NullMsg(IntPtr h) {
    UIntPtr res; var sw = System.Diagnostics.Stopwatch.StartNew();
    IntPtr ret = SendMessageTimeout(h, 0, UIntPtr.Zero, IntPtr.Zero, 2, 2000, out res);
    int err = ret == IntPtr.Zero ? Marshal.GetLastWin32Error() : 0;
    return string.Format("smto_ret={0} smto_err={1} smto_ms={2}", ret == IntPtr.Zero ? 0 : 1, err, sw.ElapsedMilliseconds);
  }
}
'@

$script:LogFile = ''
# 直接写控制台而不进管道：Step 的返回值被丢弃时，步骤里打的行照样看得到。
function Say([string]$s) {
  [Console]::Out.WriteLine($s)
  if ($script:LogFile) { Add-Content -LiteralPath $script:LogFile -Value $s }
}
# 每一步先打印要执行的命令；-WhatIf 时只打印不执行。
function Step([string]$What, [scriptblock]$Do) {
  Say "STEP $What"
  if ($WhatIfPreference) { return $null }
  return (& $Do)
}

# ---- 会话 1 里的探测：窗口状态与屏幕取样，一行一项写进 -ProbeOut ----------------------------------------------
function Get-WinLine([string]$Name, [IntPtr]$h) {
  if ($h -eq [IntPtr]::Zero) { return "WIN $Name exists=0" }
  $r = New-Object RkShellWin+RECT
  [void][RkShellWin]::GetWindowRect($h, [ref]$r)
  $wpid = [uint32]0
  [void][RkShellWin]::GetWindowThreadProcessId($h, [ref]$wpid)
  $vis = if ([RkShellWin]::IsWindowVisible($h)) { 1 } else { 0 }
  return ('WIN {0} exists=1 hwnd=0x{1:X} pid={2} visible={3} rect={4},{5},{6}x{7}' -f $Name, $h.ToInt64(), $wpid, $vis, $r.L, $r.T, ($r.R - $r.L), ($r.B - $r.T))
}
# 窗口所属线程还取不取消息。is_hung=1：系统认为它约 5 秒没取消息。smto_ret=0：WM_NULL 没被处理，
# smto_err=1460（ERROR_TIMEOUT）是等满 2 秒或因已判挂起直接放弃。tid 用来在转储里找这个线程。
function Get-HungLine([string]$Name, [IntPtr]$h) {
  if ($h -eq [IntPtr]::Zero) { return "HUNG $Name exists=0" }
  $wpid = [uint32]0
  $tid = [RkShellWin]::GetWindowThreadProcessId($h, [ref]$wpid)
  $hung = if ([RkShellWin]::IsHungAppWindow($h)) { 1 } else { 0 }
  return ('HUNG {0} hwnd=0x{1:X} pid={2} tid={3} is_hung={4} {5}' -f $Name, $h.ToInt64(), $wpid, $tid, $hung, [RkShellWin]::NullMsg($h))
}
# 按窗口状态判 notaskbar / gray / ok。会话 1 的探测与主流程共用，两边判法一致。
function Get-WinVerdict($win) {
  $tray = $win | Where-Object { $_ -match '^WIN Shell_TrayWnd exists=1 .* visible=1 rect=\S+x(\d+)$' -and [int]$Matches[1] -ge 8 }
  if (-not $tray) { return 'notaskbar' }
  if (-not ($win | Where-Object { $_ -match '^WIN Progman exists=1 .* visible=1 ' })) { return 'gray' }
  if ($win | Where-Object { $_ -like 'DEFVIEW visible=0 *' }) { return 'gray' }
  if ($win | Where-Object { $_ -match '^PIX .* uniform_dark=1 ' }) { return 'gray' }
  return 'ok'
}
function Invoke-Probe {
  $lines = @()
  [void][RkShellWin]::SetProcessDpiAwarenessContext([IntPtr](-4))   # 按显示器感知：取样坐标与真实像素一致
  $lines += ('SESSION {0}' -f [Diagnostics.Process]::GetCurrentProcess().SessionId)
  $z = [IntPtr]::Zero
  # 标题传真正的空指针：PowerShell 把 $null 传给 string 参数时变成 ""，只能找到标题为空的窗口（Progman 的标题不空）。
  $nt = [NullString]::Value
  $prog = [RkShellWin]::FindWindowEx($z, $z, 'Progman', $nt)
  $lines += Get-WinLine 'Progman' $prog
  $defv = 0
  if ($prog -ne $z) {
    $d = [RkShellWin]::FindWindowEx($prog, $z, 'SHELLDLL_DefView', $nt)
    $lines += Get-WinLine 'Progman/SHELLDLL_DefView' $d
    if ($d -ne $z -and [RkShellWin]::IsWindowVisible($d)) { $defv++ }
  }
  $i = 0
  foreach ($h in [RkShellWin]::TopLevel()) {
    $c = [RkShellWin]::Cls($h)
    if ($c -eq 'WorkerW') {
      # 不可见、又不带图标层的 WorkerW 是 explorer 的杂项窗口，一个桌面有十几个，只计数不逐个写。
      $d = [RkShellWin]::FindWindowEx($h, $z, 'SHELLDLL_DefView', $nt)
      if ($d -ne $z -or [RkShellWin]::IsWindowVisible($h)) { $lines += Get-WinLine "WorkerW[$i]" $h }
      if ($d -ne $z) { $lines += Get-WinLine "WorkerW[$i]/SHELLDLL_DefView" $d; if ([RkShellWin]::IsWindowVisible($d)) { $defv++ } }
      $i++
    } elseif ($c -eq 'Shell_SecondaryTrayWnd') {
      $lines += Get-WinLine 'Shell_SecondaryTrayWnd' $h
    }
  }
  $tray = [RkShellWin]::FindWindowEx($z, $z, 'Shell_TrayWnd', $nt)
  $lines += Get-WinLine 'Shell_TrayWnd' $tray
  $tn = if ($tray -ne $z) { [RkShellWin]::FindWindowEx($tray, $z, 'TrayNotifyWnd', $nt) } else { $z }
  $lines += Get-WinLine 'Shell_TrayWnd/TrayNotifyWnd' $tn
  $lines += "DEFVIEW visible=$defv workerw_total=$i"
  # 每块屏 8x6 个取样点，避开底部 80 像素（任务栏）。
  Add-Type -AssemblyName System.Windows.Forms
  $dc = [RkShellWin]::GetDC($z)
  $s = 0
  foreach ($scr in [System.Windows.Forms.Screen]::AllScreens) {
    $b = $scr.Bounds
    $cols = @()
    for ($y = 0; $y -lt 6; $y++) { for ($x = 0; $x -lt 8; $x++) {
      $px = $b.X + [int](($x + 0.5) * $b.Width / 8); $py = $b.Y + [int](($y + 0.5) * ($b.Height - 80) / 6)
      $v = [RkShellWin]::GetPixel($dc, $px, $py)
      if ($v -ne [uint32]::MaxValue) { $cols += , @(($v -band 0xFF), (($v -shr 8) -band 0xFF), (($v -shr 16) -band 0xFF)) }
    } }
    $uni = 0; $col = 'none'
    if ($cols.Count -gt 0) {
      $f = $cols[0]; $col = '{0},{1},{2}' -f $f[0], $f[1], $f[2]
      $same = @($cols | Where-Object { [Math]::Abs($_[0] - $f[0]) -le 4 -and [Math]::Abs($_[1] - $f[1]) -le 4 -and [Math]::Abs($_[2] - $f[2]) -le 4 }).Count
      if ($same -eq $cols.Count -and $f[0] -le 48 -and $f[1] -le 48 -and $f[2] -le 48) { $uni = 1 }
    }
    $lines += ('PIX screen={0} name={1} bounds={2},{3},{4}x{5} points={6} uniform_dark={7} first={8}' -f $s, $scr.DeviceName, $b.X, $b.Y, $b.Width, $b.Height, $cols.Count, $uni, $col)
    $s++
  }
  [void][RkShellWin]::ReleaseDC($z, $dc)
  # 只在窗口已判为 gray 或 notaskbar 时取：正常时不打扰资源管理器，灰屏时与窗口状态是同一时刻。
  if ((Get-WinVerdict $lines) -ne 'ok') {
    $lines += Get-HungLine 'Progman' $prog
    $lines += Get-HungLine 'Shell_TrayWnd' $tray
  }
  return $lines
}
if ($Probe) {
  $code = 0
  try { $out = Invoke-Probe } catch { $out = @("ERROR probe: $($_.Exception.Message)"); $code = 1 }
  Set-Content -LiteralPath $ProbeOut -Value ($out + "SHELLPROBE_EXIT_$code")
  exit $code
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
# ---- 会话 0 侧：计划任务把探测转进会话 1 ------------------------------------------------------------------------
function Invoke-ProbeInSession1([string]$Out) {
  $user = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10).UserName
  if (-not $user) { return @('ERROR probe: no console user') }
  $exe = Join-Path $PSHOME 'pwsh.exe'
  $arg = "-NoProfile -WindowStyle Hidden -File `"$PSCommandPath`" -Probe -ProbeOut `"$Out`""
  $task = 'rock5t-shellcap-' + (Get-Date -Format 'HHmmss')
  Remove-Item -LiteralPath $Out -Force -ErrorAction SilentlyContinue
  try {
    $a = New-ScheduledTaskAction -Execute $exe -Argument $arg
    $p = New-Session1Principal -UserId $user
    Register-ScheduledTask -TaskName $task -Action $a -Principal $p | Out-Null
    Start-ScheduledTask -TaskName $task
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt 30) {
      if ((Test-Path -LiteralPath $Out) -and ((Get-Content -LiteralPath $Out -Raw) -match 'SHELLPROBE_EXIT_')) { break }
      Start-Sleep -Milliseconds 300
    }
  } catch { return @("ERROR probe: $($_.Exception.Message)") }
  finally { Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction SilentlyContinue }
  if (-not (Test-Path -LiteralPath $Out)) { return @('ERROR probe: no output within 30 s') }
  return @(Get-Content -LiteralPath $Out)
}
function Get-ShellProcs {
  foreach ($p in @(Get-Process -Name $ShellNames -ErrorAction SilentlyContinue | Sort-Object Name, Id)) {
    $umd = 'none'
    try { $m = @($p.Modules | Where-Object { $_.ModuleName -like 'rk3588gpu_umd*' }); if ($m.Count) { $umd = ($m.FileName -join ';') } } catch { $umd = 'unreadable' }
    $st = try { $p.StartTime.ToString('HH:mm:ss.fff') } catch { '?' }
    [pscustomobject]@{ Name = $p.Name; Id = $p.Id; Start = $st; Session = $p.SessionId; Umd = $umd }
  }
}
function Format-Procs($list) { @($list | ForEach-Object { 'PROC {0} pid={1} start={2} session={3} umd={4}' -f $_.Name, $_.Id, $_.Start, $_.Session, $_.Umd }) }
# 从字节偏移读到文件尾：日志由别的进程开着，要共享读写。
function Read-Tail([string]$Path, [long]$Offset) {
  $fs = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite, Delete')
  try {
    if ($Offset -gt $fs.Length) { $Offset = 0 }   # 文件被截断或换了新文件：从头读
    [void]$fs.Seek($Offset, 'Begin')
    return (New-Object IO.StreamReader($fs)).ReadToEnd()
  } finally { $fs.Dispose() }
}
# RESULT 的 hung= 字段：progman:<is_hung>,<smto_ret>,<smto_err>/tray:…；窗口不在记 none；探测没取（窗口判为 ok）记 na。
function Format-Hung($win) {
  $hl = @($win | ForEach-Object {
      if ($_ -match '^HUNG (\S+) (.*)$') {
        $tag = if ($Matches[1] -eq 'Progman') { 'progman' } else { 'tray' }
        if ($Matches[2] -match 'is_hung=(\d) smto_ret=(\d) smto_err=(\d+)') { "${tag}:$($Matches[1]),$($Matches[2]),$($Matches[3])" } else { "${tag}:none" }
      } })
  if ($hl.Count) { return ($hl -join '/') }
  return 'na'
}
function Get-Verdict($procs, $win) {
  if (-not ($procs | Where-Object { $_.Name -eq 'explorer' })) { return 'notaskbar' }
  if (-not ($win | Where-Object { $_ -like 'SESSION *' })) { return 'unknown' }
  return (Get-WinVerdict $win)
}
# 存资源管理器的完整转储，用来查看它的线程停在哪个等待上。同一个 pid 只存一次：灰屏一直保持，再存一份内容相同。
# 本进程直接调 dbghelp.dll 的 MiniDumpWriteDump：comsvcs.dll 的 MiniDump 在开发板上没有写出文件（开发板实测），
# 这条路写出了文件。类型 0x1026 = 整进程内存 | 句柄 | 已卸载模块 | 线程信息，
# 够看各线程停在哪个等待上。打开别的用户的进程要调试特权，先给本进程打开。
# 返回值进 RESULT 的 dump=：字节数、same、none、skip 或 fail。
$DumpType = 0x1026
$script:dumped = @{}
function Save-ExplorerDump([string]$ExPid, [string]$Dir) {
  if (-not $ExPid) { Say 'DUMP skipped: no explorer process'; return 'none' }
  if ($script:dumped.ContainsKey($ExPid)) { Say "DUMP skipped: explorer pid=$ExPid was dumped in $($script:dumped[$ExPid])"; return 'same' }
  $file = Join-Path (Resolve-Path -LiteralPath $Dir).ProviderPath "explorer-$ExPid.dmp"
  $free = ([IO.DriveInfo]::new([IO.Path]::GetPathRoot($file))).AvailableFreeSpace
  if ($free -lt 2GB) { Say ('DUMP skipped: {0} MB free on {1}, need 2048' -f [long]($free / 1MB), [IO.Path]::GetPathRoot($file)); return 'skip' }
  try { [Diagnostics.Process]::EnterDebugMode() } catch { Say "DUMP note: EnterDebugMode failed: $($_.Exception.Message)" }
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $ok = $false; $err = 0
  try {
    $p = [Diagnostics.Process]::GetProcessById([int]$ExPid)
    $fs = [IO.File]::Create($file)
    try {
      $ok = [RkShellDump]::MiniDumpWriteDump($p.Handle, [uint32]$p.Id, $fs.SafeFileHandle, $DumpType, [IntPtr]::Zero, [IntPtr]::Zero, [IntPtr]::Zero)
      $err = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
    } finally { $fs.Dispose() }
  } catch { Say "DUMP note: $($_.Exception.Message)" }
  $bytes = if (Test-Path -LiteralPath $file) { (Get-Item -LiteralPath $file).Length } else { 0 }
  # lasterror 只在 ok=0 时有意义（板上成功时也读到过 6）
  Say ('DUMP explorer pid={0} file={1} bytes={2} ok={3} lasterror={4} type=0x{5:X} seconds={6:N1}' -f $ExPid, $file, $bytes, [int]$ok, $err, $DumpType, $sw.Elapsed.TotalSeconds)
  if (-not $ok -or $bytes -le 0) { return 'fail' }
  $script:dumped[$ExPid] = Split-Path -Leaf $Dir
  return "$bytes"
}

# ---- 主流程 ---------------------------------------------------------------------------------------------------
if (-not $OutDir) { Write-Output 'ERROR: give -OutDir <dir>'; Write-Output 'RESULT summary restarts=0 error=usage'; exit 4 }
if (-not $WhatIfPreference) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin -or -not (Get-Service rk3588gpu -ErrorAction SilentlyContinue)) {
    Write-Output 'ERROR: run on the board from an elevated pwsh 7 (needs admin and the rk3588gpu service)'
    Write-Output 'RESULT summary restarts=0 error=not-board'; exit 2
  }
  New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
  $script:LogFile = Join-Path $OutDir 'capture.txt'
}
$HungNote = '; if its windows read gray|notaskbar, IsHungAppWindow + SendMessageTimeout(WM_NULL, SMTO_ABORTIFHUNG, 2000 ms) on Progman and Shell_TrayWnd'
Say ('shell-redraw-capture restarts={0} interval={1}s outdir={2} device={3} whatif={4}' -f $Restarts, $Interval, $OutDir, $GpuDevice, [int][bool]$WhatIfPreference)
$tally = @{ ok = 0; gray = 0; notaskbar = 0; unknown = 0 }
for ($n = 1; $n -le $Restarts; $n++) {
  $rd = Join-Path $OutDir "r$n"
  Step "mkdir $rd; Get-Process -Name $($ShellNames -join ',') > $rd\procs-before.txt" {
    New-Item -ItemType Directory -Force -Path (Join-Path $rd 'umd') | Out-Null
    $script:before = @(Get-ShellProcs); Set-Content (Join-Path $rd 'procs-before.txt') (Format-Procs $script:before)
  } | Out-Null
  Step "session 1 task: pwsh -File $PSCommandPath -Probe -ProbeOut $rd\win-before.txt$HungNote" { Invoke-ProbeInSession1 (Join-Path $rd 'win-before.txt') | Out-Null } | Out-Null
  Step "mark: length of $KernelLog and of each $UmdLogDir\d3d10umd-*.log" {
    $script:kOff = (Get-Item -LiteralPath $KernelLog).Length
    $script:uOff = @{}; foreach ($f in Get-ChildItem -LiteralPath $UmdLogDir -Filter 'd3d10umd-*.log') { $script:uOff[$f.Name] = $f.Length }
    $script:t0 = Get-Date
  } | Out-Null
  Step "pnputil /restart-device `"$GpuDevice`"; Start-Sleep $Interval" {
    Say ('restart {0} at {1}' -f $n, (Get-Date -Format 'HH:mm:ss'))
    & pnputil /restart-device $GpuDevice | ForEach-Object { if ("$_".Trim()) { Say "  $_" } }
    Start-Sleep -Seconds $Interval
  } | Out-Null
  Step "Get-Process -Name $($ShellNames -join ',') > $rd\procs-after.txt" {
    $script:after = @(Get-ShellProcs); Set-Content (Join-Path $rd 'procs-after.txt') (Format-Procs $script:after)
  } | Out-Null
  Step "session 1 task: pwsh -File $PSCommandPath -Probe -ProbeOut $rd\win-after.txt$HungNote" { $script:win = @(Invoke-ProbeInSession1 (Join-Path $rd 'win-after.txt')) } | Out-Null
  Step "Copy-Item $UmdLogDir\d3d10umd-<pid>.log (written since the restart) $rd\umd\; count key lines of shell pids" {
    $shellPids = @($script:before + $script:after | ForEach-Object { $_.Id }) | Sort-Object -Unique
    $script:cnt = [ordered]@{}; foreach ($k in $KeyLines.Keys) { $script:cnt[$k] = 0 }
    $script:nlog = 0
    foreach ($f in Get-ChildItem -LiteralPath $UmdLogDir -Filter 'd3d10umd-*.log' | Where-Object { $_.LastWriteTime -ge $script:t0 }) {
      Copy-Item -LiteralPath $f.FullName -Destination (Join-Path $rd 'umd') -Force; $script:nlog++
      $lpid = [int]($f.BaseName -replace '^d3d10umd-', '')
      if ($shellPids -notcontains $lpid) { continue }
      $new = Read-Tail $f.FullName ([long]$script:uOff[$f.Name])
      foreach ($k in $KeyLines.Keys) { $script:cnt[$k] += ([regex]::Matches($new, $KeyLines[$k])).Count }
    }
  } | Out-Null
  Step "Get-WinEvent Application (level 1-2, shell names) and System (4101, 4102) since the restart > $rd\events.txt" {
    $ev = @(Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Level = 1, 2; StartTime = $script:t0 } -ErrorAction SilentlyContinue |
      Where-Object { $m = $_.Message; ($ShellNames | Where-Object { $m -match [regex]::Escape($_) }).Count -gt 0 })
    $sy = @(Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 4101, 4102; StartTime = $script:t0 } -ErrorAction SilentlyContinue)
    $script:napp = $ev.Count; $script:nsys = $sy.Count
    Set-Content (Join-Path $rd 'events.txt') (@($ev + $sy | ForEach-Object { "EVENT $($_.LogName) $($_.Id) $($_.TimeCreated.ToString('HH:mm:ss')) $($_.ProviderName): $(("$($_.Message)" -replace '\s+', ' '))" }))
  } | Out-Null
  Step "read $KernelLog from the mark > $rd\kernel.txt" {
    $k = Read-Tail $KernelLog $script:kOff
    Set-Content (Join-Path $rd 'kernel.txt') $k -NoNewline
    $script:nk = ([regex]::Matches($k, "`n")).Count
    $script:nkerr = ([regex]::Matches($k, '(?m)^\[\s*[\d.]+\] E ')).Count
    $script:nfault = ([regex]::Matches($k, '(?i)page fault|MMU fault|AS_FAULT')).Count
  } | Out-Null
  $v = 'whatif'; $epid = ''; $script:dump = 'na'
  if (-not $WhatIfPreference) {
    $v = Get-Verdict $script:after $script:win
    $tw = $script:win | Where-Object { $_ -like 'WIN Shell_TrayWnd exists=1 *' } | Select-Object -First 1
    $epid = if ($tw -match ' pid=(\d+) ') { $Matches[1] } else { ($script:after | Where-Object { $_.Name -eq 'explorer' } | Sort-Object Start | Select-Object -First 1).Id }
  }
  if ($v -in 'whatif', 'gray', 'notaskbar') {
    Step "only if shell=gray|notaskbar: dbghelp MiniDumpWriteDump(<explorer pid>, type 0x$('{0:X}' -f $DumpType)) > $rd\explorer-<pid>.dmp (once per pid); print the dump size" {
      $script:dump = Save-ExplorerDump "$epid" $rd
    } | Out-Null
  }
  if ($WhatIfPreference) { Say "RESULT restart $n shell=whatif"; continue }
  $tally[$v]++
  $bpid = { param($nm, $l) (@($l | Where-Object { $_.Name -eq $nm }) | ForEach-Object { $_.Id }) -join '+' }
  $tray = if ($script:win | Where-Object { $_ -match '^WIN Shell_TrayWnd/TrayNotifyWnd exists=1 .* visible=1 ' }) { 1 } else { 0 }
  $pix = (@($script:win | Where-Object { $_ -like 'PIX *' } | ForEach-Object { if ($_ -match 'screen=(\d+) .* uniform_dark=(\d) first=(\S+)') { "s$($Matches[1]):$($Matches[2]):$($Matches[3])" } }) -join '/')
  $c = ($script:cnt.Keys | ForEach-Object { "$_=$($script:cnt[$_])" }) -join ' '
  $hung = Format-Hung $script:win
  Say ('RESULT restart {0} shell={1} explorer_pid={2} explorer_before={3} dwm_pid={4} dwm_before={5} tray={6} pix={7} umd_logs={8} {9} app_errors={10} sys_4101_4102={11} klog_lines={12} klog_E={13} klog_faults={14} hung={15} dump={16}' -f
    $n, $v, $epid, (& $bpid 'explorer' $script:before), (& $bpid 'dwm' $script:after), (& $bpid 'dwm' $script:before), $tray, $pix,
    $script:nlog, $c, $script:napp, $script:nsys, $script:nk, $script:nkerr, $script:nfault, $hung, $script:dump)
}
Say ('RESULT summary restarts={0} ok={1} gray={2} notaskbar={3} unknown={4}' -f $Restarts, $tally.ok, $tally.gray, $tally.notaskbar, $tally.unknown)
