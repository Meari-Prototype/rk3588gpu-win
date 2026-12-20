# 开发板画屏辅助：在指定屏幕上开无边框全屏窗口，画一种固定颜色，或固定深灰背景上一列平移的小方块。
# 只依赖 Windows PowerShell + Windows Forms；会话 1 中运行。
#   -Screen primary   = 主屏
#   -Screen secondary = 非主屏；两台显示器时就是第二台（多于一块非主屏时报错退出，避免画错屏）
#   -Screen \\.\DISPLAYn = 按设备名选屏；多台虚拟屏时只有这个写法能选准（屏幕列表在开头打印）
#   -Color RRGGBB     = 整段时间一种颜色，画面不动
#   不给 -Color       = 标记模式：背景固定 404040；32x32 的 909090 方块从上到下每 96 像素一个，排成一列，
#                       整列按时间以 480 像素/秒左右往返平移。整列同一时刻只有一个 x，扫描输出撕裂时截图里
#                       上下两段的方块会左右错开，用来查撕裂
#   -IntervalMs       = 标记模式的重画周期（毫秒，缺省 16，下限 10）；-Seconds = 总时长（缺省 30）
#   -ReadyFile <路径> = 窗口已经以背景色显示在屏上之后（取消 cloak 并等 DWM 合成完这一帧）写这个文件，内容是一行
#                       shown 行。别的进程以它为"盖板已在屏上"的信号：应用验证运行器（vid-apps.ps1）等到它才启动浏览器
# 防光敏性癫痫：不提供整屏轮换颜色的模式。
# 禁止改回任何频闪画面：闪烁会诱发光敏性癫痫，这是安全规则，严重程度高于损坏设备和泄露凭据。
# 规则见 docs/testing/display-safety.md：背景不变，只有边长不超过 64 像素的小方块平滑移动
# 窗口第一次显示时就是背景色，不先显示白底
# 退出码：0 正常；4 选不到屏（没有主屏、没有非主屏、设备名不在场）或 -Screen 写法不认识；5 非主屏多于一块；
#   6 -Color 不是 RRGGBB。选不到屏时只打印屏幕列表，不开窗口。
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Screen = 'primary',
  [string]$Color = '',
  [int]$IntervalMs = 16,
  [int]$Seconds = 30,
  [string]$ReadyFile = ''
)
$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

# 开头打印所有屏幕：名字、是否主屏、位置 / 大小（供人工判读画到了哪块屏）
foreach ($s in [System.Windows.Forms.Screen]::AllScreens) {
  'screen {0} primary={1} bounds=({2},{3}) {4}x{5}' -f $s.DeviceName, $s.Primary, $s.Bounds.X, $s.Bounds.Y, $s.Bounds.Width, $s.Bounds.Height
}

$all = @([System.Windows.Forms.Screen]::AllScreens)
if ($Screen -eq 'primary') {
  $target = [System.Windows.Forms.Screen]::PrimaryScreen
  if (-not $target) { 'NO PRIMARY SCREEN'; exit 4 }
} elseif ($Screen -eq 'secondary') {
  $others = @($all | Where-Object { -not $_.Primary })
  if ($others.Count -eq 0) { 'NO SECONDARY SCREEN (only one screen)'; exit 4 }
  if ($others.Count -gt 1) {
    'AMBIGUOUS SECONDARY SCREEN: {0} non-primary screens; expected exactly one' -f $others.Count
    foreach ($o in $others) { '  non-primary {0} bounds=({1},{2}) {3}x{4}' -f $o.DeviceName, $o.Bounds.X, $o.Bounds.Y, $o.Bounds.Width, $o.Bounds.Height }
    exit 5
  }
  $target = $others[0]
} elseif ($Screen -match '^\\\\\.\\DISPLAY\d+$') {
  # 设备名不在场时不开窗口：开在别的屏上会让截屏与主色判据指错屏。开头的屏幕列表就是"所有屏"。
  $target = @($all | Where-Object { $_.DeviceName -eq $Screen })[0]
  if (-not $target) {
    'NO SCREEN NAMED {0}: the list above shows the screens in this session' -f $Screen
    exit 4
  }
} else {
  'BAD SCREEN: {0} (expected primary, secondary, or \\.\DISPLAYn)' -f $Screen
  exit 4
}
'paint screen={0} primary={1} bounds=({2},{3}) {4}x{5}' -f $target.DeviceName, $target.Primary, $target.Bounds.X, $target.Bounds.Y, $target.Bounds.Width, $target.Bounds.Height

# RRGGBB → Color；格式不对返回 $null（调用者非 0 退出）
function ConvertFrom-Rrggbb([string]$Text) {
  if ($Text -notmatch '^\s*([0-9a-fA-F]{6})\s*$') { return $null }
  $hex = $Matches[1]
  $r = [Convert]::ToInt32($hex.Substring(0, 2), 16)
  $g = [Convert]::ToInt32($hex.Substring(2, 2), 16)
  $b = [Convert]::ToInt32($hex.Substring(4, 2), 16)
  return [System.Drawing.Color]::FromArgb($r, $g, $b)
}

