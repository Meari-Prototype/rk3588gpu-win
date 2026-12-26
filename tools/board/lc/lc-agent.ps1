# lc-agent.ps1：看屏台的开发板一侧。以控制台登录用户的计划任务在会话 1 常驻（pwsh 7），经操作系统事件通知
#   （命名 EventWaitHandle + FileSystemWatcher，带 1 s 兜底超时，取代 150 ms 忙轮询）监听 C:\rock5t\tmp\lc\in\
#   下的两类请求并按文件名顺序执行：
#   1. *.ps1（看屏台 lc.py 与 crit-board.sh 不带 -Wrap 的 s1）：在本进程里点源 env.ps1 后执行，输出写 out\<名>.txt，
#      结束原子写 out\<名>.done（"DONE rc=<0|1> ms=<毫秒>"），并触发对应完成事件。
#   2. *.req.json（lc-agent-run.ps1 -Action run -Wrap 与 -Action batch）：
#      - kind=exec：在代理进程内直接用 System.Diagnostics.Process 启动目标命令/脚本（去掉 Wrap 多一层 pwsh 嵌套），
#        独立注入环境变量与工作目录，输出直写指定 -Out（绝不与其他请求互相覆盖），超时以 Process.Kill($true) 结束
#        整棵进程树并写 BG-TIMEOUT，长步骤期间每 2 s 刷新 alive.txt。
#      - kind=batch：一次往返内顺序执行一批会话 1 步骤，按步声明经 board-agent.ps1 同进程记录内核/UMD 日志偏移
#        （klen/umdmark）、直接起子进程运行并收集每步输出、退出码与日志增量（kjudge/kread-gz/umdlogs），结果原子写
#        out\<reqId>.res.json 与 out\<reqId>.done 并触发完成事件。
#   alive.txt 定期写时刻、会话号、进程号、脚本哈希与 phase（start、ready、step、stop），电脑一侧据此判断代理活着、
#   跑的是不是刚上传的那一份、停在哪一步。agent.log 记启动、摆窗口类型告警、每步/每批结果与退出；超过 1 MB 滚动。
#   报活与日志都写在"做别的事之前"：先把 alive.txt 写出来，再装类型、进循环。理由：以前报活写在装类型之后，
#   装上类型之前的任何一处异常都让代理一声不响地退出，电脑一侧只能报"没有报活"，分不清是没被调度还是起来了又退出。
#   在会话 1 里执行，所以 advcolor.ps1、vkswap、display-mode.ps1 都不必再经计划任务转一次会话。
#   步骤脚本自己要返回得快：要长时间留着的窗口用 Start-Process 起，下一步再 Stop-Process。
#   stop 文件出现时退出。
# 板上环境：电脑一侧按每场把驱动包目录与流程文件的 vars 写进 env-<流程名>.ps1；电脑在触发每个步骤的同一条
#   ssh 里把它复制成 env.ps1（多场次各用各的 vars）。本代理执行每个步骤脚本之前先点源 env.ps1，
#   步骤脚本因此不写包路径。env.ps1 不存在时照旧执行，由步骤脚本自己报缺变量。
# 网页窗口：view.txt 第一行是网页地址（电脑一侧经 ssh 反向转发到开发板的 127.0.0.1），第二行是 Pixio 的显示器
#   标识片段（流程文件或命令行的 view_monitor）。代理约每秒看一次：没有标题含"看屏台"的窗口时，先对网页地址发一次
#   GET，网页通才用 Edge 应用窗口打开它（独立的用户目录，与测试用的 Edge 互不影响，10 s 内不重开）；窗口不在该
#   显示器上、而它在时，把它移到工作区的右下角（宽 28%、高 44%）并置顶。宽度取 28% 是为了不压住叠加平面测试窗口
#   （显示器中央 960×540）。显示器不在（拔了 HDMI）时不动它。view.txt 没有第二行时不摆窗口：电脑一侧在启动时就会
#   拒绝这种配置。
#   网页不通（电脑一侧的 lc.py 已退出、反向转发断了）时关掉本窗口的 Edge，不再重开，之后每 5 s 再看一次，通了再开。
#   理由：view.txt 在 lc.py 退出后仍留在板上，代理又随判据执行器常驻；网页不通时不要每 15 s 关掉再开一次 Edge，
#   否则每次都抢走前台（标题是出错页的 "127.0.0.1"），截屏切片的整屏场景因此判 SKIP（开发板实测：同一次上板里
#   前台的 msedge 进程号每执行完一个截法换一个）。判定在 Resolve-ViewStep，-SelfTest 逐条核；-SelfTest -ProbeUrl
#   <地址,…> 另把每个地址各探一次。
# 画面：深灰底的文字与按钮，静止；不闪烁。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-SCRPT
param([string]$Root = 'C:\rock5t\tmp\lc', [switch]$SelfTest, [string]$ProbeUrl = '')
$ErrorActionPreference = 'Continue'

# 网页通不通：对地址发一次 GET，2 s 内收到任何 HTTP 回答（含 4xx、5xx）算通。电脑一侧没在跑时，开发板上的
#   127.0.0.1:<端口> 要么拒绝连接，要么由残留的 ssh 转发接受之后立即断开（电脑那头没有人听），两种都不算通。
function Test-ViewPage([string]$Url) {
  $ProgressPreference = 'SilentlyContinue'
  try {
    $null = Invoke-WebRequest -Uri $Url -Method Get -TimeoutSec 2 -UseBasicParsing -NoProxy -ErrorAction Stop
    return $true
  } catch [Microsoft.PowerShell.Commands.HttpResponseException] {
    return $true
  } catch {
    return $false
  }
}

