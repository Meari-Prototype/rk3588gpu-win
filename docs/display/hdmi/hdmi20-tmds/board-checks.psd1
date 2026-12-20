# HDMI 2.0 高码率的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“判据汇总”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# port0-linkoff 判 testing.md“读回、关输出与模拟恢复的判读”一表里第一个口接 4K60 显示器重启 GPU 设备那一行：第一个口在扰码的
# 时序上（字符率超过 340 MHz）停止设备时，整组写回先关链路，再恢复 VP2 与 PHY0，最后设链路（dispout_calc.c 的
# RkgDispCalcPort0WbSteps：写回之后的固件时序不要扰码、扰码状态“开”时第一步关链路）。重启三次，每次之后第一个口仍能点亮回扰码的时序。
# 期望由读数推出，不写死显示器、目标号与模式：
#   - 第一个口的目标号与 GDI 名由 display-route.ps1 的 ROUTE 行取（port=0 那一行）。
#   - 固件时序取内核日志文件末尾里最后一行驱动加载行之后的 'target 0 timing (VP2 readback)' 行（写回把固件状态整组写回，
#     新起的这一次读回的就是固件时序，同 DSP-HDMI-P0SW 的 takeover 与 stop-restore）。像素时钟超过 340000 kHz 时固件自己就要
#     扰码，写回不关链路（RkgDispCalcPort0WbSteps 的说明），这一片的前提不成立，判 INVALID。
#   - 要扰码的时序从第一个口这台显示器的模式表里取：有效像素率（宽 × 高 × 刷新率）不低于 3840 × 2160 × 50 的逐行模式里最小的
#     一个（CTA-861 的 4K50 与 4K60 像素时钟都是 594 MHz）。模式表里没有时判 INVALID。换过去之后 gpudiag link 的第一个口
#     要读到 scrambler on（4K60 走 YCbCr 4:2:0 一类不扰码的线路时不是本片要的情形，判 INVALID）。
#   - 每次重启之后系统按保存的显示配置提交，第一个口不一定还在那个时序上；下一次重启之前再换过去一次（不保存），末步换回开始时的
#     时序（不保存）。两个 HDMI 目标都可用时先切扩展：复制模式下换第一个口的源模式会牵动另一台。
# 画面：三次重启 GPU 设备各黑一次，几次换模式各黑一次，相隔都在 3 秒以上；不画测试图，按 static 记。
@{
  Schema  = 2
  Module  = 'DSP-HDMI-H20'
  Title   = 'HDMI 2.0 on the first port: the stop write back turns the link off before restoring the firmware timing, three GPU device restarts'
  Minutes = 9
  Visible = 'static'
  Screen  = 'The desktops on both displays; every mode switch and GPU device restart blanks them once and brings them back; no test pattern is drawn.'
  Paths   = @('driver/dispout_hdmiqp.c', 'driver/dispout_hdmiqp.h', 'driver/dispout_ddc.c', 'driver/dispout_mode.c')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'the first HDMI port shows the desktop (the premises below check that its monitor offers a mode above 340 MHz)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display configuration is set there)' }
  )
  Slices  = @(
    # testing.md“读回、关输出与模拟恢复的判读”一表的第一个口接 4K60 显示器那一行，重启三次。
    @{
      Name    = 'port0-linkoff'
      Minutes = 9
      Seconds = 540
      Why     = 'subject under test: the stop write back runs only when the GPU device stops, so the slice makes three GPU device restarts (the runner waits 30 s after each and polls the device state; measured 47 s each in DSP-HDMI-P0SW) between five console steps (measured 25 to 45 s each in DSP-HDMI-P0SW, plus the mode list, the route read and the -Native read-backs at 1.5 s and 6 s); the 3 s pauses after a mode switch let gpudiag link read the settled link'
      Steps   = @(
        # 两个 HDMI 目标都可用时先切扩展，再由 display-route.ps1 取第一个口的目标号与 GDI 名。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240
          Capture = @(
            @{ Name = 't0'; Pattern = '^ROUTE target=(?<value>\d+) port=0 source=\d+ vp=\d+ gdi=\\'; Premise = 'A monitor is active on the first HDMI port (port 0): display-route.ps1 gives its target and GDI name.' }
            @{ Name = 'g1'; Pattern = '^ROUTE target=\d+ port=0 source=\d+ vp=\d+ gdi=(?<value>\\\S+) ' }
          )
          Args = @('-NoProfile', '-Command', @'
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
if (@($q | Select-String -Pattern 'rk target [01]: available=True ').Count -ge 2) {
  & '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
} else { 'TOPO fewer than two HDMI targets available, extend skipped' }
& '{pkg}\display-route.ps1' *>&1 | Out-String -Stream
'@) }
        # 记下第一个口开始时的目标时序，读固件时序，从模式表取要扰码的模式，换过去（不保存）并读 gpudiag link。
        # 前提（fwclk、uhd、scr）取不到时后面不运行，切片判 INVALID。
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Capture = @(
            @{ Name = 'fwclk'; Pattern = '^FWLOW (?<value>[0-9]+)$'; Premise = 'The firmware timing of the first port needs no scrambling: the target 0 timing (VP2 readback) line after the last driver load in the kernel log file has a pixel clock of at most 340000 kHz.' }
            @{ Name = 'uhdw'; Pattern = '^UHD (?<value>[0-9]+)x[0-9]+@[0-9]+$'; Premise = 'The monitor on the first port lists a progressive mode of at least 3840x2160x50 active pixels per second (display-mode.ps1 -ListModes).' }
            @{ Name = 'uhdh'; Pattern = '^UHD [0-9]+x(?<value>[0-9]+)@[0-9]+$' }
            @{ Name = 'scr'; Pattern = '^LINK\s+port0: lit on, pixel_khz (?<value>[0-9]+), .* scrambler on,'; Premise = 'After the switch to that mode gpudiag link reads the first port lit with the scrambler on (a YCbCr 4:2:0 wire below 340 MHz is not the case under test).' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-h20'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\pick.txt" -ErrorAction SilentlyContinue
$x = Join-Path $PSHOME 'pwsh.exe'
$g = '{g1}'
$m = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream) | Select-String -Pattern 'path\[[0-9]+\] rk=yes .* target={t0} active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) ' | Select-Object -First 1
$now = '-'
if ($m) { $now = $m.Matches[0].Groups['w'].Value + 'x' + $m.Matches[0].Groups['h'].Value + '@' + [int][math]::Round([double]$m.Matches[0].Groups['hz'].Value) }
'NOW ' + $now
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$tail = { param($f) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { [void]$s.Seek([Math]::Max([long]0, $s.Length - 16MB), 'Begin'); (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
$k = (& $tail "$L.1") + "`n" + (& $tail $L)
$ld = [regex]::Matches($k, 'rk3588gpu [0-9.]+ loaded \(')
$fw = $null
if ($ld.Count) { $fw = [regex]::Match($k.Substring($ld[$ld.Count - 1].Index), 'disp\.vidpn: target 0 timing \(VP2 readback\): total [0-9]+x[0-9]+ active (?<w>[0-9]+)x(?<h>[0-9]+), [0-9]+/[0-9]+ Hz, hsync [0-9]+ Hz, pixel (?<clk>[0-9]+)0{3} Hz') }
if (-not $fw -or -not $fw.Success) { 'FW none: no target 0 timing (VP2 readback) line after the last driver load line in the tail of ' + $L + '; nothing switched'; return }
$clk = [int]$fw.Groups['clk'].Value
'FW ' + $fw.Groups['w'].Value + 'x' + $fw.Groups['h'].Value + ' pixel ' + $clk + ' khz'
if ($clk -gt 340000) { 'FWHIGH ' + $clk + ': the firmware timing itself needs scrambling, so the stop write back keeps the link on; nothing switched'; return }
'FWLOW ' + $clk
$l = @(& '{pkg}\display-mode.ps1' -ListModes -Display $g *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() })
$req = ''
$best = [long]0
foreach ($e in $l) {
  if ($e -notmatch '^MODE (?<w>[0-9]+)x(?<h>[0-9]+)@(?<hz>[0-9]+)$') { continue }
  $r = [long]$Matches['w'] * [long]$Matches['h'] * [long]$Matches['hz']
  if ($r -lt [long]414720000 -or ($best -ne 0 -and $r -ge $best)) { continue }
  $best = $r
  $req = $Matches['w'] + 'x' + $Matches['h'] + '@' + $Matches['hz']
}
if (-not $req) { 'UHD none: the mode list of ' + $g + ' has no progressive mode of at least 3840x2160x50 active pixels per second; nothing switched'; return }
'UHD ' + $req
Set-Content -LiteralPath "$d\pick.txt" -Value ($req + ' ' + $now)
$p = $req -split '[x@]'
& '{pkg}\display-mode.ps1' -Display $g -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
& $x -NoProfile -File '{pkg}\gpudiag.ps1' link 2>&1 | ForEach-Object { 'LINK ' + "$_" }
'@) }
        @{ Name = 'restart1'; Action = 'restart-gpu' }
        # 重启之后第一个口的 GDI 名可能换了，按目标号重新查询；再换到同一个要扰码的模式（不保存）并读 gpudiag link。
        @{ Name = 'again1'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-h20'
$x = Join-Path $PSHOME 'pwsh.exe'
$t = @("$(Get-Content -LiteralPath "$d\pick.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($t.Count -ne 2) { 'REQ none: pick.txt has no mode; nothing switched'; return }
$m = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream) | Select-String -Pattern 'path\[[0-9]+\] rk=yes .* target={t0} active=True .* gdi=(?<g>\S+)' | Select-Object -First 1
if (-not $m) { 'T0 none: display-topo -Mode query lists no active path to the first port target after the restart; nothing switched'; return }
$p = $t[0] -split '[x@]'
& '{pkg}\display-mode.ps1' -Display $m.Matches[0].Groups['g'].Value -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
& $x -NoProfile -File '{pkg}\gpudiag.ps1' link 2>&1 | ForEach-Object { 'LINK ' + "$_" }
'@) }
        @{ Name = 'restart2'; Action = 'restart-gpu' }
        @{ Name = 'again2'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-h20'
$x = Join-Path $PSHOME 'pwsh.exe'
$t = @("$(Get-Content -LiteralPath "$d\pick.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($t.Count -ne 2) { 'REQ none: pick.txt has no mode; nothing switched'; return }
$m = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream) | Select-String -Pattern 'path\[[0-9]+\] rk=yes .* target={t0} active=True .* gdi=(?<g>\S+)' | Select-Object -First 1
if (-not $m) { 'T0 none: display-topo -Mode query lists no active path to the first port target after the restart; nothing switched'; return }
$p = $t[0] -split '[x@]'
& '{pkg}\display-mode.ps1' -Display $m.Matches[0].Groups['g'].Value -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
& $x -NoProfile -File '{pkg}\gpudiag.ps1' link 2>&1 | ForEach-Object { 'LINK ' + "$_" }
'@) }
        @{ Name = 'restart3'; Action = 'restart-gpu' }
        # 第三次重启之后读一次 gpudiag link（第一个口点亮），再换回开始时的时序（不保存）。
        @{ Name = 'back'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-h20'
$x = Join-Path $PSHOME 'pwsh.exe'
& $x -NoProfile -File '{pkg}\gpudiag.ps1' link 2>&1 | ForEach-Object { 'LINK ' + "$_" }
$t = @("$(Get-Content -LiteralPath "$d\pick.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($t.Count -ne 2 -or $t[1] -notmatch '^[0-9]+x[0-9]+@[0-9]+$') { 'BACK skipped: pick.txt has no start timing'; return }
$m = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream) | Select-String -Pattern 'path\[[0-9]+\] rk=yes .* target={t0} active=True .* gdi=(?<g>\S+)' | Select-Object -First 1
if (-not $m) { 'BACK skipped: no active path to the first port target'; return }
$p = $t[1] -split '[x@]'
& '{pkg}\display-mode.ps1' -Display $m.Matches[0].Groups['g'].Value -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK ' + $_.Line.Trim() }
'@) }
      )
      Checks  = @(
        @{ Id = 'prep.mode'; From = 'prep'; Kind = 'match'; Pattern = '^MODE RESULT .* failed=no' }
        @{ Id = 'prep.fw'; From = 'prep'; Kind = 'info'; Pattern = '^FW [0-9]+x[0-9]+ pixel ' }
        # 每次停止设备：步骤表三步、第一步关链路（写回之前扰码状态“开”，写回的固件时序不要扰码），关链路的结论行
        # 写 scramb_config0 0、状态“关”，关链路排在写回各项之前；时钟守卫没有拒绝（testing.md 那一行的判据）。
        @{ Id = 'r1.steps'; From = 'restart1:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): write-back steps 3: \[link off\] \[restore vp2 and phy0\] \[link set\] \(write timing 1, applied mode [01], link plan ok 1 scramble 0, scrambler state on, scdc declared 1\)' }
        @{ Id = 'r1.first'; From = 'restart1:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): link off first: scrambler state on, the write-back timing {fwclk} khz ' }
        @{ Id = 'r1.off'; From = 'restart1:klog'; Kind = 'match'; Pattern = 'disp\.hdmi: port 0 link off: pixel [0-9]+ khz, .*scramb_config0 wrote 0, state off' }
        @{ Id = 'r1.order'; From = 'restart1:klog'; Kind = 'order'; Before = 'disp\.hdmi: port 0 link off: pixel '; After = 'disp\.mode: port 0 restore \(stop\): [0-9]+ written, ' }
        @{ Id = 'r1.guard'; From = 'restart1:klog'; Kind = 'absent'; Pattern = 'cmu_status has clock off bits' }
        @{ Id = 'r1.idle'; From = 'restart1:klog'; Kind = 'absent'; Pattern = 'link off: cmu_status 0x' }
        @{ Id = 'r1.relit'; From = 'again1'; Kind = 'match'; Pattern = '^MODE RESULT .* failed=no' }
        @{ Id = 'r1.link'; From = 'again1'; Kind = 'match'; Pattern = '^LINK\s+port0: lit on, .* scrambler on, .* mode {uhdw}x{uhdh},' }
        @{ Id = 'r2.steps'; From = 'restart2:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): write-back steps 3: \[link off\] \[restore vp2 and phy0\] \[link set\] \(write timing 1, applied mode [01], link plan ok 1 scramble 0, scrambler state on, scdc declared 1\)' }
        @{ Id = 'r2.first'; From = 'restart2:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): link off first: scrambler state on, the write-back timing {fwclk} khz ' }
        @{ Id = 'r2.off'; From = 'restart2:klog'; Kind = 'match'; Pattern = 'disp\.hdmi: port 0 link off: pixel [0-9]+ khz, .*scramb_config0 wrote 0, state off' }
        @{ Id = 'r2.order'; From = 'restart2:klog'; Kind = 'order'; Before = 'disp\.hdmi: port 0 link off: pixel '; After = 'disp\.mode: port 0 restore \(stop\): [0-9]+ written, ' }
        @{ Id = 'r2.guard'; From = 'restart2:klog'; Kind = 'absent'; Pattern = 'cmu_status has clock off bits' }
        @{ Id = 'r2.idle'; From = 'restart2:klog'; Kind = 'absent'; Pattern = 'link off: cmu_status 0x' }
        @{ Id = 'r2.relit'; From = 'again2'; Kind = 'match'; Pattern = '^MODE RESULT .* failed=no' }
        @{ Id = 'r2.link'; From = 'again2'; Kind = 'match'; Pattern = '^LINK\s+port0: lit on, .* scrambler on, .* mode {uhdw}x{uhdh},' }
        @{ Id = 'r3.steps'; From = 'restart3:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): write-back steps 3: \[link off\] \[restore vp2 and phy0\] \[link set\] \(write timing 1, applied mode [01], link plan ok 1 scramble 0, scrambler state on, scdc declared 1\)' }
        @{ Id = 'r3.first'; From = 'restart3:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): link off first: scrambler state on, the write-back timing {fwclk} khz ' }
        @{ Id = 'r3.off'; From = 'restart3:klog'; Kind = 'match'; Pattern = 'disp\.hdmi: port 0 link off: pixel [0-9]+ khz, .*scramb_config0 wrote 0, state off' }
        @{ Id = 'r3.order'; From = 'restart3:klog'; Kind = 'order'; Before = 'disp\.hdmi: port 0 link off: pixel '; After = 'disp\.mode: port 0 restore \(stop\): [0-9]+ written, ' }
        @{ Id = 'r3.guard'; From = 'restart3:klog'; Kind = 'absent'; Pattern = 'cmu_status has clock off bits' }
        @{ Id = 'r3.idle'; From = 'restart3:klog'; Kind = 'absent'; Pattern = 'link off: cmu_status 0x' }
        # 第三次重启之后第一个口点亮（按保存的显示配置），末步换回开始时的时序。
        @{ Id = 'r3.lit'; From = 'back'; Kind = 'match'; Pattern = '^LINK\s+port0: lit on, ' }
        @{ Id = 'back'; From = 'back'; Kind = 'info'; Pattern = '^BACK ' }
      )
    }
  )
}
