# 第一个口的模式切换的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在 testing.md 的“开发板判据”与“时序不变、只换窗口”两节；每个切片的注释写明它判的是哪几步。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 前提：两个 HDMI 口各接一台显示器，接法不固定（哪台接第一个口都可以），扩展模式，控制台会话已登录。
# FirstPortModeset 取缺省 1，切片不写开关。要人在场的切片（attended-pixio）另按它的注释换线。可见画面都是桌面本身；
# 换模式与重启设备时屏上黑一下再亮，不绘制测试画面；afbc-solid 画 testing.md 写的静止纯色 203040（RGB 32、48、64），不闪烁。
#
# 期望值的来由：
#   - 随显示器与固件模式变的值，从同一次运行的读数推出：固件留下的时序取 'target 0 timing (VP2 readback)' 一行
#     （VP2 时序寄存器的总尺寸乘量得的刷新率，不读 PHY0）；EDID 的长度、模式条数与 link max 取第一个口读 EDID 的那一段；
#     PHY0 的锁相环值按固件像素时钟查驱动的锁相环表；固件帧缓冲的尺寸取驱动报的 'fits the framebuffer' 一行，地址取接管行；
#     待机的 dsp_ctrl 取进待机那一步写下的值。
#   - 不随显示器变的值照 testing.md 与驱动的表：标准模式（1280x720@60 74250 kHz、1920x1080@60 148500 kHz）的锁相环参数、
#     87 项快照与 75 项写回（ColorTransform 缺省为 1）、宽 720/1280/1360/1920 的行距 3072/5120/5632/7680。
#   - 内核日志的范围：重启 GPU 设备那一步的日志先是旧的一次停止、后是新的一次启动；判“启动后”的项用
#     After = 驱动加载行，只看新起的这一次。
# 换模式的约定：
#   - 要换时序的步骤一律带 -Native：只换桌面分辨率时，系统可能保留显示器的首选时序（例如 4K 显示器上桌面 1280x720、
#     输出仍是 3840x2160），驱动只做第 6 步，判不到换时序的各行。
#   - 第一个步骤记下第一个口的 GDI 名与开始时的目标时序（g1.txt、t0.txt，START 行），末步按记下的时序 -Native 恢复。
#     GDI 名与目标时序取 display-topo.ps1 -Mode query 里目标 0 的活动路径行（QDC_ALL_PATHS，模式下标不拆，开批的事实
#     display.t0.* 也取这一行，两边同源）。不用 display-mode.ps1 -Query 的桌面一段：它按虚拟模式布局读，曾把不带 0x8
#     的路径按不拆的下标读，目标 0 打成 targetMode=n/a (index 196607)（开发板实测，30.0.1207.138 一批；12-07 起按实测的
#     拆开下标读），取空之后拿 0x0 去切、-Display 为空串时换的是主屏（第二个口）。取不到目标 0 的活动路径时步骤写 T0 none 一行、什么也不换，Capture 的 Premise 判
#     INVALID，后面的步骤不运行；先读到 GDI 名、再切模式，恢复一步读不到记下的时序时写 BACK skipped，不拿 0x0 去切。
#   - 开始时的目标时序不一定是固件模式（30.0.1207.138 一批：固件 3840x2160，开始时 1920x1080；display-topo 的扩展按
#     1920x1080 交源模式）。所以要“系统交回的就是固件模式”的 takeover 与 stop-restore 先重启一次 GPU 设备，再从内核
#     日志文件读这一次加载之后的 'target 0 timing (VP2 readback)' 行（固件时序），把它 1:1 存进显示配置（-Save）。
#   - 拓扑改过之后（单屏、复制、扩展），第一个口的 GDI 名可能换了（目标 0 换了源），用到它的步骤重新查询。
#   - 只用第一个口的切片（takeover、stop-restore、resolutions、standby-wake）只要第一个口有显示器；要第二个口的切片
#     另写 Needs（两个口都出图）。扩展拓扑只在两个 HDMI 目标都可用（rk target 0、1 available=True）时才设，只接一台时
#     跳过这一下；takeover 与 stop-restore 只在目标 0 不在桌面上时才设（扩展按 1920x1080 交源模式，会换掉固件模式）。
# 用时：每个会话 1 的步骤约 25～33 秒（投递、运行、取回输出），取内核日志另加约 10 秒，重启 GPU 设备约 47 秒，整板重启约
#   180 秒（开发板实测：Pixio 接第一个口的一批）。所以不取没有判据读的内核日志，前后相接、互不影响判定的步骤合成一步
#   （步骤名写合在一起的几件事），收尾的恢复并进最后一个取日志的步骤（用 BACK 行与只认这次几何的判据区分）；
#   等待只留给异步到达的行：翻页写整表的行在提交之后约 0.2 秒内到（开发板实测 0.06～0.17 秒），换模式之后等 2 秒；
#   -Native 自己在提交之后 1.5 秒与 6 秒各读回一次，不另等。各片的 Seconds 按这几个数加总再留余量，Why 写出处。
# testing.md 写的 display-mode.ps1 -Off/-On 实际由 monitor-power.ps1 -Off/-On 执行（display-mode 没有这两个开关）。
@{
  Schema  = 2
  Module  = 'DSP-HDMI-P0SW'
  Title   = 'First port mode switch: the snapshot clock check, the mode table, the first commit and the stop write back'
  Minutes = 40
  Visible = 'static'
  Screen  = 'The desktops on both displays; every mode switch, display power action and GPU device restart blanks them once and brings them back; no test pattern is drawn except the solid colour of afbc-solid.'
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'the first HDMI port shows the desktop (any display; the premise below checks that it is on the first port)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display configuration and monitor power are set there)' }
  )
  # 前提：第一个口有接收端，整批开始前读一次（各片的期望都从第一个口的读数推出，没有接收端时推不出，判 INVALID 而不是 FAIL）。
  # 读法：gpudiag disp 的 connected 一行（查询时读第一个口的 HPD），gpudiag ports 的 port 0 一行（驱动最近一次结论：
  # 有没有 EDID、接收端名与首选模式）。两个工具直接写控制台，各起一个 pwsh 子进程收它的标准输出，原文照样留在证据里；
  # 末行 PORT0-SINK 写出读到的值：hpd、edid 取 1/0（读不到那一行时写 ?），known = 接收端名与首选模式都认得出。
  # 三条 absent 判据在不满足时把这一行原样写进 INVALID 的原因。只读查询，不改模式、不写开关。
  Preflight = @{
    Steps  = @(
      @{ Name = 'sink'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
        Args = @('-NoProfile', '-Command', '$x = Join-Path $PSHOME ''pwsh.exe''; $d = (& $x -NoProfile -File ''{pkg}\gpudiag.ps1'' disp 2>&1 | Out-String); $p = (& $x -NoProfile -File ''{pkg}\gpudiag.ps1'' ports 2>&1 | Out-String); $d; $p; $c = [regex]::Match($d, ''(?m)^\s+connected\s+(.*)$''); $l = [regex]::Match($p, ''(?m)^\s+port 0\s+(.*)$''); $t = $l.Groups[1].Value.Trim(); $hpd = if (-not $c.Success) { ''?'' } elseif ($c.Groups[1].Value -match ''(^| )port0( |$)'') { ''1'' } else { ''0'' }; $edid = if (-not $l.Success) { ''?'' } elseif ($t -match '', edid, receiver '') { ''1'' } else { ''0'' }; $rcv = ''unknown''; $pref = ''none''; if ($t -match ''receiver (.+?); preferred (\S+), committed '') { $rcv = $Matches[1]; $pref = $Matches[2] }; $known = if ($rcv -cne ''unknown'' -and $pref -cne ''none'') { ''1'' } else { ''0'' }; $what = if ($l.Success) { $t } else { ''no port 0 line in gpudiag ports'' }; ''PORT0-SINK hpd='' + $hpd + '' edid='' + $edid + '' known='' + $known + '' receiver='' + $rcv + '' preferred='' + $pref + '' (port 0: '' + $what + '')''') }
    )
    Checks = @(
      @{ Id = 'sink.read'; From = 'sink'; Kind = 'match'; Pattern = '^PORT0-SINK hpd=' }
      @{ Id = 'sink.hpd'; From = 'sink'; Kind = 'absent'; Pattern = '^PORT0-SINK hpd=(?!1 )' }
      @{ Id = 'sink.edid'; From = 'sink'; Kind = 'absent'; Pattern = '^PORT0-SINK hpd=\S+ edid=(?!1 )' }
      @{ Id = 'sink.known'; From = 'sink'; Kind = 'absent'; Pattern = '^PORT0-SINK hpd=\S+ edid=\S+ known=(?!1 )' }
    )
  }
  Slices  = @(
    # 开发板判据第 1～3 步：开关取缺省，重启 GPU 设备看快照、描述符与模式表、看启动后的第一次提交。
    # 期望由重启日志里新起的这一次推出（见文件头）；计数行按开关 ColorTransform 缺省为 1 时的 87 项。
    @{
      Name     = 'takeover'
      Minutes  = 3
      Seconds  = 180
      Why      = 'subject under test: the snapshot and the first commit after a GPU device restart are what this slice judges; two GPU device restarts (the runner waits 30 s after each and polls the device state; measured 47 s each) and one console step that reads the firmware timing and saves it (measured 25 to 33 s per console step, plus the -Native read-backs at 1.5 s and 6 s), plus the Linkr snap'
      # 前提：本次开机固件点亮了第一个口。快照是驱动加载时读到的第一个口的状态，停止设备按它写回。整板
      # 上电时第一个口的显示器关着，固件只点第二个口，第一个口的 VP2 留在待机（dsp_ctrl 带待机位，esmart2 窗口是固件写的
      # 1920x1080、未使能）；这次开机里每次重启 GPU 设备都把待机写回去：cfg_done 不自清、cmu_status 0x25a，带出 E 行
      # 'port 0 link: cmu_status has clock off bits'，下一次加载的快照仍是待机，第一次提交做完整换模式而不是沿用固件时序。
      # 显示器之后开机、唤醒或重启 GPU 设备都改不回来，只有两台显示器都开着时整板重启才行（开发板实测：12-25 04:08 Pixio
      # 关着时整板重启，20261225-0934 一批读到 'vp2 is NOT scanning out'、本片 FAIL；20261224-2013 一批是 Pixio 开着开的机，
      # 读到 'vp2 is scanning out'、本片 PASS）。
      # 读法：内核日志文件（与 .log.1）里最后一行驱动加载行之后的 'disp: port 0 takeover scan state:' 一行（dispout_core.c
      # 写），'vp2 is scanning out' 才满足；'is NOT scanning out' 或读不到时整片 INVALID，原因写出那一行与要怎么做。只读文件：
      # 先读末尾 16 MB，其中没有驱动加载行时读整个文件，再没有时连上 .log.1（开批时最后一次加载可能早于末尾 16 MB；两份
      # 64 MB 都读完的最坏情形在电脑上约 5 秒）。
      # 只写在用快照的 takeover 与 stop-restore 两片、不写在模块顶层：不重启设备的 resolutions、standby-wake 在同一次开机里
      # PASS（20261225-1012、0934 两批）；clone-oversize 与两片 attended-pixio 自己整板重启，不看开批时的这次开机，写在顶层会
      # 把它们一并拦下（在场批次任何一条前提不过即整批停下）。同一段脚本另写在 stop-restore、DSP-TOP-MODE 的模块顶层与
      # DSP-MPO-POOL:slots，四份逐字相同（tools\test\cases\board-run\03-keys-runner.ps1 核对）。
      Preflight = @{
        Steps  = @(
          @{ Name = 'scan'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
            Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$read = { param($f, [long]$n) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { if ($n -gt 0) { [void]$s.Seek([Math]::Max([long]0, $s.Length - $n), 'Begin') }; (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
$rx = 'rk3588gpu [0-9.]+ loaded \([^\r\n]*'
$k = & $read $L 16MB
$ld = [regex]::Matches($k, $rx)
if (-not $ld.Count) { $k = & $read $L 0; $ld = [regex]::Matches($k, $rx) }
if (-not $ld.Count) { $k = (& $read "$L.1" 0) + "`n" + $k; $ld = [regex]::Matches($k, $rx) }
if (-not $ld.Count) { 'PORT0-SCAN unknown: no driver load line (rk3588gpu <version> loaded) in ' + $L + ' or ' + $L + '.1'; return }
$m = $ld[$ld.Count - 1]
'LOAD ' + $m.Value
$t = [regex]::new('disp: port 0 takeover scan state: vp2 (is NOT scanning out|is scanning out) [^\r\n]*').Match($k, $m.Index)
if (-not $t.Success) { 'PORT0-SCAN unknown: no ''disp: port 0 takeover scan state'' line after the last driver load line in ' + $L; return }
if ($t.Groups[1].Value -ceq 'is scanning out') { 'PORT0-SCAN lit: ' + $t.Value; return }
'PORT0-SCAN dark: the firmware did not light the first HDMI port at this boot (its display was off at power-on); turn both displays on and reboot the whole board, then run again. Every GPU device restart and failed commit of this boot writes that standby state back to port 0: ' + $t.Value
'@) }
        )
        Checks = @(
          @{ Id = 'scan.read'; From = 'scan'; Kind = 'match'; Pattern = '^PORT0-SCAN (lit|dark|unknown): ' }
          @{ Id = 'scan.lit'; From = 'scan'; Kind = 'absent'; Pattern = '^PORT0-SCAN (?!lit: )' }
        )
      }
      Steps    = @(
        # 先重启一次 GPU 设备：停止设备把第一个口写回固件状态，新起的这一次读回的 VP2 时序就是固件时序，下一步从内核
        # 日志文件读它。开始时第一个口的目标时序不一定是固件模式（文件头“换模式的约定”）。
        @{ Name = 'restart0'; Action = 'restart-gpu' }
        # 把第一个口的桌面设成固件时序、1:1，存进显示配置：重启之后系统交的第一次提交才是固件模式本身。
        # 显示配置里存着别的桌面分辨率时（例如 1920x1080 缩放到 3840x2160），第一次提交只做第 6 步，判不到“沿用固件时序”；
        # 存着别的时序时（例如 1920x1080），第一次提交换时序，同样判不到。固件时序取内核日志文件末尾 16 MB（与 .log.1 的
        # 末尾 16 MB）里最后一行驱动加载行之后的 VP2 时序行；NOW 行是开始时的目标时序，只记录。
        # 两个前提各一行 Capture：目标 0 在桌面上（g1）、读得到固件时序（fw）；取不到时什么也不换，切片判 INVALID。
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240
          Capture = @(
            @{ Name = 'g1'; Pattern = '^G1 (?<value>\S+)$'; Premise = 'The first HDMI port (target 0) is in the desktop: display-topo -Mode query lists an active path to target 0 with its target mode.' }
            @{ Name = 'fw'; Pattern = '^FW (?<value>[0-9]+x[0-9]+@[0-9]+)$'; Premise = 'The kernel log file has the target 0 timing (VP2 readback) line of the driver load after restart0.' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\g1.txt", "$d\t0.txt" -ErrorAction SilentlyContinue
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
# 第一个 HDMI 口的目标号从查询的 rk target 行取（行按号排序，最低的那个就是第一个口），不写死 0。
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'T0 none: display-topo -Mode query lists no HDMI target; nothing switched'; return }
$rx = 'path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=(?<g>\S+)'
$m = $q | Select-String -Pattern $rx | Select-Object -First 1
if (-not $m -and @($q | Select-String -Pattern 'rk target [01]: available=True ').Count -ge 2) {
  & '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
  Start-Sleep -Seconds 2
  $q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
  $m = $q | Select-String -Pattern $rx | Select-Object -First 1
}
if (-not $m) {
  'T0 none: display-topo -Mode query lists no active path to target 0 (the first HDMI port is not in the desktop); nothing switched'
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
$g = $m.Matches[0].Groups['g'].Value
'G1 ' + $g
'NOW ' + $m.Matches[0].Groups['w'].Value + 'x' + $m.Matches[0].Groups['h'].Value + '@' + $m.Matches[0].Groups['hz'].Value
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$tail = { param($f) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { [void]$s.Seek([Math]::Max([long]0, $s.Length - 16MB), 'Begin'); (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
$k = (& $tail "$L.1") + "`n" + (& $tail $L)
$ld = [regex]::Matches($k, 'rk3588gpu [0-9.]+ loaded \(')
$fw = $null
if ($ld.Count) { $fw = [regex]::Match($k.Substring($ld[$ld.Count - 1].Index), 'disp\.vidpn: target 0 timing \(VP2 readback\): total [0-9]+x[0-9]+ active (?<w>[0-9]+)x(?<h>[0-9]+), (?<n>[0-9]+)/(?<dn>[1-9][0-9]*) Hz') }
if (-not $fw -or -not $fw.Success) { 'FW none: no target 0 timing (VP2 readback) line after the last driver load line in the tail of ' + $L + '; nothing switched'; return }
$w = [int]$fw.Groups['w'].Value
$h = [int]$fw.Groups['h'].Value
$hz = [int][math]::Round([double]$fw.Groups['n'].Value / [double]$fw.Groups['dn'].Value)
Set-Content -LiteralPath "$d\g1.txt" -Value $g
'FW ' + $w + 'x' + $h + '@' + $hz
& '{pkg}\display-mode.ps1' -Display $g -Width $w -Height $h -Hz $hz -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
'@) }
        # 重启设备收启动日志：开关取值、快照的值行、快照时钟核对与计数行、模式表与第一次提交。重启动作在设备回来之后
        # 至少再等 30 秒才取日志，第一次提交在驱动加载之后约 1 秒就到（开发板实测），所以不另设等待的步骤。
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # 第一次提交之后第一个口就是桌面，截一张图备查（不动画面）。
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      Extract  = @(
        # 固件留下的时序：新起的这一次读回 VP2 的时序行。像素时钟是总尺寸乘量得的刷新率，与 PHY0 无关。
        @{ Name = 'fw'; From = 'restart:klog'; After = 'rk3588gpu [0-9.]+ loaded \('
          Pattern = 'disp\.vidpn: target 0 timing \(VP2 readback\): total (?<htot>[0-9]+)x(?<vtot>[0-9]+) active (?<w>[0-9]+)x(?<h>[0-9]+), [0-9]+/1 Hz, hsync [0-9]+ Hz, pixel (?<clk>[0-9]+)000 Hz, progressive' }
        # 快照的窗口行：宽度与固件时序相同才取到（Join），高度在判据里按固件时序核对，行距另按宽 × 4 判。
        @{ Name = 'snapwin'; From = 'restart:klog'; After = 'rk3588gpu [0-9.]+ loaded \('; Join = 'fw'; On = 'w'
          Pattern = 'disp\.mode: port 0 snapshot: esmart2 9: .*, window (?<w>[0-9]+)x(?<sh>[0-9]+) pitch (?<sp>[0-9]+) \(0 = not known\), esmart3 6: ' }
        # 第一个口的 EDID：从开始读第一个口到读进目标 0 的缓存那一段。link max 与能用的模式条数取摘要行，长度取末行。
        @{ Name = 'edid'; From = 'restart:klog'; After = 'disp\.ddc: read: port 0 hdmi '; Until = 'disp\.ddc: read: [0-9]+ byte\(s\) into target 0 cache'
          Pattern = 'disp\.ddc: edid cta [0-9]+ \(rev [0-9]+, native dtd [0-9]+\), hdmi vsdb [0-9]+, link max (?<lmax>[0-9]+) khz; (?<n>[0-9]+) mode\(s\) within ' }
        @{ Name = 'edidlen'; From = 'restart:klog'; After = 'disp\.ddc: read: port 0 hdmi '; Until = 'disp\.ddc: read: [0-9]+ byte\(s\) into target 0 cache'
          Pattern = 'disp\.ddc: read: (?<len>[0-9]+) byte\(s\) into target 0 cache, edid valid' }
        # 去重之后报给系统的模式：每条一行 target 0 mode N，{#tmodes} 是条数。
        @{ Name = 'tmodes'; From = 'restart:klog'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = ' I disp\.vidpn: target 0 mode (?<i>[0-9]+): ' }
        # 快照 PHY0 前五项的期望按固件像素时钟查表：driver/dispout_pll.c 的 sRkgDispHdptxRopllTable
        # （共 21 档），码率 = 8 位像素时钟 × 10；五项照 dispout_hdptx.h 的写入计划：
        # 0x144 Mdiv、0x154 MdivAfc、0x164 (Pdiv<<4)|Refdiv、0x168 Sdiv<<4、0x178 = SdmEn ? 0x4f : 0x00。
        # 码率不是 10 的整数倍的两档（4611012 与 928125 kHz，只用于 10 位与 12 位）不在这里。
        @{ Name = 'ropll'; Join = 'fw'; On = 'clk'; Pattern = '^(?<clk>[0-9]+) (?<phy>[0-9a-f]{8}(?: [0-9a-f]{8}){4})$'
          Rows = @(
            '594000 0000007c 0000007c 00000011 00000000 0000004f'
            '371250 0000009b 0000009b 00000011 00000010 0000004f'
            '297000 0000007c 0000007c 00000011 00000010 0000004f'
            '185625 0000009b 0000009b 00000011 00000030 0000004f'
            '162000 00000087 00000087 00000011 00000030 00000000'
            '154000 000000c1 000000c1 00000011 00000050 0000004f'
            '148500 0000007b 0000007b 00000011 00000030 0000004f'
            '146250 0000007a 0000007a 00000011 00000030 0000004f'
            '119000 00000095 00000095 00000011 00000050 0000004f'
            '108000 00000087 00000087 00000011 00000050 00000000'
            '106500 00000059 00000059 00000011 00000030 0000004f'
            '85500 000000d6 000000d6 00000011 000000b0 0000004f'
            '83500 00000069 00000069 00000011 00000050 0000004f'
            '74250 0000007c 0000007c 00000011 00000070 0000004f'
            '65000 000000a2 000000a2 00000011 000000b0 0000004f'
            '50250 00000054 00000054 00000011 00000070 0000004f'
            '40000 00000064 00000064 00000011 000000b0 00000000'
            '33750 00000070 00000070 00000011 000000f0 0000004f'
            '27000 0000005a 0000005a 00000011 000000f0 00000000'
            '25175 00000054 00000054 00000011 000000f0 0000004f'
          ) }
      )
      Checks   = @(
        @{ Id = 'prep'; From = 'prep'; Kind = 'match'; Pattern = '^MODE RESULT .* failed=no' }
        @{ Id = 'switch'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.mode: FirstPortModeset 1 \(default\): port 0 mode switches are allowed \(snapshot restore on stop\)' }
        # 快照的值行：PHY0 前五项是固件像素时钟在锁相环表里的那一档；窗口是固件时序的宽高、行距宽 × 4（testing.md 第 1 步）。
        @{ Id = 'snapshot.values'; From = 'restart:klog'; Kind = 'match'; ForEach = 'ropll'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp\.mode: port 0 snapshot: cmu_status 0x[0-9a-f]+, phy 12: {phy} ' }
        @{ Id = 'snapshot.window'; From = 'restart:klog'; Kind = 'match'; ForEach = 'snapwin'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp\.mode: port 0 snapshot: esmart2 9: .*, window {w}x{h} pitch {sp} \(0 = not known\), esmart3 6: ' }
        @{ Id = 'snapshot.pitch'; Kind = 'value'; ForEach = 'snapwin'; Value = '{sp}'; Equals = '{w}*4' }
        @{ Id = 'snapshot.cluster'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 snapshot: cluster2 10: ' }
        # 快照时钟核对：VP2 时序那一支（固件像素时钟）与 PHY0 的 12 项逐项相同；计数行 87 项、两个时钟量都是固件像素时钟。
        @{ Id = 'clock'; From = 'restart:klog'; Kind = 'match'; ForEach = 'fw'; Pattern = 'disp\.mode: port 0 snapshot clock check ok: {clk} khz \(refresh 0 hz, 0 = 60 assumed\), ropll rate {clk}0 khz matches all 12 phy0 items \(candidate vp2 timing\)' }
        @{ Id = 'clock.nofail'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'snapshot clock check FAILED' }
        @{ Id = 'count'; From = 'restart:klog'; Kind = 'match'; ForEach = 'fw'; Pattern = 'disp\.mode: port 0 snapshot: 87 of 87 item\(s\) read \(.* esmart2 9, esmart3 6, cluster2 10, cluster3 10, mixers 8, 0 skipped\), pixel clock {clk} khz \(phy0 matched, the firmware clock is kept\), relock {clk} khz, dclk_vop2 mux 1' }
        # 第 2 步：描述符缓存的字节数是第一个口 EDID 的长度，系统先取 256 字节；模式表的条数与 link max 取 EDID 的摘要行，
        # 去重后的条数是 target 0 mode N 的行数，首条是固件模式。
        @{ Id = 'edid'; From = 'restart:klog'; Kind = 'match'; ForEach = 'edidlen'; Pattern = 'disp\.child: descriptor: uid 0 \(hdmi0\) edid read once \(direct\): status 0x00000000, {len} byte\(s\) cached' }
        @{ Id = 'edid.bytes'; From = 'restart:klog'; Kind = 'match'; ForEach = 'edidlen'; Pattern = 'disp\.child: descriptor: uid 0 \(hdmi0\): 256 byte\(s\) at offset 0 of {len} ' }
        @{ Id = 'modes'; From = 'restart:klog'; Kind = 'match'; ForEach = 'edid'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp\.vidpn: target 0 mode list: {n} mode\(s\) from edid \({n} pll-usable\), reported {#tmodes} after dedup, first [0-9]+x[0-9]+ clk [0-9]+ khz \(the firmware mode, the first commit keeps it\), link max {lmax} khz \(' }
        @{ Id = 'modes.first'; From = 'restart:klog'; Kind = 'match'; ForEach = 'fw'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp\.vidpn: target 0 mode list: .*, first {w}x{h} clk {clk} khz \(the firmware mode, the first commit keeps it\), ' }
        @{ Id = 'modes.add'; From = 'restart:klog'; Kind = 'match'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp\.vidpn: monitor modes: target 0 added {#tmodes} of {#tmodes} \(status 0x00000000\)' }
        # 第 3 步：第一次提交保持固件时序，一笔不写；新起的这一次到换模式之前没有改写第一个口的行。
        @{ Id = 'first'; From = 'restart:klog'; Kind = 'match'; ForEach = 'fw'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp\.mode: port 0 keeps the firmware timing: {w}x{h} clk {clk} khz total {htot}x{vtot} is what the firmware set \(snapshot clock {clk} khz\); no register written, .*phy0 untouched, recorded as the applied mode' }
        @{ Id = 'first.nocommit'; From = 'restart:klog'; Kind = 'absent'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp\.mode: port 0 commit: ' }
        @{ Id = 'first.nophy'; From = 'restart:klog'; Kind = 'absent'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp\.phy: port 0 ' }
        @{ Id = 'first.noprep'; From = 'restart:klog'; Kind = 'absent'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'prep check' }
        @{ Id = 'klog'; From = 'restart:klog'; Kind = 'klog-clean' }
      )
    }
    # 开发板判据第 4、5 步：扩展模式下换到 720p、再换回 1080p；720p 下把拓扑改为只用第二台；末步恢复开始时的模式。
    @{
      Name     = 'mode-720p-topo'
      Minutes  = 3
      Seconds  = 180
      Why      = 'three console steps that take the kernel log (measured 35 to 45 s each with the log) and two Linkr snaps; the 720p, single, extend and 1080p switches each wait for the -Native read-backs at 1.5 s and 6 s'
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on the second HDMI port too (the topology goes to the second display only)' })
      Steps    = @(
        # 先保证扩展模式（第一个口目标 0、第二个口目标 1 都出图），记下第一个口的 GDI 名与开始时的目标时序，再换到
        # 1280x720@60。扩展本来就是现状时 display-topo 什么也不改，日志里没有它的行。目标 0 没有活动路径时写 T0 none、
        # 什么也不换，Capture 的前提 g1 判 INVALID（文件头“换模式的约定”）。
        @{ Name = 'mode720'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Capture = @(
            @{ Name = 'g1'; Pattern = '^G1 (?<value>\S+)$'; Premise = 'The first HDMI port (target 0) is in the extended desktop: display-topo -Mode query lists an active path to target 0 with its target mode.' }
            @{ Name = 'after720'; Pattern = '^MODE RESULT .* after=(?<value>[0-9]+x[0-9]+)' }
          )
          Args = @('-NoProfile', '-Command', @'
& '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\g1.txt", "$d\t0.txt" -ErrorAction SilentlyContinue
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'T0 none: display-topo -Mode query lists no HDMI target; nothing switched'; return }
$m = $q | Select-String -Pattern ('path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=(?<g>\S+)') | Select-Object -First 1
if (-not $m) {
  'T0 none: display-topo -Mode query lists no active path to the first HDMI port (lowest target id; not in the desktop); nothing switched'
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
$g = $m.Matches[0].Groups['g'].Value
$w = [int]$m.Matches[0].Groups['w'].Value
$h = [int]$m.Matches[0].Groups['h'].Value
$hz = [int][math]::Round([double]$m.Matches[0].Groups['hz'].Value)
Set-Content -LiteralPath "$d\g1.txt" -Value $g
Set-Content -LiteralPath "$d\t0.txt" -Value "$w $h $hz"
'G1 ' + $g
'START ' + $w + 'x' + $h + '@' + $hz
& '{pkg}\display-mode.ps1' -Display $g -Width 1280 -Height 720 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
'@) }
        @{ Name = 'snap720'; Action = 'linkr-snap' }
        # 720p 下只留第二台显示器：报告的 scan address 那一行与 testing.md 第 5 步相同。
        @{ Name = 'single'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-topo.ps1'' -Mode single -Target 1 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() }; Start-Sleep -Seconds 2') }
        # 恢复扩展，换到 1080p（拓扑改过，第一个口的 GDI 名重新查询），最后恢复开始时的模式（固件模式），留给下一片一个
        # 相同的起点。恢复扩展时系统可能按显示配置直接交出 1080p，这时由它换时序、随后的 -Native 什么也不改：两种走法的
        # 换时序行都在这一步的日志里。恢复的结果写 BACK 行；1080p 的判据只认 1920x1080 的几何与锁相环参数，恢复换到别的
        # 模式时的行不混进来（Linkr 接第一个口时固件模式就是 1080p，恢复什么也不改）。截图在恢复之后，按上面的理由仍是 1080p
        # 桌面或第二个口的桌面。
        # 目标 0 在扩展之后没有活动路径时写 G1 none、什么也不换（restore 判 FAIL：拓扑没有恢复）；记下的开始时序读不到时
        # 写 BACK skipped，不拿 0x0 去切。
        @{ Name = 'mode1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $true
          Capture = @{ Name = 'after1080'; Pattern = '^MODE RESULT .* after=(?<value>[0-9]+x[0-9]+)' }
          Args = @('-NoProfile', '-Command', @'
& '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'G1 none: display-topo -Mode query lists no HDMI target after the extend; nothing switched'; return }
$m = $q | Select-String -Pattern ('path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=[0-9]+x[0-9]+ refresh=[0-9.]+ gdi=(?<g>\S+)') | Select-Object -First 1
if (-not $m) { 'G1 none: display-topo -Mode query lists no active path to the first HDMI port (lowest target id) after the extend; nothing switched'; return }
$g = $m.Matches[0].Groups['g'].Value
Set-Content -LiteralPath "$d\g1.txt" -Value $g
'G1 ' + $g
& '{pkg}\display-mode.ps1' -Display $g -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
$t = @("$(Get-Content -LiteralPath "$d\t0.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($t.Count -eq 3 -and $t[0] -match '^[1-9][0-9]+$' -and $t[1] -match '^[1-9][0-9]+$' -and $t[2] -match '^[1-9][0-9]*$') {
  & '{pkg}\display-mode.ps1' -Display $g -Width $t[0] -Height $t[1] -Hz $t[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK ' + $_.Line.Trim() }
} else { 'BACK skipped: t0.txt has no start mode of the first port; nothing switched' }
'@) }
        @{ Name = 'snap1080'; Action = 'linkr-snap' }
      )
      Extract  = @(
        # 目标 0 离开拓扑时驱动报的固件帧缓冲（宽、高、行距）。开始时的目标时序不一定是固件模式（30.0.1207.138 一批：开始时
        # 1920x1080，固件帧缓冲 3840x2160 pitch 15360），所以帧缓冲的尺寸取驱动这一行，下面只核对行距是宽 × 4。
        @{ Name = 'fb'; From = 'single:klog'; Pattern = ' fits the framebuffer (?<fw>[0-9]+)x(?<fh>[0-9]+) pitch (?<fp>[0-9]+); mst and cfg_done only, timing unchanged' }
      )
      Checks   = @(
        # testing.md 第 4 步：六步的日志行，720 与 1080 的锁相环参数（驱动锁相环表 742500、1485000 两档）与第 6 步的窗口行。
        @{ Id = '720.prep'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'disp\.hdmi: port 0 prep check: firmware state ok, nothing written' }
        # PHY 初始化按 TMDS 码率写：8 位色深时是像素时钟 74250 kHz 的 10 倍。
        @{ Id = '720.phy'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'disp\.phy: port 0 cmn init start \(tmds 742500 khz, bpc 8, ' }
        @{ Id = '720.ropll'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'disp\.phy: port 0 step 4/8: ropll entry \(mdiv 124 pdiv 1 refdiv 1 sdiv 7 sdm_en 1\)' }
        @{ Id = '720.lock'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'disp\.phy: port 0: pll locked \(grf status' }
        # VP2 按 1280x720 点亮（驱动的点亮行，时钟由上面 PHY 的两行判）。
        @{ Id = '720.vp2'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'disp\.vop2: port 0 light up {after720} rgb 8 bit: ' }
        @{ Id = '720.lane'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'lane locked' }
        # 第 6 步先关当前桌面窗口（标签随 AFBC 桌面是 CLUSTER2 或 ESMART2），记下新窗口的描述，等新提交的扫描地址。
        @{ Id = '720.layer'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description {after720} pitch 5120 target rect \([0-9]+,[0-9]+,[0-9]+,[0-9]+\) in {after720} waits for the new scan address of commit #' }
        @{ Id = '720.commit'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: {after720} clk 74250 khz vic 4 applied' }
        @{ Id = '1080.ropll'; From = 'mode1080:klog'; Kind = 'match'; Pattern = 'disp\.phy: port 0 step 4/8: ropll entry \(mdiv 123 pdiv 1 refdiv 1 sdiv 3 sdm_en 1\)' }
        @{ Id = '1080.layer'; From = 'mode1080:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description {after1080} pitch 7680 target rect \([0-9]+,[0-9]+,[0-9]+,[0-9]+\) in {after1080} waits for the new scan address of commit #' }
        @{ Id = '1080.commit'; From = 'mode1080:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: {after1080} clk 148500 khz vic [0-9]+ applied' }
        # testing.md 第 5 步：目标 0 离开拓扑时只换扫描地址，时序不变；720p 的窗口放得进固件帧缓冲，帧缓冲的行距是宽 × 4。
        @{ Id = 'single.addr'; From = 'single:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: commit: port 0 scan address 0x[0-9a-f]+ -> 0x[0-9a-f]+ \(firmware framebuffer\) confirmed: target 0 left the topology' }
        @{ Id = 'single.fit'; From = 'single:klog'; Kind = 'match'; Pattern = 'mode {after720} pitch 5120 .* fits the framebuffer [0-9]+x[0-9]+ pitch [0-9]+; mst and cfg_done only, timing unchanged' }
        @{ Id = 'single.fbpitch'; Kind = 'value'; ForEach = 'fb'; Value = '{fp}'; Equals = '{fw}*4' }
        @{ Id = 'restore'; From = 'mode1080'; Kind = 'match'; Pattern = '^BACK RESULT .* failed=no' }
        @{ Id = 'klog'; From = 'mode720:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog1080'; From = 'mode1080:klog'; Kind = 'klog-clean' }
      )
    }
    # 开发板判据第 6 步：720p 下重启 GPU 设备（按快照时钟重走 PHY0），再在不改模式时重启一次（写回同值，PHY0 一位不写）。
    @{
      Name     = 'stop-restore'
      Minutes  = 4
      Seconds  = 240
      Why      = 'subject under test: the stop write-back and its PHY0 relock are what this slice judges; three GPU device restarts (the runner waits 30 s after each and polls the device state; measured 47 s each) and one console step that reads the firmware timing and makes two -Native switches (each waits for the read-backs at 1.5 s and 6 s)'
      # 前提同 takeover：本次开机固件点亮了第一个口（读法与出处见 takeover 的前提注释，脚本逐字相同）。快照是待机时写回的
      # 就是待机，cfg_done 不自清，stop.done、stop.relock 一类判不过，那是开机时的接线，不是写回的错。
      Preflight = @{
        Steps  = @(
          @{ Name = 'scan'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
            Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$read = { param($f, [long]$n) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { if ($n -gt 0) { [void]$s.Seek([Math]::Max([long]0, $s.Length - $n), 'Begin') }; (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
$rx = 'rk3588gpu [0-9.]+ loaded \([^\r\n]*'
$k = & $read $L 16MB
$ld = [regex]::Matches($k, $rx)
if (-not $ld.Count) { $k = & $read $L 0; $ld = [regex]::Matches($k, $rx) }
if (-not $ld.Count) { $k = (& $read "$L.1" 0) + "`n" + $k; $ld = [regex]::Matches($k, $rx) }
if (-not $ld.Count) { 'PORT0-SCAN unknown: no driver load line (rk3588gpu <version> loaded) in ' + $L + ' or ' + $L + '.1'; return }
$m = $ld[$ld.Count - 1]
'LOAD ' + $m.Value
$t = [regex]::new('disp: port 0 takeover scan state: vp2 (is NOT scanning out|is scanning out) [^\r\n]*').Match($k, $m.Index)
if (-not $t.Success) { 'PORT0-SCAN unknown: no ''disp: port 0 takeover scan state'' line after the last driver load line in ' + $L; return }
if ($t.Groups[1].Value -ceq 'is scanning out') { 'PORT0-SCAN lit: ' + $t.Value; return }
'PORT0-SCAN dark: the firmware did not light the first HDMI port at this boot (its display was off at power-on); turn both displays on and reboot the whole board, then run again. Every GPU device restart and failed commit of this boot writes that standby state back to port 0: ' + $t.Value
'@) }
        )
        Checks = @(
          @{ Id = 'scan.read'; From = 'scan'; Kind = 'match'; Pattern = '^PORT0-SCAN (lit|dark|unknown): ' }
          @{ Id = 'scan.lit'; From = 'scan'; Kind = 'absent'; Pattern = '^PORT0-SCAN (?!lit: )' }
        )
      }
      Steps    = @(
        # 同 takeover：先重启一次 GPU 设备，读这一次加载的固件时序（开始时的目标时序不一定是固件模式）。
        @{ Name = 'restart0'; Action = 'restart-gpu' }
        # 同 takeover 的 prep：桌面设成固件时序 1:1 并存进显示配置，两次重启之后系统交回的都是固件模式，不改模式的那次
        # 写回才是逐项同值。随后同一步换到 720p（不存，M720 行）：两件事前后相接，没有判据读这一步的内核日志。
        # 前提（g1、fw）取不到时什么也不换，切片判 INVALID。
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Capture = @(
            @{ Name = 'g1'; Pattern = '^G1 (?<value>\S+)$'; Premise = 'The first HDMI port (target 0) is in the desktop: display-topo -Mode query lists an active path to target 0 with its target mode.' }
            @{ Name = 'fw'; Pattern = '^FW (?<value>[0-9]+x[0-9]+@[0-9]+)$'; Premise = 'The kernel log file has the target 0 timing (VP2 readback) line of the driver load after restart0.' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\g1.txt", "$d\t0.txt" -ErrorAction SilentlyContinue
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
# 第一个 HDMI 口的目标号从查询的 rk target 行取（行按号排序，最低的那个就是第一个口），不写死 0。
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'T0 none: display-topo -Mode query lists no HDMI target; nothing switched'; return }
$rx = 'path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=(?<g>\S+)'
$m = $q | Select-String -Pattern $rx | Select-Object -First 1
if (-not $m -and @($q | Select-String -Pattern 'rk target [01]: available=True ').Count -ge 2) {
  & '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
  Start-Sleep -Seconds 2
  $q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
  $m = $q | Select-String -Pattern $rx | Select-Object -First 1
}
if (-not $m) {
  'T0 none: display-topo -Mode query lists no active path to target 0 (the first HDMI port is not in the desktop); nothing switched'
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
$g = $m.Matches[0].Groups['g'].Value
'G1 ' + $g
'NOW ' + $m.Matches[0].Groups['w'].Value + 'x' + $m.Matches[0].Groups['h'].Value + '@' + $m.Matches[0].Groups['hz'].Value
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$tail = { param($f) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { [void]$s.Seek([Math]::Max([long]0, $s.Length - 16MB), 'Begin'); (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
$k = (& $tail "$L.1") + "`n" + (& $tail $L)
$ld = [regex]::Matches($k, 'rk3588gpu [0-9.]+ loaded \(')
$fw = $null
if ($ld.Count) { $fw = [regex]::Match($k.Substring($ld[$ld.Count - 1].Index), 'disp\.vidpn: target 0 timing \(VP2 readback\): total [0-9]+x[0-9]+ active (?<w>[0-9]+)x(?<h>[0-9]+), (?<n>[0-9]+)/(?<dn>[1-9][0-9]*) Hz') }
if (-not $fw -or -not $fw.Success) { 'FW none: no target 0 timing (VP2 readback) line after the last driver load line in the tail of ' + $L + '; nothing switched'; return }
$w = [int]$fw.Groups['w'].Value
$h = [int]$fw.Groups['h'].Value
$hz = [int][math]::Round([double]$fw.Groups['n'].Value / [double]$fw.Groups['dn'].Value)
Set-Content -LiteralPath "$d\g1.txt" -Value $g
'FW ' + $w + 'x' + $h + '@' + $hz
& '{pkg}\display-mode.ps1' -Display $g -Width $w -Height $h -Hz $hz -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
& '{pkg}\display-mode.ps1' -Display $g -Width 1280 -Height 720 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'M720 ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
'@) }
        # 换过模式时停止设备：写回先按写回用的时钟重走 PHY0。
        @{ Name = 'restart1'; Action = 'restart-gpu' }
        # 不改模式时再重启一次（这一步之前不动模式）。
        @{ Name = 'restart2'; Action = 'restart-gpu' }
      )
      Extract  = @(
        # 写回用的时钟是固件像素时钟：重启之后新起的这一次读回的固件时序（写回把固件状态整组写回，新的快照读到的就是它）。
        @{ Name = 'fw'; From = 'restart1:klog'; After = 'rk3588gpu [0-9.]+ loaded \('
          Pattern = 'disp\.vidpn: target 0 timing \(VP2 readback\): total [0-9]+x[0-9]+ active [0-9]+x[0-9]+, [0-9]+/1 Hz, hsync [0-9]+ Hz, pixel (?<clk>[0-9]+)000 Hz, progressive' }
        # 固件帧缓冲的地址：新起的这一次接管时记下的固件扫描地址（同一次开机不变）。
        @{ Name = 'fwpa'; From = 'restart1:klog'; After = 'rk3588gpu [0-9.]+ loaded \('
          Pattern = 'disp: port 0 taken over: (?:the acquire receipt|the per-boot record|the esmart2 readback) 0x(?<fwpa>[0-9a-f]{16}) recorded as the firmware scan address' }
        # 不改模式的那次写回的计数行：写了几项、其中几项已同值。按 at 并进下面的差异行，判两行对得上。
        @{ Name = 'cnt'; From = 'restart2:klog'
          Pattern = 'disp\.mode: port 0 restore \((?<at>stop)\): (?<cw>[0-9]+) written, (?<same>[0-9]+) already equal, ' }
        # 计数行之后的差异行：写回时现值与快照值不同的项（组、块内偏移、不同的位），按组号排，GRF、接口位、VP 时序与 HDMI
        # 排在最前；行尾写各组的项数，一行列不下的项只少列、不少计。VP 与 HDMI 的组名从行里取，判据不写死口号。
        # 不写这一行的驱动判 INVALID（Premise），依赖它的判据不出行。
        @{ Name = 'diff'; From = 'restart2:klog'; Join = 'cnt'; On = 'at'
          Premise = 'The driver writes the restore difference line after the count line; a driver without that line cannot be judged here.'
          Pattern = 'disp\.mode: port 0 restore \((?<at>stop)\): (?<n>[0-9]+) of [0-9]+ written item\(s\) differ from the snapshot: .*; by group grf [0-9]+, if [0-9]+, (?<vp>vp[0-9]+) [0-9]+, (?<hdmi>hdmi[0-9]+) [0-9]+, layer [0-9]+, ' }
      )
      Checks   = @(
        @{ Id = 'prep'; From = 'prep'; Kind = 'match'; Pattern = '^MODE RESULT .* failed=no' }
        @{ Id = 'stop.hpd'; From = 'restart1:klog'; Kind = 'match'; Pattern = 'disp\.hpd: poll thread stopped' }
        @{ Id = 'stop.relock'; From = 'restart1:klog'; Kind = 'match'; ForEach = 'fw'; Pattern = 'disp\.phy: port 0 relock \(stop\): re-running the phy init at {clk} khz \(pll, then lanes\)' }
        @{ Id = 'stop.relock.done'; From = 'restart1:klog'; Kind = 'match'; ForEach = 'fw'; Pattern = 'relock \(stop\) done: pll locked and lanes ready at {clk} khz' }
        @{ Id = 'stop.clock'; From = 'restart1:klog'; Kind = 'match'; ForEach = 'fw'; Pattern = 'disp\.mode: port 0 restore \(stop\): phy0 relock clock {clk} khz from exact' }
        @{ Id = 'stop.relock.ok'; From = 'restart1:klog'; Kind = 'match'; ForEach = 'fw'; Pattern = 'disp\.mode: port 0 restore \(stop\): phy0 relock {clk} khz ok, if 2: ' }
        # 停止设备时系统先把目标 0 撤出拓扑，驱动随即把第一个口的扫描地址换成固件帧缓冲；桌面窗口随后从 CLUSTER2
        # 搬回 ESMART2 时用的就是这个地址。所以写回时 ESMART2 的地址已是固件帧缓冲、不再写，交还时也不写
        # （开发板实测：每一次停止设备都是这三行）。
        @{ Id = 'stop.topo'; From = 'restart1:klog'; Kind = 'match'; ForEach = 'fwpa'; Pattern = 'disp\.vidpn: commit: port 0 scan address 0x[0-9a-f]+ -> 0x{fwpa} \(firmware framebuffer\) confirmed: target 0 left the topology' }
        @{ Id = 'stop.address'; From = 'restart1:klog'; Kind = 'match'; ForEach = 'fwpa'; Pattern = 'disp\.mode: port 0 restore \(stop\): esmart2 9: .* scan address {fwpa} -> firmware framebuffer {fwpa}: already the firmware framebuffer, not written' }
        # 计数行：87 项里除去 PHY0 的 12 项，其余 75 项都写（ColorTransform 缺省为 1 时多一项 3D 表控制寄存器）。
        @{ Id = 'stop.count'; From = 'restart1:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): 75 written, .* already equal, 0 skipped, 2 commit\(s\), 12 phy0 item\(s\) not written one by one \(phy0 re-initialized\), 0 no-clock refusal\(s\)' }
        @{ Id = 'stop.nohdmi'; From = 'restart1:klog'; Kind = 'absent'; Pattern = 'hdmi0 block skipped' }
        @{ Id = 'stop.done'; From = 'restart1:klog'; Kind = 'match'; Pattern = 'restore \(stop\) done: cfg_done self cleared' }
        @{ Id = 'stop.release'; From = 'restart1:klog'; Kind = 'match'; ForEach = 'fwpa'; Pattern = 'disp: port 0 released: scan address is already the firmware value 0x{fwpa} \(no write\)' }
        # 不改模式：写回第一行写 PHY0 自快照以来没动过，没有 disp.phy 行，计数行写 not re-initialized、75 项都写。
        # 已同值的项数不定：桌面在接管后从 ESMART2 挪到 CLUSTER2，停止设备只关它的使能位，其余窗口寄存器与层序留着桌面
        # 的值，写回把它们写回快照（开发板实测 75 项里 62 项同值）。哪些项不同、该不该不同由下面几条读差异行判。
        @{ Id = 'same.phy'; From = 'restart2:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): phy0 untouched since the snapshot, not re-initialized' }
        @{ Id = 'same.nophy'; From = 'restart2:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 ' }
        @{ Id = 'same.count'; From = 'restart2:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): 75 written, [0-9]+ already equal, 0 skipped, 2 commit\(s\), 12 phy0 item\(s\) not written one by one \(phy0 not re-initialized\), 0 no-clock refusal\(s\)' }
        # 差异行与计数行对得上：不同的项数加已同值的项数等于写数。
        @{ Id = 'same.diff'; Kind = 'value'; ForEach = 'diff'; Value = '{n}+{same}'; Equals = '{cw}' }
        # GRF、接口位与 VP 时序一项都不同：不改模式时它们写回的就是现值。这几组排在列项最前，有不同的项时第一项就是它，
        # 摘录（行首 200 字符）写出项名、偏移与不同的位；行尾这几组的项数不为 0 时同样判 FAIL。
        # 唯一放过的一项：VP 的 DSP_VTOTAL_VS_END（VP 基址 + 0x50，VP0～VP3 是 0xc50～0xf50）只有 bit15 sw_dsp_vtotal_imd
        # 不同、VP 组只有这一项。时序相同的提交（只换窗口）之后帧长引擎在下一次帧开始把名义总行数带立即生效位写回
        # （dispout_vrr.c 的 RkgDispVrrCommitSameTiming → RkgDispVrrExit → RkgDispVrrOnFrameStart，写值见 dispout_vrr_calc.c
        # 的 RkgVrrCalcWrite），总行数与场同步结束行不变，不是时序变了（开发板实测 30.0.1207.138：vp2 0xe50^00008000，
        # 计数行 VRR 各项为 0，这一笔不计数）。
        @{ Id = 'same.fixed'; From = 'restart2:klog'; Kind = 'absent'; ForEach = 'diff'; Pattern = 'disp\.mode: port 0 restore \(stop\): [0-9]+ of [0-9]+ written item\(s\) differ from the snapshot: (?:(?:grf|if) 0x|{vp} (?!0x[c-f]50\^00008000[,;])|.*; by group grf (?:[1-9]|0, if [1-9]|0, if 0, {vp} (?:[2-9]|[1-9][0-9])))' }
        # HDMI 只允许 PKTSCHED_PKT_EN（0xaa8）的音频包位不同：点亮后按显示器配置音频包（ACR 0x2、音频采样 0x4、音频元数据
        # 0x100、音频信息帧 0x8000），停止设备按设计不关音频（链路关掉后音频包随之停），快照里这几位是关的。HDMI 的其他项或其他位
        # 不同、或 HDMI 有两项以上不同都判 FAIL，摘录写出那一行。
        @{ Id = 'same.hdmi'; From = 'restart2:klog'; Kind = 'absent'; ForEach = 'diff'; Pattern = 'disp\.mode: port 0 restore \(stop\): [0-9]+ of [0-9]+ written item\(s\) differ from the snapshot: (?:(?:[^;]*, )?{hdmi} (?!0xaa8\^0000[08][01]0[0246](?:,|;))|.*; by group .*, {hdmi} (?:[2-9]|[1-9][0-9]))' }
        # 窗口块（桌面窗口、光标、两个 Cluster 与混合器 4、5）与层序的项允许不同，只记录这一行。
        @{ Id = 'same.list'; From = 'restart2:klog'; Kind = 'info'; ForEach = 'diff'; Pattern = 'disp\.mode: port 0 restore \(stop\): [0-9]+ of [0-9]+ written item\(s\) differ from the snapshot: ' }
      )
    }
    # 开发板判据第 9 步：换分辨率（含缩放）。每次切换有一行窗口描述，随后同一次切换的整表写或翻页在同一帧内到达；
    # 没有 2 秒没写成的行，内核日志 E 0。末步恢复开始时的模式。
    @{
      Name     = 'resolutions'
      Minutes  = 4
      Seconds  = 240
      Why      = 'four console steps that take the kernel log (measured 35 to 45 s each with the log); the -Native switches each wait for the read-backs at 1.5 s and 6 s, and the restore at the end applies the saved display configuration once'
      Steps    = @(
        # 只读：存下开始时的显示配置（两条活动路径、两个口的桌面与输出时序），片末的还原步按这个文件重建。
        # 这一片会把第一个口换到三个模式，back1080 只把输出时序换回开始时的值；-Native 同时把桌面也换到那个尺寸，
        # 开始时的桌面尺寸（开机时是 1920x1080，输出时序 3840x2160）没有别处记着，只能整份存下来再还原。
        @{ Name = 'save'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'saved'; Pattern = '^RES TOPO *RESULT mode=save validate=none apply=none verify=ok'
                       Premise = 'display-topo.ps1 -Mode save writes the active paths of the HDMI ports to the file the restore step rebuilds them from.' }
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-topo.ps1'' -Mode save -File ''C:\rock5t\tmp\dsp-hdmi-p0\topo.json'' *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''RES TOPO '' + $_.Line.Trim() }') }
        # 扩展模式（两个 HDMI 目标都可用时才设），记下第一个口的 GDI 名与开始时的目标时序，再换到 1280x720@60。
        # 目标 0 没有活动路径时写 T0 none、什么也不换，前提 g1 判 INVALID（文件头“换模式的约定”）。
        @{ Name = 'mode720'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Capture = @(
            @{ Name = 'g1'; Pattern = '^G1 (?<value>\S+)$'; Premise = 'The first HDMI port (target 0) is in the desktop: display-topo -Mode query lists an active path to target 0 with its target mode.' }
            @{ Name = 'after720'; Pattern = '^MODE RESULT .* after=(?<value>[0-9]+x[0-9]+)' }
          )
          Args = @('-NoProfile', '-Command', @'
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
if (@($q | Select-String -Pattern 'rk target [01]: available=True ').Count -ge 2) {
  & '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
  Start-Sleep -Seconds 2
  $q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
} else { 'TOPO fewer than two HDMI targets available, extend skipped' }
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\g1.txt", "$d\t0.txt" -ErrorAction SilentlyContinue
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'T0 none: display-topo -Mode query lists no HDMI target; nothing switched'; return }
$m = $q | Select-String -Pattern ('path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=(?<g>\S+)') | Select-Object -First 1
if (-not $m) {
  'T0 none: display-topo -Mode query lists no active path to the first HDMI port (lowest target id; not in the desktop); nothing switched'
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
$g = $m.Matches[0].Groups['g'].Value
$w = [int]$m.Matches[0].Groups['w'].Value
$h = [int]$m.Matches[0].Groups['h'].Value
$hz = [int][math]::Round([double]$m.Matches[0].Groups['hz'].Value)
Set-Content -LiteralPath "$d\g1.txt" -Value $g
Set-Content -LiteralPath "$d\t0.txt" -Value "$w $h $hz"
'G1 ' + $g
'START ' + $w + 'x' + $h + '@' + $hz
& '{pkg}\display-mode.ps1' -Display $g -Width 1280 -Height 720 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
'@) }
        @{ Name = 'mode1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'after1080'; Pattern = '^MODE RESULT .* after=(?<value>[0-9]+x[0-9]+)' }
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 2') }
        # 源 3840x2160、目标保持 1920x1080（缩放）：时序相同、只做第 6 步。窗口描述行在提交之后约 0.9 秒才到（开发板实测），
        # 多等 1 秒。目标时序从 -Query 的读回取，不写死。
        # 读的是 -Query 的桌面图像段：`path[i] gdi=… sourceMode(desktop)=宽x高 targetMode=宽x高@刷新率`（display-mode.ps1 的
        # Format-CcdVmPath，QDC_VIRTUAL_MODE_AWARE）。老格式的 `sourceMode=… total=… vsync=n/d`（Format-CcdPath）只在不带
        # 虚拟模式位的读里出现，-Query 不打，按它解析会一条也匹配不到、整步写 SCALE none 而不换模式。
        @{ Name = 'scale'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'afterscale'; Pattern = '^MODE RESULT .* after=(?<value>[0-9]+x[0-9]+)' }
          Args = @('-NoProfile', '-Command', @'
$g = Get-Content -LiteralPath 'C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'
$q = @(& '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream)
$p = @(); foreach ($line in $q) { if ($line -match 'gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=[0-9]+x[0-9]+ targetMode=([0-9]+)x([0-9]+)@([0-9.]+)') { $p += [pscustomobject]@{ G = $Matches[1]; T = [long]$Matches[2]; W = $Matches[3]; H = $Matches[4]; HZ = [double]$Matches[5] } } }
$t = $p | Where-Object { $_.G -eq $g } | Sort-Object T | Select-Object -First 1
if (-not $t -or $t.HZ -le 0) { 'SCALE none: display-mode -Query lists no active target timing of the first port; nothing switched'; return }
$hz = [int][math]::Round($t.HZ)
$target = $t.W + 'x' + $t.H + '@' + $hz
& '{pkg}\display-mode.ps1' -Display $g -Width 3840 -Height 2160 -Target $target -Scaling aspect *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
'@) }
        # 切回 1920x1080，再恢复开始时的模式（BACK 行），留给下一片一个相同的起点。back 的两条判据只认 1920x1080 的描述与
        # 缓冲，恢复换到别的模式时的行不混进来（Linkr 接第一个口时固件模式就是 1080p，恢复什么也不改）。
        @{ Name = 'back1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$g = Get-Content -LiteralPath "$d\g1.txt"
& '{pkg}\display-mode.ps1' -Display $g -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
$t = @("$(Get-Content -LiteralPath "$d\t0.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($t.Count -eq 3 -and $t[0] -match '^[1-9][0-9]+$' -and $t[1] -match '^[1-9][0-9]+$' -and $t[2] -match '^[1-9][0-9]*$') {
  & '{pkg}\display-mode.ps1' -Display $g -Width $t[0] -Height $t[1] -Hz $t[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK ' + $_.Line.Trim() }
} else { 'BACK skipped: t0.txt has no start mode of the first port; nothing switched' }
'@) }
        # 片末一定做：按 save 存下的文件重建开始时的显示配置（两条活动路径、两个口的桌面与输出时序），
        # 留给下一片与开跑时相同的起点。只把输出时序换回去不够：-Native 把桌面也换成了那个尺寸。
        @{ Name = 'resback'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; Finally = $true
          Args = @('-NoProfile', '-Command', '$f = ''C:\rock5t\tmp\dsp-hdmi-p0\topo.json''; if (Test-Path -LiteralPath $f) { & ''{pkg}\display-topo.ps1'' -Mode restore -File $f *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''RES BACK '' + $_.Line.Trim() } } else { ''RES BACK none: no saved display configuration file '' + $f }') }
      )
      Checks   = @(
        # 每次切换记下待写描述，随后整表写在一帧内到：驱动写 'port 0 window description of commit #N: the whole
        # window table is written by a flip'（或每帧路径的 flip issued）。描述行有两种，按这次提交换不换时序分开：
        # 换时序（mode720／mode1080）是第 6 步先关当前桌面窗口，写 'port 0 layer: CLUSTER2 closed …; the window
        # description WxH pitch P target rect … waits for the new scan address of commit #N'（标签随 AFBC 桌面是
        # CLUSTER2 或 ESMART2）；时序没变、只换窗口几何（scale 与 back1080：桌面缩放、原生时序不动）走的是
        # dispout_mode_k.h 里同一个口的第三种提交结果 layer only，写 'port 0 commit: layer only: the window description WxH
        # pitch P … is recorded, waiting for the new scan address of commit #N; no register written'——窗口不关，
        # 待写描述由后到的翻页整表写。两档都满足“描述记下了、等这次提交的扫描地址”，所以两种措辞都收；
        # 描述宽高与整表写的判据不放松，真故障仍判 FAIL。
        @{ Id = '720.desc'; From = 'mode720:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed .*; the window description .* waits for the new scan address of commit #' }
        @{ Id = '720.table'; From = 'mode720:klog'; Kind = 'match'; Pattern = '(disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip|flip issued)' }
        @{ Id = '1080.desc'; From = 'mode1080:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed .*; the window description .* waits for the new scan address of commit #' }
        @{ Id = '1080.table'; From = 'mode1080:klog'; Kind = 'match'; Pattern = '(disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip|flip issued)' }
        @{ Id = 'scale.desc'; From = 'scale:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 (layer: [A-Z0-9]+ closed .*; the window description {afterscale} .* waits for the new scan address of commit #|commit: layer only: the window description {afterscale} .* is recorded, waiting for the new scan address of commit #)' }
        @{ Id = 'scale.table'; From = 'scale:klog'; Kind = 'match'; Pattern = '(disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip|flip issued)' }
        @{ Id = 'back.desc'; From = 'back1080:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 (layer: [A-Z0-9]+ closed .*; the window description {after1080} .* waits for the new scan address of commit #|commit: layer only: the window description {after1080} .* is recorded, waiting for the new scan address of commit #)' }
        @{ Id = 'back.table';From = 'back1080:klog'; Kind = 'match'; Pattern = '(disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip \(buffer {after1080} |flip issued)' }
        # testing.md 第 9 步：没有 2 秒没写成的行，内核日志 E 0。
        @{ Id = 'notwritten'; From = 'scale:klog'; Kind = 'absent'; Pattern = 'port 0 window description .* not written after' }
        @{ Id = 'restore'; From = 'back1080'; Kind = 'match'; Pattern = '^BACK RESULT .* failed=no' }
        @{ Id = 'klog'; From = 'mode720:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog1080'; From = 'mode1080:klog'; Kind = 'klog-clean' }
        @{ Id = 'klogscale'; From = 'scale:klog'; Kind = 'klog-clean' }
        @{ Id = 'klogback'; From = 'back1080:klog'; Kind = 'klog-clean' }
        # 开始时的显示配置存下来了，片末按它重建：restore 报 verify=ok（两条路径与两个口的模式都回到文件里的样子）。
        @{ Id = 'saved'; From = 'save'; Kind = 'match'; Pattern = '^RES TOPO *RESULT mode=save validate=none apply=none verify=ok' }
        @{ Id = 'resback'; From = 'resback'; Kind = 'match'; Pattern = '^RES BACK *RESULT mode=restore .* verify=ok' }
      )
    }
    # 开发板判据第 10 步：宽度不是 64 倍数的模式与表外码率。720x576@50、720x480@60、1360x768@60、1024x768@30，
    # 再恢复开始时的模式；第二个口切 720x480@60 看它的窗口计划行。每次切换的源模式行距 S、第 6 步的行距 P
    # 与分配行距 Q 三者相等；末步重启设备读停止设备的计数行（downgrade_pitch=0）。
    # 模式只在第一个口的模式表里有时才切：没有时那一步写 SKIP-MODE，这一档的判据各判 SKIP（接 4K 显示器时
    # 模式表里通常只有 720x480@60）。
    @{
      Name     = 'odd-timings'
      Minutes  = 5
      Seconds  = 300
      Why      = 'subject under test: the widths that are not a multiple of 64 and the out-of-table pixel clock are what this slice judges; five console steps that take the kernel log (measured 35 to 45 s each with the log; a mode missing from the mode list costs the step without a switch), one GPU device restart for the stop counters (measured 47 s) and one Linkr snap'
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on the second HDMI port too (its window plan at 720x480 is judged)' })
      Steps    = @(
        # 扩展模式，两个口的 GDI 名与开始时的目标时序，再切第一档。三件事前后相接；扩展本来就是现状时 display-topo 什么也
        # 不改，日志里没有它的行，这一档的判据只认 720x576 的几何。两个目标任一没有活动路径时写 G<n> none、什么也不换，
        # 前提 g1、g2 判 INVALID（文件头“换模式的约定”）。
        @{ Name = 'm576'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Capture = @(
            @{ Name = 'g1'; Pattern = '^G1 (?<value>\S+) START '; Premise = 'The first HDMI port (target 0) is in the extended desktop: display-topo -Mode query lists an active path to target 0 with its target mode.' }
            @{ Name = 'g2'; Pattern = '^G2 (?<value>\S+) START '; Premise = 'The second HDMI port (target 1) is in the extended desktop: display-topo -Mode query lists an active path to target 1 with its target mode.' }
          )
          Args = @('-NoProfile', '-Command', @'
& '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\g1.txt", "$d\g2.txt", "$d\t0.txt", "$d\t1.txt" -ErrorAction SilentlyContinue
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$ok = $true
foreach ($n in 0, 1) {
  $m = $q | Select-String -Pattern ('path\[[0-9]+\] rk=yes .* target=' + $n + ' active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=(?<g>\S+)') | Select-Object -First 1
  if (-not $m) { 'G' + ($n + 1) + ' none: display-topo -Mode query lists no active path to target ' + $n; $ok = $false; continue }
  $g = $m.Matches[0].Groups['g'].Value
  $t = $m.Matches[0].Groups['w'].Value + ' ' + $m.Matches[0].Groups['h'].Value + ' ' + [int][math]::Round([double]$m.Matches[0].Groups['hz'].Value)
  Set-Content -LiteralPath ("$d\g" + ($n + 1) + '.txt') -Value $g
  Set-Content -LiteralPath ("$d\t" + $n + '.txt') -Value $t
  'G' + ($n + 1) + ' ' + $g + ' START ' + $t
}
if (-not $ok) {
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  'nothing switched'
  return
}
$g = Get-Content -LiteralPath "$d\g1.txt"
if (@(& '{pkg}\display-mode.ps1' -ListModes -Display $g *>&1 | Out-String -Stream) -match '^ *MODE 720x576@50$') {
  & '{pkg}\display-mode.ps1' -Display $g -Width 720 -Height 576 -Hz 50 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
  Start-Sleep -Seconds 2
} else { 'SKIP-MODE 720x576@50 is not in the mode list of the first port' }
'@) }
        @{ Name = 'm480'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$g = Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt''; if (@(& ''{pkg}\display-mode.ps1'' -ListModes -Display $g *>&1 | Out-String -Stream) -match ''^ *MODE 720x480@60$'') { & ''{pkg}\display-mode.ps1'' -Display $g -Width 720 -Height 480 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 2 } else { ''SKIP-MODE 720x480@60 is not in the mode list of the first port'' }') }
        @{ Name = 'm1360'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$g = Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt''; if (@(& ''{pkg}\display-mode.ps1'' -ListModes -Display $g *>&1 | Out-String -Stream) -match ''^ *MODE 1360x768@60$'') { & ''{pkg}\display-mode.ps1'' -Display $g -Width 1360 -Height 768 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 2 } else { ''SKIP-MODE 1360x768@60 is not in the mode list of the first port'' }') }
        # 1024x768@30 是 testing.md 第 10 步指定的一档；匹配串由这次请求的三个数拼出，判据不另写一遍分辨率。
        @{ Name = 'm1024'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$w = 1024; $h = 768; $hz = 30
$m = '' + $w + 'x' + $h + '@' + $hz
$g = Get-Content -LiteralPath 'C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'
if (@(& '{pkg}\display-mode.ps1' -ListModes -Display $g *>&1 | Out-String -Stream) -match ('^ *MODE ' + $m + '$')) {
  & '{pkg}\display-mode.ps1' -Display $g -Width $w -Height $h -Hz $hz -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
  Start-Sleep -Seconds 2
} else { 'SKIP-MODE ' + $m + ' is not in the mode list of the first port' }
'@) }
        # 恢复第一个口开始时的模式（BACK 行），再让第二个口切 720x480@60（换时序）、恢复它开始时的模式（BACK1 行）。两件事
        # 前后相接，这一步的判据只认第二个口的 720x480 计划行与两行恢复。第二个口的模式表里没有 720x480@60 时写 SKIP-MODE1，
        # 那一条判 SKIP。记下的开始时序读不到时写 BACK skipped / G2 none，不拿 0x0 去切、不切主屏。
        @{ Name = 'port1'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$ok = { param($t) $t.Count -eq 3 -and $t[0] -match '^[1-9][0-9]+$' -and $t[1] -match '^[1-9][0-9]+$' -and $t[2] -match '^[1-9][0-9]*$' }
$g = "$(Get-Content -LiteralPath "$d\g1.txt" -ErrorAction SilentlyContinue)"
$t = @("$(Get-Content -LiteralPath "$d\t0.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($g -and (& $ok $t)) {
  & '{pkg}\display-mode.ps1' -Display $g -Width $t[0] -Height $t[1] -Hz $t[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK ' + $_.Line.Trim() }
  Start-Sleep -Seconds 2
} else { 'BACK skipped: g1.txt or t0.txt has no start mode of the first port; nothing switched' }
$g = "$(Get-Content -LiteralPath "$d\g2.txt" -ErrorAction SilentlyContinue)"
$t = @("$(Get-Content -LiteralPath "$d\t1.txt" -ErrorAction SilentlyContinue)" -split ' ')
if (-not $g -or -not (& $ok $t)) { 'G2 none: g2.txt or t1.txt has no start mode of the second port; nothing switched'; return }
if (@(& '{pkg}\display-mode.ps1' -ListModes -Display $g *>&1 | Out-String -Stream) -match '^ *MODE 720x480@60$') {
  & '{pkg}\display-mode.ps1' -Display $g -Width 720 -Height 480 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
  Start-Sleep -Seconds 2
  & '{pkg}\display-mode.ps1' -Display $g -Width $t[0] -Height $t[1] -Hz $t[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK1 ' + $_.Line.Trim() }
} else { 'SKIP-MODE1 720x480@60 is not in the mode list of the second port' }
'@) }
        @{ Name = 'snap'; Action = 'linkr-snap' }
        # 停止设备收计数行：每次切换都不降级（downgrade_pitch=0）。
        @{ Name = 'restart'; Action = 'restart-gpu' }
      )
      Extract  = @(
        # 每次切换的提交行取送第一个口（target mask 0x1）的源模式报的行距 S；源号随拓扑变，不写死。
        # 下面的判据要求第 6 步的 P 等于 S，分配行的 Q 与翻页写表的缓冲行距按布局核（见 same.alloc 上的说明）。
        @{ Name = 's576'; From = 'm576:klog'; Pattern = 'disp\.vidpn: commit: source [0-9]+(?: #[0-9]+)? 720x576 stride (?<stride>[0-9]+) fmt [0-9]+ rot [0-9]+ -> visible 1 target mask 0x1 '
          SkipWhen = @{ From = 'm576'; Present = '(?m)^SKIP-MODE '; Text = '720x576@50 is not in the mode list of the first port' } }
        @{ Name = 's480'; From = 'm480:klog'; Pattern = 'disp\.vidpn: commit: source [0-9]+(?: #[0-9]+)? 720x480 stride (?<stride>[0-9]+) fmt [0-9]+ rot [0-9]+ -> visible 1 target mask 0x1 '
          SkipWhen = @{ From = 'm480'; Present = '(?m)^SKIP-MODE '; Text = '720x480@60 is not in the mode list of the first port' } }
        @{ Name = 's1360'; From = 'm1360:klog'; Pattern = 'disp\.vidpn: commit: source [0-9]+(?: #[0-9]+)? 1360x768 stride (?<stride>[0-9]+) fmt [0-9]+ rot [0-9]+ -> visible 1 target mask 0x1 '
          SkipWhen = @{ From = 'm1360'; Present = '(?m)^SKIP-MODE '; Text = '1360x768@60 is not in the mode list of the first port' } }
        @{ Name = 's1024'; From = 'm1024:klog'; Pattern = 'disp\.vidpn: commit: source [0-9]+(?: #[0-9]+)? 1024x768 stride (?<stride>[0-9]+) fmt [0-9]+ rot [0-9]+ -> visible 1 target mask 0x1 '
          SkipWhen = @{ From = 'm1024'; Present = '(?m)^SKIP-MODE '; Text = '1024x768@30 is not in the mode list of the first port' } }
      )
      Checks   = @(
        # testing.md 第 10 步：宽度 720 的源模式行距 3072、1360 的 5632（第 6 步的窗口描述行）；1024x768@30 的锁相环参数、锁定与提交。
        @{ Id = '576.pitch'; From = 'm576:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description 720x576 pitch 3072 '
          SkipWhen = @{ From = 'm576'; Present = '(?m)^SKIP-MODE '; Text = '720x576@50 is not in the mode list of the first port' } }
        @{ Id = '480.pitch'; From = 'm480:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description 720x480 pitch 3072 '
          SkipWhen = @{ From = 'm480'; Present = '(?m)^SKIP-MODE '; Text = '720x480@60 is not in the mode list of the first port' } }
        @{ Id = '1360.pitch'; From = 'm1360:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description 1360x768 pitch 5632 '
          SkipWhen = @{ From = 'm1360'; Present = '(?m)^SKIP-MODE '; Text = '1360x768@60 is not in the mode list of the first port' } }
        # 第 6 步的 P 取提交行报出的 S（720 宽 3072、1360 宽 5632，1024 宽与它们按同一规则）。
        @{ Id = '576.same.pitch'; From = 'm576:klog'; Kind = 'match'; ForEach = 's576'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description 720x576 pitch {stride} ' }
        @{ Id = '480.same.pitch'; From = 'm480:klog'; Kind = 'match'; ForEach = 's480'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description 720x480 pitch {stride} ' }
        @{ Id = '1360.same.pitch'; From = 'm1360:klog'; Kind = 'match'; ForEach = 's1360'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description 1360x768 pitch {stride} ' }
        @{ Id = '1024.same.pitch'; From = 'm1024:klog'; Kind = 'match'; ForEach = 's1024'; Pattern = 'disp\.mode: port 0 layer: [A-Z0-9]+ closed \(.*\); the window description [0-9]+x[0-9]+ pitch {stride} ' }
        # 分配行的 Q 与翻页写表的缓冲行距按主表面的布局核，不一律等于 S。线性主表面的行距按 256 字节对齐，等于 S；AFBC
        # 主表面（桌面缺省）的行距是 Wb × 64（Wb = ⌈宽 ÷ 16⌉，driver/rk3588gpu_wddm.h 第 15 节与 driver/surfdesc.h 的
        # RkgSurfAfbcSize），720 宽 2880、1360 宽 5440、1024 宽 4096。翻页按分配记录的布局写整张窗口表（线性 VIR =
        # 行距 ÷ 4，AFBC 头表行距按超块列数算），不按第 6 步描述的 P 扫，所以 Q 与 S 不同不会斜。
        # [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1376-1385、1433、1444]
        # 30.0.1207.553 一批 Pixio 接第一个口：720x480 主表面 pitch 2880 layout afbc，旧判据要 Q = S 判了 FAIL。
        @{ Id = '576.same.alloc'; From = 'm576:klog'; Kind = 'match'; ForEach = 's576'; Pattern = 'surf alloc .* created: 720x576 dxgi fmt [0-9]+ -> d3dddi fmt [0-9]+ pitch (?:{stride}|2880)\b' }
        @{ Id = '480.same.alloc'; From = 'm480:klog'; Kind = 'match'; ForEach = 's480'; Pattern = 'surf alloc .* created: 720x480 dxgi fmt [0-9]+ -> d3dddi fmt [0-9]+ pitch (?:{stride}|2880)\b' }
        @{ Id = '1360.same.alloc'; From = 'm1360:klog'; Kind = 'match'; ForEach = 's1360'; Pattern = 'surf alloc .* created: 1360x768 dxgi fmt [0-9]+ -> d3dddi fmt [0-9]+ pitch (?:{stride}|5440)\b' }
        @{ Id = '1024.same.alloc'; From = 'm1024:klog'; Kind = 'match'; ForEach = 's1024'; Pattern = 'surf alloc .* created: [0-9]+x[0-9]+ dxgi fmt [0-9]+ -> d3dddi fmt [0-9]+ pitch (?:{stride}|4096)\b' }
        # 窗口表由翻页写成，写表用的缓冲行距与布局相配：线性时等于 S，AFBC 时等于 Wb × 64。
        @{ Id = '576.same.flip'; From = 'm576:klog'; Kind = 'match'; ForEach = 's576'; Pattern = 'disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip \(buffer 720x576 pitch (?:{stride} layout linear|2880 layout afbc), ' }
        @{ Id = '480.same.flip'; From = 'm480:klog'; Kind = 'match'; ForEach = 's480'; Pattern = 'disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip \(buffer 720x480 pitch (?:{stride} layout linear|2880 layout afbc), ' }
        @{ Id = '1360.same.flip'; From = 'm1360:klog'; Kind = 'match'; ForEach = 's1360'; Pattern = 'disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip \(buffer 1360x768 pitch (?:{stride} layout linear|5440 layout afbc), ' }
        @{ Id = '1024.same.flip'; From = 'm1024:klog'; Kind = 'match'; ForEach = 's1024'; Pattern = 'disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip \(buffer [0-9]+x[0-9]+ pitch (?:{stride} layout linear|4096 layout afbc), ' }
        # 32500 kHz 不在锁相环表里，参数由驱动的算式给出（主机单测 D79 的 32.5 MHz 一格）。
        @{ Id = '1024.ropll'; From = 'm1024:klog'; Kind = 'match'; Pattern = 'disp\.phy: port 0 step 4/8: ropll entry \(mdiv 109 pdiv 1 refdiv 1 sdiv 15 sdm_en 1\)'
          SkipWhen = @{ From = 'm1024'; Present = '(?m)^SKIP-MODE '; Text = '1024x768@30 is not in the mode list of the first port' } }
        @{ Id = '1024.lock'; From = 'm1024:klog'; Kind = 'match'; Pattern = 'disp\.phy: port 0: pll locked \(grf status 0x0000000c phy_clk_rdy 1 pll_lock_done 1'
          SkipWhen = @{ From = 'm1024'; Present = '(?m)^SKIP-MODE '; Text = '1024x768@30 is not in the mode list of the first port' } }
        @{ Id = '1024.lane'; From = 'm1024:klog'; Kind = 'match'; Pattern = 'lane locked'
          SkipWhen = @{ From = 'm1024'; Present = '(?m)^SKIP-MODE '; Text = '1024x768@30 is not in the mode list of the first port' } }
        @{ Id = '1024.commit'; From = 'm1024:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: [0-9]+x[0-9]+ clk 32500 khz vic 0 applied'
          SkipWhen = @{ From = 'm1024'; Present = '(?m)^SKIP-MODE '; Text = '1024x768@30 is not in the mode list of the first port' } }
        # 第二个口的桌面窗口（AFBC 桌面缺省在 CLUSTER1，窗口号 1）按 720x480 重新计划。
        @{ Id = 'port1.plan'; From = 'port1:klog'; Kind = 'match'; Pattern = 'disp\.vop2: layer: window 1 port 1 plan: .* mode 720x480 pitch 3072'
          SkipWhen = @{ From = 'port1'; Present = '(?m)^SKIP-MODE1 '; Text = '720x480@60 is not in the mode list of the second port' } }
        # 两个口都恢复了开始时的模式，留给下一片一个相同的起点（30.0.1207.138 一批两行恢复都拿 0x0 去切，没有判到）。
        @{ Id = 'restore'; From = 'port1'; Kind = 'match'; Pattern = '^BACK RESULT .* failed=no' }
        @{ Id = 'restore1'; From = 'port1'; Kind = 'match'; Pattern = '^BACK1 RESULT .* failed=no'
          SkipWhen = @{ From = 'port1'; Present = '(?m)^SKIP-MODE1 '; Text = '720x480@60 is not in the mode list of the second port, so it was not switched' } }
        # 停止设备的计数行：每次切换都不降级（testing.md 第 10 步）。计数行只在有 Present 时才写，缺行按 0 判。
        @{ Id = 'downgradepitch'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'downgrade_pitch=[1-9]' }
        # 日志没有 failed at 与 writing the snapshot back；每次切换都成功。
        @{ Id = 'failed'; From = 'm576:klog'; Kind = 'absent'; Pattern = 'failed at' }
        @{ Id = 'writesnap'; From = 'm576:klog'; Kind = 'absent'; Pattern = 'writing the snapshot back' }
        @{ Id = 'klog'; From = 'm576:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog480'; From = 'm480:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog1360'; From = 'm1360:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog1024'; From = 'm1024:klog'; Kind = 'klog-clean' }
      )
    }
    # 开发板判据第 12 步：显示器关开与关停中的换模式。testing.md 写 display-mode.ps1 -Off/-On，实际由 monitor-power.ps1
    # 做这两件事（display-mode 没有 -Off/-On）。关停时的提交只记下，唤醒时按记下的模式重做，所以两次唤醒（on1、on2）
    # 的第 1 步各有一行 SKIP（窗口已关、VP2 已在待机）与一行 already in standby；dsp_ctrl 是进待机那一步写下的值。
    @{
      Name     = 'standby-wake'
      Minutes  = 5
      Seconds  = 300
      Why      = 'five console steps that take the kernel log (measured 35 to 45 s each with the log); monitor-power.ps1 itself takes about 14 s per -Off and -On (measured), and the 720p and restore switches wait for the -Native read-backs at 1.5 s and 6 s'
      Steps    = @(
        # 扩展模式（两个 HDMI 目标都可用时才设），记下第一个口的 GDI 名与开始时的目标时序（关着时换模式与末步恢复用），
        # 再关显示器。目标 0 没有活动路径时写 T0 none、不关显示器，前提 g1 判 INVALID（文件头“换模式的约定”）。
        # 关、开之后各等 3 秒：monitor-power 自己约 14 秒，进待机与唤醒的行都在它返回之前到（开发板实测），两次切换之间
        # 另有每步约 20 秒的投递与取回。
        @{ Name = 'off1'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'g1'; Pattern = '^G1 (?<value>\S+)$'; Premise = 'The first HDMI port (target 0) is in the desktop: display-topo -Mode query lists an active path to target 0 with its target mode.' }
          Args = @('-NoProfile', '-Command', @'
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
if (@($q | Select-String -Pattern 'rk target [01]: available=True ').Count -ge 2) {
  & '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
  Start-Sleep -Seconds 2
  $q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
} else { 'TOPO fewer than two HDMI targets available, extend skipped' }
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\g1.txt", "$d\t0.txt" -ErrorAction SilentlyContinue
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'T0 none: display-topo -Mode query lists no HDMI target; the displays stay on'; return }
$m = $q | Select-String -Pattern ('path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=(?<g>\S+)') | Select-Object -First 1
if (-not $m) {
  'T0 none: display-topo -Mode query lists no active path to the first HDMI port (lowest target id; not in the desktop); the displays stay on'
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
$g = $m.Matches[0].Groups['g'].Value
Set-Content -LiteralPath "$d\g1.txt" -Value $g
Set-Content -LiteralPath "$d\t0.txt" -Value ($m.Matches[0].Groups['w'].Value + ' ' + $m.Matches[0].Groups['h'].Value + ' ' + [int][math]::Round([double]$m.Matches[0].Groups['hz'].Value))
'G1 ' + $g
'START ' + (Get-Content -LiteralPath "$d\t0.txt")
& '{pkg}\monitor-power.ps1' -Off *>&1 | Out-String -Stream | Select-String -Pattern '^(RESULT|ERROR)|^ *-- session' | ForEach-Object { 'POWER ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
'@) }
        @{ Name = 'on1'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\monitor-power.ps1'' -On *>&1 | Out-String -Stream | Select-String -Pattern ''^(RESULT|ERROR)|^ *-- session'' | ForEach-Object { ''POWER '' + $_.Line.Trim() }; Start-Sleep -Seconds 3') }
        @{ Name = 'snap1'; Action = 'linkr-snap' }
        # 再关显示器，关着时换到 720p（换时序，-Native），再唤醒：唤醒按 720p 重做，第 1 步走 SKIP。
        @{ Name = 'off2'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\monitor-power.ps1'' -Off *>&1 | Out-String -Stream | Select-String -Pattern ''^(RESULT|ERROR)|^ *-- session'' | ForEach-Object { ''POWER '' + $_.Line.Trim() }; Start-Sleep -Seconds 3') }
        # 关着时换 720p：GDI 名用 off1 记下的（显示器关着时不再查询）。
        @{ Name = 'mode720'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$g = "$(Get-Content -LiteralPath 'C:\rock5t\tmp\dsp-hdmi-p0\g1.txt' -ErrorAction SilentlyContinue)"
if (-not $g) { 'G1 none: g1.txt is empty; nothing switched'; return }
'G1 ' + $g
& '{pkg}\display-mode.ps1' -Display $g -Width 1280 -Height 720 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
'@) }
        # 唤醒，再恢复 off1 记下的开始时序（BACK 行）；读不到时写 BACK skipped，不拿 0x0 去切。
        @{ Name = 'on2'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
& '{pkg}\monitor-power.ps1' -On *>&1 | Out-String -Stream | Select-String -Pattern '^(RESULT|ERROR)|^ *-- session' | ForEach-Object { 'POWER ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$g = "$(Get-Content -LiteralPath "$d\g1.txt" -ErrorAction SilentlyContinue)"
$t = @("$(Get-Content -LiteralPath "$d\t0.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($g -and $t.Count -eq 3 -and $t[0] -match '^[1-9][0-9]+$' -and $t[1] -match '^[1-9][0-9]+$' -and $t[2] -match '^[1-9][0-9]*$') {
  & '{pkg}\display-mode.ps1' -Display $g -Width $t[0] -Height $t[1] -Hz $t[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK ' + $_.Line.Trim() }
} else { 'BACK skipped: g1.txt or t0.txt has no start mode of the first port; nothing switched' }
'@) }
        @{ Name = 'snap2'; Action = 'linkr-snap' }
      )
      Extract  = @(
        # 进待机时第一个口写下的 dsp_ctrl（固件留下的值或驱动点亮之后的值，再置 standby 位），唤醒的 SKIP 行读到的应是它。
        @{ Name = 'sb1'; From = 'off1:klog'; Pattern = 'disp\.vop2: port 0 standby committed: dsp_ctrl 0x[0-9a-f]+ \(readback 0x[0-9a-f]+\) -> 0x(?<dc>[0-9a-f]{8}), ' }
        @{ Name = 'sb2'; From = 'off2:klog'; Pattern = 'disp\.vop2: port 0 standby committed: dsp_ctrl 0x[0-9a-f]+ \(readback 0x[0-9a-f]+\) -> 0x(?<dc>[0-9a-f]{8}), ' }
      )
      Checks   = @(
        # 两次唤醒的第 1 步各有一行 SKIP，dsp_ctrl 是那一次进待机写下的值。
        @{ Id = 'off1.skip'; From = 'on1:klog'; Kind = 'match'; ForEach = 'sb1'; Pattern = 'the desktop window [0-9]+ is already closed and vp2 is in standby \(dsp_ctrl 0x{dc}\): nothing to close, no wait' }
        @{ Id = 'off2.skip'; From = 'on2:klog'; Kind = 'match'; ForEach = 'sb2'; Pattern = 'the desktop window [0-9]+ is already closed and vp2 is in standby \(dsp_ctrl 0x{dc}\): nothing to close, no wait' }
        @{ Id = 'standby'; From = 'on1:klog'; Kind = 'match'; Pattern = 'disp\.vop2: port 0 standby: already in standby' }
        # 内核日志没有这两条失败行：进待机前窗口没关（关停那一步）、唤醒重做换模式时关窗口之后 cfg_done 不自清。
        @{ Id = 'notclosed'; From = 'on1:klog'; Kind = 'absent'; Pattern = 'desktop window was not closed before standby' }
        @{ Id = 'nocfg'; From = 'on2:klog'; Kind = 'absent'; Pattern = 'cfg_done after closing the desktop window did not self clear' }
        @{ Id = 'restore'; From = 'on2'; Kind = 'match'; Pattern = '^BACK RESULT .* failed=no' }
        @{ Id = 'klog'; From = 'on1:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog720'; From = 'mode720:klog'; Kind = 'klog-clean' }
      )
    }
    # 开发板判据第 13 步：固件把第一个口克隆成 4K、接收端（链路上限低于固件的像素时钟，例如 Linkr 的 340000 kHz）收不下。
    # 整板重启：第二个口接 4K 显示器时固件在开机时把第一个口克隆成 4K。取快照写 PHY0 没在出像素时钟，
    # 系统提交 1920x1080 时从零点 PHY0；没有第 0 步拒绝。
    # 第一个口接的显示器收得下固件的时序时（例如接 4K 显示器，快照时钟核对通过）没有这个情形，整片判 SKIP。
    @{
      Name     = 'clone-oversize'
      Minutes  = 4
      Seconds  = 240
      Attended = 'Put a self-powered display with a link limit below 594 MHz on the first HDMI port and the 4K display on the second (no +5V on port 0, so not the Linkr).'
      Why      = 'subject under test: the firmware clone at boot and the recovery of the first port from a dark PHY0 are what this slice judges; one board reboot: reboot-wait.sh waits for Windows to come back, the runner then waits 60 s for the services and reads the kernel log (measured about 180 s), plus the Linkr snap'
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on the second HDMI port too (the firmware clones its mode to the first port)' })
      Steps    = @(
        # 整板重启，让固件在开机时点第一个口。重启动作在 Windows 回来之后再等 60 秒才取日志，系统交给第一个口的提交
        # （开机时与登录时）都在这份日志里（开发板实测），所以不另设等待的步骤。
        @{ Name = 'reboot'; Action = 'reboot' }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      SkipWhen = @(
        @{ Id = 'fits'; From = 'reboot:klog'; Present = @('disp\.mode: port 0 snapshot clock check ok: '); Absent = @('phy0 is not driving a pixel clock')
          Text = 'the display on the first port takes the firmware timing (snapshot clock check ok, phy0 drives the firmware clock): no oversize clone to recover from; this slice needs a first port display whose link max is below the firmware clock' }
      )
      Checks   = @(
        # 快照：PHY0 不在出像素时钟，计数行没有 mode switches refused，也没有核对失败。
        @{ Id = 'dark'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 snapshot: phy0 is not driving a pixel clock \(.*pcg clk_en 0.*\): no firmware mode, mode switches program phy0 from scratch, write backs relock phy0 at 594000 khz' }
        @{ Id = 'nodarkrefused'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'mode switches refused' }
        @{ Id = 'nofailed'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'snapshot clock check FAILED' }
        # 系统提交 1080p：CRU 那一行、PHY0 从零初始化、锁定、lane、提交；没有第 0 步拒绝。
        @{ Id = 'cru'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.vop2: port 0 cru 0x4c0 0x[0-9a-f]+ -> \[11\] = 1 \(phy pixel clock\)' }
        @{ Id = 'phy'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.phy: port 0 cmn init start \(' }
        @{ Id = 'lock'; From = 'reboot:klog'; Kind = 'match'; Pattern = '(pll locked|lane locked)' }
        @{ Id = 'commit'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: [0-9]+x[0-9]+ clk 148500 khz .* applied' }
        @{ Id = 'norofused'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'refused at step 0' }
        @{ Id = 'klog'; From = 'reboot:klog'; Kind = 'klog-clean' }
      )
    }
    # “时序不变、只换窗口”第 1～3 条：复制模式下改分辨率，第一个口只有翻页写窗口，第二个口不解绑；
    # 1600x900 仍按 DISP_CHANGE_BADMODE (-2) 拒绝；扩展模式改一次分辨率，两个口正常出图，再恢复开始时的模式。
    @{
      Name     = 'clone-flip-window'
      Minutes  = 4
      Seconds  = 240
      Why      = 'four console steps that take the kernel log and one that does not (measured 25 to 45 s each), three Linkr snaps; the extend step waits 3 s for the topology and once more for the -Native read-backs at 1.5 s and 6 s'
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on the second HDMI port too (clone mode needs two displays)' })
      Steps    = @(
        # 记下开始时第一个口的目标时序，切到复制模式 1920x1080；复制之后第一个口跟着复制组的源，GDI 名在切换之后再查。
        # 没有判据读这一步的内核日志。目标 0 开始时没有活动路径时写 T0 none、不改拓扑，前提 start 判 INVALID
        # （文件头“换模式的约定”；30.0.1207.138 一批这一步取空了时序，末步拿 0x0 去恢复，没有判到）。
        @{ Name = 'clone'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Capture = @{ Name = 'start'; Pattern = '^START (?<value>[0-9]+x[0-9]+@[0-9]+)$'; Premise = 'The first HDMI port (target 0) is in the desktop: display-topo -Mode query lists an active path to target 0 with its target mode.' }
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\g1.txt", "$d\t0.txt" -ErrorAction SilentlyContinue
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'T0 none: display-topo -Mode query lists no HDMI target; the topology is not changed'; return }
$rx = 'path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=(?<w>[0-9]+)x(?<h>[0-9]+) refresh=(?<hz>[0-9.]+) gdi=(?<g>\S+)'
$m = $q | Select-String -Pattern $rx | Select-Object -First 1
if (-not $m) {
  'T0 none: display-topo -Mode query lists no active path to the first HDMI port (lowest target id; not in the desktop); the topology is not changed'
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
$w = [int]$m.Matches[0].Groups['w'].Value
$h = [int]$m.Matches[0].Groups['h'].Value
$hz = [int][math]::Round([double]$m.Matches[0].Groups['hz'].Value)
Set-Content -LiteralPath "$d\t0.txt" -Value "$w $h $hz"
'START ' + $w + 'x' + $h + '@' + $hz
& '{pkg}\display-topo.ps1' -Mode clone -Width 1920 -Height 1080 -KeepTargetModes *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
Start-Sleep -Seconds 5
$m = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream) | Select-String -Pattern $rx | Select-Object -First 1
$g = if ($m) { $m.Matches[0].Groups['g'].Value } else { '' }
Set-Content -LiteralPath "$d\g1.txt" -Value $g
'G1 ' + $g
'@) }
        # 依次改 1280x720、1920x1080、1600x900（预期拒绝）、1280x720，每次 Linkr 截图。
        @{ Name = 'm720'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 1280 -Height 720 -Hz 60 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 2') }
        @{ Name = 'snap720'; Action = 'linkr-snap' }
        @{ Name = 'm1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 1920 -Height 1080 -Hz 60 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 2') }
        @{ Name = 'snap1080'; Action = 'linkr-snap' }
        # 1600x900 被拒之后仍是 1920x1080，再改 1920x1080 什么也不提交、判不到整表写；所以改回 1280x720，这才是一次真的
        # 切换。被拒的那一下（BAD1600 行）与它前后相接合成一步，这一步的判据只认整表写的行与被拒的返回码。
        @{ Name = 'back'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$g = (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt''); & ''{pkg}\display-mode.ps1'' -Display $g -Width 1600 -Height 900 -Hz 60 *>&1 | Out-String -Stream | Select-String -Pattern ''ChangeDisplaySettingsEx|^ *RESULT'' | ForEach-Object { ''BAD1600 '' + $_.Line.Trim() }; Start-Sleep -Seconds 2; & ''{pkg}\display-mode.ps1'' -Display $g -Width 1280 -Height 720 -Hz 60 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 2') }
        @{ Name = 'snapback'; Action = 'linkr-snap' }
        # 扩展模式下改一次分辨率，再恢复开始时的模式（BACK 行；拓扑改过，第一个口的 GDI 名重新查询）。目标 0 在扩展之后
        # 没有活动路径时写 G1 none、什么也不换；记下的开始时序读不到时写 BACK skipped，不拿 0x0 去切。
        @{ Name = 'extend'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
& '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'G1 none: display-topo -Mode query lists no HDMI target after the extend; nothing switched'; return }
$m = $q | Select-String -Pattern ('path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=[0-9]+x[0-9]+ refresh=[0-9.]+ gdi=(?<g>\S+)') | Select-Object -First 1
if (-not $m) { 'G1 none: display-topo -Mode query lists no active path to the first HDMI port (lowest target id) after the extend; nothing switched'; return }
$g = $m.Matches[0].Groups['g'].Value
'G1 ' + $g
& '{pkg}\display-mode.ps1' -Display $g -Width 1280 -Height 720 -Hz 60 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 2
$t = @("$(Get-Content -LiteralPath "$d\t0.txt" -ErrorAction SilentlyContinue)" -split ' ')
if ($t.Count -eq 3 -and $t[0] -match '^[1-9][0-9]+$' -and $t[1] -match '^[1-9][0-9]+$' -and $t[2] -match '^[1-9][0-9]*$') {
  & '{pkg}\display-mode.ps1' -Display $g -Width $t[0] -Height $t[1] -Hz $t[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'BACK ' + $_.Line.Trim() }
} else { 'BACK skipped: t0.txt has no start mode of the first port; nothing switched' }
'@) }
      )
      Checks   = @(
        # 每次切换第一个口只有翻页写窗口（第 6 步的关窗行或只换窗口的描述行，标签随 AFBC 桌面）；第二个口不解绑，
        # 它的描述行与整表写都在。整表写的行是 'port N window description of commit #M: the whole window table is written by a flip'。
        @{ Id = '720.desc'; From = 'm720:klog'; Kind = 'match'; Pattern = '(port 0 layer: [A-Z0-9]+ closed .*; the window description|layer only: the window description)' }
        @{ Id = '720.table'; From = 'm720:klog'; Kind = 'match'; Pattern = '(disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip|flip issued)' }
        @{ Id = '1080.table'; From = 'm1080:klog'; Kind = 'match'; Pattern = '(disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip|flip issued)' }
        @{ Id = 'back.table'; From = 'back:klog'; Kind = 'match'; Pattern = '(disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip|flip issued)' }
        @{ Id = 'port1.desc'; From = 'm720:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 1 window description \(commit\): ' }
        @{ Id = 'port1.table'; From = 'm720:klog'; Kind = 'match'; Pattern = '(disp\.flip: port 1 window description of commit #[0-9]+: the whole window table is written by a flip|flip issued)' }
        @{ Id = 'port1.unbind'; From = 'm720:klog'; Kind = 'absent'; Pattern = 'disp\.vop2: layer unbind \(window .* port 1\)' }
        # 没有 2 秒没写成的行，内核日志 E 0。
        @{ Id = 'notwritten'; From = 'm720:klog'; Kind = 'absent'; Pattern = 'port 0 window description .* not written after' }
        @{ Id = 'klog'; From = 'm720:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog1080'; From = 'm1080:klog'; Kind = 'klog-clean' }
        # 1600x900 按 DISP_CHANGE_BADMODE (-2) 拒绝（两台显示器的模式表里都没有它）。
        @{ Id = 'badmode'; From = 'back'; Kind = 'match'; Pattern = '^BAD1600 .*DISP_CHANGE_BADMODE \(-2\)' }
        # 扩展模式改一次：两个口正常出图，内核日志 E 0。
        @{ Id = 'extend.commit'; From = 'extend:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: ' }
        @{ Id = 'extend.klog'; From = 'extend:klog'; Kind = 'klog-clean' }
        # 末步恢复了开始时的模式，留给下一片一个相同的起点（30.0.1207.138 一批这一下拿 0x0 去切，没有判到）。
        @{ Id = 'restore'; From = 'extend'; Kind = 'match'; Pattern = '^BACK RESULT .* failed=no' }
      )
    }
    # “时序不变、只换窗口”第 4 条：AFBC 桌面（缺省打开），第一个口的输出时序固定在 1920x1080 不变。
    # 换到 1280x720 后会话 1 画整屏纯色 203040（RGB 32、48、64），Linkr 截图；切回 1920x1080 再判一次。
    # 截图判读（占比不低于 95%）在证据里由读证据的人判，切片自己只判日志行与停止设备的计数。
    @{
      Name     = 'afbc-solid'
      Minutes  = 8
      Seconds  = 240
      Why      = 'platform constraint: two full mode changes on the first port (1920x1080 to 1280x720 and back), each with a GPU device stop counted in the log, a Linkr screenshot at each mode and a solid fill drawn in session 1; measured 219.6 s on the board (package 30.0.1207.553).'
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on each HDMI port (extended desktop)' })
      Screen   = 'A solid 0x203040 colour (RGB 32,48,64) fills the first port display; the window does not move or change colour, no flashing.'
      Steps    = @(
        # 扩展模式，先把第一个口的输出时序固定在 1920x1080，再只换源分辨率。目标 0 在扩展之后没有活动路径时写 G1 none、
        # 什么也不换，前提 g1 判 INVALID（GDI 名取空时后面几步换的、画的都会是主屏，即第二个口）。
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'g1'; Pattern = '^G1 (?<value>\S+)$'; Premise = 'The first HDMI port (target 0) is in the extended desktop: display-topo -Mode query lists an active path to target 0 with its target mode.' }
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\g1.txt" -ErrorAction SilentlyContinue
& '{pkg}\display-topo.ps1' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
Start-Sleep -Seconds 5
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$t0 = @($q | Select-String -Pattern 'rk target ([0-9]+): available=' | ForEach-Object { [long]$_.Matches[0].Groups[1].Value } | Sort-Object) | Select-Object -First 1
if ($null -eq $t0) { 'G1 none: display-topo -Mode query lists no HDMI target after the extend; nothing switched'; return }
$m = $q | Select-String -Pattern ('path\[[0-9]+\] rk=yes .* target=' + $t0 + ' active=True .* targetMode=[0-9]+x[0-9]+ refresh=[0-9.]+ gdi=(?<g>\S+)') | Select-Object -First 1
if (-not $m) {
  'G1 none: display-topo -Mode query lists no active path to the first HDMI port (lowest target id) after the extend; nothing switched'
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
$g = $m.Matches[0].Groups['g'].Value
Set-Content -LiteralPath "$d\g1.txt" -Value $g
'G1 ' + $g
& '{pkg}\display-mode.ps1' -Display $g -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 5
'@) }
        @{ Name = 'mode720'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 1280 -Height 720 -Hz 60 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
        # 后台起画屏，窗口留 60 秒，够截图；不等待它退出，等它写出“已在屏上”的文件（-ReadyFile，至多 20 秒）就结束这一步。
        # 不用 Start-Process -NoNewWindow：那样画屏进程继承这一步的标准输出管道，步骤要等它 60 秒后退出才收到输出结尾，
        # 步骤时限 60 秒先到（30.0.1207.138 一批 paint720、paint1080 都是 BG-TIMEOUT，截图时窗口已关）。不带 -NoNewWindow
        # 时经 ShellExecute 起、不继承句柄；画屏的控制台由 pwsh 自己的 -WindowStyle Hidden 藏起，窗口本身照常显示。
        @{ Name = 'paint720'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$g = "$(Get-Content -LiteralPath "$d\g1.txt" -ErrorAction SilentlyContinue)"
if (-not $g) { 'PAINT-NOT-SHOWN g1.txt is empty; nothing painted'; return }
$r = "$d\paint720.txt"
Remove-Item -LiteralPath $r -ErrorAction SilentlyContinue
$null = Start-Process -FilePath 'C:\Program Files\PowerShell\7\pwsh.exe' -ArgumentList '-NoProfile', '-WindowStyle', 'Hidden', '-File', '{pkg}\paint-screen.ps1', '-Screen', $g, '-Color', '203040', '-Seconds', '60', '-ReadyFile', $r
$w = [Diagnostics.Stopwatch]::StartNew()
while (-not (Test-Path -LiteralPath $r) -and $w.Elapsed.TotalSeconds -lt 20) { Start-Sleep -Milliseconds 250 }
if (Test-Path -LiteralPath $r) { 'PAINT the solid 203040 window is up on the first port display: ' + "$(Get-Content -LiteralPath $r)".Trim() } else { 'PAINT-NOT-SHOWN no ready file ' + $r + ' within 20 s' }
'@) }
        @{ Name = 'snap720'; Action = 'linkr-snap' }
        # 等画屏窗口自己关掉，再把时序换回 1920x1080 并再画一次。
        @{ Name = 'wait720'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 60; ''WAIT the paint window of the 720p mode has closed''') }
        @{ Name = 'mode1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 1920 -Height 1080 -Hz 60 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
        @{ Name = 'paint1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$g = "$(Get-Content -LiteralPath "$d\g1.txt" -ErrorAction SilentlyContinue)"
if (-not $g) { 'PAINT-NOT-SHOWN g1.txt is empty; nothing painted'; return }
$r = "$d\paint1080.txt"
Remove-Item -LiteralPath $r -ErrorAction SilentlyContinue
$null = Start-Process -FilePath 'C:\Program Files\PowerShell\7\pwsh.exe' -ArgumentList '-NoProfile', '-WindowStyle', 'Hidden', '-File', '{pkg}\paint-screen.ps1', '-Screen', $g, '-Color', '203040', '-Seconds', '60', '-ReadyFile', $r
$w = [Diagnostics.Stopwatch]::StartNew()
while (-not (Test-Path -LiteralPath $r) -and $w.Elapsed.TotalSeconds -lt 20) { Start-Sleep -Milliseconds 250 }
if (Test-Path -LiteralPath $r) { 'PAINT the solid 203040 window is up on the first port display: ' + "$(Get-Content -LiteralPath $r)".Trim() } else { 'PAINT-NOT-SHOWN no ready file ' + $r + ' within 20 s' }
'@) }
        @{ Name = 'snap1080'; Action = 'linkr-snap' }
        @{ Name = 'wait1080'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 60; ''WAIT the paint window of the 1080p mode has closed''') }
        # 停止设备收计数行：flip_downgraded 为 0（计数行只在有 Present 时才写，缺行按 0 判）。
        @{ Name = 'restart'; Action = 'restart-gpu' }
      )
      Checks   = @(
        # 每次切换在 layer only 的描述行之后没有 2 秒没写成的行。
        @{ Id = '720.desc'; From = 'mode720:klog'; Kind = 'match'; Pattern = '(layer only: the window description [0-9]+x[0-9]+ pitch 5120 .* is recorded|the window description [0-9]+x[0-9]+ pitch 5120 .* waits for the new scan address)' }
        @{ Id = '1080.desc'; From = 'mode1080:klog'; Kind = 'match'; Pattern = '(layer only: the window description [0-9]+x[0-9]+ pitch 7680 .* is recorded|the window description [0-9]+x[0-9]+ pitch 7680 .* waits for the new scan address)' }
        @{ Id = 'notwritten'; From = 'mode720:klog'; Kind = 'absent'; Pattern = 'port 0 window description .* not written after' }
        @{ Id = 'notwritten2'; From = 'mode1080:klog'; Kind = 'absent'; Pattern = 'port 0 window description .* not written after' }
        @{ Id = 'paint720'; From = 'paint720'; Kind = 'info'; Pattern = '^PAINT ' }
        @{ Id = 'paint1080'; From = 'paint1080'; Kind = 'info'; Pattern = '^PAINT ' }
        # testing.md 的停止设备计数行：flip_downgraded 为 0；没有这个计数行时同样算 0。
        @{ Id = 'downgraded'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'flip_downgraded=[1-9]' }
        @{ Id = 'klog'; From = 'mode720:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog1080'; From = 'mode1080:klog'; Kind = 'klog-clean' }
      )
    }
    # 要人在场的三条判据（开发板判据第 7、8、11 步）：Pixio 接第一个口、运行中拔线换 Linkr、Pixio 接第一个口时的音频。
    # 插拔次数：开始 4 次（Linkr 第一个口与 Pixio 第二个口各自拔出、互换插上），换线那一步 4 次（同一对线再互换），
    # 一共 8 次；这是三条判据合在一片、按最少次数安排的结果。切片末尾要求把线接回平常接法。
    # 这一片判的就是“哪台显示器接第一个口”，各期望写明是哪台显示器的值（Pixio 4K60 594000 kHz、Linkr 148500 kHz）。
    # 每一条要人动手的步骤前有一行 MAINTAINER-… 说明，步骤里有 60～90 秒做动作。
    # gpudiag link 把读到的行直接写控制台（端口行前有两个空格），步骤以 -File 运行它、证据原样收下，
    # 判据用 '^  port0:' 取端口 0 那一段。
    # 判定：第 7、8 步照 testing.md 的日志行；第 11 条的音频只在四种情形下判“没有多出的提交与 PHY0 行”，
    # 音频自身的写入行只记 INFO（两个音频节点的 ACPI 表是前提，不在切片里造）。
    @{
      Name     = 'attended-pixio'
      Minutes  = 18
      Why      = 'diagnostic: testing.md steps 7, 8 and 11 with the maintainer swapping the cables and pressing the power key; the 90 s cable windows, the 60 s plus 30 s power-key window and the 15 to 20 s settles are fixed waits for the maintainer and the sink power cycle (measured on the board), one board reboot (about 180 s with the 60 s service wait, as measured for clone-oversize) and three GPU device restarts (about 47 s each)'
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'the Linkr and the Pixio on the two HDMI ports' })
      Attended = 'Swap the Linkr and Pixio cables between the ports as the MAINTAINER lines ask (8 plug operations), press the Pixio power key once when asked, and put the cables back at the end.'
      Screen   = 'The Pixio on the first port shows the 4K60 desktop, then 1080p and back to 4K60; after the swap the Linkr shows the 1080p desktop.'
      Steps    = @(
        # 开始：先把 Linkr 与 Pixio 的线对调（Pixio 到第一个口、Linkr 到第二个口），再整板重启让固件点 4K60。
        @{ Name = 'wait-cables'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 90; ''MAINTAINER-CABLES unplug the display from the first port and the display from the second port, then plug the 4K60 display into the first port and the 1080p display into the second port (4 operations)''') }
        @{ Name = 'reboot'; Action = 'reboot' }
        @{ Name = 'settle'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 20; & ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''RESULT action=query'' | ForEach-Object { ''QUERY '' + $_.Line.Trim() }') }
        # testing.md 第 7 步：读链路与 SCDC，再在显示设置里换到 1080p 和换回 4K60。
        @{ Name = 'link1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link') }
        @{ Name = 'mode1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
# 第一个 HDMI 口 = 目标号最小的那条活动路径（按号排序），不写死目标号。
$q = @(& '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream)
$p = @(); foreach ($line in $q) { if ($line -match 'gdi=(\S+) source=[0-9]+ target=([0-9]+) ') { $p += [pscustomobject]@{ G = $Matches[1]; T = [long]$Matches[2] } } }
$g = ($p | Sort-Object T | Select-Object -First 1).G
if (-not $g) { 'G1 none: display-mode -Query lists no active path to the first HDMI port (lowest target id); nothing switched'; return }
Set-Content -LiteralPath "$d\g1.txt" -Value $g
& '{pkg}\display-mode.ps1' -Display $g -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 10
'@) }
        @{ Name = 'mode4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 3840 -Height 2160 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 10') }
        @{ Name = 'link2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link') }
        # 按一次 Pixio 的电源键，等守护重写或 HPD 掉了又接上；本步取内核日志，电源键事件期间的
        # scdc watch 或 HPD 行就在这份日志里（下一步只做查询，取不到事件期间的日志）。
        @{ Name = 'wait-power'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 60; ''MAINTAINER-POWER press the power key of the 4K60 display on the first port once now; the slice waits 30 s more for the scdc watch or the hpd replug''; Start-Sleep -Seconds 30') }
        @{ Name = 'link3'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link') }
        @{ Name = 'settlepower'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 15; & ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''RESULT action=query'' | ForEach-Object { ''QUERY '' + $_.Line.Trim() }') }
        @{ Name = 'snap4k'; Action = 'linkr-snap' }
        # testing.md 第 11 步：只改源分辨率（目标仍是 4K60），不换时序的一档。
        @{ Name = 'source720'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 1280 -Height 720 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 6; & ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 3840 -Height 2160 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
        # HdmiTestMask bit0：先写 0（驱动启动前就是 1 不算上升沿），再写 1 让它按拔掉读 20 秒，到点自己接回。
        @{ Name = 'hotplug'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HdmiTestMask /t REG_DWORD /d 0 /f | Out-Null; Start-Sleep -Seconds 2; & reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HdmiTestMask /t REG_DWORD /d 1 /f | Out-Null; Start-Sleep -Seconds 25; & reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HdmiTestMask /t REG_DWORD /d 0 /f | Out-Null; Start-Sleep -Seconds 3; ''MAINTAINER-HOTPLUG simulated with HdmiTestMask bit0, the switch is back to 0''') }
        # testing.md 第 11 步的第四档：重启 GPU 设备（不换模式）。
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # testing.md 第 8 步：运行中拔线换 Linkr，再重启设备一次；随后平常接法再重启一次。
        @{ Name = 'wait-swap'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 90; ''MAINTAINER-SWAP unplug the 4K60 display from the first port and the 1080p display from the second port, then plug the 1080p display into the first port and the 4K60 display into the second port (4 operations)''') }
        # 换线之后等系统按新显示器的 EDID 重新提交一次，第一个口的当前像素时钟才是 148500 khz。
        @{ Name = 'settle-swap'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 20; ''SETTLE the system has re-committed the mode for the 1080p display on the first port''') }
        @{ Name = 'restart-changed'; Action = 'restart-gpu' }
        @{ Name = 'restart-same'; Action = 'restart-gpu' }
        @{ Name = 'link4'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link') }
        @{ Name = 'snap-linkr'; Action = 'linkr-snap' }
      )
      Checks   = @(
        # testing.md 第 7 步：开机快照 594000 kHz、模式表 12 条去重后 10 条、首条 3840x2160、模式 0 的时序。
        @{ Id = 'pixio.clock'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 snapshot clock check ok: 594000 khz' }
        @{ Id = 'pixio.modes'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: target 0 mode list: 12 mode\(s\) from edid \(12 pll-usable\), reported 10 after dedup, first [0-9]+x[0-9]+ clk 594000 khz \(the firmware mode, the first commit keeps it\)' }
        @{ Id = 'pixio.mode0'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: target 0 mode 0: [0-9]+x[0-9]+ reported as total 4400x2250, (?:60(?:/1)?|594000000/9900000) hz, hsync 135000 hz, pixel 594000000 hz' }
        @{ Id = 'pixio.first'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 keeps the firmware timing: [0-9]+x[0-9]+ clk 594000 khz total 4400x2250 (?:.* )?is what the firmware set' }
        @{ Id = 'pixio.nocommit'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        # 链路：扰码开、scdc40 低 4 位 0xF、sink_ver 不是 EDID 的 0x90（输出是十进制 144）。
        @{ Id = 'link.scrambler'; From = 'link1'; Kind = 'match'; Pattern = '^  port0: lit on, pixel_khz 594000, .* scrambler on,' }
        @{ Id = 'link.scdc40'; From = 'link1'; Kind = 'match'; Pattern = 'scdc40 0x[0-9a-f]?f, reg_age_ms' }
        @{ Id = 'link.sinkver'; From = 'link1'; Kind = 'absent'; Pattern = 'sink_ver 144\b' }
        # 两次换模式各一行 commit applied；换完之后链路的 sink version 合法（1），scdc tmds_config 读数合法。
        @{ Id = 'commit1080'; From = 'mode1080:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: [0-9]+x[0-9]+ clk 148500 khz .* applied' }
        @{ Id = 'commit4k'; From = 'mode4k:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: [0-9]+x[0-9]+ clk 594000 khz .* applied' }
        @{ Id = 'link.sinkversion'; From = 'mode4k:klog'; Kind = 'match'; Pattern = 'disp\.hdmi: port 0 link set: .* sink version 1,' }
        @{ Id = 'link.tmds'; From = 'mode4k:klog'; Kind = 'match'; Pattern = 'scdc tmds_config 0x[0-9a-f]{2}( -> 0x[0-9a-f]{2})?, scramb_config0 wrote' }
        @{ Id = 'link.ninvalid'; From = 'mode4k:klog'; Kind = 'absent'; Pattern = '\(not valid\)' }
        # 电源键之后守护重写或 HPD 掉了又接上；第一个口回到 3840x2160@60。
        @{ Id = 'power.watch'; From = 'wait-power:klog'; Kind = 'match'; Pattern = '(scdc watch port 0:|disp\.hpd: (hdmi0 status change|port 0 ))' }
        @{ Id = 'power.back'; From = 'link3'; Kind = 'match'; Pattern = '^  port0: lit on, pixel_khz 594000, .* mode [0-9]+x[0-9]+' }
        # testing.md 第 11 步：四种情形里没有多出的 port 0 commit applied 与 disp.phy 行；音频行只记 INFO。
        # 第一个口的提交只认真正换了时序的 applied：Windows 把 Pixio 排到第二个桌面源时，驱动只按新源重记窗口描述（layer only，no register written）。
        # 模拟拔插时，显示器一拔驱动就按 Port0PowerOff 关第一个口，接回再重新上电，这一段的 PHY0 行是关口与上电本身，所以从上电完成那一行之后看；
        # 重启 GPU 时，停设备的写回在第一个口通过电之后按快照重建 PHY0，所以从写回的计数行之后看。
        @{ Id = 'audio.cold'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        @{ Id = 'audio.cold.phy'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 ' }
        @{ Id = 'audio.cold.info'; From = 'reboot:klog'; Kind = 'info'; Pattern = 'disp\.audio: port 0 (config|config after)' }
        @{ Id = 'audio.source'; From = 'source720:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        @{ Id = 'audio.source.phy'; From = 'source720:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 ' }
        @{ Id = 'audio.source.info'; From = 'source720:klog'; Kind = 'info'; Pattern = '(port 0 (commit: layer only|keeps the firmware timing|is already the active timing)|disp\.audio: port 0 )' }
        @{ Id = 'audio.hotplug'; From = 'hotplug:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        @{ Id = 'audio.hotplug.phy'; From = 'hotplug:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 '; After = 'disp\.power: port 0 on done: all steps done' }
        @{ Id = 'audio.hotplug.info'; From = 'hotplug:klog'; Kind = 'info'; Pattern = 'disp\.audio: port 0 ' }
        @{ Id = 'audio.restart'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        @{ Id = 'audio.restart.phy'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 '; After = 'disp\.mode: port 0 restore \(stop\): \d+ written' }
        @{ Id = 'audio.restart.info'; From = 'restart:klog'; Kind = 'info'; Pattern = 'disp\.audio: port 0 ' }
        # testing.md 第 8 步：换线后停止设备判出显示器换过，快照时序不写回；Linkr 不开扰码、没有 SCDC 写入。
        @{ Id = 'changed'; From = 'restart-changed:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): the display on port 0 changed \(the edid is different\): snapshot edid 384 byte\(s\) 0x[0-9a-f]+, current edid 256 byte\(s\) 0x[0-9a-f]+ \(.*\); write-back clock 594000 khz, current pixel clock 148500 khz; disposition: keep the current mode \(the sink link max is below the write-back clock\)' }
        @{ Id = 'kept'; From = 'restart-changed:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): the snapshot timing is not written back \(keep the current mode .*\); the current mode is kept, the scan address .* -> firmware framebuffer .*' }
        @{ Id = 'changed.nophy'; From = 'restart-changed:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 relock \(stop\)' }
        @{ Id = 'changed.noscramble'; From = 'restart-changed:klog'; Kind = 'absent'; Pattern = 'scdc tmds_config 0x00 -> 0x03' }
        @{ Id = 'linkr.scrambler'; From = 'link4'; Kind = 'match'; Pattern = '^  port0: lit on, pixel_khz 148500, .* scrambler off,' }
        # 平常接法再重启一次：没有 the display on port 0 changed 这一行，写回与平常逐笔相同。
        @{ Id = 'same.nochanged'; From = 'restart-same:klog'; Kind = 'absent'; Pattern = 'the display on port 0 changed' }
        @{ Id = 'same.equal'; From = 'restart-same:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 restore \(stop\): .* already equal' }
      )
    }
    # 第 7、11 步的短版：第一个口给 Linkr 供电的 5V 不通时（开发板实测，第一个口 +5V 那颗二极管开路，Linkr 在第一个口
    # 没有 HPD 与 EDID），第 8 步要的"Linkr 换到第一个口"做不了，这一片去掉换线的两段（开始的对调与第 8 步），其余步骤与
    # 判据照 attended-pixio。开始前把 Pixio 接第一个口、Linkr 接第二个口；运行中只按一次 Pixio 的电源键。
    # 第 8 步（换线后停止设备判出显示器换过、平常接法再重启一次）仍在 attended-pixio 里，第一个口能给 Linkr 供电时跑它。
    @{
      Name     = 'attended-pixio-port0'
      Minutes  = 12
      Seconds  = 720
      Why      = 'diagnostic: testing.md steps 7 and 11 with the maintainer pressing the Pixio power key once; one board reboot (about 180 s with the 60 s service wait, as measured for clone-oversize), three gpudiag link reads, two mode switches, the 90 s power-key wait, the 20 s HdmiTestMask unplug and one GPU restart, about 600 s'
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'the Pixio on the first HDMI port and the Linkr on the second' })
      Attended = 'Before the start, put the Pixio on the first HDMI port and the Linkr on the second; while the slice runs, press the Pixio power key once when the MAINTAINER line asks.'
      Screen   = 'The Pixio on the first port shows the 4K60 desktop, then 1080p and back to 4K60; it goes dark once when its power key is pressed.'
      Steps    = @(
        @{ Name = 'reboot'; Action = 'reboot' }
        @{ Name = 'settle'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 20; & ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''RESULT action=query'' | ForEach-Object { ''QUERY '' + $_.Line.Trim() }') }
        # testing.md 第 7 步：读链路与 SCDC，再在显示设置里换到 1080p 和换回 4K60。
        @{ Name = 'link1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link') }
        @{ Name = 'mode1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-hdmi-p0'
$null = New-Item -ItemType Directory -Force $d
# 第一个 HDMI 口 = 目标号最小的那条活动路径（按号排序），不写死目标号。
$q = @(& '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream)
$p = @(); foreach ($line in $q) { if ($line -match 'gdi=(\S+) source=[0-9]+ target=([0-9]+) ') { $p += [pscustomobject]@{ G = $Matches[1]; T = [long]$Matches[2] } } }
$g = ($p | Sort-Object T | Select-Object -First 1).G
if (-not $g) { 'G1 none: display-mode -Query lists no active path to the first HDMI port (lowest target id); nothing switched'; return }
Set-Content -LiteralPath "$d\g1.txt" -Value $g
& '{pkg}\display-mode.ps1' -Display $g -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 10
'@) }
        @{ Name = 'mode4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 3840 -Height 2160 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 10') }
        @{ Name = 'link2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link') }
        # 按一次 Pixio 的电源键，等守护重写或 HPD 掉了又接上；本步取内核日志，电源键事件期间的
        # scdc watch 或 HPD 行就在这份日志里（下一步只做查询，取不到事件期间的日志）。
        @{ Name = 'wait-power'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 60; ''MAINTAINER-POWER press the power key of the 4K60 display on the first port once now; the slice waits 30 s more for the scdc watch or the hpd replug''; Start-Sleep -Seconds 30') }
        @{ Name = 'link3'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link') }
        @{ Name = 'settlepower'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 15; & ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''RESULT action=query'' | ForEach-Object { ''QUERY '' + $_.Line.Trim() }') }
        @{ Name = 'snap4k'; Action = 'linkr-snap' }
        # testing.md 第 11 步：只改源分辨率（目标仍是 4K60），不换时序的一档。
        @{ Name = 'source720'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 1280 -Height 720 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 6; & ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-hdmi-p0\g1.txt'') -Width 3840 -Height 2160 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
        # HdmiTestMask bit0：先写 0（驱动启动前就是 1 不算上升沿），再写 1 让它按拔掉读 20 秒，到点自己接回。
        @{ Name = 'hotplug'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HdmiTestMask /t REG_DWORD /d 0 /f | Out-Null; Start-Sleep -Seconds 2; & reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HdmiTestMask /t REG_DWORD /d 1 /f | Out-Null; Start-Sleep -Seconds 25; & reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HdmiTestMask /t REG_DWORD /d 0 /f | Out-Null; Start-Sleep -Seconds 3; ''MAINTAINER-HOTPLUG simulated with HdmiTestMask bit0, the switch is back to 0''') }
        # testing.md 第 11 步的第四档：重启 GPU 设备（不换模式）。
        @{ Name = 'restart'; Action = 'restart-gpu' }
      )
      Checks   = @(
        # testing.md 第 7 步：开机快照 594000 kHz、模式表 12 条去重后 10 条、首条 3840x2160、模式 0 的时序。
        @{ Id = 'pixio.clock'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 snapshot clock check ok: 594000 khz' }
        @{ Id = 'pixio.modes'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: target 0 mode list: 12 mode\(s\) from edid \(12 pll-usable\), reported 10 after dedup, first [0-9]+x[0-9]+ clk 594000 khz \(the firmware mode, the first commit keeps it\)' }
        @{ Id = 'pixio.mode0'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: target 0 mode 0: [0-9]+x[0-9]+ reported as total 4400x2250, (?:60(?:/1)?|594000000/9900000) hz, hsync 135000 hz, pixel 594000000 hz' }
        @{ Id = 'pixio.first'; From = 'reboot:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 keeps the firmware timing: [0-9]+x[0-9]+ clk 594000 khz total 4400x2250 (?:.* )?is what the firmware set' }
        @{ Id = 'pixio.nocommit'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        # 链路：扰码开、scdc40 低 4 位 0xF、sink_ver 不是 EDID 的 0x90（输出是十进制 144）。
        @{ Id = 'link.scrambler'; From = 'link1'; Kind = 'match'; Pattern = '^  port0: lit on, pixel_khz 594000, .* scrambler on,' }
        @{ Id = 'link.scdc40'; From = 'link1'; Kind = 'match'; Pattern = 'scdc40 0x[0-9a-f]?f, reg_age_ms' }
        @{ Id = 'link.sinkver'; From = 'link1'; Kind = 'absent'; Pattern = 'sink_ver 144\b' }
        # 两次换模式各一行 commit applied；换完之后链路的 sink version 合法（1），scdc tmds_config 读数合法。
        @{ Id = 'commit1080'; From = 'mode1080:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: [0-9]+x[0-9]+ clk 148500 khz .* applied' }
        @{ Id = 'commit4k'; From = 'mode4k:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: [0-9]+x[0-9]+ clk 594000 khz .* applied' }
        @{ Id = 'link.sinkversion'; From = 'mode4k:klog'; Kind = 'match'; Pattern = 'disp\.hdmi: port 0 link set: .* sink version 1,' }
        @{ Id = 'link.tmds'; From = 'mode4k:klog'; Kind = 'match'; Pattern = 'scdc tmds_config 0x[0-9a-f]{2}( -> 0x[0-9a-f]{2})?, scramb_config0 wrote' }
        @{ Id = 'link.ninvalid'; From = 'mode4k:klog'; Kind = 'absent'; Pattern = '\(not valid\)' }
        # 电源键之后守护重写或 HPD 掉了又接上；第一个口回到 3840x2160@60。
        @{ Id = 'power.watch'; From = 'wait-power:klog'; Kind = 'match'; Pattern = '(scdc watch port 0:|disp\.hpd: (hdmi0 status change|port 0 ))' }
        @{ Id = 'power.back'; From = 'link3'; Kind = 'match'; Pattern = '^  port0: lit on, pixel_khz 594000, .* mode [0-9]+x[0-9]+' }
        # testing.md 第 11 步：四种情形里没有多出的 port 0 commit applied 与 disp.phy 行；音频行只记 INFO。
        # 第一个口的提交只认真正换了时序的 applied：Windows 把 Pixio 排到第二个桌面源时，驱动只按新源重记窗口描述（layer only，no register written）。
        # 模拟拔插时，显示器一拔驱动就按 Port0PowerOff 关第一个口，接回再重新上电，这一段的 PHY0 行是关口与上电本身，所以从上电完成那一行之后看；
        # 重启 GPU 时，停设备的写回在第一个口通过电之后按快照重建 PHY0，所以从写回的计数行之后看。
        @{ Id = 'audio.cold'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        @{ Id = 'audio.cold.phy'; From = 'reboot:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 ' }
        @{ Id = 'audio.cold.info'; From = 'reboot:klog'; Kind = 'info'; Pattern = 'disp\.audio: port 0 (config|config after)' }
        @{ Id = 'audio.source'; From = 'source720:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        @{ Id = 'audio.source.phy'; From = 'source720:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 ' }
        @{ Id = 'audio.source.info'; From = 'source720:klog'; Kind = 'info'; Pattern = '(port 0 (commit: layer only|keeps the firmware timing|is already the active timing)|disp\.audio: port 0 )' }
        @{ Id = 'audio.hotplug'; From = 'hotplug:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        @{ Id = 'audio.hotplug.phy'; From = 'hotplug:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 '; After = 'disp\.power: port 0 on done: all steps done' }
        @{ Id = 'audio.hotplug.info'; From = 'hotplug:klog'; Kind = 'info'; Pattern = 'disp\.audio: port 0 ' }
        @{ Id = 'audio.restart'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 0 commit: .* applied' }
        @{ Id = 'audio.restart.phy'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'disp\.phy: port 0 '; After = 'disp\.mode: port 0 restore \(stop\): \d+ written' }
        @{ Id = 'audio.restart.info'; From = 'restart:klog'; Kind = 'info'; Pattern = 'disp\.audio: port 0 ' }
      )
    }
  )
}
