# 色彩变换矩阵（3D 查找表）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“三项待核实的判据 › 3D 表与 1D 表的先后”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 判的是 3D 查找表与 1D Gamma 表谁先作用。手册 §7.1 与 §7.2 说法相反，厂商与主线源码都不写这一句，所以只能上板读画面。
# 预设 3（escape 0xE09 的预设号 3）装“通道轮换矩阵（R←G、G←B、B←R）+ 1D 表 R、G 恒等、B 恒为 0”：两张表在数学上
# 不可交换，整屏青色 0x00FFFF 在两种次序下是大红 FF 00 00（1D 表在前，现实现的建表次序）与明黄 FF FF 00（3D 表在前）。
# 表值只取 0 与 1，不受网格插值与 1D 表量化影响，在场的人一眼能分开。
#
# 驱动侧判四件事：CTM 一行的 status 为 0（类型 4 入口受理）、table_on 为 1（cubic_lut_en 读回置起，3D 表当真了）、
# readback 为 ok（表状态与预设相符），以及内核日志里 3D 表与 1D Gamma 表各一行装表行（两张表都当真了才谈得上先后）。
# 屏幕上的主色由人读，切片标 Attended：读回大红 = 现实现正确，按 design.md“3D 表与 1D 表的先后”定稿；
# 读回明黄 = 次序相反，按同一节把去 Gamma 折进 3D 表的网格点、1D 表填恒等表。这条判据不因屏幕读数是明黄而判
# PASS——本切片的判据只核驱动侧与“表都真装上了”，画面结论写进 testing.md 的验证记录，改法是另一路改动。
#
# 画面：整屏静止青色 0x00FFFF 上一条 kmtprobe 让整屏变一次色（青 → 大红），之后 20 秒不变，
# 末条把两张表关掉、画面回到青色；任意 1 秒内大面积变化不超过 3 次，按 static 记。
@{
  Schema  = 2
  Module  = 'DSP-HDR-CTM'
  Title   = 'Color transform: a rotation matrix with a 1D table that keeps R and G and zeroes B installs both tables in the order they were built for'
  Minutes = 2
  Visible = 'static'
  Screen  = 'A still solid cyan 0x00FFFF on the first-port display; one ctm run turns the whole screen red (1D table first) or yellow (3D table first) once, it stays 20 s, and a second run returns it to cyan.'
  # README 没有“代码位置”表，本模块的源文件在这里列出：驱动侧的矩阵合成、执行层与预设构造，以及工具侧的入口。
  Paths   = @('driver/dispout_ctm.c', 'driver/dispout_ctm_calc.c', 'driver/dispout_ctm.h', 'driver/escape.c', 'tools/kmtprobe.c')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'the first HDMI port shows the desktop (the premise below checks that the display is on the first port)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the still colour is painted there)' }
  )
  # 要读第一个口的屏幕主色，所以整批开始前先核对第一个口在扫出（Attended 的前提）。读法与切片里的 paint 同源：
  # display-topo -Mode query 的 rk target 行取最低的目标号（第一个口），再看它的活动路径与 GDI 名。
  Preflight = @{
    Steps  = @(
      @{ Name = 'order0'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
        Args = @('-NoProfile', '-Command', @'
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | ForEach-Object { "$_" })
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'ORDER0-PORT none: display-topo -Mode query lists no HDMI target of this driver'; return }
$rx = '^path\[\d+\] rk=yes .* target=' + $t0 + ' active=True .* gdi=(?<g>\S+)'
$g = ''
foreach ($l in $q) { if ($l -match $rx) { $g = $Matches['g']; break } }
if (-not $g) { 'ORDER0-PORT ' + $t0 + ' none: no active path, the first HDMI port does not show the desktop'; return }
'ORDER0-PORT ' + $t0 + ' gdi=' + $g
'@) }
    )
    Checks = @(
      @{ Id = 'order0.read'; From = 'order0'; Kind = 'match'; Pattern = '^ORDER0-PORT [0-9]+ gdi=\S+' }
      @{ Id = 'order0.active'; From = 'order0'; Kind = 'absent'; Pattern = '^ORDER0-PORT [0-9]+ none' }
    )
  }
  Slices  = @(
    # testing.md“3D 表与 1D 表的先后”的四步：放纯色、装预设 3、读屏幕、把表关回去。
    @{
      Name     = 'order-1d-before-3d'
      Seconds  = 120
      Why      = 'four console steps: paint-screen plus the display-topo query and the ready wait (about 20 s), kmtprobe ctm 0 3 with its kernel log (about 10 s), the 20 s the maintainer reads the screen in, and kmtprobe ctm 0 0 with its kernel log (about 10 s); paint-screen keeps the overlay up for 60 s, which covers all four'
      Attended = 'Read the main colour of the first-port display after the MAINTAINER-ORDER line: red means the 1D table acts first, yellow means the 3D table does.'
      Steps    = @(
        # 选第一个口的显示器（display-topo -Mode query 的 rk target 行取最低的目标号，活动路径给出 GDI 名），在上面画
        # 静止青色 0x00FFFF，等 paint-screen 的 ready 文件再往下走。目标号读不出来或它没有活动路径时写 T0 none、不画，
        # Capture 的前提 tp 判 INVALID。
        @{ Name = 'paint'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Capture = @(
            @{ Name = 'tp'; Pattern = '^T0 (?<tp>[0-9]+) gdi=\S+$'
               Premise = 'The first HDMI port (target 0) is scanning out: display-topo -Mode query lists an active path to target 0 with its GDI name.' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdr-ctm'
$null = New-Item -ItemType Directory -Force $d
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | ForEach-Object { "$_" })
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'T0 none'; 'PAINT SKIP display-topo -Mode query lists no HDMI target of this driver'; return }
$rx = '^path\[\d+\] rk=yes .* target=' + $t0 + ' active=True .* gdi=(?<g>\S+)'
$g = ''
foreach ($l in $q) { if ($l -match $rx) { $g = $Matches['g']; break } }
if (-not $g) { 'T0 none'; 'PAINT SKIP no active path to the first HDMI port'; return }
'T0 ' + $t0 + ' gdi=' + $g
Remove-Item -LiteralPath "$d\ready.txt" -ErrorAction SilentlyContinue
$null = Start-Process -FilePath (Join-Path $PSHOME 'pwsh.exe') -ArgumentList '-NoProfile', '-WindowStyle', 'Hidden', '-File', '{pkg}\paint-screen.ps1', '-Screen', $g, '-Color', '00FFFF', '-Seconds', '60', '-ReadyFile', "$d\ready.txt"
for ($i = 0; $i -lt 200 -and -not (Test-Path -LiteralPath "$d\ready.txt"); $i++) { Start-Sleep -Milliseconds 100 }
if (-not (Test-Path -LiteralPath "$d\ready.txt")) { 'PAINT TIMEOUT the overlay did not report ready in 20 s'; return }
'PAINT ready gdi=' + $g
'@) }
        # 预设 3：通道轮换矩阵 + 1D 表 R、G 恒等、B 恒为 0。屏幕由青色变成大红（1D 表在前）或明黄（3D 表在前）。
        @{ Name = 'ctm'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('ctm', '0', '3'); TimeoutSec = 60; KernelLog = $true }
        # 看屏的时间：先打出判据读法，再留 20 秒。画面不变，只是让人读主色。
        @{ Name = 'read'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
'MAINTAINER-ORDER read the main colour on the first HDMI port now: red means the 1D gamma table acts before the 3D table, yellow means the 3D table acts first'
Start-Sleep -Seconds 20
'READ done'
'@) }
        # 收尾：预设 0 是恒等并关表，画面回到青色，3D 表与 1D 表都关掉。
        @{ Name = 'restore'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('ctm', '0', '0'); TimeoutSec = 60; KernelLog = $true }
      )
      Checks   = @(
        # 盖上静止纯色；T0 一行已经由 Capture 的前提 g1 取走（没有第一个口的活动路径时整片判 INVALID）。
        @{ Id = 'paint.ready'; From = 'paint'; Kind = 'match'; Pattern = '^PAINT ready gdi=\S+'
           SkipWhen = @{ From = 'paint'; Present = '(?m)^PAINT SKIP '; Text = 'the first HDMI port (target 0) has no active path, so nothing was painted'; Quote = '^PAINT SKIP ' } }
        # 预设 3：类型 4 入口受理、3D 表当真（cubic_lut_en 读回置起）、表状态与预设相符。
        @{ Id = 'ctm.result'; From = 'ctm'; Kind = 'probe-result' }
        @{ Id = 'ctm.line'; From = 'ctm'; Kind = 'match'; Pattern = '^CTM target={tp} preset=3 status=0x00000000\(OK\) port={tp} vp=2 ctm=0x[0-9A-F]{8} ctrl=0x[0-9A-F]{8} table_on=1 readback=ok' }
        @{ Id = 'ctm.order'; From = 'ctm'; Kind = 'match'; Pattern = '^CTM ORDER preset=3 solid=0x00FFFF 1d-first=FF 00 00 red 3d-first=FF FF 00 yellow ' }
        # 两张表都当真了：3D 表的装表行与 1D Gamma 表的装表行各一条（先后未定，但两张都得装上才谈得上先后）。
        @{ Id = 'ctm.install'; From = 'ctm:klog'; Kind = 'match'; Pattern = 'disp\.ctm: install on port {tp} \(vp2\): grid 17, matrix row0 ' }
        @{ Id = 'ctm.gamma'; From = 'ctm:klog'; Kind = 'match'; Pattern = 'disp\.color: gamma table installed on port {tp} \(vp2\): 1024 entries, ' }
        # 装表没有走任何一条失败分支：缓冲不可用、提交位没自清、读回不合格。
        @{ Id = 'ctm.nobuffer'; From = 'ctm:klog'; Kind = 'absent'; Pattern = 'disp.ctm: install on port 0 rejected: no 3D LUT buffer' }
        @{ Id = 'ctm.nocfg'; From = 'ctm:klog'; Kind = 'absent'; Pattern = 'disp.ctm: install on port 0: cfg_done 0x' }
        @{ Id = 'ctm.noreadback'; From = 'ctm:klog'; Kind = 'absent'; Pattern = 'disp.ctm: install on port 0: ctrl readback 0x' }
        # 收尾：两张表关回去，画面回到 20 30 40。
        @{ Id = 'restore.result'; From = 'restore'; Kind = 'probe-result' }
        @{ Id = 'restore.line'; From = 'restore'; Kind = 'match'; Pattern = '^CTM target={tp} preset=0 status=0x00000000\(OK\) port={tp} vp=2 ctm=0x[0-9A-F]{8} ctrl=0x[0-9A-F]{8} table_on=0 readback=ok' }
        @{ Id = 'restore.off'; From = 'restore:klog'; Kind = 'match'; Pattern = 'disp\.ctm: 3D LUT off on port 0 \(vp2\): ctrl 0x' }
        @{ Id = 'read.done'; From = 'read'; Kind = 'info'; Pattern = '^MAINTAINER-ORDER ' }
      )
    }
  )
}
