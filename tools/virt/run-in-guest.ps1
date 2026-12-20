# run-in-guest.ps1：在来宾里清点显示适配器，或在来宾里跑一个测试程序并把结果取回宿主。两种模式：
#   -Inventory        经 PowerShell Direct 列来宾的显示适配器（Win32_VideoController 的名字、状态、
#                     驱动版本）、显示类设备（Get-PnpDevice -Class Display）、宿主驱动库目录
#                     （C:\Windows\System32\HostDriverStore\FileRepository 下的目录名）与三个加载器
#                     （System32 下的 vulkan-1.dll、opengl32.dll、OpenCL.dll 在不在、文件版本）。
#   -Name <名> -Probe <宿主上的程序> [-ProbeArgs <参数>] [-Files <附带文件>]
#                     在来宾里建 C:\rktest\，删掉输出目录里上一次取回的文件，把程序与附带文件拷进来宾，
#                     运行，限时（缺省 300 秒，到时结束程序起的整棵进程树），取回标准输出、标准错误、
#                     退出码与来宾的 C:\rock5t\tmp\d3d10umd-*.log，存到宿主 C:\rock5t\virt\out\<名>\。
#                     宿主侧每一处等来宾（建会话、Invoke-Command、Copy-Item）也有上限，缺省是限时加 120 秒
#                     （-GuestTimeoutSec 可改）：来宾整体不响应时不会一直等，到时打一行 INFO 再按步骤失败。
#                     来宾脚本起程序之前先删掉来宾里上一次的两个输出文件；程序没起来时不取回这两个文件。
#                     加 -Limited 时程序以会话令牌的副本运行，副本的完整性级别降为 Medium，不算提权；
#                     其余照旧。运行前后各一行 RUN token 写程序所用令牌的完整性级别与是否提权。
# 末行：运行模式成功是 "RESULT exit=<n>"；失败是 "FAIL <步骤> <原因>"，退出码 1。
# -DryRun 只打印将执行的命令与将写的来宾脚本，不建目录、不写文件、不连来宾。
# 用法：
#   pwsh -NoProfile -File tools\virt\run-in-guest.ps1 -Inventory -DryRun
#   pwsh -NoProfile -File tools\virt\run-in-guest.ps1 -Inventory
#   pwsh -NoProfile -File tools\virt\run-in-guest.ps1 -Name d3d11 -Probe C:\rock5t\tmp\d3d11probe.exe -DryRun
#   pwsh -NoProfile -File tools\virt\run-in-guest.ps1 -Name d3d11 -Probe C:\rock5t\tmp\d3d11probe.exe -ProbeArgs "-frames 60"
# 参数、每一步、输出行与失败处理见 docs\virtualization\platform\guest-run\README.md。
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VRT-PLAT-RUN
[CmdletBinding(PositionalBinding = $false)]
param(
    # 清点模式：只列来宾的显示适配器、显示类设备与宿主驱动库目录
    [switch]$Inventory,
    # 运行模式：输出目录 <OutDir>\<名>
    [string]$Name = '',
    # 运行模式：宿主上的程序，拷进来宾 C:\rktest\ 后运行
    [string]$Probe = '',
    # 运行模式：传给程序的参数，原样交给 Start-Process 的 -ArgumentList
    [string]$ProbeArgs = '',
    # 运行模式：一并拷进来宾的附带文件，逗号分隔或分多个参数
    [string[]]$Files = @(),
    # 运行模式的限时，秒。这条限时只作用于来宾里的程序，见 -GuestTimeoutSec
    [int]$TimeoutSec = 300,
    # 宿主侧每一处等来宾的上限，秒。0 表示按 -TimeoutSec 加 120 秒余量算（会话建立、脚本上传、输出取回）。
    # 来宾整体不响应（过载、蓝屏）时 Invoke-Command 与 Copy-Item 都不会自己返回，靠这条上限停下。
    [int]$GuestTimeoutSec = 0,
    # 运行模式：程序以会话令牌的副本运行，副本的完整性级别降为 Medium（不提权）
    [switch]$Limited,
    # 只打印将执行的命令与将写的来宾脚本，零写入
    [switch]$DryRun,
    # 取回文件的父目录；板上用缺省值
    [string]$OutDir = 'C:\rock5t\virt\out',
    # 自测注入用：假的 PowerShell Direct 实现。空表示真的连来宾
    [string]$DirectCommand = '',
    # 来宾本地管理员的密码。不给时读用户目录里的 guest-password.txt（new-guest-vm.ps1 生成/写回的那份）
    [string]$GuestPassword = ''
)
$ErrorActionPreference = 'Stop'

# -File 传参时数组会被拆成多个位置参数，所以附带文件按逗号再切一次，两种写法都收。
$Files = @(@($Files) | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })

$Utf8NoBom = [Text.UTF8Encoding]::new($false)
# 虚拟机名、来宾账户与路径与 tools\virt\new-guest-vm.ps1 一致：进的是同一台来宾。
# 密码不在仓库里：-GuestPassword 或用户目录里的 guest-password.txt（new-guest-vm.ps1 生成后写回的那份），
# 取法见 docs\virtualization\platform\guest-run\README.md 的"依赖的虚拟机与路径"。
$VmName = 'rk-guest'
$GuestAccount = 'rkguest'
$GuestWorkDir = 'C:\rktest'                  # 来宾里放程序与两个输出文件的目录
$GuestLogDir = 'C:\rock5t\tmp'               # 来宾里 D3D 用户态驱动写日志的目录
$LogPattern = 'd3d10umd-*.log'
$InventoryName = 'inventory'                 # 清点模式用的输出目录名
$RunScriptName = 'run-in-guest.ps1'
$InventoryScriptName = 'inventory.ps1'
# -Limited 给程序的完整性级别：Medium 的标签 SID。Vulkan 加载器把 High（0x3000）及以上当成提权。
$LimitedLabel = 'S-1-16-8192'
$StdoutName = 'stdout.txt'
$StderrName = 'stderr.txt'
$script:GuestSession = $null
# 宿主侧等待的余量：来宾脚本里的限时到点后还要取回两个输出文件与日志，会话建立与脚本上传也要时间。
$GuestWaitSlackSec = 120
$script:GuestWaitSec = 0                  # 主流程按 -GuestTimeoutSec 与 -TimeoutSec 算出，见文件末尾
$script:PwshExe = [Diagnostics.Process]::GetCurrentProcess().MainModule.FileName

# ---- 输出与失败 -------------------------------------------------------------------------------------------------------
# 程序输出一律英文：经 ssh 传回的中文会乱码，自测也要能逐行比对。
function Out-Line([string]$Text) { [Console]::WriteLine($Text) }
# 失败一律走这里：末行是 "FAIL <步骤> <原因>"，退出码 1。原因只写我们自己拼的英文（退出码、异常类型名与
# HRESULT），不带系统给的错误文字，因为后者随系统语言变化。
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
# 来宾密码不在仓库里：读 new-guest-vm.ps1 写回用户目录的那份（%LOCALAPPDATA%\gpu-win\guest-password.txt）。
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
# 捕获到的异常转成 FAIL 行里的原因：预期失败用我们写的英文，其它异常用类型名与 HRESULT。
function Get-ReasonText($ErrorRecord) {
    $ex = if ($null -ne $ErrorRecord) { $ErrorRecord.Exception } else { $null }
    if ($null -ne $ex -and $ex -is [System.InvalidOperationException]) { return $ex.Message }
    Format-Reason $ErrorRecord
}
# 系统来的文字（适配器名、设备名、日志路径）只留可打印 ASCII：经 ssh 传回的中文会乱码，输出也要能逐行比对。
function ConvertTo-Ascii([string]$Text) {
    if ([string]::IsNullOrEmpty($Text)) { return '-' }
    $o = [Text.StringBuilder]::new()
    foreach ($ch in $Text.ToCharArray()) {
        if ([int]$ch -ge 32 -and [int]$ch -le 126) { [void]$o.Append($ch) } else { [void]$o.Append('?') }
    }
    $o.ToString()
}
# 模板里的取值都落在单引号字符串里：值自身的单引号加倍，免得拼出来的脚本语法坏掉。
function ConvertTo-ScriptLiteral([string]$Text) { "$Text" -replace "'", "''" }