$fixed = $null
if ($Color) {
  $fixed = ConvertFrom-Rrggbb $Color
  if (-not $fixed) { 'BAD COLOR: {0} (expected RRGGBB, e.g. FF0000)' -f $Color; exit 6 }
}
# 画面生成处的参数：方块边长与间距都远小于屏幕，背景与方块对比度适中；一列方块同一时刻只有一个 x，
# 截图里上下错开就是撕裂，不必靠整屏换色查撕裂。禁止做成频闪画面，规则见 docs/testing/display-safety.md
$MarkBg = [System.Drawing.Color]::FromArgb(0x40, 0x40, 0x40)
$MarkFg = [System.Drawing.Color]::FromArgb(0x90, 0x90, 0x90)
$MarkSide = 32
$MarkPitch = 96
$MarkSpeed = 480.0
$form = New-Object System.Windows.Forms.Form
$form.FormBorderStyle = 'None'
$form.StartPosition = 'Manual'
$form.Bounds = $target.Bounds
$form.TopMost = $true
$form.ShowInTaskbar = $false
$form.BackColor = if ($fixed) { $fixed } else { $MarkBg }
# 开双缓冲：重画时先擦背景再画方块，不开双缓冲方块会闪烁
$form.GetType().GetProperty('DoubleBuffered', [Reflection.BindingFlags]'Instance,NonPublic').SetValue($form, $true, $null)
# 窗口第一次显示时就是背景色，避免整屏白闪（安全规则，见 docs/testing/display-safety.md）：
# DWM 拿到新窗口第一帧之前把客户区画成白底，全屏窗口会整屏白约 0.3 s
# 所以句柄一建好就 cloak（DWMWA_CLOAK = 13），Shown 里画完第一帧并 DwmFlush 后再取消 cloak
if (-not ('PaintScreen.Dwm' -as [type])) {
  Add-Type -Namespace PaintScreen -Name Dwm -MemberDefinition @'
[DllImport("dwmapi.dll")] public static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int val, int size);
[DllImport("dwmapi.dll")] public static extern int DwmFlush();
'@
}
$form.Add_HandleCreated({
  $on = 1
  [void][PaintScreen.Dwm]::DwmSetWindowAttribute($form.Handle, 13, [ref]$on, 4)
})
$script:i = 0
$script:t0 = Get-Date
$script:x = 0
$range = [Math]::Max(0, $target.Bounds.Width - $MarkSide)
$markBrush = New-Object System.Drawing.SolidBrush($MarkFg)
# 方块的 x 按时间计算，在 [0, 屏宽 - 边长] 里往返，速度不随重画周期变化
function Get-MarkX([double]$Sec) {
  if ($range -le 0) { return 0 }
  $p = ($MarkSpeed * $Sec) % (2.0 * $range)
  if ($p -gt $range) { $p = 2.0 * $range - $p }
  return [int]$p
}
$form.Add_Paint({
  param($s, $e)
  if ($fixed) { return }
  for ($y = ($MarkPitch - $MarkSide) / 2; $y -lt $form.ClientSize.Height; $y += $MarkPitch) {
    $e.Graphics.FillRectangle($markBrush, $script:x, $y, $MarkSide, $MarkSide)
  }
})
$timer = New-Object System.Windows.Forms.Timer
# 固定颜色时画面不动，定时器只负责到点关窗；标记模式每 -IntervalMs 毫秒移动一次方块列
$timer.Interval = if ($fixed) { 250 } else { [Math]::Max(10, $IntervalMs) }
$timer.Add_Tick({
  $script:i++
  $sec = ((Get-Date) - $script:t0).TotalSeconds
  if (-not $fixed) {
    $nx = Get-MarkX $sec
    if ($nx -ne $script:x) {
      # 只重画新旧两列之间的竖条，其余部分不重画
      $lo = [Math]::Min($nx, $script:x)
      $hi = [Math]::Max($nx, $script:x) + $MarkSide
      $script:x = $nx
      $form.Invalidate((New-Object System.Drawing.Rectangle($lo, 0, ($hi - $lo), $form.ClientSize.Height)))
    }
  }
  if ($sec -ge $Seconds) { $timer.Stop(); $form.Close() }
})
# 事件处理块的管道输出会被丢掉，这两行用 Write-Host 才进得了 stdout
$form.Add_Shown({
  # 先同步画完第一帧（背景色与方块），等 DWM 收下后再取消 cloak
  $form.Update()
  [void][PaintScreen.Dwm]::DwmFlush()
  $off = 0
  [void][PaintScreen.Dwm]::DwmSetWindowAttribute($form.Handle, 13, [ref]$off, 4)
  $shown = 'shown {0:HH:mm:ss.fff} at ({1},{2}) {3}x{4} color={5} mode={6}' -f (Get-Date), $form.Bounds.X, $form.Bounds.Y, $form.Bounds.Width,
    $form.Bounds.Height, $(if ($fixed) { '{0:X2}{1:X2}{2:X2}' -f $fixed.R, $fixed.G, $fixed.B } else { '{0:X2}{1:X2}{2:X2}' -f $MarkBg.R, $MarkBg.G, $MarkBg.B }), $(if ($fixed) { 'fixed' } else { 'marker' })
  Write-Host $shown
  if ($ReadyFile) {
    # 取消 cloak 之后再等一次合成：DwmFlush 返回时屏上已是这块窗口，等这个文件的进程才可以在它下面开别的窗口
    [void][PaintScreen.Dwm]::DwmFlush()
    try { [IO.File]::WriteAllText($ReadyFile, $shown + "`n") } catch { Write-Host ('ready file not written: {0}: {1}' -f $ReadyFile, $_.Exception.Message) }
  }
  if (-not $fixed) {
    Write-Host ('marker: {0}x{0} squares {1:X2}{2:X2}{3:X2}, one every {4} px down a single column, sliding at {5} px/s, redraw every {6} ms' -f $MarkSide,
      $MarkFg.R, $MarkFg.G, $MarkFg.B, $MarkPitch, $MarkSpeed, $timer.Interval)
  }
  $script:t0 = Get-Date
  $timer.Start()
})
[void]$form.ShowDialog()
'done {0:HH:mm:ss.fff} ticks={1}' -f (Get-Date), $script:i
exit 0
