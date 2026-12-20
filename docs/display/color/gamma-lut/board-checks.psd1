# Gamma 查找表的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“判据汇总”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 判的是装表以软件缓存里 DSP_CTRL 的写前值为底（dispout_color.c 的 RkgDispColorInstall 第 3 步：CFG_DONE 之前的 MMIO 读回
# 可能仍是旧值）：系统下发一份斜坡之后，换模式与显示器电源恢复两个事件按“表在用就重装”处置（dispout_calc.c 的
# RkgDispCalcGammaEvent：换模式成功、显示器电源恢复都回 reinstall），重装之后硬件读回的 bit28 仍是 1。
# 口号与显示器不写死：控制台会话里 gammaprobe -list 列出的显示器，与 display-topo -Mode query 里本驱动目标 0 或 1 的活动路径
# 按 GDI 名对上，取第一台；口号取目标号的低 24 位（目标 0 = 第一个口、目标 1 = 第二个口，见 tools\board\display-topo.ps1
# 文件头）。换模式按这台显示器的模式表取刷新率与开始时序相同、宽度比它小的模式里最宽的一个（由模式表推出，不写死分辨率），
# 换过去再换回开始时的时序（-Native，不 -Save）。
# 事件行（'disp.color: event <事件> on port <口> …'）按（口，原因）只写第一次（RkgDispColorFirstEvent），换模式与电源恢复
# 的原因同为 lit，一次加载里只出一行，所以只记录不判；判的是每一步内核日志里的装表行（每次装表都写）与 gpudiag disp 的
# color 一行（口的 dsp_ctrl bit28 现场读数、表开着、装表次数、最近一次结果）。装表失败的三种 W 行同样按原因只写第一次，
# 判它们不出现只是辅证，最近一次结果为 installed 才是主判。
# 系统在某一步之后把斜坡换回了恒等（gammaprobe -list 读到 identity=yes）时表按设计关掉，那一步“表开着”一项判 SKIP，原文写出
# 读到的斜坡。
# 画面：一台显示器在 3 秒里慢慢偏黄（蓝通道降到 0.85，gammaprobe 每步不超过总变化的 1/30），换模式与换回、关显示器再开各黑一次，
# 末步 3 秒里慢慢回到恒等；任意 1 秒内大面积变化不超过 3 次，按 slow 记。
@{
  Schema  = 2
  Module  = 'DSP-CLR-LUT'
  Title   = 'Gamma LUT: a system ramp stays installed with bit28 set after a mode switch and after the display power returns'
  Minutes = 6
  Visible = 'slow'
  Screen  = 'The desktop; one display slowly turns slightly yellow over 3 s (blue at 0.85), blanks once for each of two mode switches and the power off/on, then slowly returns to normal over 3 s.'
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'an HDMI port shows the desktop (any display, either port)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (gammaprobe, display-mode and monitor-power run there)' }
  )
  Slices  = @(
    # testing.md“主机单测”末条的开发板判据：换模式与显示器电源恢复之后 Gamma 表与系统期望一致。
    @{
      Name    = 'shadow'
      Minutes = 6
      Seconds = 330
      Why     = 'four console steps (measured 25 to 45 s each with the kernel log, DSP-HDMI-P0SW board-checks header): the ramp step (3 s ramp plus two gammaprobe -list reads and one gpudiag disp read), two -Native switches that wait for the read-backs at 1.5 s and 6 s, monitor-power -Off and -On (about 14 s each, measured) and the 3 s reset ramp'
      Steps   = @(
        # 选显示器、记下 GDI 名与开始时序，下发斜坡并留着（-keep），再读 color 一行与系统此刻的斜坡。
        @{ Name = 'ramp'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Capture = @(
            @{ Name = 'gdi'; Pattern = '^PICK display=[0-9]+ gdi=(?<value>\S+) port='
               Premise = 'A display that gammaprobe -list lists is on an active path to HDMI target 0 or 1 of this driver (display-topo -Mode query gives its GDI name).' }
            @{ Name = 'port'; Pattern = '^PICK display=[0-9]+ gdi=\S+ port=(?<value>[01]) ' }
            @{ Name = 'inst_ramp'; Pattern = '^COLOR-RAMP .*port{port} (?:dsp_ctrl bit28 [01], bit22 [01]|dsp_ctrl unread), table \S+, installs (?<value>[0-9]+), ' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-clr-lut'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\pick.txt" -ErrorAction SilentlyContinue
$x = Join-Path $PSHOME 'pwsh.exe'
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$l = @(& '{probe}\gammaprobe.exe' -list 2>&1 | ForEach-Object { "$_" })
$l | ForEach-Object { 'LIST ' + $_ }
$n = ''
$g = ''
$port = -1
$w = ''
$h = ''
$hz = ''
foreach ($m in @($l | Select-String -Pattern '^DISPLAY (?<n>[0-9]+) (?<g>\S+) primary=')) {
  $gn = $m.Matches[0].Groups['g'].Value
  $p = $q | Select-String -Pattern ('path\[[0-9]+\] rk=yes .* target=(?<t>[0-9]+) active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=' + [regex]::Escape($gn) + '(\s|$)') | Select-Object -First 1
  if (-not $p) { continue }
  $t = [int64]$p.Matches[0].Groups['t'].Value -band 0xFFFFFF
  if ($t -gt 1) { continue }
  $n = $m.Matches[0].Groups['n'].Value
  $g = $gn
  $port = $t
  $w = $p.Matches[0].Groups['w'].Value
  $h = $p.Matches[0].Groups['h'].Value
  $hz = [string][int][math]::Round([double]$p.Matches[0].Groups['hz'].Value)
  break
}
if ($port -lt 0) {
  'PICK none: no display listed by gammaprobe -list is on an active path to HDMI target 0 or 1 of this driver; nothing ramped'
  $q | Select-String -Pattern 'rk=yes' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
Set-Content -LiteralPath "$d\pick.txt" -Value ($g + ' ' + $w + ' ' + $h + ' ' + $hz + ' ' + $n)
'PICK display=' + $n + ' gdi=' + $g + ' port=' + $port + ' start=' + $w + 'x' + $h + '@' + $hz
& '{probe}\gammaprobe.exe' -ramp -display $n -blue 0.85 -seconds 3 -hold 1 -keep 2>&1 | ForEach-Object { 'RAMP ' + $_ }
Start-Sleep -Seconds 1
$o = @(& $x -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | ForEach-Object { "$_" })
$c = "$($o | Where-Object { $_ -match '^\s*color\s+LUT_PORT_SEL' } | Select-Object -First 1)".Trim()
if ($c) { 'COLOR-RAMP ' + $c } else { 'COLOR-RAMP none: gpudiag disp printed no color line (first line: ' + "$($o | Select-Object -First 1)".Trim() + ')' }
$r = @(& '{probe}\gammaprobe.exe' -list 2>&1 | ForEach-Object { "$_" })
$v = 'none: gammaprobe -list printed no ramp line for this display'
for ($k = 0; $k -lt $r.Count; $k++) { if ($r[$k] -match ('^DISPLAY ' + $n + ' ') -and $k + 1 -lt $r.Count) { $v = $r[$k + 1].Trim(); break } }
'RAMPNOW-RAMP display=' + $n + ' ' + $v
'@) }
        # 同一台显示器换到另一个时序、3 秒后换回开始时的时序，再读 color 一行与斜坡。模式表列的是桌面能用的模式，
        # 显示器未必都能原生收下（开发板实测：Linkr 采集卡列出 1600x1200@60，-Native 换过去只得到 30 Hz）：同一刷新率、
        # 比开始时窄的候选按宽高从大到小最多试 3 个，没换成的那次换回开始时序（行头 MODE-TRY、BACK-TRY）再试下一个；
        # 3 个都没换成时把最后一次写成 MODE 行，判 FAIL。
        @{ Name = 'mode'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'inst_mode'; Pattern = '^COLOR-MODE .*port{port} (?:dsp_ctrl bit28 [01], bit22 [01]|dsp_ctrl unread), table \S+, installs (?<value>[0-9]+), ' }
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-clr-lut'
$x = Join-Path $PSHOME 'pwsh.exe'
$t = @("$(Get-Content -LiteralPath "$d\pick.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($t.Count -ne 5 -or $t[1] -notmatch '^[1-9][0-9]+$' -or $t[2] -notmatch '^[1-9][0-9]+$' -or $t[3] -notmatch '^[1-9][0-9]*$') { 'REQ none: pick.txt has no display and start timing; nothing switched'; return }
$g = $t[0]
$n = $t[4]
$l = @(& '{pkg}\display-mode.ps1' -ListModes -Display $g *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() })
$cand = New-Object System.Collections.Generic.List[string]
foreach ($e in $l) {
  if ($e -notmatch '^MODE (?<w>[0-9]+)x(?<h>[0-9]+)@(?<hz>[0-9]+)$') { continue }
  if ($Matches['hz'] -ne $t[3] -or [int]$Matches['w'] -ge [int]$t[1]) { continue }
  $m = $Matches['w'] + 'x' + $Matches['h'] + '@' + $Matches['hz']
  if (-not $cand.Contains($m)) { $cand.Add($m) }
}
$cand = @($cand | Sort-Object -Property @{ Expression = { [int](($_ -split '[x@]')[0]) }; Descending = $true }, @{ Expression = { [int](($_ -split '[x@]')[1]) }; Descending = $true } | Select-Object -First 3)
if ($cand.Count -eq 0) { 'REQ none: the mode list of ' + $g + ' has no mode narrower than the start timing ' + $t[1] + 'x' + $t[2] + ' at the same refresh rate ' + $t[3] + '; nothing switched'; return }
$last = ''
foreach ($req in $cand) {
  'REQ ' + $req + ' on ' + $g
  $p = $req -split '[x@]'
  $res = "$(& '{pkg}\display-mode.ps1' -Display $g -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | Select-Object -Last 1 | ForEach-Object { $_.Line.Trim() })"
  if ($res -match ' failed=no\b') { 'MODE ' + $res; $last = ''; break }
  $last = $res
  'MODE-TRY ' + $res
  Start-Sleep -Seconds 3
  & '{pkg}\display-mode.ps1' -Display $g -Width $t[1] -Height $t[2] -Hz $t[3] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK-TRY ' + $_.Line.Trim() }
  Start-Sleep -Seconds 3
}
if ($last) { 'MODE ' + $last }
Start-Sleep -Seconds 3
& '{pkg}\display-mode.ps1' -Display $g -Width $t[1] -Height $t[2] -Hz $t[3] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
$o = @(& $x -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | ForEach-Object { "$_" })
$c = "$($o | Where-Object { $_ -match '^\s*color\s+LUT_PORT_SEL' } | Select-Object -First 1)".Trim()
if ($c) { 'COLOR-MODE ' + $c } else { 'COLOR-MODE none: gpudiag disp printed no color line (first line: ' + "$($o | Select-Object -First 1)".Trim() + ')' }
$r = @(& '{probe}\gammaprobe.exe' -list 2>&1 | ForEach-Object { "$_" })
$v = 'none: gammaprobe -list printed no ramp line for this display'
for ($k = 0; $k -lt $r.Count; $k++) { if ($r[$k] -match ('^DISPLAY ' + $n + ' ') -and $k + 1 -lt $r.Count) { $v = $r[$k + 1].Trim(); break } }
'RAMPNOW-MODE display=' + $n + ' ' + $v
'@) }
        # 换模式之后系统把斜坡复位成恒等（开发板实测 RAMPNOW-MODE identity=yes），表按设计关掉；所以先按斜坡一步的写法重设
        # 测试斜坡、读一次装表次数（COLOR-PREPOWER），再关显示器 3 秒再打开，等 3 秒（适配器回到 D0，gpudiag 现场读得到
        # dsp_ctrl），再读 color 一行与斜坡。电源恢复的重装次数按 PREPOWER 之后算。
        @{ Name = 'power'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @(
            @{ Name = 'inst_prepower'; Pattern = '^COLOR-PREPOWER .*port{port} (?:dsp_ctrl bit28 [01], bit22 [01]|dsp_ctrl unread), table \S+, installs (?<value>[0-9]+), ' }
            @{ Name = 'inst_power'; Pattern = '^COLOR-POWER .*port{port} (?:dsp_ctrl bit28 [01], bit22 [01]|dsp_ctrl unread), table \S+, installs (?<value>[0-9]+), ' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-clr-lut'
$x = Join-Path $PSHOME 'pwsh.exe'
$t = @("$(Get-Content -LiteralPath "$d\pick.txt" -ErrorAction SilentlyContinue)" -split ' ')
$n = if ($t.Count -eq 5) { $t[4] } else { '0' }
& '{probe}\gammaprobe.exe' -ramp -display $n -blue 0.85 -seconds 3 -hold 1 -keep 2>&1 | ForEach-Object { 'RAMP ' + $_ }
$o = @(& $x -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | ForEach-Object { "$_" })
$c = "$($o | Where-Object { $_ -match '^\s*color\s+LUT_PORT_SEL' } | Select-Object -First 1)".Trim()
if ($c) { 'COLOR-PREPOWER ' + $c } else { 'COLOR-PREPOWER none: gpudiag disp printed no color line (first line: ' + "$($o | Select-Object -First 1)".Trim() + ')' }
& '{pkg}\monitor-power.ps1' -Off *>&1 | Out-String -Stream | Select-String -Pattern '^(RESULT|ERROR)' | ForEach-Object { 'POWER ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
& '{pkg}\monitor-power.ps1' -On *>&1 | Out-String -Stream | Select-String -Pattern '^(RESULT|ERROR)' | ForEach-Object { 'POWER ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
$o = @(& $x -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | ForEach-Object { "$_" })
$c = "$($o | Where-Object { $_ -match '^\s*color\s+LUT_PORT_SEL' } | Select-Object -First 1)".Trim()
if ($c) { 'COLOR-POWER ' + $c } else { 'COLOR-POWER none: gpudiag disp printed no color line (first line: ' + "$($o | Select-Object -First 1)".Trim() + ')' }
$r = @(& '{probe}\gammaprobe.exe' -list 2>&1 | ForEach-Object { "$_" })
$v = 'none: gammaprobe -list printed no ramp line for this display'
for ($k = 0; $k -lt $r.Count; $k++) { if ($r[$k] -match ('^DISPLAY ' + $n + ' ') -and $k + 1 -lt $r.Count) { $v = $r[$k + 1].Trim(); break } }
'RAMPNOW-POWER display=' + $n + ' ' + $v
'@) }
        # 收尾（无论前面成败）：所有显示器 3 秒慢慢回到恒等斜坡。
        @{ Name = 'reset'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; Finally = $true
          Args = @('-NoProfile', '-Command', '& ''{probe}\gammaprobe.exe'' -reset 2>&1 | ForEach-Object { ''RESET '' + $_ }') }
      )
      Checks  = @(
        # 斜坡下发：探针的上坡一段通过，内核日志有本口的 SetTargetGamma 行与装表行，装表行的读回 bit28 置上（最高位十六进制数为奇数）。
        @{ Id = 'ramp.probe'; From = 'ramp'; Kind = 'match'; Pattern = '^RAMP TEST gamma_ramp_up PASS$' }
        @{ Id = 'ramp.set'; From = 'ramp:klog'; Kind = 'match'; Pattern = 'disp\.color: SetTargetGamma target [0-9]+ type [0-9]+ DataSize [0-9]+ on port {port} \(vp[0-9]+\): 1D table ' }
        @{ Id = 'ramp.install'; From = 'ramp:klog'; Kind = 'match'; Pattern = 'disp\.color: gamma table installed on port {port} \(vp[0-9]+\): 1024 entries, .*dsp_ctrl 0x[0-9a-f]{8} -> 0x[13579bdf][0-9a-f]{7}, cfg_done self cleared' }
        @{ Id = 'ramp.table'; From = 'ramp'; Kind = 'match'; Pattern = '^COLOR-RAMP .*port{port} dsp_ctrl bit28 1, bit22 [01], table on, installs [0-9]+, last 0 \(installed\)'
           SkipWhen = @{ From = 'ramp'; Present = '(?m)^RAMPNOW-RAMP display=[0-9]+ ramp .*identity=yes'; Text = 'the system ramp of this display reads back as identity, so the table is off by design'; Quote = '^RAMPNOW-RAMP ' } }
        @{ Id = 'ramp.now'; From = 'ramp'; Kind = 'info'; Pattern = '^RAMPNOW-RAMP ' }
        # 换模式与换回：两次都成功，每次换模式成功按表在用重装一次（系统另外重送斜坡时还会多装），所以装表次数至少加 2；
        # 装表行的读回 bit28 置上；换回之后 color 一行仍是表开着、bit28 为 1、最近一次结果 installed。
        @{ Id = 'mode.switch'; From = 'mode'; Kind = 'match'; Pattern = '^MODE RESULT .* failed=no'
           SkipWhen = @{ From = 'mode'; Present = '(?m)^REQ none'; Text = 'the display lists no narrower mode at the start refresh rate, so no mode was switched'; Quote = '^REQ none' } }
        @{ Id = 'mode.back'; From = 'mode'; Kind = 'match'; Pattern = '^BACK RESULT .* failed=no'
           SkipWhen = @{ From = 'mode'; Present = '(?m)^REQ none'; Text = 'the display lists no narrower mode at the start refresh rate, so no mode was switched'; Quote = '^REQ none' } }
        @{ Id = 'mode.install'; From = 'mode:klog'; Kind = 'match'; Pattern = 'disp\.color: gamma table installed on port {port} \(vp[0-9]+\): 1024 entries, .*dsp_ctrl 0x[0-9a-f]{8} -> 0x[13579bdf][0-9a-f]{7}, cfg_done self cleared'
           SkipWhen = @{ From = 'mode'; Present = '(?m)^REQ none'; Text = 'the display lists no narrower mode at the start refresh rate, so no mode was switched'; Quote = '^REQ none' } }
        @{ Id = 'mode.count'; Kind = 'value'; Value = '{inst_mode}-{inst_ramp}'; Min = 2
           Source = 'design: RkgDispCalcGammaEvent (driver/dispout_calc.c) reinstalls the table in use on every successful mode switch, and this step makes two switches (there and back)'
           SkipWhen = @{ From = 'mode'; Present = '(?m)^REQ none'; Text = 'the display lists no narrower mode at the start refresh rate, so no mode was switched'; Quote = '^REQ none' } }
        @{ Id = 'mode.table'; From = 'mode'; Kind = 'match'; Pattern = '^COLOR-MODE .*port{port} dsp_ctrl bit28 1, bit22 [01], table on, installs [0-9]+, last 0 \(installed\)'
           SkipWhen = @{ From = 'mode'; Present = '(?m)^RAMPNOW-MODE display=[0-9]+ ramp .*identity=yes'; Text = 'the system ramp of this display reads back as identity after the mode switches, so the table is off by design'; Quote = '^RAMPNOW-MODE ' } }
        @{ Id = 'mode.event'; From = 'mode:klog'; Kind = 'info'; Pattern = 'disp\.color: event mode switch ok on port {port} ' }
        @{ Id = 'mode.now'; From = 'mode'; Kind = 'info'; Pattern = '^RAMPNOW-MODE ' }
        # 显示器电源关再开：两步都成功，电源恢复重装至少一次（读回 bit28 置上），之后表仍开着。
        @{ Id = 'power.off'; From = 'power'; Kind = 'match'; Pattern = '^POWER RESULT action=off .*failed=no' }
        @{ Id = 'power.on'; From = 'power'; Kind = 'match'; Pattern = '^POWER RESULT action=on .*failed=no' }
        @{ Id = 'power.install'; From = 'power:klog'; Kind = 'match'; Pattern = 'disp\.color: gamma table installed on port {port} \(vp[0-9]+\): 1024 entries, .*dsp_ctrl 0x[0-9a-f]{8} -> 0x[13579bdf][0-9a-f]{7}, cfg_done self cleared' }
        @{ Id = 'power.count'; Kind = 'value'; Value = '{inst_power}-{inst_prepower}'; Min = 1
           Source = 'design: the display power return reinstalls the table in use once (RkgDispCalcPowerOnColor in driver/dispout_mode.c, or the mode switch event when the port is lit again)' }
        @{ Id = 'power.table'; From = 'power'; Kind = 'match'; Pattern = '^COLOR-POWER .*port{port} dsp_ctrl bit28 1, bit22 [01], table on, installs [0-9]+, last 0 \(installed\)'
           SkipWhen = @{ From = 'power'; Present = '(?m)^RAMPNOW-POWER display=[0-9]+ ramp .*identity=yes'; Text = 'the system ramp of this display reads back as identity after the power cycle, so the table is off by design'; Quote = '^RAMPNOW-POWER ' } }
        @{ Id = 'power.event'; From = 'power:klog'; Kind = 'info'; Pattern = 'disp\.color: event monitor power on on port {port} ' }
        @{ Id = 'power.now'; From = 'power'; Kind = 'info'; Pattern = '^RAMPNOW-POWER ' }
        # 三步都没有装表失败的三种 W 行（提交位没自清、bit28 没留下、其它位被改）。
        @{ Id = 'ramp.nocfg'; From = 'ramp:klog'; Kind = 'absent'; Pattern = 'gamma table on port [0-9]+ \(vp[0-9]+\): CFG_DONE 0x[0-9a-f]+ did not self clear' }
        @{ Id = 'ramp.noenable'; From = 'ramp:klog'; Kind = 'absent'; Pattern = 'gamma enable readback failed on port' }
        @{ Id = 'ramp.nomismatch'; From = 'ramp:klog'; Kind = 'absent'; Pattern = 'DSP_CTRL readback mismatch on port' }
        @{ Id = 'mode.nocfg'; From = 'mode:klog'; Kind = 'absent'; Pattern = 'gamma table on port [0-9]+ \(vp[0-9]+\): CFG_DONE 0x[0-9a-f]+ did not self clear' }
        @{ Id = 'mode.noenable'; From = 'mode:klog'; Kind = 'absent'; Pattern = 'gamma enable readback failed on port' }
        @{ Id = 'mode.nomismatch'; From = 'mode:klog'; Kind = 'absent'; Pattern = 'DSP_CTRL readback mismatch on port' }
        @{ Id = 'power.nocfg'; From = 'power:klog'; Kind = 'absent'; Pattern = 'gamma table on port [0-9]+ \(vp[0-9]+\): CFG_DONE 0x[0-9a-f]+ did not self clear' }
        @{ Id = 'power.noenable'; From = 'power:klog'; Kind = 'absent'; Pattern = 'gamma enable readback failed on port' }
        @{ Id = 'power.nomismatch'; From = 'power:klog'; Kind = 'absent'; Pattern = 'DSP_CTRL readback mismatch on port' }
        # 收尾回到恒等斜坡。
        @{ Id = 'reset'; From = 'reset'; Kind = 'match'; Pattern = '^RESET RESULT pass=[1-9][0-9]* fail=0 exit=0 mode=reset$' }
      )
    }
  )
}