# ---- 宿主侧的等待上限与持久 Runspace ------------------------------------------------------------------------------------
# 来宾整体不响应（过载、蓝屏）时 Invoke-Command、Copy-Item 与 New-PSSession 都不会自己返回，宿主会一直等
# （板上就是这么等到只能按 Ctrl-C 的）。每一处等于是两种有上限的等法：
#   Script/Mkdir/Copy/session 交给同一个持久 Runspace 的异步调用，主线程只等 $script:GuestWaitSec；
#   自测注入的假实现与它起的进程按子进程等，超时按整棵进程树结束。
# PowerShell 7 的 Start-ThreadJob 退出销毁临时 Runspace 时会自动把该 Runspace 建的 PSSession 关成 Closed；
# 全部 PowerShell Direct 调用共用同一个 $script:GuestRunspace，既保住超时打断，又保持 PSSession 为 Opened。
# 超时一律先打一行 INFO 写明是什么动作、等了多少秒，再按步骤失败。
$script:GuestRunspace = $null
function Get-GuestRunspace {
    if ($null -eq $script:GuestRunspace -or $script:GuestRunspace.RunspaceStateInfo.State -ne 'Opened') {
        $rs = [Management.Automation.Runspaces.RunspaceFactory]::CreateRunspace()
        $rs.Open()
        $script:GuestRunspace = $rs
    }
    $script:GuestRunspace
}
function Close-GuestRunspace {
    if ($null -eq $script:GuestRunspace) { return }
    try { $script:GuestRunspace.Close() } catch { }
    try { $script:GuestRunspace.Dispose() } catch { }
    $script:GuestRunspace = $null
}
function Invoke-ProcessTree([Diagnostics.Process]$Process) {
    # Process.Kill($true) 由系统先枚举子进程再逐个结束：只杀父进程会把假实现起的子进程留在宿主上。
    try { $Process.Kill($true) } catch { try { $Process.Kill() } catch { } }
    if (-not $Process.WaitForExit(10000)) {
        try { Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue } catch { }
        [void]$Process.WaitForExit(5000)
    }
}
# 起一个子进程，两个流一路读空（不读会把子进程堵在管道上），最多等 $TimeoutSec 秒。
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
    if ($timedOut) { Invoke-ProcessTree $p } else { $p.WaitForExit() }
    $code = if ($timedOut) { -1 } else { $p.ExitCode }
    $exited = $p.HasExited
    $text = ''
    if (-not $timedOut) {
        try { $text = "$($outTask.GetAwaiter().GetResult())$($errTask.GetAwaiter().GetResult())" } catch { }
    }
    $p.Dispose()
    [pscustomobject]@{
        TimedOut = $timedOut; ExitCode = $code; Exited = $exited
        Lines    = @($text -split "`r?`n" | Where-Object { $_ -ne '' })
    }
}
# 一条来宾动作的上限（持久 Runspace 异步调用）。脚本里出错时打一行 "[rk-error] <原因>"，这里按步骤失败原样报出。
function Invoke-GuestBounded([string]$Label, [scriptblock]$Block, [object[]]$Arguments, [int]$TimeoutSec) {
    $rs = Get-GuestRunspace
    $ps = [powershell]::Create()
    $ps.Runspace = $rs
    [void]$ps.AddScript($Block.ToString())
    foreach ($arg in @($Arguments)) { [void]$ps.AddArgument($arg) }
    $async = $ps.BeginInvoke()
    $timedOut = -not $async.AsyncWaitHandle.WaitOne([TimeSpan]::FromSeconds($TimeoutSec))
    $out = @()
    if (-not $timedOut) {
        try {
            $out = @($ps.EndInvoke($async))
        } catch {
            $out = @("[rk-error] type=$($_.Exception.GetType().Name) hresult=0x$($_.Exception.HResult.ToString('x8'))")
        } finally {
            try { $ps.Dispose() } catch { }
        }
    } else {
        try { [void]$ps.BeginStop($null, $null) } catch { }
        try { $ps.Dispose() } catch { }
        $script:GuestSession = $null
        Close-GuestRunspace
        Out-Line "INFO guest-timeout action=$Label timeout=$($TimeoutSec)s session=closed"
        Stop-Step "$Label timeout=$($TimeoutSec)s"
    }
    foreach ($item in @($out)) {
        if ($item -is [string] -and $item -match '^\[rk-error\] (.+)$') { Stop-Step "$Label $($Matches[1])" }
    }
    $out
}

# ---- 来宾侧脚本：纯文本模板 -------------------------------------------------------------------------------------------
# 两个模板是来宾里实际执行的脚本。模板用单引号这里字符串写，@TOKEN@ 由函数换成取值，所以脚本里的
# $ 与 { } 不用转义。改内容要同时改 tools\test\virt\guest-run\ 下的样例，自测逐行比对。
# 这两份脚本的注释也写英文，与别的脚本的"注释用中文"不同：全文会经过 PowerShell Direct 到来宾，
# 也逐行出现在 -DryRun 与日志里，输出的要求是没有非 ASCII 字符，否则 ssh 传回时会乱码。
# 输出行（RUN、GUESTLOG、ADAPTER、PNP、DRIVERSTORE）是我们自己定的英文标记，不解析系统的本地化文字。
# 进程树的两个函数是一段单独的文本，由 @FUNCTIONS@ 插进来宾脚本；行都经 Emit 打出，由插入它的脚本定义。
# -Limited 起程序的 C# 正文也是一段单独的文本，由 @CSHARP@ 插进来宾脚本里的单引号这里字符串，
# @CSHARPEND@ 换成那个这里字符串的结束行：在本模板里直接写结束行会提前结束本模板。
$GuestFunctionsTemplate = @'
# Every process below the seeds, found by parent process id, parents before children; the seeds themselves
# are not returned. A seed has Id and Start. A child must not be older than its parent (one second of
# slack for the clock resolution): Windows reuses process ids, and a process whose parent id points to a
# reused id is not part of the tree. Win32_Process keeps ParentProcessId after the parent exits, so the
# children of a killed wrapper are still found.
function Get-ProcessTree($All, $Seeds) {
    $found = New-Object System.Collections.Generic.List[object]
    $seen = @{}
    $queue = New-Object System.Collections.Generic.Queue[object]
    foreach ($s in @($Seeds)) { $seen[[int]$s.Id] = $true; $queue.Enqueue($s) }
    while ($queue.Count -gt 0) {
        $parent = $queue.Dequeue()
        foreach ($p in @($All)) {
            $id = [int]$p.ProcessId
            if ([int]$p.ParentProcessId -ne [int]$parent.Id -or $seen.ContainsKey($id)) { continue }
            if ($null -eq $p.CreationDate -or $p.CreationDate -lt $parent.Start.AddSeconds(-1)) { continue }
            $seen[$id] = $true
            $found.Add($p)
            $queue.Enqueue([pscustomobject]@{ Id = $id; Start = $p.CreationDate })
        }
    }
    $found.ToArray()
}
# Kill RootId and every process below it, parents first so that no killed parent starts a new child, one
# "RUN kill" line per process. Then look again for up to ten seconds, because TerminateProcess returns
# before the process is gone: every process of the tree still there gets a "RUN left" line, and the
# last line counts both, "RUN tree killed=<n> left=<n>".
function Stop-ProcessTree([int]$RootId, [datetime]$RootStart) {
    $all = @(Get-CimInstance -ClassName Win32_Process)
    $seeds = @([pscustomobject]@{ Id = $RootId; Start = $RootStart })
    $targets = @(@($all | Where-Object { [int]$_.ProcessId -eq $RootId }) + @(Get-ProcessTree $all $seeds))
    $killed = 0
    foreach ($t in $targets) {
        try {
            Stop-Process -Id $t.ProcessId -Force -ErrorAction Stop
            $killed++
            Emit ('RUN kill name={0} pid={1}' -f $t.Name, $t.ProcessId)
        } catch {
            Emit ('RUN kill-failed name={0} pid={1} type={2}' -f $t.Name, $t.ProcessId, $_.Exception.GetType().Name)
        }
    }
    # A child of a killed process is reached through the old id and start time, so every target is a seed.
    foreach ($t in $targets) { $seeds += [pscustomobject]@{ Id = [int]$t.ProcessId; Start = $t.CreationDate } }
    $left = @()
    for ($i = 0; $i -lt 20; $i++) {
        $all = @(Get-CimInstance -ClassName Win32_Process)
        $alive = @($all | Where-Object { $p = $_; @($targets | Where-Object { $_.ProcessId -eq $p.ProcessId -and $_.CreationDate -eq $p.CreationDate }).Count -gt 0 })
        $left = @($alive) + @(Get-ProcessTree $all $seeds)
        if ($left.Count -eq 0) { break }
        Start-Sleep -Milliseconds 500
    }
    foreach ($p in $left) { Emit ('RUN left name={0} pid={1}' -f $p.Name, $p.ProcessId) }
    Emit ('RUN tree killed={0} left={1}' -f $killed, $left.Count)
}
'@

$GuestLimitedTypeTemplate = @'
using System;
using System.Runtime.InteropServices;
using System.Text;

// A process started by RkLimited.Start. It has the members the guest script uses on a Process object
// (Id, Handle, WaitForExit, ExitCode), so the wait, the time limit and the exit line are the same code.
public sealed class RkLimitedProcess : IDisposable
{
    private IntPtr handle;
    private readonly int id;