# 找不到标题含"看屏台"的窗口时这一轮做什么。PageUp：网页通不通；Mine：本窗口的 Edge 进程数；SinceLaunch：距上次开窗的秒数。
#   wait      上次开窗不到 10 s（页面还在加载），或本窗口的 Edge 开着、开窗不到 15 s
#   close     网页不通、本窗口的 Edge 还开着：关掉，不再重开
#   idle      网页不通、也没有本窗口的 Edge：什么都不做
#   relaunch  网页通、本窗口的 Edge 开着却没有标题（停在出错页）、开窗已过 15 s：关掉再开
#   launch    网页通、没有本窗口的 Edge：开窗
function Resolve-ViewStep([bool]$PageUp, [int]$Mine, [double]$SinceLaunch) {
  if ($SinceLaunch -lt 10) { return 'wait' }
  if (-not $PageUp) {
    if ($Mine -gt 0) { return 'close' }
    return 'idle'
  }
  if ($Mine -gt 0) {
    if ($SinceLaunch -lt 15) { return 'wait' }
    return 'relaunch'
  }
  return 'launch'
}

# -SelfTest：只核 Resolve-ViewStep（给了 -ProbeUrl 时另把逗号分隔的每个地址各探一次），不建目录、不写报活、不进循环。
if ($SelfTest) {
  $pass = 0
  $fail = 0
  $cases = @(
    @{ Up = $false; Mine = 1; Since = 3600.0; Want = 'close' }      # lc.py 已退出，遗留的出错页窗口要关掉
    @{ Up = $false; Mine = 0; Since = 3600.0; Want = 'idle' }       # 网页不通且没有窗口：不开
    @{ Up = $false; Mine = 2; Since = 12.0; Want = 'close' }
    @{ Up = $false; Mine = 0; Since = 5.0; Want = 'wait' }          # 刚开过：页面还在加载
    @{ Up = $true; Mine = 0; Since = 3600.0; Want = 'launch' }
    @{ Up = $true; Mine = 0; Since = 9.9; Want = 'wait' }
    @{ Up = $true; Mine = 1; Since = 12.0; Want = 'wait' }
    @{ Up = $true; Mine = 1; Since = 15.0; Want = 'relaunch' }      # 网页通了但窗口停在出错页
    @{ Up = $true; Mine = 1; Since = [double]::MaxValue; Want = 'relaunch' }
  )
  foreach ($c in $cases) {
    $got = Resolve-ViewStep $c.Up $c.Mine $c.Since
    $ok = ($got -eq $c.Want)
    if ($ok) { $pass++ } else { $fail++ }
    'VIEW-STEP {0} up={1} mine={2} since={3} want={4} got={5}' -f $(if ($ok) { 'PASS' } else { 'FAIL' }),
      [int]$c.Up, $c.Mine, $c.Since, $c.Want, $got
  }
  foreach ($u in @($ProbeUrl -split ',' | Where-Object { $_ })) { 'VIEW-PROBE url={0} up={1}' -f $u, [int](Test-ViewPage $u) }
  'RESULT pass={0} fail={1}' -f $pass, $fail
  exit $(if ($fail -eq 0) { 0 } else { 1 })
}
$in = Join-Path $Root 'in'
$out = Join-Path $Root 'out'
New-Item -ItemType Directory -Force -Path $in, $out | Out-Null
$alive = Join-Path $Root 'alive.txt'
$stop = Join-Path $Root 'stop'
$envFile = Join-Path $Root 'env.ps1'
$viewFile = Join-Path $Root 'view.txt'
$viewLog = Join-Path $Root 'view.log'
$agentLog = Join-Path $Root 'agent.log'
$edge = 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
Remove-Item -LiteralPath $stop -Force -ErrorAction SilentlyContinue
$sid = (Get-Process -Id $PID).SessionId
# 启动时记下自己的哈希，写进 alive.txt；电脑一侧据此判断板上跑的是不是刚上传的那份脚本。
$agentHash = ''
if ($PSCommandPath) {
  try { $agentHash = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash } catch { $agentHash = '' }
}

# 报活与日志先写：电脑一侧只认 alive.txt（它与 agent.log 是"代理停在哪一步"的唯一见证），所以第一件事就写它。
$script:phase = 'start'
function Write-Alive {
  try {
    Set-Content -LiteralPath $alive -Value ((Get-Date -Format o) + ' session ' + $sid + ' pid ' + $PID + ' agent=' + $agentHash + ' phase ' + $script:phase)
  } catch { }
}
function Write-AgentLog {
  param([string]$Text)
  try {
    if ((Test-Path -LiteralPath $agentLog) -and (Get-Item -LiteralPath $agentLog).Length -gt 1048576) {
      Move-Item -LiteralPath $agentLog -Destination ($agentLog + '.1') -Force
    }
    Add-Content -LiteralPath $agentLog -Value ((Get-Date -Format o) + ' ' + $Text)
  } catch { }
}
Write-AgentLog ('start root=' + $Root + ' session ' + $sid + ' pid ' + $PID + ' agent=' + $agentHash + ' pwsh ' + $PSVersionTable.PSVersion)
Write-Alive

