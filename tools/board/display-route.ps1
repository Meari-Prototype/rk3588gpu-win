# display-route.ps1：读出两个 HDMI 目标各接哪台显示器，以及驱动这个目标的源、口、桌面窗口与寄存器地址。只读。
#   用途：开发板判据不写死接法，先由这份读数认出 Pixio（报 HDR 的那台），再推出后面步骤与判据要用的目标号、口号、
#   源号、GDI 设备名、显示器序号与寄存器地址。两个 HDMI 口各接哪台显示器不固定。
#   在控制台会话里运行（advcolor、QueryDisplayConfig 与 EnumDisplayMonitors 读的是交互桌面）；只支持 pwsh 7。
#   读数来源，都以子进程运行同目录的脚本（gpudiag 经 [Console]::Out 直接写标准输出，同一进程里取不到）：
#     advcolor.ps1            每个目标的显示器名与 color2 一行（hdrSupported 等）；
#     display-mode.ps1 -Query 每条活动路径的 GDI 设备名与目标号（path[i] gdi=… source=… target=…）；
#     gpudiag.ps1 disp        驱动的每口记录（mpo port<P>: source <S>, … desktop <窗口>）；
#     内核日志                 有活动路径的每个目标最后一条 link info 行（先读轮转出的 .log.1，再读当前文件）；
#     EnumDisplayMonitors     显示器序号（从 1 数，与 d3d11probe 的 -display 同一次序）与左上角坐标。
#   固定的对应（driver/dispout_regs.h 的 RKG_DISP_VRR_TARGET_VP 与 RKG_DISP_VOP2_VP_BASE、dispout_calc.c 的
#   RkgDispLayerWin 一表）：HDMI 目标号就是口号；
#   口 0 = VP2、口 1 = VP1；VP 的 DSP_CTRL 在 0xFDD90C00 + 0x100 × VP；CLUSTER0～3 的窗口块在 0xFDD91000 + 0x200 × n，
#   WIN_CTRL0 在块首，AFBCD_CTRL 在块内 0x6C。
#   输出（英文，一行一条）：
#     ADV target <T>: …                  advcolor 的目标行，加前缀（与判据里其它 adv 步骤同一写法）
#     ADV <T> color2: …                  该目标的 color2 行
#     KLOG <行>                          有活动路径的每个目标最后一条 link info 行，从 disp.vidpn: 起
#     ROUTE target=<T> port=<P> source=<S> vp=<V> gdi=<G> display=<I> pos=<X>,<Y> desktop=<窗口>
#           dsp_ctrl=<地址> win_ctrl0=<地址> afbcd_ctrl=<地址> monitor="<名>"
#                                        每个 HDMI 目标一行（实际在一行里）；取不到的字段写 n/a
#     ROUTE-NOTE <英文说明>             某一项读数取不到的原因
#   用法：pwsh -NoProfile -File C:\rock5t\tmp\display-route.ps1
#   退出码：0 = 至少写出一行 ROUTE；1 = 一行也没有。
# 文档：TST-HLP-SCRPT
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param([string]$Log = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log')
Set-StrictMode -Version 3.0

# advcolor 的输出改写成 ADV 行，并记下每个目标的显示器名。返回 { Lines; Monitor（目标号 → 名） }。
function ConvertTo-RouteAdv([string[]]$Lines) {
  $out = [Collections.Generic.List[string]]::new()
  $mon = @{}
  $cur = -1
  foreach ($l in $Lines) {
    if ($l -match '^target (\d+):') {
      $cur = [int]$Matches[1]
      $out.Add('ADV ' + $l.Trim())
      if ($l -match 'monitor="([^"]*)"') { $mon[$cur] = $Matches[1] }
    } elseif ($l -match '^  color2: ') {
      $out.Add('ADV ' + $cur + ' ' + $l.Trim())
    }
  }
  [pscustomobject]@{ Lines = $out.ToArray(); Monitor = $mon }
}

# 内核日志全文里每个目标最后一条 link info 行（从 disp.vidpn: 起），按目标号排序。只写 Targets 里的目标（现在有
# 活动路径的）：显示器关掉或拔掉之后日志里仍留着它早先的一行，不能拿来认现在接着的显示器。
function Get-RouteLinkInfo([string]$Text, [int[]]$Targets) {
  $last = @{}
  foreach ($m in [regex]::Matches($Text, 'disp\.vidpn: link info: target (\d+) caps [^\r\n]*')) {
    $last[[int]$m.Groups[1].Value] = $m.Value
  }
  foreach ($t in @($last.Keys | Where-Object { $_ -in $Targets } | Sort-Object)) { $last[$t] }
}

# display-mode -Query 的路径行：目标号 → GDI 设备名。
function Get-RouteGdi([string[]]$Lines) {
  $gdi = @{}
  foreach ($l in $Lines) {
    if ($l -match '\bpath\[\d+\] gdi=(\S+) source=\d+ target=(\d+) ') { $gdi[[int]$Matches[2]] = $Matches[1] }
  }
  $gdi
}

# gpudiag disp 的每口记录：口号 → { Source; Desktop }。
function Get-RoutePorts([string[]]$Lines) {
  $ports = @{}
  foreach ($l in $Lines) {
    if ($l -match '^\s*mpo port(\d+): source (\d+), .*\bdesktop ([A-Z]+\d+)') {
      $ports[[int]$Matches[1]] = [pscustomobject]@{ Source = [int]$Matches[2]; Desktop = $Matches[3] }
    }
  }
  $ports
}

# 一个 HDMI 目标的 ROUTE 行。Monitors 是 EnumDisplayMonitors 次序的 { Device; X; Y } 列表。
function Format-RouteLine([int]$Target, [hashtable]$Ports, [hashtable]$Gdi, [object[]]$Monitors, [hashtable]$Names) {
  $na = 'n/a'
  $port = $Target
  $vp = @{ 0 = 2; 1 = 1 }[$port]
  $src = $na; $desk = $na; $win = $na; $afbcd = $na
  if ($Ports.ContainsKey($port)) {
    $src = "$($Ports[$port].Source)"
    $desk = $Ports[$port].Desktop
    if ($desk -match '^CLUSTER([0-3])$') {
      $base = 0xFDD91000 + 0x200 * [int]$Matches[1]
      $win = '0x{0:X8}' -f $base
      $afbcd = '0x{0:X8}' -f ($base + 0x6C)
    }
  }
  $g = if ($Gdi.ContainsKey($Target)) { $Gdi[$Target] } else { $na }
  $disp = $na; $pos = $na
  for ($i = 0; $i -lt @($Monitors).Count; $i++) {
    if ($g -ne $na -and $Monitors[$i].Device -ieq $g) { $disp = "$($i + 1)"; $pos = '{0},{1}' -f $Monitors[$i].X, $Monitors[$i].Y }
  }
  $name = if ($Names.ContainsKey($Target)) { $Names[$Target] } else { $na }
  'ROUTE target={0} port={1} source={2} vp={3} gdi={4} display={5} pos={6} desktop={7} dsp_ctrl={8} win_ctrl0={9} afbcd_ctrl={10} monitor="{11}"' -f
    $Target, $port, $src, $vp, $g, $disp, $pos, $desk, ('0x{0:X8}' -f (0xFDD90C00 + 0x100 * $vp)), $win, $afbcd, $name
}

# 读数汇成 ROUTE 行：只写 HDMI 目标（0 与 1），任一份读数里出现过的都写。
function Get-RouteLines([hashtable]$Ports, [hashtable]$Gdi, [object[]]$Monitors, [hashtable]$Names) {
  $ts = @(@($Ports.Keys) + @($Gdi.Keys) + @($Names.Keys) | Where-Object { $_ -in 0, 1 } | Sort-Object -Unique)
  foreach ($t in $ts) { Format-RouteLine $t $Ports $Gdi $Monitors $Names }
}

# 以子进程运行同目录的脚本，返回它的标准输出与错误输出的各行。
function Invoke-RouteChild([string]$Script, [string[]]$ArgList) {
  $exe = (Get-Process -Id $PID).Path
  @(& $exe -NoProfile -File (Join-Path $PSScriptRoot $Script) @ArgList 2>&1 | ForEach-Object { "$_" })
}

# 按共享读打开（驱动在写，轮转时会改名）；没有文件时返回空串。
function Read-RouteLogText([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return '' }
  $f = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite, Delete')
  try { (New-Object IO.StreamReader($f)).ReadToEnd() } finally { $f.Dispose() }
}

# EnumDisplayMonitors 次序的显示器：{ Device; X; Y }。按每显示器感知取物理坐标，与 d3d11probe 一致。
function Get-RouteMonitors {
  if (-not ('RouteNative' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class RouteNative {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  public struct MONITORINFOEX {
    public int cbSize; public RECT rcMonitor; public RECT rcWork; public uint dwFlags;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string szDevice;
  }
  public delegate bool MonitorEnumProc(IntPtr hMonitor, IntPtr hdc, ref RECT rc, IntPtr data);
  [DllImport("user32.dll")] public static extern bool EnumDisplayMonitors(IntPtr hdc, IntPtr clip, MonitorEnumProc cb, IntPtr data);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool GetMonitorInfo(IntPtr hMonitor, ref MONITORINFOEX mi);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
  // 每一项 "设备名|左|上"，顺序与回调顺序相同；读不到信息的一项设备名为空。
  public static string[] List() {
    var list = new List<string>();
    MonitorEnumProc cb = delegate(IntPtr h, IntPtr dc, ref RECT rc, IntPtr d) {
      var mi = new MONITORINFOEX();
      mi.cbSize = Marshal.SizeOf(typeof(MONITORINFOEX));
      list.Add(GetMonitorInfo(h, ref mi) ? mi.szDevice + "|" + mi.rcMonitor.Left + "|" + mi.rcMonitor.Top : "|0|0");
      return true;
    };
    EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, cb, IntPtr.Zero);
    return list.ToArray();
  }
}
'@
  }
  # -4 = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2；已设过时返回假，不影响读数。
  $null = [RouteNative]::SetProcessDpiAwarenessContext([IntPtr](-4))
  foreach ($e in [RouteNative]::List()) {
    $p = $e.Split('|')
    [pscustomobject]@{ Device = $p[0]; X = [int]$p[1]; Y = [int]$p[2] }
  }
}

# 被单测以 AST 取函数时不运行下面的主体。
if ($MyInvocation.InvocationName -eq '.') { return }

$adv = ConvertTo-RouteAdv (Invoke-RouteChild 'advcolor.ps1' @())
if (-not $adv.Lines.Count) { 'ROUTE-NOTE advcolor.ps1 printed no target line' }
$adv.Lines

$gdi = Get-RouteGdi (Invoke-RouteChild 'display-mode.ps1' @('-Query'))
if (-not $gdi.Count) { 'ROUTE-NOTE display-mode.ps1 -Query printed no path line' }

$text = (Read-RouteLogText "$Log.1") + "`n" + (Read-RouteLogText $Log)
$klog = @(Get-RouteLinkInfo $text ([int[]]@($gdi.Keys)))
if (-not $klog.Count) { "ROUTE-NOTE no 'link info: target' line of a target with an active path in $Log or $Log.1" }
foreach ($l in $klog) { 'KLOG ' + $l }

$ports = Get-RoutePorts (Invoke-RouteChild 'gpudiag.ps1' @('disp'))
if (-not $ports.Count) { 'ROUTE-NOTE gpudiag.ps1 disp printed no mpo port line' }
$mons = @()
try { $mons = @(Get-RouteMonitors) } catch { 'ROUTE-NOTE EnumDisplayMonitors failed: ' + $_.Exception.Message }

$route = @(Get-RouteLines $ports $gdi $mons $adv.Monitor)
$route
if (-not $route.Count) { exit 1 }
exit 0