    public RkLimitedProcess(IntPtr handle, int id)
    {
        this.handle = handle;
        this.id = id;
    }

    public int Id { get { return id; } }

    public IntPtr Handle { get { return handle; } }

    public bool WaitForExit(int milliseconds)
    {
        return RkLimited.WaitForSingleObject(handle, (uint)milliseconds) == 0;
    }

    // Valid after the process has exited. -1 when the code cannot be read.
    public int ExitCode
    {
        get
        {
            uint code;
            if (!RkLimited.GetExitCodeProcess(handle, out code)) { return -1; }
            return unchecked((int)code);
        }
    }

    public void Dispose()
    {
        if (handle != IntPtr.Zero) { RkLimited.CloseHandle(handle); handle = IntPtr.Zero; }
    }
}

// Starts a program with a copy of the token of this process whose integrity level is lowered to the given
// label. Lowering needs no privilege, and CreateProcessAsUserW takes a token duplicated from the token of
// the caller without SeAssignPrimaryTokenPrivilege. Standard output and standard error go to two files
// through inherited handles, standard input reads from NUL, and no console window is shown.
public static class RkLimited
{
    [StructLayout(LayoutKind.Sequential)]
    public struct SecurityAttributes
    {
        public int Length;
        public IntPtr Descriptor;
        public int Inherit;
    }

    // TOKEN_MANDATORY_LABEL: one SID_AND_ATTRIBUTES.
    [StructLayout(LayoutKind.Sequential)]
    public struct MandatoryLabel
    {
        public IntPtr Sid;
        public uint Attributes;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct StartupInfo
    {
        public int Size;
        public string Reserved;
        public string Desktop;
        public string Title;
        public int X;
        public int Y;
        public int XSize;
        public int YSize;
        public int XCountChars;
        public int YCountChars;
        public int FillAttribute;
        public int Flags;
        public short ShowWindow;
        public short Reserved2Size;
        public IntPtr Reserved2;
        public IntPtr StdInput;
        public IntPtr StdOutput;
        public IntPtr StdError;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct ProcessInformation
    {
        public IntPtr Process;
        public IntPtr Thread;
        public int ProcessId;
        public int ThreadId;
    }

    private const uint TokenAssignPrimary = 0x0001;
    private const uint TokenDuplicate = 0x0002;
    private const uint TokenQuery = 0x0008;
    private const uint TokenAdjustDefault = 0x0080;
    private const int SecurityImpersonation = 2;
    private const int TokenPrimary = 1;
    private const int TokenIntegrityLevel = 25;
    private const uint SeGroupIntegrity = 0x00000020;
    private const uint GenericRead = 0x80000000;
    private const uint GenericWrite = 0x40000000;
    private const uint ShareAll = 0x00000007;
    private const uint CreateAlways = 2;
    private const uint OpenExisting = 3;
    private const uint FileAttributeNormal = 0x00000080;
    private const int StartfUseStdHandles = 0x00000100;
    private const uint CreateNoWindow = 0x08000000;
    private static readonly IntPtr InvalidHandle = new IntPtr(-1);

    [DllImport("kernel32.dll")]
    private static extern IntPtr GetCurrentProcess();

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool DuplicateTokenEx(IntPtr token, uint access, IntPtr attributes, int level, int type, out IntPtr newToken);

    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern bool ConvertStringSidToSidW(string text, out IntPtr sid);

    [DllImport("advapi32.dll")]
    private static extern int GetLengthSid(IntPtr sid);

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool SetTokenInformation(IntPtr token, int infoClass, IntPtr info, int length);

    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern bool CreateProcessAsUserW(IntPtr token, string application, StringBuilder commandLine,
        IntPtr processAttributes, IntPtr threadAttributes, bool inheritHandles, uint flags, IntPtr environment,
        string directory, ref StartupInfo startup, out ProcessInformation info);

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern IntPtr CreateFileW(string name, uint access, uint share, ref SecurityAttributes attributes,
        uint disposition, uint flags, IntPtr template);

    [DllImport("kernel32.dll")]
    private static extern IntPtr LocalFree(IntPtr memory);

    [DllImport("kernel32.dll", SetLastError = true)]
    internal static extern bool CloseHandle(IntPtr handle);

    [DllImport("kernel32.dll", SetLastError = true)]
    internal static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);

    [DllImport("kernel32.dll", SetLastError = true)]
    internal static extern bool GetExitCodeProcess(IntPtr process, out uint code);

    // The failed function and its Win32 error, read right after the call.
    private static string Failure(string step)
    {
        return "step=" + step + " error=" + Marshal.GetLastWin32Error();
    }