# 摆窗口用的类型：装不上（编译失败、这台机器没有要用的 API）时只记一行，照样执行步骤，只是不摆网页窗口。
# 装在类型之前的异常让代理一声不响退出；这里先把失败写进 alive.txt 再决定退出。
$script:view = $true
try {
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class LcView {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  public struct MONITORINFOEX { public int cbSize; public RECT rcMonitor; public RECT rcWork; public uint dwFlags;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string szDevice; }
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  public struct DISPLAY_DEVICE { public int cb; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceString; public uint StateFlags;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceID;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey; }
  delegate bool EnumWindowsProc(IntPtr h, IntPtr p);
  delegate bool MonitorEnumProc(IntPtr m, IntPtr dc, ref RECT r, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumWindowsProc cb, IntPtr p);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] static extern IntPtr MonitorFromWindow(IntPtr h, uint f);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool GetMonitorInfo(IntPtr m, ref MONITORINFOEX mi);
  [DllImport("user32.dll")] static extern bool EnumDisplayMonitors(IntPtr dc, IntPtr clip, MonitorEnumProc cb, IntPtr p);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplayDevices(string dev, uint i, ref DISPLAY_DEVICE dd, uint f);
  [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int hh, uint f);
  [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  public static void PerMonitorAware() { SetThreadDpiAwarenessContext(new IntPtr(-4)); }
  public static IntPtr FindTitle(string part) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, p) => { if (!IsWindowVisible(h)) return true; var s = new StringBuilder(256); GetWindowText(h, s, 256);
      if (s.ToString().Contains(part)) { found = h; return false; } return true; }, IntPtr.Zero);
    return found;
  }
  static string MonitorId(string device) {
    var dd = new DISPLAY_DEVICE(); dd.cb = Marshal.SizeOf(dd);
    return EnumDisplayDevices(device, 0, ref dd, 0) ? dd.DeviceID : "";
  }
  static MONITORINFOEX Info(IntPtr m) { var mi = new MONITORINFOEX(); mi.cbSize = Marshal.SizeOf(mi); GetMonitorInfo(m, ref mi); return mi; }
  public static string WindowMonitor(IntPtr h) { var mi = Info(MonitorFromWindow(h, 2)); return mi.szDevice + " " + MonitorId(mi.szDevice); }
  // 找监视器标识含 idPart 的显示器，返回它的工作区；没有时返回 null。
  public static RECT? Work(string idPart) {
    RECT? hit = null;
    EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, (IntPtr m, IntPtr dc, ref RECT r, IntPtr p) => {
      var mi = Info(m); if (MonitorId(mi.szDevice).Contains(idPart)) { hit = mi.rcWork; return false; } return true; }, IntPtr.Zero);
    return hit;
  }
  public static void Place(IntPtr h, RECT w) {
    int ww = (w.R - w.L) * 28 / 100, hh = (w.B - w.T) * 44 / 100;
    SetWindowPos(h, new IntPtr(-1), w.R - ww - 8, w.B - hh - 8, ww, hh, 0x0040);
  }
}
'@
[LcView]::PerMonitorAware()
} catch {
  $script:view = $false
  Write-AgentLog ('the window type is not available; steps still run, no window is placed: ' + ($_.Exception.Message -replace '\s+', ' '))
}

