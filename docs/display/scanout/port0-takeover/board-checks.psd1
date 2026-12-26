# 第一个口接管与交还的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“判据汇总”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# handback-wb 判停机交还的写回一支：停止设备时第一个口的扫描地址不是固件帧缓冲，整组写回把固件帧缓冲的地址与窗口放进同一笔
# CFG_DONE，交还读回已是固件值、认出是这次写回换的，按交还的口径改源记录并等两帧（dispout_core.c 的 RkgDispStopHandover，
# 行 'disp: port 0 released: the firmware scan address … went in with the write back''s cfg_done (was …)'）。
# 平常重启 GPU 设备走不到这一支：系统先把目标 0 撤出拓扑，驱动随即把第一个口换到固件帧缓冲（dispout_vidpn.c 的
# RkgDispCommitPort0Left），写回时地址已是固件值，交还只走“已经是固件值”一支（DSP-HDMI-P0SW:stop-restore 的 stop.release）。
# 让交还时不是固件值、又不写开关：把第一个口换到比固件帧缓冲大的模式（窗口的行距 × 高超过帧缓冲的行距 × 高，
# RkgDispCalcPort0FwFit 判不能换），目标 0 撤出拓扑时端口 0 留在源的缓冲上（W 行 'port 0 scan address kept at …'），
# 停止设备的写回一步读到的地址就不是固件值。
# 期望由读数推出，不写死显示器、目标号与模式：
#   - 第一个口的目标号与 GDI 名由 display-route.ps1 的 ROUTE 行取（port=0 那一行）。
#   - 固件帧缓冲的几何取内核日志文件末尾里最后一行驱动加载行之后的 'target 0 timing (VP2 readback)' 行的有效区
#     （同 DSP-HDMI-P0SW 的 takeover：新起的这一次读回的就是固件时序）。
#   - 模式从第一个口这台显示器的模式表里取：面积大于固件有效区的逐行模式里面积最小的一个。没有时判 INVALID（例如固件已点成
#     这台显示器的最大模式）。换过去不保存：重启之后系统按保存的显示配置提交，回到开始时的模式；末步仍按开始时的目标时序
#     换回一次（不保存）。两个 HDMI 目标都可用时先切扩展：复制模式下换第一个口的源模式会牵动另一台。
#   - 固件帧缓冲的地址取重启之后新起的这一次接管行（同一次开机不变，同 DSP-HDMI-P0SW 的 stop-restore）。
# 交还失败一支（'port 0 release FAILED'）与不经整组写回、由交还自己写地址的一支（'wrote back the firmware scan address'，
# 只在 FirstPortModeset = 0 跳过写回一步时可能走到，而那时第一个口不换模式、离开拓扑总能换到固件帧缓冲）没有现成开关能造出来，
# 本片只判它们不出现。
# 画面：换模式黑一次，重启 GPU 设备黑一次，换回再黑一次，相隔都在 3 秒以上；不画测试图，按 static 记。
@{
  Schema  = 2
  Module  = 'DSP-SCAN-PORT0'
  Title   = 'First port hand back: the stop write back puts the firmware scan address in when the port was not on the firmware framebuffer'
  Minutes = 5
  Visible = 'static'
  Screen  = 'The desktops on both displays; the mode switch, the GPU device restart and the switch back each blank them once and bring them back; no test pattern is drawn.'
  Paths   = @('driver/dispout_core.c', 'driver/dispout_vidpn.c', 'driver/dispout_vop2.c', 'driver/dispout_port0.c')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'the first HDMI port shows the desktop (the premises below check that its monitor offers a mode larger than the firmware framebuffer)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display configuration is set there)' }
  )
  Slices  = @(
    # testing.md“停机交还”一节：写回一支。
    @{
      Name    = 'handback-wb'
      Minutes = 5
      Seconds = 300
      Why     = 'subject under test: the hand back runs only when the GPU device stops, so the slice restarts the GPU device once (the runner waits 30 s after it and polls the device state; measured 47 s in DSP-HDMI-P0SW) between three console steps (measured 25 to 45 s each in DSP-HDMI-P0SW, plus the mode list, the route read and the -Native read-backs at 1.5 s and 6 s)'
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
        # 记下开始时的目标时序，读固件有效区，从模式表取面积大于它的最小模式，换过去（不保存）。
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Capture = @(
            @{ Name = 'fw'; Pattern = '^FW (?<value>[0-9]+x[0-9]+)$'; Premise = 'The kernel log file has the target 0 timing (VP2 readback) line of the last driver load (the firmware framebuffer geometry).' }
            @{ Name = 'big'; Pattern = '^BIG (?<value>[0-9]+x[0-9]+@[0-9]+)$'; Premise = 'The monitor on the first port lists a progressive mode larger than the firmware framebuffer (display-mode.ps1 -ListModes); a firmware that already lit its largest mode leaves no such mode.' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-scan-port0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\now.txt" -ErrorAction SilentlyContinue
$g = '{g1}'
$m = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream) | Select-String -Pattern 'path\[[0-9]+\] rk=yes .* target={t0} active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) ' | Select-Object -First 1
$now = '-'
if ($m) { $now = $m.Matches[0].Groups['w'].Value + 'x' + $m.Matches[0].Groups['h'].Value + '@' + [int][math]::Round([double]$m.Matches[0].Groups['hz'].Value) }
'NOW ' + $now
Set-Content -LiteralPath "$d\now.txt" -Value $now
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$tail = { param($f) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { [void]$s.Seek([Math]::Max([long]0, $s.Length - 16MB), 'Begin'); (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
$k = (& $tail "$L.1") + "`n" + (& $tail $L)
$ld = [regex]::Matches($k, 'rk3588gpu [0-9.]+ loaded \(')
$fw = $null
if ($ld.Count) { $fw = [regex]::Match($k.Substring($ld[$ld.Count - 1].Index), 'disp\.vidpn: target 0 timing \(VP2 readback\): total [0-9]+x[0-9]+ active (?<w>[0-9]+)x(?<h>[0-9]+), ') }
if (-not $fw -or -not $fw.Success) { 'FW none: no target 0 timing (VP2 readback) line after the last driver load line in the tail of ' + $L + '; nothing switched'; return }
$fa = [long]$fw.Groups['w'].Value * [long]$fw.Groups['h'].Value
'FW ' + $fw.Groups['w'].Value + 'x' + $fw.Groups['h'].Value
$l = @(& '{pkg}\display-mode.ps1' -ListModes -Display $g *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() })
$req = ''
$best = [long]0
foreach ($e in $l) {
  if ($e -notmatch '^MODE (?<w>[0-9]+)x(?<h>[0-9]+)@(?<hz>[0-9]+)$') { continue }
  $a = [long]$Matches['w'] * [long]$Matches['h']
  if ($a -le $fa -or ($best -ne 0 -and $a -ge $best)) { continue }
  $best = $a
  $req = $Matches['w'] + 'x' + $Matches['h'] + '@' + $Matches['hz']
}
if (-not $req) { 'BIG none: the mode list of ' + $g + ' has no progressive mode larger than the firmware framebuffer ' + $fw.Groups['w'].Value + 'x' + $fw.Groups['h'].Value + '; nothing switched'; return }
'BIG ' + $req
$p = $req -split '[x@]'
& '{pkg}\display-mode.ps1' -Display $g -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
'@) }
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # 重启之后第一个口回到桌面（按保存的显示配置）；再按开始时的目标时序换回一次（不保存）。
        @{ Name = 'back'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-scan-port0'
$m = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream) | Select-String -Pattern 'path\[[0-9]+\] rk=yes .* target={t0} active=True .* gdi=(?<g>\S+)' | Select-Object -First 1
if (-not $m) { 'T0 gone: display-topo -Mode query lists no active path to the first port target after the restart'; return }
'T0 back ' + $m.Line.Trim()
$now = "$(Get-Content -LiteralPath "$d\now.txt" -ErrorAction SilentlyContinue)".Trim()
if ($now -notmatch '^[0-9]+x[0-9]+@[0-9]+$') { 'BACK skipped: the start timing was not read'; return }
$p = $now -split '[x@]'
& '{pkg}\display-mode.ps1' -Display $m.Matches[0].Groups['g'].Value -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK ' + $_.Line.Trim() }
'@) }
      )
      Extract = @(
        # 固件帧缓冲的地址：重启之后新起的这一次接管时记下的固件扫描地址（同一次开机不变）。
        @{ Name = 'fwpa'; From = 'restart:klog'; After = 'rk3588gpu [0-9.]+ loaded \('
          Pattern = 'disp: port 0 taken over: (?:the acquire receipt|the per-boot record|the esmart2 readback) 0x(?<fwpa>[0-9a-f]{16}) recorded as the firmware scan address' }
      )
      Checks  = @(
        @{ Id = 'prep.mode'; From = 'prep'; Kind = 'match'; Pattern = '^MODE RESULT .* failed=no' }
        # 目标 0 撤出拓扑时端口 0 留在源的缓冲上（窗口放不进固件帧缓冲）；系统没有先撤目标 0 时没有这一行，交还照样走写回一支，
        # 所以只记录。
        @{ Id = 'left'; From = 'restart:klog'; Kind = 'info'; Pattern = 'disp\.vidpn: commit: port 0 scan address kept at 0x[0-9a-f]+, not switched to the firmware framebuffer ' }
        @{ Id = 'restore'; From = 'restart:klog'; Kind = 'info'; Pattern = 'disp\.mode: port 0 restore \(stop\): esmart2 9: .*scan address ' }
        # 写回一支：固件地址随写回的那一笔 CFG_DONE 进去，交还前的地址不是固件值。
        @{ Id = 'wb'; From = 'restart:klog'; Kind = 'match'; ForEach = 'fwpa'
          Pattern = 'disp: port 0 released: the firmware scan address 0x{fwpa} went in with the write back''s cfg_done \(was 0x(?!{fwpa})[0-9a-f]{16}\), settled [0-9]+ ms' }
        @{ Id = 'nofail'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'port 0 release FAILED' }
        @{ Id = 'leaks'; From = 'restart:klog'; Kind = 'match'; Pattern = 'stop device: disp leaks: scanout block 0, display context 0, ' }
        @{ Id = 'taken'; From = 'restart:klog'; Kind = 'match'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp: port 0 taken over: (?:the acquire receipt|the per-boot record|the esmart2 readback) 0x[0-9a-f]{16} recorded as the firmware scan address' }
        @{ Id = 'desktop'; From = 'back'; Kind = 'match'; Pattern = '^T0 back ' }
        @{ Id = 'back'; From = 'back'; Kind = 'info'; Pattern = '^BACK ' }
      )
    }
    # testing.md“停机交回的失败注入”一节：写回一步按没读回确认处理，走进 'port 0 release FAILED' 那一支。
    # 这一个分支在开发板上造不出来（读回总是确认），驱动因此加了一个只在测试开关下生效的注入：Parameters\HandbackFailAt
    # （device.c 的 GpuReadHandbackFailAt 在 StartDevice 读一次，缺省 0 = 关）。次序是“组首写 1 并重启 GPU 设备
    # （这一次重启的停设备按关走，注入在重启之后的这次加载才装上）→ 切片自己再重启一次，这一次的停设备走进注入”。
    # 第一个口必须接着显示器、醒着、并在出图（见下面的 prep）：交回先判端口 0 出不出帧，不出帧时它写一行
    # 'released while not scanning' 就返回，写回一步与注入都走不到。上一次上板就是这样判 FAIL 的：目标 0
    # 'connected 1 active 0'、hpd bit16 0，日志里是 'port 0 edid read: no sink on port 0'——第一个口的显示器当时
    # 不在，目标 0 的模式表被清空、系统一次都没点亮它，停设备时 VP2 待机。“显示器不在”不是驱动的错：第一个口叫不
    # 回来时这一片判 INVALID，原文带上日志里那一句 no sink。
    # 注入一格寄存器都不写：一笔没写、端口 0 继续扫源的主表面，所以失败之后屏幕停在最后一幅画面上，块与池故意
    # 不还（要重启开发板）；设备随后重新起来、重新接管，桌面回来。
    # 拓扑：prep 只在第一个口不在桌面上时才加一次扩展，那是别人的桌面状态。所以切片开头存一份显示配置（save），
    # 片末按它还原（resback，与 DSP-HDMI-P0SW 同一写法）；这两步只记 info，还原失败不让这一片红。
    @{
      Name    = 'handback-fail'
      Minutes = 6
      Seconds = 300
      Visible = 'slow'
      Screen  = 'The first port freezes on its last picture while the hand back is reported as failed; the GPU device restart then blanks both displays and the desktops come back; a dark first port is lit first.'
      Why     = 'fault injection: HandbackFailAt = 1 is a test-only value (default 0, no INF value): the stop hand back reports its write back as not confirmed without touching any register, so the failed branch (port 0 release FAILED, the scanout block kept, reboot required) and the display state after it finally run on the board. Estimated ~200 s: one console step that saves the display configuration (~10 s), one that reads the first port and lights it when it is dark (~40 s; the waking path adds the monitor power wake, display-topo -Mode detect and -Mode extend with its own 1.5 s and 6 s re-reads, and a 3 s settle), one GPU device restart for the group switch (~40 s with the wait for the device), one restart of the slice whose stop fails on purpose (~40 s), the kernel log it captures and the device read-back (~20 s), one step that restores the saved display configuration (~15 s), and the group restore restart (~40 s); budget 300 s. The hand back itself blanks nothing (the port keeps scanning the last picture); the two device restarts blank the displays once each, which the P0 rule allows for a device restart.'
      Switches = @(
        @{ Name = 'HandbackFailAt'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps   = @(
        # 只读：存下开始时的显示配置（每条活动路径的桌面与输出时序），片末的还原步按这个文件重建。
        @{ Name = 'save'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'saved'; Pattern = '^RES TOPO *RESULT mode=save validate=none apply=none verify=ok'
                       Premise = 'display-topo.ps1 -Mode save writes the active display paths to the file the restore step rebuilds them from.' }
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-topo.ps1'' -Mode save -File ''C:\rock5t\tmp\dsp-p0-handback\topo.json'' *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''RES TOPO '' + $_.Line.Trim() }') }
        # 第一个口要真的在出图：交回先判端口 0 出不出帧，不出帧时写回一步与注入都走不到。先按 DSP-HDMI-P0SW 同一判法
        # 查目标 0 的活动路径（display-topo.ps1 -Mode query 的 path 行），有就直接记下 P0；没有再把它叫回来
        # （唤醒显示器 → 要系统像“检测”按钮那样重新认一次 → 两个 HDMI 口都可用时再交一次扩展），复判一次。
        # 还是不在时写 T0 none，并把日志里那句原始读数（显示器不在时就是 'port 0 edid read: no sink on port 0'）
        # 一起写出来；P0 取不到时由 Capture 前提判 INVALID（显示器没接、没醒不是被测功能的错），后面几步不跑。
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Capture = @(
            @{ Name = 'p0'; Pattern = '^P0 target=(?<value>\d+) gdi=\\\S+'
              Premise = 'The first HDMI port (target 0) is lit after the wake: display-topo -Mode query lists its active path, so the stop hand back reaches its write back step.' }
          )
          Args = @('-NoProfile', '-Command', @'
$t0 = 0
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$li = @($q | Select-String -Pattern '^rk target 0: available=') | Select-Object -First 1
if (-not $li) { 'T0 none: display-topo -Mode query lists no line for the first HDMI port (the os has no path to it); the stop hand back would take its no-scan branch and the injection would never run'; return }
$rx = 'path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=(?<g>\S+)'
$m = $q | Select-String -Pattern $rx | Select-Object -First 1
if (-not $m) {
  $L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
  $tail = { param($f) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { [void]$s.Seek([Math]::Max([long]0, $s.Length - 16MB), 'Begin'); (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
  $k = (& $tail "$L.1") + "`n" + (& $tail $L)
  $ns = [regex]::Matches($k, 'port 0 edid read: no sink on port 0[^\r\n]*')
  if ($ns.Count) { 'P0 sink: ' + $ns[$ns.Count - 1].Value.Substring(0, [Math]::Min(180, $ns[$ns.Count - 1].Value.Length)) } else { 'P0 sink: no "port 0 edid read: no sink" line in the tail of ' + $L }
  'T0 wake: display-topo -Mode query lists no active path to the first HDMI port; waking the monitors and asking the os to detect them again'
  & '{pkg}\monitor-power.ps1' -On *>&1 | Out-String -Stream | Select-String -Pattern '^(RESULT|ERROR)' | ForEach-Object { 'WAKE ' + $_.Line.Trim() }
  & '{pkg}\display-topo.ps1' -Mode detect *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'DETECT ' + $_.Line.Trim() }
  if (@($q | Select-String -Pattern 'rk target [01]: available=True ').Count -ge 2) {
    & '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
  }
  Start-Sleep -Seconds 3
  $q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
  $m = $q | Select-String -Pattern $rx | Select-Object -First 1
}
$q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
if (-not $m) {
  'T0 none: the first HDMI port is still not in the desktop after the wake (no active path to it); the stop hand back would take its no-scan branch and the injection would never run'
  return
}
'P0 target=' + $t0 + ' gdi=' + $m.Matches[0].Groups['g'].Value + ' mode=' + $m.Matches[0].Groups['w'].Value + 'x' + $m.Matches[0].Groups['h'].Value + '@' + [int][math]::Round([double]$m.Matches[0].Groups['hz'].Value)
'@) }
        # 注入在这一步的停设备上生效：写回一步判没读回确认，块与池不还，设备随后重新起来。
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # 注入不该把设备留在错误态：问题码 0、状态 OK。
        @{ Name = 'device'; Action = 'pnp-check' }
        # 片末一定做：按 save 存下的文件重建开始时的显示配置，留给同批后面的切片一样的起点。只记 info，
        # 还原失败不让这一片红（拓扑是别人的桌面状态，这一片只在第一个口不在桌面上时才动过它）。
        @{ Name = 'resback'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; Finally = $true
          Args = @('-NoProfile', '-Command', '$f = ''C:\rock5t\tmp\dsp-p0-handback\topo.json''; if (Test-Path -LiteralPath $f) { & ''{pkg}\display-topo.ps1'' -Mode restore -File $f *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''RES BACK '' + $_.Line.Trim() } } else { ''RES BACK none: no saved display configuration file '' + $f }') }
      )
      Extract = @(
        # 前提：注入进了这一次驱动加载（组首写开关并重启之后的那一次）。读不到时本片判 INVALID，不跑后面的步骤。
        @{ Name = 'armed'; From = 'restart.on:klog'; After = 'rk3588gpu [0-9.]+ loaded \('
          Pattern = 'start device: HandbackFailAt (?<value>\d+) armed'
          Premise = 'HandbackFailAt reached this driver load: the kernel log says "start device: HandbackFailAt 1 armed (fault injection: the hand back of the first port reports its write back as not confirmed".' }
      )
      Checks  = @(
        # 注入装上了：取到的值就是 1。{value} 是那个 Extract 的命名组，ForEach 逐个取（写 {armed} 取不到）。
        @{ Id = 'armed'; ForEach = 'armed'; Kind = 'value'; Value = '{value}'; Equals = 1 }
        # 第一个口在停设备时在出图：prep 记下的那一行是这一步的读数（缺少时上面那条 Capture 前提已判 INVALID）。
        @{ Id = 'prep.p0'; From = 'prep'; Kind = 'match'; Pattern = '^P0 target=\d+ gdi=\\\S+ mode=[0-9]+x[0-9]+@[0-9]+$' }
        # 注入行：写回一步按没读回确认处理，一笔没写，端口 0 仍在扫同一个地址。
        @{ Id = 'inject'; From = 'restart:klog'; Kind = 'match'
          Pattern = 'disp: port 0 release: fault injection HandbackFailAt 1: the write back of 0x[0-9a-f]{16} is reported as not confirmed, rollback confirmed \(nothing was written, the port keeps scanning 0x[0-9a-f]{16}\)' }
        # 失败分支的 E 行：状态码 STATUS_IO_TIMEOUT（0xc00000b5），块故意不还、这里的泄漏计数不为 0。
        @{ Id = 'failed'; From = 'restart:klog'; Kind = 'match'
          Pattern = 'disp: port 0 release FAILED: write back 0x[0-9a-f]{16} over 0x[0-9a-f]{16} \(status 0xc00000b5\), rollback confirmed; the scanout block is kept \(leaked on purpose, VOP2 may still scan it\): reboot required \(scanout block leaks [1-9][0-9]*\)' }
        # 注入装上却没被用掉：交回在“端口 0 不出帧”那一支就返回了（上一次上板判 FAIL 的原因）。这一行出现说明第一个口
        # 在停设备时不在出图，上一行 released while not scanning 带着当时的读数。
        @{ Id = 'used'; From = 'restart:klog'; Kind = 'absent'
          Pattern = 'disp: port 0 release: fault injection HandbackFailAt [0-9]+ not used: port 0 is not scanning' }
        # 走的是失败一支：成功写回的那一行不该出现（写入的内容是源码里的格式串原文）。
        @{ Id = 'nowb'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'went in with the write back' }
        # 停止汇总里的泄漏计数只记录：同一次开机里别的停设备也可能漏过块，块数由上面那条 E 行判。
        @{ Id = 'leaks'; From = 'restart:klog'; Kind = 'info'; Pattern = 'stop device: disp leaks: scanout block ' }
        # 存下与还原显示配置：只记录（拓扑这一片只在第一个口不在桌面上时才动过，还原失败不让这一片红）。
        @{ Id = 'topo.saved'; From = 'save'; Kind = 'info'; Pattern = '^RES TOPO ' }
        @{ Id = 'topo.restored'; From = 'resback'; Kind = 'info'; Pattern = '^RES BACK ' }
        # 之后的显示状态：设备重新起来并重新接管第一个口，桌面回来。
        @{ Id = 'taken'; From = 'restart:klog'; Kind = 'match'; After = 'rk3588gpu [0-9.]+ loaded \('
          Pattern = 'disp: port 0 taken over: (?:the acquire receipt|the per-boot record|the esmart2 readback) 0x[0-9a-f]{16} recorded as the firmware scan address' }
      )
    }
  )
}