    // Returns the started process, or null with failure set to "step=<function> error=<Win32 error> ...".
    // stderrPath may equal stdoutPath: both streams then share one handle. directory may be empty.
    public static RkLimitedProcess Start(string label, string exe, string arguments, string stdoutPath,
        string stderrPath, string directory, out string failure)
    {
        failure = "";
        IntPtr own = IntPtr.Zero;
        IntPtr token = IntPtr.Zero;
        IntPtr sid = IntPtr.Zero;
        IntPtr info = IntPtr.Zero;
        IntPtr input = InvalidHandle;
        IntPtr output = InvalidHandle;
        IntPtr error = InvalidHandle;
        try
        {
            if (!OpenProcessToken(GetCurrentProcess(), TokenDuplicate | TokenQuery, out own))
            {
                failure = Failure("OpenProcessToken");
                return null;
            }
            if (!DuplicateTokenEx(own, TokenAssignPrimary | TokenDuplicate | TokenQuery | TokenAdjustDefault,
                    IntPtr.Zero, SecurityImpersonation, TokenPrimary, out token))
            {
                failure = Failure("DuplicateTokenEx");
                return null;
            }
            if (!ConvertStringSidToSidW(label, out sid))
            {
                failure = Failure("ConvertStringSidToSidW") + " label=" + label;
                return null;
            }
            MandatoryLabel tml = new MandatoryLabel();
            tml.Sid = sid;
            tml.Attributes = SeGroupIntegrity;
            int size = Marshal.SizeOf(typeof(MandatoryLabel)) + GetLengthSid(sid);
            info = Marshal.AllocHGlobal(size);
            Marshal.StructureToPtr(tml, info, false);
            if (!SetTokenInformation(token, TokenIntegrityLevel, info, size))
            {
                failure = Failure("SetTokenInformation") + " label=" + label;
                return null;
            }

            SecurityAttributes inherit = new SecurityAttributes();
            inherit.Length = Marshal.SizeOf(typeof(SecurityAttributes));
            inherit.Descriptor = IntPtr.Zero;
            inherit.Inherit = 1;
            input = CreateFileW("NUL", GenericRead, ShareAll, ref inherit, OpenExisting, 0, IntPtr.Zero);
            if (input == InvalidHandle)
            {
                failure = Failure("CreateFileW") + " path=NUL";
                return null;
            }
            output = CreateFileW(stdoutPath, GenericWrite, ShareAll, ref inherit, CreateAlways, FileAttributeNormal, IntPtr.Zero);
            if (output == InvalidHandle)
            {
                failure = Failure("CreateFileW") + " path=" + stdoutPath;
                return null;
            }
            if (!string.Equals(stderrPath, stdoutPath, StringComparison.OrdinalIgnoreCase))
            {
                error = CreateFileW(stderrPath, GenericWrite, ShareAll, ref inherit, CreateAlways, FileAttributeNormal, IntPtr.Zero);
                if (error == InvalidHandle)
                {
                    failure = Failure("CreateFileW") + " path=" + stderrPath;
                    return null;
                }
            }

            StartupInfo startup = new StartupInfo();
            startup.Size = Marshal.SizeOf(typeof(StartupInfo));
            startup.Flags = StartfUseStdHandles;
            startup.StdInput = input;
            startup.StdOutput = output;
            startup.StdError = (error == InvalidHandle) ? output : error;
            // The same command line Start-Process builds: the program in quotes, then the arguments.
            // CreateProcessAsUserW runs a .cmd or .bat file through cmd.exe, as Start-Process does.
            string command = "\"" + exe + "\"" + (string.IsNullOrEmpty(arguments) ? "" : " " + arguments);
            StringBuilder line = new StringBuilder(command, command.Length + 1);
            ProcessInformation started;
            if (!CreateProcessAsUserW(token, null, line, IntPtr.Zero, IntPtr.Zero, true, CreateNoWindow, IntPtr.Zero,
                    string.IsNullOrEmpty(directory) ? null : directory, ref startup, out started))
            {
                failure = Failure("CreateProcessAsUserW") + " exe=" + exe;
                return null;
            }
            CloseHandle(started.Thread);
            return new RkLimitedProcess(started.Process, started.ProcessId);
        }
        finally
        {
            // The child holds its own copies of the three inherited handles.
            if (error != InvalidHandle) { CloseHandle(error); }
            if (output != InvalidHandle) { CloseHandle(output); }
            if (input != InvalidHandle) { CloseHandle(input); }
            if (info != IntPtr.Zero) { Marshal.FreeHGlobal(info); }
            if (sid != IntPtr.Zero) { LocalFree(sid); }
            if (token != IntPtr.Zero) { CloseHandle(token); }
            if (own != IntPtr.Zero) { CloseHandle(own); }
        }
    }
}
'@

# 来宾脚本里把 RKVKTRACE 设为 1：本驱动的 RKVKTRACE 行缺省不写，设 1 才能与垫片行一起取回
# （标准错误与来宾的 <系统临时目录>\RK3588\vkshim-trace.log）。
$RunScriptTemplate = @'
# run-in-guest.ps1: run the probe program in the guest with a time limit, report the exit code and the logs.
# Generated by tools\virt\run-in-guest.ps1 on the host: change that template together with this text and with
# the samples under tools\test\virt\guest-run\.
# Standard output and standard error go to two files under C:\rktest\ on the guest; the host copies them back.
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
$ErrorActionPreference = 'Stop'
$OutDir = '@OUTDIR@'
$LogDir = '@LOGDIR@'
$Exe = '@EXE@'
$ExeArgs = '@ARGS@'
$TimeoutSec = @TIMEOUT@
# The user-mode driver shims write their RKSHIM TRACE lines (to standard error and C:\rock5t\tmp\vkshim-trace.log)
# only when RKSHIM_TRACE is 1. The program inherits the variable from this session, with and without -Limited.
$env:RKSHIM_TRACE = '1'
$env:RKVKTRACE = '1'
# $true with -Limited: the program runs with a copy of the token of this session whose integrity level is
# lowered to the label below. $false: the program gets the token of this session, which is elevated.
$Limited = @LIMITED@
$LimitedLabel = '@LABEL@'
function Emit([string]$Text) { Write-Output $Text }
# Integrity level of the token whoami ran with, from whoami /groups. The Vulkan loader 1.3.277 treats High
# (RID 0x3000) and above as elevated and then ignores VK_DRIVER_FILES and the other loader variables;
# elevated=1 uses the same rule. Only the S-1-16-<rid> SID is read: the group names depend on the language.
function Get-TokenLine([string]$When, [string[]]$Groups) {
    $rid = -1
    foreach ($g in @($Groups)) {
        if ("$g" -match '"S-1-16-(\d+)"') { $rid = [int]$Matches[1]; break }
    }
    if ($rid -lt 0) { return ('RUN token when={0} integrity=unknown rid=- elevated=-' -f $When) }
    $names = @{ 0 = 'Untrusted'; 4096 = 'Low'; 8192 = 'Medium'; 8448 = 'MediumPlus'; 12288 = 'High'; 16384 = 'System'; 20480 = 'Protected' }
    $name = 'Other'
    if ($names.ContainsKey($rid)) { $name = $names[$rid] }
    $elevated = 0
    if ($rid -ge 12288) { $elevated = 1 }
    'RUN token when={0} integrity={1} rid=0x{2:x4} elevated={3}' -f $When, $name, $rid, $elevated
}
@FUNCTIONS@
# C# for -Limited, compiled only then: Add-Type takes a few seconds and the default mode does not need it.
# Without -Limited the text is empty.
$LimitedSource = @'
@CSHARP@
@CSHARPEND@
# The groups whoami prints for its own token. With -Limited, whoami is started the same way as the program,
# with the lowered token, so the token line shows the token the program gets. No output gives no lines.
function Get-LimitedGroups {
    $file = Join-Path $OutDir 'token.txt'
    $failure = ''
    $lines = @()
    $whoami = Join-Path $env:SystemRoot 'System32\whoami.exe'
    $p = [RkLimited]::Start($LimitedLabel, $whoami, '/groups /fo csv /nh', $file, $file, (Get-Location).ProviderPath, [ref]$failure)
    if ($null -ne $p) {
        try { [void]$p.WaitForExit(30000) } finally { $p.Dispose() }
        try { $lines = @([IO.File]::ReadAllLines($file)) } catch { }
    }
    Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue
    $lines
}
function Write-TokenLine([string]$When) {
    $groups = @()
    if ($Limited) {
        $groups = @(Get-LimitedGroups)
    } else {
        try { $groups = @(& whoami.exe /groups /fo csv /nh) } catch { }
    }
    Emit (Get-TokenLine $When $groups)
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$outFile = Join-Path $OutDir 'stdout.txt'
$errFile = Join-Path $OutDir 'stderr.txt'
$ready = $true
# The two output files of an earlier run go first: when this program does not start, nothing an earlier
# program wrote may be taken for its output. A file that stays (a process of an earlier run still holds it
# open) stops the run with a RUN clean-failed line.
foreach ($f in @($outFile, $errFile)) {
    Remove-Item -LiteralPath $f -Force -ErrorAction SilentlyContinue
    if (Test-Path -LiteralPath $f) {
        Emit ('RUN clean-failed path={0}' -f $f)
        $ready = $false
    }
}
if ($ready -and $Limited) {
    try {
        Add-Type -TypeDefinition $LimitedSource
        Emit ('RUN limited user={0} label={1}' -f [Security.Principal.WindowsIdentity]::GetCurrent().Name, $LimitedLabel)
    } catch {
        Emit ('RUN limited-start-failed step=add-type type={0}' -f $_.Exception.GetType().Name)
        $ready = $false
    }
}
if ($ready) {
    # One line before the program starts and one after it ends: the token the program ran with, at a glance.
    Write-TokenLine 'before'
    $start = Get-Date
    $proc = $null
    if ($Limited) {
        # Same files, same wait and same exit line as Start-Process below; only the token differs.
        $failure = ''
        $proc = [RkLimited]::Start($LimitedLabel, $Exe, $ExeArgs, $outFile, $errFile, (Get-Location).ProviderPath, [ref]$failure)
        if ($null -eq $proc) { Emit ('RUN limited-start-failed {0}' -f $failure) }
    } else {
        $errType = ''
        try {
            # Same console, both streams redirected to files: the host copies those two files back.
            $proc = Start-Process -FilePath $Exe@ARGUMENTLIST@ -NoNewWindow -PassThru -RedirectStandardOutput $outFile -RedirectStandardError $errFile
        } catch {
            $errType = $_.Exception.GetType().Name
        }
        if ($null -eq $proc) { Emit ('RUN start-failed type={0}' -f $errType) }
    }
    if ($null -ne $proc) {
        # Cache the process handle before waiting: with -PassThru the exit code reads back empty when
        # the child has already exited before the wait is reached (seen on the board:
        # the guest printed "RUN exit=" and the host could only report no-result). Best effort: when
        # the child exits first the access may fail, and the exit code stays empty on purpose - the
        # host must keep reporting no-result instead of guessing a code.
        try { $null = $proc.Handle } catch { }
        $timeout = 0
        if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
            $timeout = 1
            # On timeout the whole process tree is killed: the program usually waits for the GPU and never exits
            # by itself, and a wrapper such as cmd.exe killed alone leaves the program it started running, holding
            # the CPU and the output files of the next runs.
            Stop-ProcessTree $proc.Id $start
            [void]$proc.WaitForExit(10000)
        }
        $code = if ($timeout -eq 1) { -1 } else { $proc.ExitCode }
        $seconds = [int][Math]::Ceiling(((Get-Date) - $start).TotalSeconds)
        Emit ('RUN exit={0} timeout={1} seconds={2}' -f $code, $timeout, $seconds)
        $proc.Dispose()
    }
    Write-TokenLine 'after'
}
# The host copies back the logs listed here: no line when the directory has no such file.
foreach ($log in @(Get-ChildItem -LiteralPath $LogDir -Filter '@PATTERN@' -ErrorAction SilentlyContinue)) {
    Emit ('GUESTLOG {0}' -f $log.FullName)
}
'@

$InventoryScriptTemplate = @'
# inventory.ps1: list the display adapters, the display class devices and the host driver store directories.
# Generated by tools\virt\run-in-guest.ps1 -Inventory on the host: change that template together with this text.
# One value per line, prefixed ADAPTER, PNP or DRIVERSTORE; a section with no data prints "<prefix> none".
# Error texts of the system are not read: they depend on the system language.
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
$ErrorActionPreference = 'SilentlyContinue'
$count = 0
foreach ($a in @(Get-CimInstance -ClassName Win32_VideoController)) {
    $count++
    Write-Output ('ADAPTER name={0} status={1} driverversion={2}' -f $a.Name, $a.Status, $a.DriverVersion)
}
if ($count -eq 0) { Write-Output 'ADAPTER none' }
$count = 0
foreach ($d in @(Get-PnpDevice -Class Display)) {
    $count++
    Write-Output ('PNP status={0} friendlyname={1} instance={2}' -f $d.Status, $d.FriendlyName, $d.InstanceId)
}
if ($count -eq 0) { Write-Output 'PNP none' }
# GPU paravirtualization needs the whole host driver store directory copied here, so only this directory is listed.
$root = Join-Path $env:SystemRoot 'System32\HostDriverStore\FileRepository'
$count = 0
foreach ($d in @(Get-ChildItem -LiteralPath $root -Directory)) {
    $count++
    Write-Output ('DRIVERSTORE dir={0}' -f $d.Name)
}
if ($count -eq 0) { Write-Output 'DRIVERSTORE none' }
# The loader DLLs the user-mode drivers need: presence and file version decide whether the host
# copies a loader into the guest. Always three lines, version is - when the file is missing.
foreach ($n in @('vulkan-1.dll', 'opengl32.dll', 'OpenCL.dll')) {
    $present = 0
    $version = '-'
    $f = Get-Item -LiteralPath (Join-Path $env:SystemRoot ('System32\' + $n)) -ErrorAction SilentlyContinue
    if ($null -ne $f) {
        $present = 1
        $v = "$($f.VersionInfo.FileVersion)".Trim()
        if ($v -ne '') { $version = $v }
    }
    Write-Output ('LOADER name={0} present={1} version={2}' -f $n, $present, $version)
}
'@

# ---- 纯函数：来宾脚本的行 ---------------------------------------------------------------------------------------------
function New-RunScript($Config) {
    $exe = "$GuestWorkDir\$($Config.ProbeName)"
    # 没有参数时连 -ArgumentList 一起省掉：给 Start-Process 传空参数列表等于传一个空串参数。
    $argList = if ($Config.ProbeArgs) { ' -ArgumentList $ExeArgs' } else { '' }
    $limited = if ($Config.Limited) { '$true' } else { '$false' }
    $text = $RunScriptTemplate
    $text = $text.Replace('@LIMITED@', $limited)
    $text = $text.Replace('@LABEL@', (ConvertTo-ScriptLiteral $LimitedLabel))
    $text = $text.Replace('@OUTDIR@', (ConvertTo-ScriptLiteral $GuestWorkDir))
    $text = $text.Replace('@LOGDIR@', (ConvertTo-ScriptLiteral $GuestLogDir))
    $text = $text.Replace('@EXE@', (ConvertTo-ScriptLiteral $exe))
    $text = $text.Replace('@ARGS@', (ConvertTo-ScriptLiteral $Config.ProbeArgs))
    $text = $text.Replace('@TIMEOUT@', "$($Config.TimeoutSec)")
    $text = $text.Replace('@PATTERN@', (ConvertTo-ScriptLiteral $LogPattern))
    $text = $text.Replace('@ARGUMENTLIST@', $argList)
    # 两段插入的文本最后插：其余记号换完再插，插入文本里的字符不会被当成记号。C# 正文只在 -Limited 时
    # 写进脚本（-DryRun 打出的就是来宾里编译的那一份）；不带 -Limited 时那个这里字符串是空的。
    $csharp = if ($Config.Limited) { $GuestLimitedTypeTemplate.Trim() } else { '' }
    $text = $text.Replace('@CSHARPEND@', "'@")
    $text = $text.Replace('@CSHARP@', $csharp)
    $text = $text.Replace('@FUNCTIONS@', $GuestFunctionsTemplate.TrimEnd())
    @($text -split "`r?`n")
}
function New-InventoryScript() { @($InventoryScriptTemplate -split "`r?`n") }

# ---- 来宾操作：真的 PowerShell Direct，或自测注入的假实现 -------------------------------------------------------------
# 三种动作：Script 把宿主上的脚本文件送到来宾里执行并取回输出行，Put 把宿主文件拷进来宾，
# Get 从来宾拷回宿主。真实实现是 Hyper-V 模块的 PowerShell Direct 会话：
# New-PSSession -VMName、Copy-Item -ToSession / -FromSession、Invoke-Command -FilePath。
function Get-GuestSession {
    # 自测：假实现按样例作答，没有真的会话。
    if ($DirectCommand) { return $null }
    if ($null -ne $script:GuestSession) { return $script:GuestSession }
    try {
        Import-Module -Name Hyper-V -ErrorAction Stop
    } catch {
        Stop-Step "hyper-v module unavailable $(Format-Reason $_)"
    }
    if ($GuestPassword -eq '') {
        $storedPassword = Read-GuestPassword
        if ($storedPassword) { $GuestPassword = $storedPassword }
        else {
            Stop-Step "no guest password (set -GuestPassword or create the guest with tools\virt\new-guest-vm.ps1; expected $(Get-GuestPasswordPath))"
        }
    }
    # 建会话也有上限：来宾刚出心跳时 PowerShell Direct 服务可能还在启动，短时间内遇到瞬态连接失败重试至多 60 秒；
    # 建在持久 Runspace 里，不销毁 Runspace，会话保持 Opened 供后续步骤复用。
    $out = Invoke-GuestBounded 'session' {
        param($vmName, $account, $password)
        $deadline = (Get-Date).AddSeconds(60)
        $lastErr = ''
        while ($true) {
            try {
                $cred = [pscredential]::new($account, (ConvertTo-SecureString $password -AsPlainText -Force))
                return (New-PSSession -VMName $vmName -Credential $cred -ErrorAction Stop)
            } catch {
                $ex = $_.Exception
                $inner = if ($null -ne $ex.InnerException) { "$($ex.InnerException.Message)" } else { '-' }
                $inner = (($inner -replace '\s+', ' ').Trim() -replace '[^ -~]', '?')
                if ($inner.Length -gt 200) { $inner = $inner.Substring(0, 200) }
                $fq = ("$($_.FullyQualifiedErrorId)" -replace '\s+', ' ').Trim() -replace '[^ -~]', '?'
                $lastErr = "[rk-error] type=$($ex.GetType().Name) hresult=0x$($ex.HResult.ToString('x8')) fq=$fq inner=$inner"
                if ((Get-Date) -ge $deadline) { return $lastErr }
                Start-Sleep -Seconds 3
            }
        }
    } @($VmName, $GuestAccount, $GuestPassword) $script:GuestWaitSec
    $session = @($out | Where-Object { $_ -isnot [string] }) | Select-Object -First 1
    if ($null -eq $session) { Stop-Step 'session type=null hresult=0x00000000' }
    # 会话的状态当场核一次：这一条把"作业里建成的会话在宿主这一侧用不了"直接报在第 3 步，
    # 不让它变成后面某一步的会话异常。
    if ("$($session.State)" -ne 'Opened') { Stop-Step "session state=$($session.State) expected=Opened" }
    $script:GuestSession = $session
    $script:GuestSession
}
# 会话用完就关：来宾连不上时后面的步骤全都没意义，留着会话只会让下一次运行也用到坏的会话。
function Close-GuestSession {
    if ($null -ne $script:GuestSession) {
        try {
            $null = Invoke-GuestBounded 'close-session' {
                param($s)
                try { Remove-PSSession -Session $s -ErrorAction SilentlyContinue } catch { }
            } @($script:GuestSession) 15
        } catch { }
        $script:GuestSession = $null
    }
    Close-GuestRunspace
}
function Invoke-DirectAction {
    param([string]$Action, [string]$ScriptFile = '', [string]$Source = '', [string]$Destination = '')
    # 自测：假实现按同样的参数走一遍，输出与退出码与真的 PowerShell Direct 同形。
    # 假实现在子进程里跑：它的等待有上限，超时按整棵进程树结束，结束时留下什么也能在宿主上看出来。
    if ($DirectCommand) {
        $r = Invoke-ProcessBounded $script:PwshExe @('-NoProfile', '-File', $DirectCommand,
            '-Action', $Action, '-VmName', $VmName, '-ScriptFile', $ScriptFile, '-Source', $Source,
            '-Destination', $Destination) $script:GuestWaitSec
        if ($r.TimedOut) {
            Out-Line "INFO guest-timeout action=$Action timeout=$($script:GuestWaitSec)s tree-killed exited=$([int]$r.Exited)"
            Stop-Step "$Action timeout=$($script:GuestWaitSec)s"
        }
        if ($r.ExitCode -ne 0) { Stop-Step "$Action exit=$($r.ExitCode)" }
        return $r.Lines
    }
    $session = Get-GuestSession
    switch ($Action) {
        # -FilePath 读宿主上的脚本文件在会话里执行：来宾里不留脚本副本，免得与宿主的版本不一致。
        'Script' {
            return @(Invoke-GuestBounded 'Script' {
                    param($s, $file)
                    try {
                        @(Invoke-Command -Session $s -FilePath $file -ErrorAction Stop | ForEach-Object { "$_" })
                    } catch {
                        "[rk-error] type=$($_.Exception.GetType().Name) hresult=0x$($_.Exception.HResult.ToString('x8'))"
                    }
                } @($session, $ScriptFile) $script:GuestWaitSec)
        }
        # 来宾侧建目录：全新来宾上没有 C:\rktest，先建它，后面的拷入才有落脚处。
        'Mkdir' {
            return @(Invoke-GuestBounded 'Mkdir' {
                    param($s, $path)
                    try {
                        @(Invoke-Command -Session $s -ArgumentList $path -ErrorAction Stop -ScriptBlock {
                                param($p)
                                New-Item -ItemType Directory -Force -Path $p | Out-Null
                            } | ForEach-Object { "$_" })
                    } catch {
                        "[rk-error] type=$($_.Exception.GetType().Name) hresult=0x$($_.Exception.HResult.ToString('x8'))"
                    }
                } @($session, $Source) $script:GuestWaitSec)
        }
        # 源路径一律按字面处理：文件名里的 [ ] 与 * 不当通配符。
        'Put' {
            $null = Invoke-GuestBounded 'Put' {
                param($s, $src, $dst)
                try {
                    Copy-Item -LiteralPath $src -Destination $dst -ToSession $s -ErrorAction Stop
                    'ok'
                } catch {
                    "[rk-error] type=$($_.Exception.GetType().Name) hresult=0x$($_.Exception.HResult.ToString('x8'))"
                }
            } @($session, $Source, $Destination) $script:GuestWaitSec
            return @()
        }
        # 取回失败不在这里抛：文件是否存在由调用方核对并给出带路径的 FAIL 行。
        'Get' {
            $null = Invoke-GuestBounded 'Get' {
                param($s, $src, $dst)
                try {
                    Copy-Item -FromSession $s -LiteralPath $src -Destination $dst -ErrorAction SilentlyContinue
                    'ok'
                } catch {
                    'ok'                        # 取回失败留给调用方按文件在不在核对
                }
            } @($session, $Source, $Destination) $script:GuestWaitSec
            return @()
        }
    }
}
# 每条来宾日志单独取回：一个文件打不开时只影响这一条，失败原因留给 INFO 行。
# 来宾列的是 C:\rock5t\tmp 里的全部日志，其中有别的进程正在写的文件；它们拷不回时不算"缺文件"。
# 失败时删掉目标位置上的半截文件：clean-log 已删过旧文件，留下的一定是这一次写了一半的，
# 不删会被当成取回成功。
function Copy-GuestLog([string]$GuestPath, [string]$OutDir) {
    $dest = Join-Path $OutDir (Split-Path -Leaf $GuestPath)
    if ($DirectCommand) {
        $r = Invoke-ProcessBounded $script:PwshExe @('-NoProfile', '-File', $DirectCommand,
            '-Action', 'Get', '-VmName', $VmName, '-ScriptFile', '', '-Source', $GuestPath,
            '-Destination', "$OutDir\") $script:GuestWaitSec
        if ($r.TimedOut) {
            Out-Line "INFO guest-timeout action=Get timeout=$($script:GuestWaitSec)s tree-killed exited=$([int]$r.Exited)"
            if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Force -ErrorAction SilentlyContinue }
            return [pscustomobject]@{ Ok = $false; Reason = "timeout=$($script:GuestWaitSec)s" }
        }
        if ($r.ExitCode -ne 0) {
            if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Force -ErrorAction SilentlyContinue }
            return [pscustomobject]@{ Ok = $false; Reason = "Copy-Item exit=$($r.ExitCode)" }
        }
        if (-not (Test-Path -LiteralPath $dest)) { return [pscustomobject]@{ Ok = $false; Reason = 'file not written' } }
        return [pscustomobject]@{ Ok = $true; Reason = '' }
    }
    try {
        # 拷不回来不算失败，只把原因（异常类型与 HRESULT）带回宿主写 INFO 行；所以这条作业用
        # "[rk-fail]" 而不是 Invoke-GuestBounded 会转成 FAIL 的 "[rk-error]"。
        $out = Invoke-GuestBounded 'Get-log' {
            param($s, $src, $dst)
            try {
                Copy-Item -FromSession $s -LiteralPath $src -Destination $dst -ErrorAction Stop
                'ok'
            } catch {
                '[rk-fail] type=' + $_.Exception.GetType().Name + ' hresult=0x' + $_.Exception.HResult.ToString('x8')
            }
        } @((Get-GuestSession), $GuestPath, "$OutDir\") $script:GuestWaitSec
        $failed = @($out | Where-Object { $_ -is [string] -and $_ -like '[rk-fail]*' })
        if ($failed.Count -gt 0) {
            if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Force -ErrorAction SilentlyContinue }
            return [pscustomobject]@{ Ok = $false; Reason = ("$($failed[0])" -replace '^\[rk-fail\] ', '') }
        }
        if (-not (Test-Path -LiteralPath $dest)) { return [pscustomobject]@{ Ok = $false; Reason = 'file not written' } }
        return [pscustomobject]@{ Ok = $true; Reason = '' }
    } catch {
        if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Force -ErrorAction SilentlyContinue }
        return [pscustomobject]@{ Ok = $false; Reason = (Get-ReasonText $_) }
    }
}

# ---- 计划：命令清单。每一项是 "命令" 或 "写一个文件"，执行时按顺序走 ----
function New-CmdStep([string]$Name, [string]$Text, [scriptblock]$Run, $Data = $null) {
    [pscustomobject]@{ Name = $Name; Kind = 'cmd'; Text = $Text; Path = ''; Content = @(); Run = $Run; Data = $Data }
}
function New-FileStep([string]$Name, [string]$Path, [string[]]$Content) {
    [pscustomobject]@{ Name = $Name; Kind = 'file'; Text = ''; Path = $Path; Content = @($Content); Run = $null; Data = $null }
}
# 两种模式共用的三步：建输出目录、写来宾脚本、开会话。
function New-OutDirStep($Config) {
    New-CmdStep 'out-dir' "New-Item -ItemType Directory -Force -Path $($Config.OutDir)" {
        param($c, $s, $step)
        New-Item -ItemType Directory -Force -Path $c.OutDir -ErrorAction Stop | Out-Null
    }
}
function New-SessionStep {
    New-CmdStep 'session' "New-PSSession -VMName $VmName -Credential $GuestAccount" {
        param($c, $s, $step)
        [void](Get-GuestSession)
    }
}
# 关闭会话这一步放进计划里：-DryRun 时也要打出来，真实运行时排在取回文件之后。
function New-CloseStep {
    New-CmdStep 'close-session' 'Remove-PSSession -Session <session>' {
        param($c, $s, $step)
        Close-GuestSession
    }
}
# 来宾工作目录：全新来宾上没有 C:\rktest，第一条拷入就落不下去。来宾脚本里也建一次（-Force 幂等），
# 两处都不依赖对方：脚本可以单独跑，拷入也可以单独看。
function New-GuestDirStep {
    New-CmdStep 'guest-dir' "Invoke-Command -Session <session> -ScriptBlock { New-Item -ItemType Directory -Force -Path $GuestWorkDir }" {
        param($c, $s, $step)
        Invoke-DirectAction -Action 'Mkdir' -Source $GuestWorkDir | Out-Null
    }
}
# 上一次同名运行留在输出目录里的取回文件先删掉：这次取回失败时，旧文件不该被当成本次结果。
# 固定名字按字面删，日志按通配符删（个数只有上一次留下才知道）。
function New-CleanOutStep($Config) {
    $paths = @(@($StdoutName, $StderrName) | ForEach-Object { Join-Path $Config.OutDir $_ })
    New-CmdStep 'clean-out' "Remove-Item -Force -ErrorAction SilentlyContinue -LiteralPath $($paths -join ',')" {
        param($c, $s, $step)
        foreach ($path in @($step.Data)) {
            if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
        }
    } -Data $paths
}
function New-CleanLogStep($Config) {
    New-CmdStep 'clean-log' "Remove-Item -Force -ErrorAction SilentlyContinue -Path $($Config.OutDir)\$LogPattern" {
        param($c, $s, $step)
        foreach ($file in @(Get-ChildItem -LiteralPath $c.OutDir -Filter $LogPattern -File -ErrorAction SilentlyContinue)) {
            Remove-Item -LiteralPath $file.FullName -Force
        }
    }
}
function New-InventoryPlan($Config) {
    $scriptPath = Join-Path $Config.OutDir $InventoryScriptName
    @(
        New-OutDirStep $Config
        New-FileStep 'write-script' $scriptPath (New-InventoryScript)
        New-SessionStep
        New-CmdStep 'inventory' "Invoke-Command -Session <session> -FilePath $scriptPath" {
            param($c, $s, $step)
            $s.GuestLines = @(Invoke-DirectAction -Action 'Script' -ScriptFile $step.Data)
        } -Data $scriptPath
        New-CloseStep
    )
}
function New-RunPlan($Config) {
    $scriptPath = Join-Path $Config.OutDir $RunScriptName
    $copyIn = @($Config.CopyIn)
    $steps = [Collections.Generic.List[object]]::new()
    $steps.Add((New-OutDirStep $Config))
    $steps.Add((New-FileStep 'write-script' $scriptPath (New-RunScript $Config)))
    $steps.Add((New-SessionStep))
    $steps.Add((New-GuestDirStep))
    $steps.Add((New-CleanOutStep $Config))
    $steps.Add((New-CleanLogStep $Config))
    foreach ($file in $copyIn) {
        # 每个文件一项，文件路径放在 Data 里：脚本块循环结束后再看循环变量只会拿到最后一个取值。
        $steps.Add((New-CmdStep 'copy-in' "Copy-Item -LiteralPath $file -Destination $GuestWorkDir\ -ToSession <session> -ErrorAction Stop" {
                    param($c, $s, $step)
                    Invoke-DirectAction -Action 'Put' -Source $step.Data -Destination "$GuestWorkDir\" | Out-Null
                } -Data $file))
    }
    $steps.Add((New-CmdStep 'run' "Invoke-Command -Session <session> -FilePath $scriptPath" {
                param($c, $s, $step)
                $s.GuestLines = @(Invoke-DirectAction -Action 'Script' -ScriptFile $step.Data)
            } -Data $scriptPath))
    # 顺序按"先两个固定的输出文件、再日志"：日志个数只有来宾跑完才知道，所以这一步按来宾打的 GUESTLOG
    # 清单逐条拷。每条一条 Copy-Item，一个文件打不开时不影响其它文件；失败原因由调用方写成 INFO。
    # 两个输出文件只在来宾打了 RUN exit= 行（程序起来了）时取：程序没起来时来宾目录里的同名文件只能是
    # 更早一次运行留下的，取回来会被当成这一次的输出。
    foreach ($pair in @(@{ Step = 'get-out'; Name = $StdoutName }, @{ Step = 'get-err'; Name = $StderrName })) {
        $source = "$GuestWorkDir\$($pair.Name)"
        $steps.Add((New-CmdStep $pair.Step "Copy-Item -FromSession <session> -LiteralPath $source -Destination $($Config.OutDir)\ -ErrorAction SilentlyContinue" {
                    param($c, $s, $step)
                    if (-not (Get-RunResult $s.GuestLines).Started) { return }
                    Invoke-DirectAction -Action 'Get' -Source $step.Data -Destination "$($c.OutDir)\" | Out-Null
                } -Data $source))
    }
    # 源路径按字面传：日志文件名里的字符不当通配符。拷不回的说明写在 INFO 行，不计入缺文件。
    $steps.Add((New-CmdStep 'get-log' "Copy-Item -FromSession <session> -LiteralPath <each GUESTLOG path> -Destination $($Config.OutDir)\ -ErrorAction Stop" {
                param($c, $s, $step)
                foreach ($log in @((Get-RunResult $s.GuestLines).Logs)) {
                    $r = Copy-GuestLog $log $c.OutDir
                    if (-not $r.Ok) { $s.LogFailures[$log] = $r.Reason }
                }
            }))
    $steps.Add((New-CloseStep))
    $steps.ToArray()
}

# ---- 执行一条计划项 ---------------------------------------------------------------------------------------------------
# 文件项先打 FILE 行与内容，再写文件；命令项先打 CMD 行，再执行。$DryRun 时只打不执行。
function Invoke-PlanStep($Step, $Config, $State, [switch]$DryRun) {
    if ($Step.Kind -eq 'file') {
        Out-Line "FILE $($Step.Path)"
        foreach ($line in $Step.Content) { Out-Line "| $line" }
        Out-Line 'END FILE'
        if ($DryRun) { return }
        $dir = Split-Path -Parent $Step.Path
        if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
        [IO.File]::WriteAllLines($Step.Path, [string[]]$Step.Content, $Utf8NoBom)
        return
    }
    Out-Line "CMD $($Step.Text)"
    if ($DryRun) { return }
    & $Step.Run $Config $State $Step
}

# ---- 来宾里的一行结果 -------------------------------------------------------------------------------------------------
# RUN 行有三种：正常跑完的 exit=、起不来时的 start-failed、以及 GUESTLOG 给出的日志路径。
# 限时结束进程树时另有 RUN kill / kill-failed / left 各一行一个进程，末了一行 RUN tree killed=<n> left=<n>；
# 宿主只取 left 的名单与条数，其余照原样转打。
# 令牌行 RUN token when=before|after 只取 before 的 elevated；-Limited 起不来程序时是 RUN limited-start-failed，
# 行里是失败的那一步与 Win32 错误码，宿主原样报出。来宾删不掉上一次的输出文件时是 RUN clean-failed。
# Started：有一行 RUN exit=（取值为空也算），说明程序起来了，两个输出文件是这一次写的。
function Get-RunResult([string[]]$Lines) {
    $r = [pscustomobject]@{ Ok = $false; Exit = 0; Timeout = 0; Seconds = 0; StartFailed = ''; Logs = @(); Left = @(); TreeLeft = 0
        LimitedFailed = ''; Elevated = ''; CleanFailed = ''; Started = $false
    }
    $logs = [Collections.Generic.List[string]]::new()
    $left = [Collections.Generic.List[string]]::new()
    foreach ($line in @($Lines)) {
        $text = "$line".Trim()
        if ($text -match '^RUN left name=(.+) pid=(\d+)$') { $left.Add("$($Matches[1]):$($Matches[2])"); continue }
        if ($text -match '^RUN tree killed=\d+ left=(\d+)$') { $r.TreeLeft = [int]$Matches[1]; continue }
        if ($text -match '^RUN token when=before integrity=\S+ rid=\S+ elevated=([01-])$') { $r.Elevated = $Matches[1]; continue }
        if ($text -match '^RUN limited-start-failed (.+)$') { $r.LimitedFailed = $Matches[1]; continue }
        if ($text -match '^RUN clean-failed (.+)$') { $r.CleanFailed = $Matches[1]; continue }
        if ($text -match '^RUN start-failed type=(\S+)$') { $r.StartFailed = $Matches[1]; $r.Ok = $true; continue }
        if ($text -match '^RUN exit=') { $r.Started = $true }
        if ($text -match '^RUN exit=(-?\d+) timeout=([01]) seconds=(\d+)$') {
            $r.Exit = [int]$Matches[1]
            $r.Timeout = [int]$Matches[2]
            $r.Seconds = [int]$Matches[3]
            $r.Ok = $true
            continue
        }
        if ($text -match '^GUESTLOG (.+)$') { $logs.Add($Matches[1]); continue }
    }
    $r.Logs = $logs.ToArray()
    $r.Left = $left.ToArray()
    # 汇总行缺了（来宾脚本中途出错）时按 left 行的条数算，留下的进程不能因为少一行就被当成 0。
    if ($r.TreeLeft -lt $r.Left.Count) { $r.TreeLeft = $r.Left.Count }
    $r
}
# 统计来宾输出里某一段的条数：不把 "<前缀> none" 当成一条。
function Get-PrefixCount([string[]]$Lines, [string]$Pattern) {
    @(@($Lines) | Where-Object { "$_".Trim() -match $Pattern }).Count
}

# ---- 两个模式 ---------------------------------------------------------------------------------------------------------
function Invoke-InventoryStage($Config, [switch]$DryRun) {
    $state = @{ GuestLines = @() }
    $scriptPath = Join-Path $Config.OutDir $InventoryScriptName
    $row = 0
    try {
        foreach ($step in (New-InventoryPlan $Config)) {
            $row++
            Invoke-PlanStep $step $Config $state -DryRun:$DryRun
        }
    } catch {
        Fail "inventory-step$row" (Get-ReasonText $_)
    } finally {
        if (-not $DryRun) { Close-GuestSession }
    }
    if ($DryRun) { Out-Line 'DONE inventory dry-run'; return }
    $lines = @($state.GuestLines)
    if ($lines.Count -eq 0) { Fail 'inventory' 'no-output from guest' }
    foreach ($line in $lines) { Out-Line "GUEST $(ConvertTo-Ascii $line)" }
    $adapters = Get-PrefixCount $lines '^ADAPTER name='
    $pnp = Get-PrefixCount $lines '^PNP status='
    $store = Get-PrefixCount $lines '^DRIVERSTORE dir='
    Out-Line "OUTFILE $scriptPath"
    Out-Line "DONE inventory adapters=$adapters pnp=$pnp driverstore=$store"
    Out-Line "RESULT inventory adapters=$adapters pnp=$pnp driverstore=$store"
}
function Invoke-RunStage($Config, [switch]$DryRun) {
    $state = @{ GuestLines = @(); LogFailures = @{} }
    $scriptPath = Join-Path $Config.OutDir $RunScriptName
    $row = 0
    try {
        foreach ($step in (New-RunPlan $Config)) {
            $row++
            Invoke-PlanStep $step $Config $state -DryRun:$DryRun
        }
    } catch {
        Fail "run-step$row" (Get-ReasonText $_)
    } finally {
        # 中途失败时也要把会话关掉：留着它，下一次运行会拿到一个不响应的会话。
        if (-not $DryRun) { Close-GuestSession }
    }
    if ($DryRun) { Out-Line "DONE run name=$($Config.Name) dry-run"; return }

    $result = Get-RunResult $state.GuestLines
    # 来宾打的每一行原样转成 ASCII 再打：判据要能从日志里对上，中文经 ssh 传回会乱码。
    foreach ($line in @($state.GuestLines)) { Out-Line "GUEST $(ConvertTo-Ascii $line)" }
    # 程序在来宾里起不来时先报这一条：两个输出文件本来就不会有，报"取不到文件"会盖掉真正的原因。
    if ($result.StartFailed) { Fail 'run' "start-failed type=$($result.StartFailed)" }
    # -Limited 没把程序起来：行里带失败的那一步（C# 编译或某个 Win32 函数）与错误码，原样报出。
    if ($result.LimitedFailed) { Fail 'run' "limited-start-failed $($result.LimitedFailed)" }
    # 来宾删不掉上一次的输出文件，程序没有起：行里是那个文件的来宾路径。
    if ($result.CleanFailed) { Fail 'run' "clean-failed $($result.CleanFailed)" }
    if (-not $result.Ok) { Fail 'run' 'no-result from guest' }
    # 取回的文件逐个核对：先给已取回的每个打 OUTFILE，缺的记下来，全部核对完再报一条 FAIL。
    # 来宾列的日志拷不回时打 INFO 并写原因，不算缺文件：日志目录里还有别的进程正在写的文件。
    $got = [Collections.Generic.List[string]]::new()
    $missing = [Collections.Generic.List[object]]::new()
    $notCopied = [Collections.Generic.List[object]]::new()
    foreach ($pair in @(@{ Step = 'get-out'; Name = $StdoutName }, @{ Step = 'get-err'; Name = $StderrName })) {
        $path = Join-Path $Config.OutDir $pair.Name
        if (Test-Path -LiteralPath $path) { $got.Add($path) } else { $missing.Add([pscustomobject]@{ Step = $pair.Step; Path = $path }) }
    }
    foreach ($log in @($result.Logs)) {
        $path = Join-Path $Config.OutDir (Split-Path -Leaf $log)
        if (Test-Path -LiteralPath $path) {
            $got.Add($path)
        } else {
            $reason = if ($state.LogFailures.ContainsKey($log)) { $state.LogFailures[$log] } else { 'not attempted' }
            $notCopied.Add([pscustomobject]@{ Path = $path; Reason = $reason })
        }
    }
    foreach ($item in $notCopied) { Out-Line "INFO get-log $($item.Path) not copied: $($item.Reason)" }
    Out-Line "OUTFILE $scriptPath"
    foreach ($path in $got) { Out-Line "OUTFILE $path" }
    # 结束进程树之后还有进程留在来宾里：单独一条 FAIL，列出名字与进程号。它们占着 CPU 与输出文件，
    # 后面几次运行的结果都不可信。限时那次末行仍是 FAIL timeout，所以这一条打在它前面、不退出。
    if ($result.TreeLeft -gt 0) {
        $leftText = "left=$($result.TreeLeft) $(@($result.Left) -join ',')".TrimEnd()
        if ($result.Timeout -ne 1) { Fail 'kill-tree' $leftText }
        Out-Line "FAIL kill-tree $leftText"
    }
    # 限时优先于缺文件：限时那次程序被结束，本来就可能没写文件，先报缺文件会盖掉真正的原因。
    if ($result.Timeout -eq 1) { Fail 'timeout' "$($Config.TimeoutSec)s name=$($Config.Name)" }
    # 要求不提权、令牌却是提权的：这次结果不能当不提权的结果用。令牌行取不到（elevated=-）时不判。
    if ($Config.Limited -and $result.Elevated -eq '1') { Fail 'limited' 'token elevated=1' }
    # 缺文件报一条：步骤名取第一个缺的文件的步骤，行里列出全部缺的路径。
    if ($missing.Count -gt 0) {
        Fail $missing[0].Step ('missing ' + (@($missing | ForEach-Object { $_.Path }) -join ', '))
    }
    Out-Line "DONE run name=$($Config.Name) exit=$($result.Exit) seconds=$($result.Seconds)"
    Out-Line "RESULT exit=$($result.Exit)"
}

# ---- 主流程 -----------------------------------------------------------------------------------------------------------
if (-not [IO.Path]::IsPathRooted($OutDir)) { Fail 'usage' "OutDir must be an absolute path: $OutDir" }
if ($TimeoutSec -le 0) { Fail 'usage' "TimeoutSec must be positive: $TimeoutSec" }
if ($GuestTimeoutSec -lt 0) { Fail 'usage' "GuestTimeoutSec must not be negative: $GuestTimeoutSec" }
if ($Inventory -and ($Name -or $Probe)) { Fail 'usage' 'give either -Inventory or -Name, not both' }
if ($Inventory -and $Limited) { Fail 'usage' '-Limited goes with -Name, not with -Inventory' }
if (-not $Inventory -and -not $Name) { Fail 'usage' 'give -Inventory or -Name with -Probe' }
# 宿主侧每一处等来宾的上限：-GuestTimeoutSec 给了就用它，否则按来宾脚本的限时加余量算。
# 这条值比来宾脚本里的限时大，程序在来宾里跑到限时那次宿主也与来宾脚本自己的限时一致。
$script:GuestWaitSec = if ($GuestTimeoutSec -gt 0) { $GuestTimeoutSec } else { $TimeoutSec + $GuestWaitSlackSec }

if ($Inventory) {
    $out = Join-Path $OutDir $InventoryName
    Out-Line "MODE inventory out=$out"
    Out-Line "INFO guest-wait limit=$($script:GuestWaitSec)s"
    $config = [ordered]@{ Name = $InventoryName; OutDir = $out }
    if ($DryRun) { Out-Line 'INFO dry-run: no command runs, no file is written, no guest is contacted' }
    if ($DryRun) { Out-Line 'INFO <session> stands for the live PowerShell Direct session' }
    Invoke-InventoryStage $config -DryRun:$DryRun
    exit 0
}

if (-not $Probe) { Fail 'usage' '-Probe is required with -Name' }
if (-not [IO.Path]::IsPathRooted($Probe)) { Fail 'usage' "Probe must be an absolute path: $Probe" }
if ($Name -notmatch '^[A-Za-z0-9][A-Za-z0-9._-]*$') { Fail 'usage' "Name must be letters, digits, dot, dash or underscore: $Name" }
$copyIn = @($Probe) + @($Files)
$seen = @{}
foreach ($file in $copyIn) {
    if (-not [IO.Path]::IsPathRooted($file)) { Fail 'usage' "Files must be an absolute path: $file" }
    $leaf = Split-Path -Leaf $file
    # 重名会互相覆盖，来宾里留下哪个文件看拷贝顺序，所以先停下。
    if ($seen.ContainsKey($leaf)) { Fail 'usage' "two input files share the name $leaf" }
    $seen[$leaf] = $true
}
# 程序与附带文件是否存在只在真实运行前核对：电脑上没有这些程序，-DryRun 要能照样跑。
if (-not $DryRun) {
    if (-not (Test-Path -LiteralPath $Probe -PathType Leaf)) { Fail 'probe' "missing $Probe" }
    foreach ($file in @($Files)) {
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { Fail 'files' "missing $file" }
    }
}

$out = Join-Path $OutDir $Name
Out-Line "MODE run name=$Name out=$out"
Out-Line "INFO guest-wait limit=$($script:GuestWaitSec)s"
if ($Limited) { Out-Line "INFO limited: the program runs with a copy of the session token lowered to integrity $LimitedLabel (Medium), not elevated" }
if ($DryRun) { Out-Line 'INFO dry-run: no command runs, no file is written, no guest is contacted' }
if ($DryRun) { Out-Line 'INFO <session> stands for the live PowerShell Direct session' }
$runConfig = [ordered]@{
    Name       = $Name
    OutDir     = $out
    ProbeName  = (Split-Path -Leaf $Probe)
    ProbeArgs  = $ProbeArgs
    TimeoutSec = $TimeoutSec
    CopyIn     = $copyIn
    Limited    = [bool]$Limited
}
Invoke-RunStage $runConfig -DryRun:$DryRun
exit 0
