# 图层池的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”与“判据汇总”两节，切片与条目的对应也写在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 拓扑：照开发板实测写，切片不改拓扑、不插拔线缆（dp-move 用包里的 display-topo.ps1 切）。两个口扩展，主屏（源 0，
#   1920x1080）在第二个口（端口 1），Pixio 在第一个口（端口 0，源 1 的 1920x1080 拉伸到 3840x2160）。注册表不写 Mpo、
#   DeskCluster、DpPort（取缺省 1、3、1）：目标 2 不在已提交拓扑，CLUSTER0 归第二个口，它的池是桌面 CLUSTER1（槽 2）、
#   层 1 CLUSTER0（槽 1）、层 2 ESMART0（槽 0）；第一个口是桌面 CLUSTER2、层 1 CLUSTER3、层 2 ESMART2。
# 画面（docs/testing/display-safety.md 逐条核对过，都不闪烁，按 slow 记）：
#   d3d11probe -dflip  盖住主屏的无边框窗口，固定深灰底（约 26,26,31），一个 48x48 青绿方块按时间水平平移；dp-move 里在
#                      第二个口运行两次，不做整屏换色。
#   重启 GPU 设备时整屏黑一下再亮。dp-move 里目标 2 进入拓扑的那一刻，第二个口在 CLUSTER0 上的叠加区可能黑一下，之后由
#   dwm 合成画出（见 design.md 的“CLUSTER0 的归属”一节），不闪烁。
# gpudiag.ps1 vop2 的输出行（切片按它判）：一行 OVL_CTRL 0x600 = 0x…, OVL_LAYER_SEL 0x604 = 0x…, OVL_PORT_SEL 0x608 = 0x…
#   （八位大写十六进制），每口一行 port VP<n> mux <数> slots <区间|none>，一行 owners（CLUSTER0 归谁看这一行），
#   同一条总线上有重复的读通道号时另有一行 chan DUP。
@{
  Schema  = 2
  Module  = 'DSP-MPO-POOL'
  Title   = 'The layer pool with target 2 out of the topology: window slots, the overlay windows of both ports, and CLUSTER0 moving to target 2 and back'
  Minutes = 20
  Visible = 'slow'
  Screen  = 'A dark grey full-screen window (about 26,26,31) with a 48x48 teal square that pans slowly; the GPU device restart and the topology change blank the screens once.'
  # 两个口共用的两笔与池的纯函数在这里，层序的写入在 dispout_vop2.c，搬口的调用点在 dispout_dptgt.c 与 dispout_vidpn.c，
  # 用户态读到的那一位由 qai.c 回答；读数与拓扑用包里的两个脚本取。
  Paths   = @('driver/dispout_mpo.c', 'driver/dispout_mpo_calc.c', 'driver/dispout_mpo.h', 'driver/dispout_vop2.c', 'driver/dispout_calc.c', 'driver/dispout_dptgt.c', 'driver/dispout_vidpn.c', 'driver/qai.c', 'tools/gpudiag.ps1', 'tools/board/display-topo.ps1')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 2; Text = 'both HDMI ports show the desktop (Pixio on the first port, Linkr on the second), extended mode' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the topology is set there and the probe shows a window there)' }
  )
  Slices  = @(
    # 开发板判据第 1、2 步：装包后重启 GPU 设备，第二个口的池三个平面（桌面 CLUSTER1、层 1 CLUSTER0、层 2 ESMART0）、
    # 第一层叠加窗口是 CLUSTER0；第一个口的池不退步（桌面 CLUSTER2、层 1 CLUSTER3、层 2 ESMART2）。两笔是
    # 0x74563102、0xA5A57738，VP0 没有槽（mux 8），VP1 的区间是 0..3，CLUSTER0 归 VP1，没有重复的读通道号；
    # 内核的回答认第二个口的第一层叠加是 CLUSTER0，启动的划分行写“目标 2 不在拓扑”。
    # 第 2 步的 rgb1.window（第一个口的 RGB 叠加仍在 CLUSTER3）与 rgb2.window（第二个口在 CLUSTER0）由
    # DSP-MPO-YUV:caps-rgb 判，本切片只判两个口的池结论行。
    # 先重启 GPU 设备：池结论行与回答行在启动、dwm 重开适配器时写出，内核日志的限频也从头计。
    @{
      Name    = 'slots'
      Minutes = 6
      Seconds = 90
      Why     = 'platform constraint: the pool conclusion lines and the start-up split line are written only when the driver starts, and the kernel log rate limit also starts over, so the slice restarts the GPU device once; 未实测：一次 GPU 设备重启约 20 s 加一次 gpudiag vop2，按 Minutes 折算，上板后按实测改'
      # 前提：本次开机固件点亮了第一个口（读法、出处与四份逐字相同的脚本见 docs\display\hdmi\
      # port0-mode-switch\board-checks.psd1 的 takeover 前提注释）。r 一步里上一个实例停止时按快照写回第一个口；整板上电时
      # 第一个口的显示器关着，快照是待机，写回不完整（cfg_done 不自清、cmu_status 0x25a），带出 E 行 'port 0 link:
      # cmu_status has clock off bits'，klog 判 FAIL，两个口的池结论等其余判据照旧 PASS（开发板实测：20261225-0934 一批
      # r-klog.txt 写回的快照 vp2 8001000f，新起的这一次快照仍是待机加 1920x1080）。不满足时整片 INVALID；不给这一条 E 行
      # 开豁免：豁免要按同一次开机的快照分情形，前提更直接。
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
      Steps   = @(
        @{ Name = 'r'; Action = 'restart-gpu' }
        @{ Name = 'vop2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'vop2') }
      )
      Checks  = @(
        # 两笔与四个 VP 的 port mux：VP0 没有槽，第二个口 0..3，CLUSTER0 归 VP1。
        @{ Id = 'sel'; From = 'vop2'; Kind = 'match'
          Pattern = '^  OVL_CTRL 0x600 = 0x[0-9A-F]{8}, OVL_LAYER_SEL 0x604 = 0x74563102, OVL_PORT_SEL 0x608 = 0xA5A57738$' }
        @{ Id = 'vp0'; From = 'vop2'; Kind = 'match'; Pattern = '^  port VP0 mux 8 slots none$' }
        @{ Id = 'vp1'; From = 'vop2'; Kind = 'match'; Pattern = '^  port VP1 mux 3 slots 0\.\.3$' }
        @{ Id = 'owner'; From = 'vop2'; Kind = 'match'; Pattern = '^  owners .*CLUSTER0->VP1( |$)' }
        # 同一条总线上没有重复的读通道号（第二个口的 CLUSTER0 是 2/3，与其余三个窗口不重复）。
        @{ Id = 'noclone'; From = 'vop2'; Kind = 'absent'; Pattern = '^  chan DUP ' }
        @{ Id = 'win'; From = 'vop2'; Kind = 'info'; Pattern = '^  win (CLUSTER0|CLUSTER1|ESMART0|ESMART1) ' }
        # 两个口的池结论行：第二个口三个平面、第一层叠加 CLUSTER0；第一个口照旧。
        @{ Id = 'pool1'; From = 'r:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: port 1 pool ok: 3 plane\(s\), desktop CLUSTER1 slot 2 mixer 0x660, overlay CLUSTER0 slot 1 mixer 0x650, overlay2 ESMART0 slot 0 ' }
        @{ Id = 'pool0'; From = 'r:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: port 0 pool ok: 3 plane\(s\), desktop CLUSTER2 slot 6 mixer 0x6A0, overlay CLUSTER3 slot 5 mixer 0x690, overlay2 ESMART2 slot 4 ' }
        # 内核给用户态的回答：两个口第一层叠加窗口都是 Cluster 才算可以扫描 AFBC。
        @{ Id = 'answer'; From = 'r:klog'; Kind = 'match'
          Pattern = 'qai: afbc overlay scanout 1: port 0 first overlay CLUSTER3, port 1 first overlay CLUSTER0' }
        # 启动的划分按“目标 2 不在已提交拓扑”写。
        @{ Id = 'split'; From = 'r:klog'; Kind = 'match'
          Pattern = 'disp\.vop2: slot partition .*for target 2 not in the committed topology: vp0 has no slot' }
        @{ Id = 'klog'; From = 'r:klog'; Kind = 'klog-clean' }
      )
    }
    # 开发板判据第 5 步：目标 2 进出已提交拓扑时 CLUSTER0 在 VP0 与第二个口之间搬。要人在场看 DP 显示器的画面；
    # 前提是 DP 显示器接在 USB-C 口并能出图（Needs 的第三条），不满足时本切片判 SKIP，记“等 DP 出图”。
    #   1. extend -Targets 0,1,2：搬口一行给 VP0 且读回等于目标值，两笔是 0x74563120、0xA5A47730，VP0 的区间 0..0，
    #      第二个口的池两个平面、第一层叠加 ESMART0。
    #   2. 在第二个口运行 -dflip：探针 fail=0；目标 2 在拓扑时第二个口没有 Cluster 叠加窗口，核对照旧以
    #      “an afbc plane needs a cluster window” 拒绝应用缓冲，dwm 合成（design.md 的设计选择一节）。
    #   3. extend -Targets 0,1：搬口一行还给第二个口，两笔回到 0x74563102、0xA5A57738，池三个平面；再运行一次 -dflip，
    #      第 2、3 段有 overlay。
    #   全程没有 TDR、没有蓝屏（每一步的内核日志 klog-clean）；Linkr 截图只记录。
    @{
      Name     = 'dp-move'
      Minutes  = 14
      Seconds  = 840
      Why      = '要人在场，未实测：三个口进出拓扑各一次，按 `Minutes` 14 折算，上板后按实测改'
      Attended = 'Watch the DP display on the USB-C port while target 2 enters the topology and leaves again: the extended desktop appears and the second port keeps its picture.'
      Needs    = @(@{ Fact = 'display.paths'; Min = 3; Text = 'the DP display on the USB-C port shows a picture, so target 2 can enter the committed topology (three active paths)' })
      Preflight = @{
        Checks = @(
          @{ Id = 'paths'; Kind = 'value'; Value = '{fact:display.paths}'; Min = 3; Source = 'three active paths required (HDMI0 + HDMI1 + USB-C DP target 2)' }
        )
      }
      Steps    = @(
        @{ Name = 'in'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\display-topo.ps1'' -Mode extend -Targets 0,1,2 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() }; Start-Sleep -Seconds 10') }
        @{ Name = 'vop2in'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'vop2') }
        @{ Name = 'dflip2'; Session = 'console'; Exe = '{pkg}\d3d11probe.exe'; Args = @('-dflip'); TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'out'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\display-topo.ps1'' -Mode extend -Targets 0,1 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() }; Start-Sleep -Seconds 10') }
        @{ Name = 'vop2out'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'vop2') }
        @{ Name = 'dflip3'; Session = 'console'; Exe = '{pkg}\d3d11probe.exe'; Args = @('-dflip'); TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      Checks   = @(
        # ---- 1. 目标 2 进入拓扑 ----
        @{ Id = 'intopo'; From = 'in'; Kind = 'info'; Pattern = '^TOPO RESULT mode=extend ' }
        # 搬口的成功行：两笔的读回都等于目标值，CLUSTER0 归 VP0。
        @{ Id = 'moved-to-vp0'; From = 'in:klog'; Kind = 'match'
          Pattern = 'disp\.vop2: cluster0 moved \(target 2 mode set, to vp0\): ovl_layer_sel 0x74563102 -> 0x74563120 \(readback 0x74563120\), ovl_port_sel 0xa5a57738 -> 0xa5a47730 \(readback 0xa5a47730\)' }
        # 搬完之后两个口的池结论行：第二个口两个平面、第一层叠加 ESMART0（CLUSTER0 归 VP0，区间 1..3）。
        @{ Id = 'pool2'; From = 'in:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: port 1 pool ok: 2 plane\(s\), desktop CLUSTER1 slot 2 mixer 0x660, overlay ESMART0 slot 1 mixer 0x000, overlay2 none slot 0 ' }
        @{ Id = 'sel-in'; From = 'vop2in'; Kind = 'match'
          Pattern = '^  OVL_CTRL 0x600 = 0x[0-9A-F]{8}, OVL_LAYER_SEL 0x604 = 0x74563120, OVL_PORT_SEL 0x608 = 0xA5A47730$' }
        @{ Id = 'vp0-in'; From = 'vop2in'; Kind = 'match'; Pattern = '^  port VP0 mux 0 slots 0\.\.0$' }
        @{ Id = 'owner-in'; From = 'vop2in'; Kind = 'match'; Pattern = '^  owners .*CLUSTER0->VP0( |$)' }
        # ---- 2. 目标 2 在拓扑时在第二个口运行 -dflip ----
        @{ Id = 'dflip2.result'; From = 'dflip2'; Kind = 'probe-result' }
        @{ Id = 'dflip2.reject'; From = 'dflip2:klog'; Kind = 'match'; Pattern = 'an afbc plane needs a cluster window' }
        @{ Id = 'dflip2.check'; From = 'dflip2:klog'; Kind = 'info'; Pattern = 'disp\.mpo: check source \d+ (pass|rejected)' }
        @{ Id = 'dflip2.klog'; From = 'dflip2:klog'; Kind = 'klog-clean' }
        # ---- 3. 目标 2 离开拓扑 ----
        @{ Id = 'outtopo'; From = 'out'; Kind = 'info'; Pattern = '^TOPO RESULT mode=extend ' }
        @{ Id = 'moved-back'; From = 'out:klog'; Kind = 'match'
          Pattern = 'disp\.vop2: cluster0 moved \(target 2 left the topology, to the second port\): ovl_layer_sel 0x74563120 -> 0x74563102 \(readback 0x74563102\), ovl_port_sel 0xa5a47730 -> 0xa5a57738 \(readback 0xa5a57738\)' }
        @{ Id = 'pool3'; From = 'out:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: port 1 pool ok: 3 plane\(s\), desktop CLUSTER1 slot 2 mixer 0x660, overlay CLUSTER0 slot 1 mixer 0x650, overlay2 ESMART0 slot 0 ' }
        @{ Id = 'sel-out'; From = 'vop2out'; Kind = 'match'
          Pattern = '^  OVL_CTRL 0x600 = 0x[0-9A-F]{8}, OVL_LAYER_SEL 0x604 = 0x74563102, OVL_PORT_SEL 0x608 = 0xA5A57738$' }
        @{ Id = 'overlay'; From = 'dflip3'; Kind = 'match'; Pattern = 'dflip seg[23] mode composed=\d+ overlay=[1-9]\d*' }
        @{ Id = 'dflip3.result'; From = 'dflip3'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'dflip3.klog'; From = 'dflip3:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