# ---- 事件通知（命名 EventWaitHandle + FileSystemWatcher，取代 150 ms 忙轮询） ----
$script:selfPwsh = (Get-Process -Id $PID).Path
function Get-LcKey([string]$Text) {
  [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($Text))).Substring(0, 16).ToLowerInvariant()
}
$rootKey = Get-LcKey ([IO.Path]::GetFullPath($Root).TrimEnd('\', '/').ToLowerInvariant())

function New-LcNamedEvent([string]$BaseName, [string]$Mode = 'AutoReset') {
  $rm = [System.Threading.EventResetMode]$Mode
  foreach ($pref in 'Global\', 'Local\') {
    $evName = $pref + $BaseName
    try {
      $sec = [System.Security.AccessControl.EventWaitHandleSecurity]::new()
      $authSid = [System.Security.Principal.SecurityIdentifier]::new([System.Security.Principal.WellKnownSidType]::AuthenticatedUserSid, $null)
      $rights = [System.Security.AccessControl.EventWaitHandleRights]::Modify -bor [System.Security.AccessControl.EventWaitHandleRights]::Synchronize
      $sec.AddAccessRule([System.Security.AccessControl.EventWaitHandleAccessRule]::new($authSid, $rights, [System.Security.AccessControl.AccessControlType]::Allow))
      $created = $false
      $ev = [System.Threading.EventWaitHandleAcl]::Create($false, $rm, $evName, [ref]$created, $sec)
      return [pscustomobject]@{ Handle = $ev; Name = $evName; Scope = $pref.TrimEnd('\') }
    } catch {
      try {
        $ev = [System.Threading.EventWaitHandle]::new($false, $rm, $evName)
        return [pscustomobject]@{ Handle = $ev; Name = $evName; Scope = $pref.TrimEnd('\') }
      } catch { }
    }
  }
  $null
}

function Set-LcNamedEvent([string]$FullName = '', [string]$BaseName = '') {
  $cands = [Collections.Generic.List[string]]::new()
  if ($FullName) { $cands.Add($FullName) }
  if ($BaseName) {
    foreach ($pref in 'Global\', 'Local\') {
      $nm = $pref + $BaseName
      if (-not $cands.Contains($nm)) { $cands.Add($nm) }
    }
  }
  $rights = [System.Security.AccessControl.EventWaitHandleRights]::Modify -bor [System.Security.AccessControl.EventWaitHandleRights]::Synchronize
  foreach ($nm in $cands) {
    $h = $null
    $opened = $false
    try {
      $opened = [System.Threading.EventWaitHandleAcl]::TryOpenExisting($nm, $rights, [ref]$h)
    } catch { $opened = $false }
    if (-not $opened) {
      try { $opened = [System.Threading.EventWaitHandle]::TryOpenExisting($nm, [ref]$h) } catch { $opened = $false }
    }
    if ($opened -and $null -ne $h) {
      try { [void]$h.Set() } catch { } finally { $h.Dispose() }
      return $true
    }
  }
  $false
}

$script:fsWake = $null
try {
  if (-not ('LcFsWake' -as [type])) {
    Add-Type -ReferencedAssemblies @('System.Threading', 'System.IO.FileSystem.Watcher', 'System.ComponentModel.Primitives') -TypeDefinition @'
using System;
using System.IO;
using System.Threading;
public sealed class LcFsWake : IDisposable {
  private readonly AutoResetEvent _wake = new AutoResetEvent(false);
  private FileSystemWatcher _wIn;
  private FileSystemWatcher _wStop;
  public LcFsWake(string rootDir, string inDir) {
    try {
      _wIn = new FileSystemWatcher(inDir);
      _wIn.NotifyFilter = NotifyFilters.FileName | NotifyFilters.CreationTime | NotifyFilters.LastWrite;
      _wIn.Created += OnEv; _wIn.Renamed += OnRen; _wIn.Error += OnErr;
      _wIn.EnableRaisingEvents = true;
    } catch { _wIn = null; }
    try {
      _wStop = new FileSystemWatcher(rootDir, "stop");
      _wStop.NotifyFilter = NotifyFilters.FileName | NotifyFilters.CreationTime | NotifyFilters.LastWrite;
      _wStop.Created += OnEv; _wStop.Renamed += OnRen; _wStop.Changed += OnEv; _wStop.Error += OnErr;
      _wStop.EnableRaisingEvents = true;
    } catch { _wStop = null; }
  }
  private void OnEv(object s, FileSystemEventArgs e) { try { _wake.Set(); } catch { } }
  private void OnRen(object s, RenamedEventArgs e) { try { _wake.Set(); } catch { } }
  private void OnErr(object s, ErrorEventArgs e) { try { _wake.Set(); } catch { } }
  public WaitHandle Handle { get { return _wake; } }
  public void Dispose() {
    if (_wIn != null) { try { _wIn.Dispose(); } catch { } _wIn = null; }
    if (_wStop != null) { try { _wStop.Dispose(); } catch { } _wStop = null; }
    try { _wake.Dispose(); } catch { }
  }
}
'@
  }
  $script:fsWake = [LcFsWake]::new($Root, $in)
} catch {
  $script:fsWake = $null
  Write-AgentLog ('filesystem watcher not available; falling back to named event / short wait: ' + ($_.Exception.Message -replace '\s+', ' '))
}
$script:inEv = New-LcNamedEvent ('rock5t-lc-in-' + $rootKey) 'AutoReset'
Write-AgentLog ('notify inEvent=' + $(if ($script:inEv) { $script:inEv.Name } else { 'none' }) + ' fsw=' + [bool]($null -ne $script:fsWake))

function Write-LcDone([string]$Stem, [string]$Value, [string]$DoneEventName = '') {
  $donePath = Join-Path $out ($Stem + '.done')
  $tmpPath = $donePath + '.tmp'
  try {
    [IO.File]::WriteAllText($tmpPath, ($Value + [Environment]::NewLine), [Text.UTF8Encoding]::new($false))
    Move-Item -LiteralPath $tmpPath -Destination $donePath -Force
  } catch { }
  $base = 'rock5t-lc-done-' + $rootKey + '-' + (Get-LcKey $Stem)
  [void](Set-LcNamedEvent -FullName $DoneEventName -BaseName $base)
}

function Split-ProcTextLines([string]$Text) {
  if (-not $Text) { return [string[]]@() }
  $raw = $Text.Split("`n")
  $n = $raw.Count
  if ($n -gt 0 -and $raw[$n - 1] -ceq '') { $n-- }
  $list = [Collections.Generic.List[string]]::new($n)
  for ($i = 0; $i -lt $n; $i++) {
    $list.Add($raw[$i].TrimEnd("`r"))
  }
  , $list.ToArray()
}

# 直接以 System.Diagnostics.Process 启动目标程序或脚本（去掉 Wrap 多一层 pwsh 嵌套）：
# 独立环境变量注入、工作目录设置、异步抽干 stdout/stderr 防管道死锁、运行中每 2 s 刷新 alive.txt、
# 超时以 Process.Kill($true) + taskkill /T /F 兜底结束整棵进程树，并按契约写 BG-START / BG-END 或 BG-TIMEOUT。
function Invoke-AgentProcess([hashtable]$Step) {
  $exe = if ($Step.ContainsKey('exe') -and $null -ne $Step['exe']) { "$($Step['exe'])" } else { '' }
  $scriptPath = if ($Step.ContainsKey('script') -and $null -ne $Step['script']) { "$($Step['script'])" } else { '' }
  $rawArgs = @(if ($Step.ContainsKey('args') -and $null -ne $Step['args']) { @($Step['args']) } else { @() })
  $workdir = if ($Step.ContainsKey('workdir') -and $null -ne $Step['workdir']) { "$($Step['workdir'])" } else { '' }
  $outPath = if ($Step.ContainsKey('out') -and $null -ne $Step['out']) { "$($Step['out'])" } else { '' }
  $timeoutSec = if ($Step.ContainsKey('timeoutSec') -and [int]$Step['timeoutSec'] -gt 0) { [int]$Step['timeoutSec'] } else { 120 }
  $writeBg = if ($Step.ContainsKey('writeBg')) { [bool]$Step['writeBg'] } else { $true }
  $writeExitLine = if ($Step.ContainsKey('writeExitLine')) { [bool]$Step['writeExitLine'] } else { [bool]$exe }
  $pwshBin = if ($Step.ContainsKey('pwsh') -and "$($Step['pwsh'])" -and (Test-Path -LiteralPath "$($Step['pwsh'])" -PathType Leaf)) { "$($Step['pwsh'])" } else { $script:selfPwsh }

  $launchExe = ''
  $launchArgs = [Collections.Generic.List[string]]::new()
  if ($exe) {
    if ($exe -imatch '\.ps1$') {
      $launchExe = $pwshBin
      foreach ($a in @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $exe)) { $launchArgs.Add($a) }
      foreach ($a in $rawArgs) { $launchArgs.Add("$a") }
    } elseif ($exe -ieq 'pwsh' -or $exe -ieq 'pwsh.exe') {
      $launchExe = $pwshBin
      foreach ($a in $rawArgs) { $launchArgs.Add("$a") }
    } else {
      $launchExe = $exe
      foreach ($a in $rawArgs) { $launchArgs.Add("$a") }
    }
  } elseif ($scriptPath) {
    $launchExe = $pwshBin
    foreach ($a in @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $scriptPath)) { $launchArgs.Add($a) }
    foreach ($a in $rawArgs) { $launchArgs.Add("$a") }
  } else {
    $errLines = [Collections.Generic.List[string]]::new()
    if ($writeBg) { $errLines.Add('BG-START ' + (Get-Date -Format s) + ' session ' + $sid) }
    $errLines.Add('LC-ERROR neither exe nor script was provided')
    if ($writeExitLine) { $errLines.Add('exit=1') }
    if ($writeBg) { $errLines.Add('BG-END exit=1 end ' + (Get-Date -Format s)) }
    if ($outPath) {
      $parentDir = Split-Path $outPath -Parent
      if ($parentDir -and -not (Test-Path -LiteralPath $parentDir)) { New-Item -ItemType Directory -Force -Path $parentDir | Out-Null }
      [IO.File]::WriteAllLines($outPath, [string[]]$errLines.ToArray(), [Text.UTF8Encoding]::new($false))
    }
    return [pscustomobject]@{ ExitCode = 1; TimedOut = $false; KillEnded = $true; Ms = 0; Lines = $errLines.ToArray(); Error = 'missing exe and script' }
  }

  $sw = [Diagnostics.Stopwatch]::StartNew()
  $startIso = Get-Date -Format s
  $psi = [Diagnostics.ProcessStartInfo]::new($launchExe)
  foreach ($a in $launchArgs) { $psi.ArgumentList.Add($a) }
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.RedirectStandardInput = $true
  $psi.UseShellExecute = $false
  # script 只来自 lc-agent-run.ps1 -Wrap，运行的是电脑一侧生成的步骤脚本（board-exec.ps1 的 New-BoardStepScript）：
  # 它把输出编码设成 UTF-8 再写，这里按 UTF-8 解。缺省按本代理控制台的代码页解，中文系统（936）上非 ASCII 的行会坏。
  # exe 一路（合批与 -Wrap 以外）照旧按控制台代码页解：那些程序按控制台代码页写。
  if ($scriptPath) { $psi.StandardOutputEncoding = [Text.UTF8Encoding]::new($false); $psi.StandardErrorEncoding = [Text.UTF8Encoding]::new($false) }
  if ($workdir -and (Test-Path -LiteralPath $workdir -PathType Container)) { $psi.WorkingDirectory = $workdir }
  if ($Step.ContainsKey('env') -and $Step['env'] -is [Collections.IDictionary]) {
    foreach ($ek in $Step['env'].Keys) {
      $psi.Environment["$ek"] = "$($Step['env'][$ek])"
    }
  }

  $lines = [Collections.Generic.List[string]]::new()
  if ($writeBg) { $lines.Add('BG-START ' + $startIso + ' session ' + $sid) }
  $p = $null
  try {
    $p = [Diagnostics.Process]::Start($psi)
  } catch {
    $sw.Stop()
    $msg = ($_.Exception.Message -replace '\s*[\r\n]+\s*', ' ')
    $lines.Add("The term '$launchExe' is not recognized as a name of a cmdlet, function, script file, or executable program. ($msg)")
    if ($writeExitLine) { $lines.Add('exit=1') }
    if ($writeBg) { $lines.Add('BG-END exit=1 end ' + (Get-Date -Format s)) }
    if ($outPath) {
      $parentDir = Split-Path $outPath -Parent
      if ($parentDir -and -not (Test-Path -LiteralPath $parentDir)) { New-Item -ItemType Directory -Force -Path $parentDir | Out-Null }
      [IO.File]::WriteAllLines($outPath, [string[]]$lines.ToArray(), [Text.UTF8Encoding]::new($false))
    }
    return [pscustomobject]@{ ExitCode = 1; TimedOut = $false; KillEnded = $true; Ms = [int]$sw.ElapsedMilliseconds; Lines = $lines.ToArray(); Error = $msg }
  }

  $timedOut = $false
  $killEnded = $true
  $childExit = 1
  try {
    try { $p.StandardInput.Close() } catch { }
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    $limitMs = [long]$timeoutSec * 1000L
    $lastHb = $sw.ElapsedMilliseconds
    $ended = $false
    while ($true) {
      $rem = $limitMs - $sw.ElapsedMilliseconds
      if ($rem -le 0) { break }
      $slice = [int][Math]::Min(1000L, $rem)
      if ($p.WaitForExit($slice)) { $ended = $true; break }
      if ($sw.ElapsedMilliseconds - $lastHb -ge 2000) {
        Write-Alive
        $lastHb = $sw.ElapsedMilliseconds
      }
    }
    if (-not $ended) {
      $timedOut = $true
      try { $p.Kill($true) } catch { }
      try { $null = $p.WaitForExit(3000) } catch { }
      $stillAlive = try { -not $p.HasExited } catch { $false }
      if ($stillAlive) {
        try { $null = & taskkill.exe /T /F /PID $p.Id 2>&1 } catch { }
        try { $null = $p.WaitForExit(2000) } catch { }
      }
      $killEnded = try { [bool]$p.HasExited } catch { $true }
      try { $null = [Threading.Tasks.Task]::WaitAll(@($outTask, $errTask), 2000) } catch { }
      $childExit = 124
    } else {
      try { $null = [Threading.Tasks.Task]::WaitAll(@($outTask, $errTask), 5000) } catch { }
      $childExit = try { [int]$p.ExitCode } catch { 1 }
    }
    $outText = if ($outTask.IsCompletedSuccessfully) { $outTask.Result } else { '' }
    $errText = if ($errTask.IsCompletedSuccessfully) { $errTask.Result } else { '' }
    $outLines = Split-ProcTextLines $outText
    $errLines = Split-ProcTextLines $errText
    if ($writeExitLine) {
      foreach ($l in $outLines) { $lines.Add($l) }
      foreach ($l in $errLines) { $lines.Add($l) }
      if (-not $timedOut) { $lines.Add('exit=' + $childExit) }
    } else {
      foreach ($l in $errLines) { $lines.Add($l) }
      foreach ($l in $outLines) { $lines.Add($l) }
    }
    if ($writeBg) {
      if (-not $timedOut) {
        $bgExit = if ($writeExitLine) { 0 } else { $childExit }
        $lines.Add('BG-END exit=' + $bgExit + ' end ' + (Get-Date -Format s))
      } else {
        $lines.Add('BG-TIMEOUT after ' + $timeoutSec + ' s')
      }
    }
  } finally {
    try { $p.Dispose() } catch { }
  }
  $sw.Stop()
  if ($outPath) {
    $parentDir = Split-Path $outPath -Parent
    if ($parentDir -and -not (Test-Path -LiteralPath $parentDir)) { New-Item -ItemType Directory -Force -Path $parentDir | Out-Null }
    [IO.File]::WriteAllLines($outPath, [string[]]$lines.ToArray(), [Text.UTF8Encoding]::new($false))
  }
  [pscustomobject]@{
    ExitCode  = $childExit
    TimedOut  = $timedOut
    KillEnded = $killEnded
    Ms        = [int]$sw.ElapsedMilliseconds
    Lines     = $lines.ToArray()
    Error     = ''
  }
}

# 在当前代理进程内直接调用 board-agent.ps1（零子进程开销），复用 klen/kread-gz/kjudge/umdmark/umdlogs 协议。
function Invoke-LcBoardAgent([string]$BoardAgent, [string]$Action, [hashtable]$ArgsMap) {
  $outLines = [Collections.Generic.List[string]]::new()
  try {
    $p = @{}
    foreach ($k in $ArgsMap.Keys) { $p[$k] = $ArgsMap[$k] }
    foreach ($item in @(& $BoardAgent $Action @p 2>&1)) {
      if ($null -eq $item) { continue }
      $val = $item.PSObject.BaseObject
      if ($val -is [string]) { $outLines.Add($val) }
      elseif ($val -is [Collections.IEnumerable]) { foreach ($sub in $val) { $outLines.Add("$sub") } }
      else { $outLines.Add("$val") }
    }
  } catch {
    $outLines.Add('ERROR board-agent in-proc failed: ' + ($_.Exception.Message -replace '\s*[\r\n]+\s*', ' '))
  }
  $outLines.ToArray()
}

function Invoke-AgentBatch([hashtable]$Req) {
  $tBatch = [Diagnostics.Stopwatch]::StartNew()
  $ba = if ($Req.ContainsKey('boardAgent') -and "$($Req['boardAgent'])") { "$($Req['boardAgent'])" } else { '' }
  $hasBa = ($ba -and (Test-Path -LiteralPath $ba -PathType Leaf))
  $baBase = @{}
  if ($Req.ContainsKey('workDir') -and "$($Req['workDir'])") { $baBase['WorkDir'] = "$($Req['workDir'])" }
  if ($Req.ContainsKey('kernelLog') -and "$($Req['kernelLog'])") { $baBase['KernelLog'] = "$($Req['kernelLog'])" }
  if ($Req.ContainsKey('umdDir') -and "$($Req['umdDir'])") { $baBase['UmdDir'] = "$($Req['umdDir'])" }
  $faultsLib = if ($Req.ContainsKey('faultsLib') -and "$($Req['faultsLib'])") { "$($Req['faultsLib'])" } else { '' }
  $compressKlog = if ($Req.ContainsKey('compressKlog')) { [bool]$Req['compressKlog'] } else { $true }
  $supportsKjudge = if ($Req.ContainsKey('supportsKjudge')) { [bool]$Req['supportsKjudge'] } else { $true }
  $noKeepHex = $false

  $stepResults = [Collections.Generic.List[object]]::new()
  $steps = @(if ($Req.ContainsKey('steps') -and $null -ne $Req['steps']) { @($Req['steps']) } else { @() })
  foreach ($st in $steps) {
    if ($st -isnot [hashtable]) { continue }
    $stName = if ($st.ContainsKey('name')) { "$($st['name'])" } else { '' }
    $stTag = if ($st.ContainsKey('tag') -and "$($st['tag'])") { "$($st['tag'])" } else { $stName }
    $wantKlog = ($st.ContainsKey('klog') -and [bool]$st['klog'])
    $wantMark = ($wantKlog -or ($st.ContainsKey('wantMark') -and [bool]$st['wantMark']))
    $wantUmd = ($st.ContainsKey('umd') -and [bool]$st['umd'])
    $umdPrefix = if ($st.ContainsKey('umdPrefix') -and "$($st['umdPrefix'])") { "$($st['umdPrefix'])" } else { 'd3d12umd' }
    $keepHex = if ($st.ContainsKey('keepHex') -and "$($st['keepHex'])") { "$($st['keepHex'])" } else { '' }
    $kjudgeSpec = if ($st.ContainsKey('kjudgeSpec') -and $st['kjudgeSpec'] -is [hashtable]) { $st['kjudgeSpec'] } else { $null }

    $kMarkObj = $null
    if ($wantMark -and $hasBa) {
      $klRaw = @(Invoke-LcBoardAgent $ba 'klen' $baBase)
      foreach ($kl in $klRaw) {
        if ("$kl" -match '^KLOG len=(\d+)(?: id=(0x[0-9a-fA-F]*)?)?$') {
          $kMarkObj = [ordered]@{ len = [long]$Matches[1]; id = "$($Matches[2])" }
          break
        }
      }
    }
    if ($wantUmd -and $hasBa) {
      $null = Invoke-LcBoardAgent $ba 'umdmark' ($baBase + @{ Name = $stTag; Prefix = $umdPrefix })
    }

    $pr = Invoke-AgentProcess $st

    $umdLines = $null
    if ($wantUmd -and $hasBa) {
      $umdLines = @(Invoke-LcBoardAgent $ba 'umdlogs' ($baBase + @{ Name = $stTag; Prefix = $umdPrefix }))
    }

    $kjudgeObj = $null
    $klogGz = ''
    $klogLines = $null
    if ($wantKlog -and $hasBa -and $null -ne $kMarkObj) {
      $kBase = @{}
      foreach ($k in $baBase.Keys) { $kBase[$k] = $baBase[$k] }
      $kBase['Off'] = [long]$kMarkObj['len']
      if ("$($kMarkObj['id'])") { $kBase['Id'] = "$($kMarkObj['id'])" }

      $judgedPass = $false
      if ($supportsKjudge -and $null -ne $kjudgeSpec) {
        $specHex = [Convert]::ToHexString([Text.Encoding]::UTF8.GetBytes(($kjudgeSpec | ConvertTo-Json -Depth 6 -Compress))).ToLowerInvariant()
        $kjArgs = @{}
        foreach ($k in $kBase.Keys) { $kjArgs[$k] = $kBase[$k] }
        $kjArgs['SpecHex'] = $specHex
        if ($faultsLib) { $kjArgs['FaultsLib'] = $faultsLib }
        $kjLine = $null
        if ($keepHex -and -not $noKeepHex) {
          $kjRaw = @(Invoke-LcBoardAgent $ba 'kjudge' ($kjArgs + @{ KeepHex = $keepHex }))
          $kjLine = @($kjRaw | Where-Object { "$_" -match '^KJUDGE-JSON ' }) | Select-Object -First 1
        }
        if (-not $kjLine) {
          $kjRaw = @(Invoke-LcBoardAgent $ba 'kjudge' $kjArgs)
          $kjLine = @($kjRaw | Where-Object { "$_" -match '^KJUDGE-JSON ' }) | Select-Object -First 1
          if ($kjLine -and $keepHex) { $noKeepHex = $true }
        }
        if ($kjLine) {
          try {
            $parsed = $kjLine.Substring(12).Trim() | ConvertFrom-Json -AsHashtable -ErrorAction Stop
            if ($parsed['ok'] -and [bool]$parsed['pass'] -and [bool]$parsed['header_ok']) {
              $kjudgeObj = $parsed
              $judgedPass = $true
            }
          } catch { }
        }
      }

      if (-not $judgedPass) {
        $act = if ($compressKlog) { 'kread-gz' } else { 'kread' }
        $krArgs = @{}
        foreach ($k in $kBase.Keys) { $krArgs[$k] = $kBase[$k] }
        $gotKlog = $false
        if ($keepHex -and -not $noKeepHex) {
          $krRaw = @(Invoke-LcBoardAgent $ba $act ($krArgs + @{ KeepHex = $keepHex }))
          if ($compressKlog) {
            $gzL = @($krRaw | Where-Object { "$_" -match '^KLOGR-GZ ' }) | Select-Object -First 1
            if ($gzL) { $klogGz = $gzL.Substring(9).Trim(); $gotKlog = $true }
          } elseif (@($krRaw | Where-Object { "$_" -match '^KLOGR-FILTER ' }).Count) {
            $klogLines = @($krRaw); $gotKlog = $true
          }
          if (-not $gotKlog) { $noKeepHex = $true }
        }
        if (-not $gotKlog) {
          $krRaw = @(Invoke-LcBoardAgent $ba $act $krArgs)
          if ($compressKlog) {
            $gzL = @($krRaw | Where-Object { "$_" -match '^KLOGR-GZ ' }) | Select-Object -First 1
            if ($gzL) { $klogGz = $gzL.Substring(9).Trim() } else { $klogLines = @($krRaw) }
          } else {
            $klogLines = @($krRaw)
          }
        }
      }
    }

    $stepResults.Add([ordered]@{
      name      = $stName
      tag       = $stTag
      exitCode  = [int]$pr.ExitCode
      timedOut  = [bool]$pr.TimedOut
      killEnded = [bool]$pr.KillEnded
      ms        = [int]$pr.Ms
      session   = [int]$sid
      lines     = @($pr.Lines)
      klen      = $kMarkObj
      kjudge    = $kjudgeObj
      klogGz    = $klogGz
      klogLines = $klogLines
      umdLines  = $umdLines
      error     = "$($pr.Error)"
    })
    if ($pr.TimedOut -and -not $pr.KillEnded) { break }
  }
  $tBatch.Stop()
  [ordered]@{
    ok      = $true
    session = [int]$sid
    ms      = [int]$tBatch.ElapsedMilliseconds
    steps   = @($stepResults)
  }
}

$script:phase = 'ready'
Write-Alive

$lastLaunch = [datetime]::MinValue
$lastView = [datetime]::MinValue
$nextProbe = [datetime]::MinValue   # 网页不通之后下一次探的时刻（每 5 s 一次）
$viewDown = $false                  # 网页不通这件事已经记过一行
function Keep-View {
  if (-not $script:view) { return }
  if (-not (Test-Path -LiteralPath $viewFile)) { return }
  $lines = @(Get-Content -LiteralPath $viewFile -ErrorAction SilentlyContinue)
  $url = if ($lines.Count -ge 1) { $lines[0] } else { '' }
  $monitor = if ($lines.Count -ge 2) { $lines[1] } else { '' }
  if (-not $url) { return }
  $h = [LcView]::FindTitle('看屏台')
  if ($h -eq [IntPtr]::Zero) {
    # 窗口还在加载或停在出错页时标题里没有"看屏台"。网页不通就关掉本窗口的 Edge、不再开（见文件头）；
    #   通了而窗口停在出错页时，15 s 后关掉再开，不重复开窗。
    $since = ((Get-Date) - $script:lastLaunch).TotalSeconds
    if ($since -lt 10 -or (Get-Date) -lt $script:nextProbe) { return }
    $up = Test-ViewPage $url
    $mine = @(Get-CimInstance -ClassName Win32_Process -Filter "Name='msedge.exe'" -ErrorAction SilentlyContinue | Where-Object { $_.CommandLine -match 'edge-view' })
    $step = Resolve-ViewStep $up $mine.Count $since
    if ($step -eq 'wait') { return }
    if ($step -eq 'close' -or $step -eq 'idle') {
      $mine | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
      $script:nextProbe = (Get-Date).AddSeconds(5)
      if (-not $script:viewDown) {
        $script:viewDown = $true
        Add-Content -LiteralPath $viewLog -Value ((Get-Date -Format o) + ' page ' + $url + ' does not answer; closed ' + $mine.Count +
          ' page window process(es); no window is opened until it answers')
      }
      return
    }
    if ($step -eq 'relaunch') {
      $mine | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
      Add-Content -LiteralPath $viewLog -Value ((Get-Date -Format o) + ' no page title; restarted the page window')
      Start-Sleep -Milliseconds 500
    }
    $script:viewDown = $false
    $script:lastLaunch = Get-Date
    Start-Process -FilePath $edge -ArgumentList "--app=$url", '--new-window', '--no-first-run', '--no-default-browser-check',
      "--user-data-dir=$Root\edge-view", '--window-size=540,480' | Out-Null
    Add-Content -LiteralPath $viewLog -Value ((Get-Date -Format o) + ' launch ' + $url)
    return
  }
  if (-not $monitor) { return }
  $mon = [LcView]::WindowMonitor($h)
  if ($mon -match ([regex]::Escape($monitor))) { return }
  $w = [LcView]::Work($monitor)
  if ($null -eq $w) { return }
  # PowerShell 把可空结构拆成结构本身或 $null，这里 $w 就是工作区矩形
  [LcView]::Place($h, $w)
  Add-Content -LiteralPath $viewLog -Value ((Get-Date -Format o) + ' moved from ' + $mon + ' to ' + $monitor + ' work ' + $w.L + ',' + $w.T + ',' + $w.R + ',' + $w.B)
}

$waitHandlesList = [Collections.Generic.List[System.Threading.WaitHandle]]::new()
if ($null -ne $script:fsWake) { $waitHandlesList.Add($script:fsWake.Handle) }
if ($null -ne $script:inEv) { $waitHandlesList.Add($script:inEv.Handle) }
$waitHandles = [System.Threading.WaitHandle[]]$waitHandlesList.ToArray()

try {
  while ($true) {
    Write-Alive
    if (Test-Path -LiteralPath $stop) {
      $script:phase = 'stop'
      Write-AgentLog 'stop file seen, exiting'
      Write-Alive
      break
    }
    $handledAny = $false
    $pending = @(Get-ChildItem -LiteralPath $in -File -ErrorAction SilentlyContinue |
      Where-Object { $_.Name -like '*.ps1' -or $_.Name -like '*.req.json' } |
      Sort-Object Name)
    foreach ($f in $pending) {
      $handledAny = $true
      if ($f.Name -like '*.req.json') {
        $stem = $f.Name.Substring(0, $f.Name.Length - 9)
        $t0 = Get-Date
        $rc = 0
        $doneEvName = ''
        $logKind = 'req'
        $logName = $stem
        $extraDone = ''
        try {
          $rawJson = [IO.File]::ReadAllText($f.FullName, [Text.UTF8Encoding]::new($false))
          Remove-Item -LiteralPath $f.FullName -Force -ErrorAction SilentlyContinue
          $req = $rawJson | ConvertFrom-Json -AsHashtable -ErrorAction Stop
          if ($req.ContainsKey('doneEvent') -and "$($req['doneEvent'])") { $doneEvName = "$($req['doneEvent'])" }
          if ($req.ContainsKey('name') -and "$($req['name'])") { $logName = "$($req['name'])" }
          $kind = if ($req.ContainsKey('kind')) { "$($req['kind'])" } else { '' }
          $script:phase = 'step'
          Write-Alive
          if ($kind -ceq 'exec') {
            $logKind = 'exec'
            $pr = Invoke-AgentProcess $req
            $rc = if ($pr.TimedOut) { 124 } else { 0 }
            $extraDone = ' timedout=' + $(if ($pr.TimedOut) { '1' } else { '0' }) + ' exit=' + $pr.ExitCode
          } elseif ($kind -ceq 'batch') {
            $logKind = 'batch'
            $resObj = Invoke-AgentBatch $req
            $resPath = Join-Path $out ($stem + '.res.json')
            $resTmp = $resPath + '.tmp'
            [IO.File]::WriteAllText($resTmp, ($resObj | ConvertTo-Json -Depth 10 -Compress), [Text.UTF8Encoding]::new($false))
            Move-Item -LiteralPath $resTmp -Destination $resPath -Force
            $extraDone = ' steps=' + @($resObj['steps']).Count
          } else {
            throw "unknown request kind '$kind'"
          }
        } catch {
          $rc = 1
          $errMsg = ($_.Exception.Message -replace '\s*[\r\n]+\s*', ' ')
          $resPath = Join-Path $out ($stem + '.res.json')
          $resTmp = $resPath + '.tmp'
          try {
            [IO.File]::WriteAllText($resTmp, (@{ ok = $false; error = $errMsg; steps = @() } | ConvertTo-Json -Compress), [Text.UTF8Encoding]::new($false))
            Move-Item -LiteralPath $resTmp -Destination $resPath -Force
          } catch { }
          Write-AgentLog ('req ' + $logName + ' error: ' + $errMsg)
        }
        $ms = [int]((Get-Date) - $t0).TotalMilliseconds
        Write-LcDone -Stem $stem -Value ('DONE rc=' + $rc + ' ms=' + $ms + $extraDone) -DoneEventName $doneEvName
        Write-AgentLog ($logKind + ' ' + $logName + ' rc=' + $rc + ' ms=' + $ms + $extraDone)
        $script:phase = 'ready'
        Write-Alive
        continue
      }
      # 兼容现有 *.ps1 请求（看屏台 lc.py 与 crit-board.sh 不带 -Wrap 的 s1）
      $n = $f.BaseName
      $o = Join-Path $out ($n + '.txt')
      $t0 = Get-Date
      $rc = 0
      $savedLoc = Get-Location
      # 读输入文件、点源 env.ps1、执行、写 .done 全部在 try 里：任何一处出错都只让这一步失败，
      # 代理继续跑下一步（以前读输入文件失败会让代理退出，电脑一侧只看到"没报活"）。
      try {
        $code = Get-Content -Raw -LiteralPath $f.FullName
        Remove-Item -LiteralPath $f.FullName -Force -ErrorAction SilentlyContinue
        if (Test-Path -LiteralPath $envFile) { $code = ". '$envFile'" + [Environment]::NewLine + $code }
        $script:phase = 'step'
        Write-Alive
        & ([scriptblock]::Create($code)) *>&1 | Out-String -Width 4096 | Set-Content -LiteralPath $o
      } catch {
        $rc = 1
        ('LC-ERROR ' + ($_ | Out-String)) | Add-Content -LiteralPath $o
      } finally {
        try { Set-Location -LiteralPath $savedLoc.Path -ErrorAction SilentlyContinue } catch { }
      }
      $ms = [int]((Get-Date) - $t0).TotalMilliseconds
      Write-LcDone -Stem $n -Value ('DONE rc=' + $rc + ' ms=' + $ms)
      Write-AgentLog ('step ' + $n + ' rc=' + $rc + ' ms=' + $ms)
      $script:phase = 'ready'
      Write-Alive
    }
    if ($handledAny) { continue }
    if (((Get-Date) - $lastView).TotalMilliseconds -ge 1000) {
      $lastView = Get-Date
      try { Keep-View } catch { Add-Content -LiteralPath $viewLog -Value ((Get-Date -Format o) + ' error ' + $_.Exception.Message) }
    }
    if ($waitHandles.Count -gt 0) {
      [void][System.Threading.WaitHandle]::WaitAny($waitHandles, 1000)
    } else {
      Start-Sleep -Milliseconds 150
    }
  }
} finally {
  if ($null -ne $script:fsWake) { try { $script:fsWake.Dispose() } catch { } }
  if ($null -ne $script:inEv) { try { $script:inEv.Handle.Dispose() } catch { } }
}
