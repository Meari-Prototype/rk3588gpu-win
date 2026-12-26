# HDR10 信令的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”“打开 HDR 的判据”与“3840×2160 桌面打开 HDR 的判据”三节，
# 以及“打开 HDR 后 180 秒”一段（依据取注册表该行记录的开发板实测）。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 前提：两个 HDMI 口一个接 Pixio、一个接 Linkr，哪台接哪个口不固定：除 wb-hdr4k 外各切片先运行 display-route.ps1，从
# 读数认出 Pixio（advcolor 报 hdrSupported=1、内核日志 link info 报 hdr yes 的那个目标），再推出它的目标号、口号、源号、
# GDI 名、显示器序号与桌面窗口的寄存器地址；认不出 Pixio 时切片判 INVALID（Capture 的 Premise；写了 Carry，同批后面的切片不再运行）。wb-hdr4k 自己按能力认
# Pixio（恰好一个目标的 color2 行 hdrSupported=1），截屏取不是主屏的那一台，所以另要求主屏是 Linkr。扩展模式，控制台会话已登录；注册表里不写 HdrCaps、SetTimings、DeepColor，即缺省值。切片自己会换
# 分辨率、开关 HDR，并在末尾把 Pixio 恢复为 1920x1080@60 并保存。
# 读数工具：advcolor（系统的 HDR/广色域状态、每通道位数与色彩模式）、gpudiag（disp 颜色行与 Pixio 那一口桌面窗口的
# AFBC 寄存器，后者按 testing.md 的 3840x2160 判据读；wire 的 AVI 与 DRM 信息帧，vop2 的主表面与窗口写表）、
# d3d11probe -hdr10（HDR10 交换链与元数据）、capture-check.ps1 的 hdr10 场景（d3d11probe -hdr10 画画面，capprobe
# -method wb 从写回通道取帧判画面）。
@{
  Schema  = 2
  Module  = 'DSP-HDR-HDR10'
  Title   = 'HDR10 signaling: the link caps, opening HDR on Pixio with no revert, the rollback switches and the write-back HDR picture'
  Minutes = 6
  Visible = 'static'
  Screen  = 'The desktops on both displays; mode switches and HDR on/off blank them once; the probe step covers Pixio with a dark grey HDR window and four 200x200 grey blocks for 20 s.'
  # 模块的前提只要求至少一个口出桌面：open-hdr 与 deepcolor-off 只判 Pixio，Pixio 接哪个口、另一个口接没接都不论，
  # 由 Capture 的 Premise 认；判 Linkr 那一口的 default、caps-off、settimings-off 各自再写两条路径，在重启 GPU 之前拦下。
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'at least one HDMI port shows the desktop (Pixio, on either port)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the display tools and probe run there)' }
  )
  Slices  = @(
    # 缺省配置的判据（testing.md“开发板测试”第 1～3 条）：启动日志、两个目标的链路能力位、系统的读数与 Linkr 那一口不变。
    # adv 一步运行 display-route.ps1：它的 ADV 行与 advcolor 的读法相同，另有 KLOG 与 ROUTE 行，Pixio 与 Linkr 的目标号
    # 从这里认。编号 link1、link0、target0 沿用旧名：现在分别是 Pixio、Linkr 与 Linkr 的目标。
    @{
      Name    = 'default'
      Minutes = 2
      Seconds = 130
      Needs   = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on each HDMI port: Pixio and Linkr, either one on either port (the Linkr target is judged too)' })
      Why     = 'platform constraint: the HdrCaps line, the link info lines and the first set timings lines are written only when the driver starts and no state query reports them, so the slice restarts the GPU device once (about 50 s measured on the board); the route step about 40 s and one Linkr snapshot (83.8 s measured on the board with the shorter adv step)'
      Steps   = @(
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'adv'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'linkr'; Pattern = '^ROUTE target=(?!{pixio} )(?<value>\d+) '; Premise = 'Linkr is on the other HDMI target: display-route.ps1 prints a ROUTE line for it.' }
            @{ Name = 'gdi'; Pattern = '^ROUTE target={pixio} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'Pixio has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
          ) }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      Checks  = @(
        @{ Id = 'startup'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp: HdrCaps 1 \(default\): display driver caps extension bits 0x00000018 \(HdrARGB10ScanoutSupport 1, Hdr10MetadataSupport 1\); the hdr10 output path is on' }
        @{ Id = 'nowireformat'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'disp: WireFormat 4 \(implied by HdrCaps 1\)' }
        # testing.md 第 2 条：Pixio 的位 1 与位 2 都报（0x6），Linkr 两块都没有（0x0）。
        # xvycc 不钉：Pixio 的色度块声明字节 12-07 读到 0xE0，12-24 起读到 0xE3（多了 xvYCC601/709 两位，EDID 由显示器给出）。
        @{ Id = 'link1'; From = 'restart:klog'; Kind = 'match'; Pattern = 'link info: target {pixio} caps 0x6, stereo (yes|no) \(stereo3d \d+\), wide color yes \(colorimetry block 1: bt2020 1 xvycc [01]\), hdr yes \(hdr static metadata block 1: st2084 1 hdr gamma 1\)' }
        @{ Id = 'link0'; From = 'restart:klog'; Kind = 'match'; Pattern = 'link info: target {linkr} caps 0x0, stereo (yes|no) \(stereo3d \d+\), wide color no \(colorimetry block 0' }
        @{ Id = 'adv.pixio'; From = 'adv'; Kind = 'match'; Count = 1; Pattern = '^ADV {pixio} .*supported=1 .*hdrSupported=1 .*hdrUserEnabled=0' }
        @{ Id = 'adv.linkr'; From = 'adv'; Kind = 'match'; Count = 1; Pattern = '^ADV {linkr} .*supported=0 .*hdrSupported=0 .*wideColorSupported=0' }
        # testing.md 第 3 条：Linkr 那一口没有变化，它的线路是 rgb 8-bit cs 0。
        @{ Id = 'target0'; From = 'restart:klog'; Kind = 'match'; Pattern = 'set timings: .*target {linkr} .*rgb 8-bit cs 0' }
      )
    }
    # 打开 HDR 当场生效，并在 180 秒内不换回 SDR；1080p60 选 10 位线路，3840x2160@60 选 8 位线路。
    # 180 秒的依据：testing.md 的“打开 HDR 后 180 秒”一条记录注册表的开发板实测（曾约 71 秒后换回 SDR，180 秒内没有再出现）。
    # 步骤在控制台会话里换分辨率与开关 HDR，gpudiag 的读数在同一步末尾读；stay 一步每 10 秒读一次系统状态，共 180 秒。
    # route 一步认出 Pixio 并取它的目标号、口号、源号、GDI 名、显示器序号、坐标、桌面窗口与两个窗口寄存器的地址，
    # 后面的步骤参数与判据都用这些值。
    @{
      Name    = 'open-hdr'
      Minutes = 11
      Seconds = 660
      Why     = 'the 180 s stay after opening HDR is the basis recorded in testing.md (a revert to SDR seen about 71 s after HDR was opened on the board, none within 180 s since); the other steps switch modes and HDR in the console session, about 37 s each measured on the board (585.5 s for the slice before the read steps were merged and the route step was added)'
      Steps   = @(
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'gdi'; Pattern = '^ROUTE target={pixio} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'Pixio has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
            @{ Name = 'port'; Pattern = '^ROUTE target={pixio} port=(?<value>\d+) ' }
            @{ Name = 'source'; Pattern = '^ROUTE target={pixio} port=\d+ source=(?<value>\d+) ' }
            @{ Name = 'desktop'; Pattern = '^ROUTE target={pixio} .* desktop=(?<value>CLUSTER\d) ' }
            @{ Name = 'win_ctrl0'; Pattern = '^ROUTE target={pixio} .* win_ctrl0=(?<value>0x[0-9A-F]{8}) ' }
            @{ Name = 'afbcd'; Pattern = '^ROUTE target={pixio} .* afbcd_ctrl=(?<value>0x[0-9A-F]{8}) ' }
          ) }
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Capture = @{ Name = 't1080'; Pattern = '^MODE RESULT .*target=(?<value>[0-9]+x[0-9]+@[0-9]+)' }
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(RESULT|saved mode|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 8') }
        @{ Name = 'on'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set on -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 5; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }') }
        # 180 秒里每 10 秒读一次 Pixio 那个目标的 activeColorMode；回到 SDR 的行逐条打出来。末尾就地读 gpudiag 的颜色行
        # （控制台会话以最高权限运行，gpudiag 可用），不另起一步。
        @{ Name = 'stay'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360
          Args = @('-NoProfile', '-Command',
            '$t0 = Get-Date; $n = 0; $bad = 0; while (((Get-Date) - $t0).TotalSeconds -lt 180) { Start-Sleep -Seconds 10; $cur = -1; $mode = '''' ; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1] } elseif ($cur -eq {pixio} -and $l -match ''color2: .*activeColorMode=(\S+)'') { $mode = $Matches[1] } }; $n++; if ($mode -ne ''HDR(2)'') { $bad++; ''REVERT n='' + $n + '' mode='' + $mode } }; ''HDR-STAY samples='' + $n + '' reverts='' + $bad; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream') }
        @{ Name = 'off'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 5; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }') }
        # 3840x2160 桌面：按 testing.md 的要求用保存的方式换分辨率，打开 HDR 前先确认 saved=yes。
        @{ Name = 'mode4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'm4k'; Pattern = '^MODE RESULT .*after=(?<value>[0-9]+x[0-9]+)@' }
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 3840 -Height 2160 -Save *>&1 | Out-String -Stream); $o | Select-String -Pattern ''^ *(RESULT|saved mode|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 10') }
        @{ Name = 'on4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set on -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 6; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }') }
        # Pixio 的显示器序号在换到 3840x2160 之后重读一次（换分辨率可能挪动显示器的坐标）：display-route.ps1 的 ROUTE 行
        # 记为 NOW 一行，取它的序号交给探针 -display；探针自己列出的 hdr10 monitor[n] 行另由 probe.pos 与这一行的坐标对照。
        # 探针结束后同一步读主表面与窗口写表（testing.md 3840x2160 判据第 3 条）：Pixio 那一口桌面窗口（第二个口
        # CLUSTER1、第一个口 CLUSTER2）的 WIN_CTRL0 [5:1] = 3、AFBCD_CTRL = 0xC8。rphys 的输出要逐行解析，以子进程运行
        # gpudiag：它经 [Console]::Out 直接写标准输出，同一进程里取不到。
        @{ Name = 'probe'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$r = @(& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream | Where-Object { $_ -match ''^ROUTE target={pixio} '' }); $r | ForEach-Object { ''NOW '' + $_ }; $n = ''''; if ($r.Count -and $r[0] -match '' display=(\d+) '') { $n = $Matches[1] }; $list = @(& ''{probe}\d3d11probe.exe'' -hdr10 -hold 0 2>&1 | Out-String -Stream); $list | Select-String -Pattern ''hdr10 monitor\['' | ForEach-Object { ''PROBE '' + $_.Line.Trim() }; ''PROBE-MONITOR '' + $n; if ($n -ne '''') { $o = @(& ''{probe}\d3d11probe.exe'' -hdr10 -display $n -hold 20 2>&1 | Out-String -Stream); $o | ForEach-Object { ''PROBE '' + $_ } }; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream; $w = @(& ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\gpudiag.ps1'' rphys {win_ctrl0} 1 2>&1 | ForEach-Object { "$_" }); $w; foreach ($l in $w) { if ($l -match ''{win_ctrl0} = 0x([0-9A-F]{8})'') { $v = [Convert]::ToUInt32($Matches[1], 16); ''{desktop} WIN_CTRL0 [5:1]={0}'' -f (($v -shr 1) -band 0x1F) } }; & ''{pkg}\gpudiag.ps1'' rphys {afbcd} 1 *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'now_display'; Pattern = '^NOW ROUTE .* display=(?<value>\d+) ' }
            @{ Name = 'now_pos'; Pattern = '^NOW ROUTE .* pos=(?<value>-?\d+,-?\d+) ' }
          ) }
        # 关 HDR，同一步末尾读当前线路位深：4K60 仍是 8 位（testing.md“打开 HDR 的判据”第 4 条）。
        @{ Name = 'off4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 5; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }; & ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern (''^ *'' + [regex]::Escape(''{gdi}'') + '': '') | ForEach-Object { ''QUERY '' + $_.Line.Trim() }; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native -Save *>&1 | Out-String -Stream); $o | Select-String -Pattern ''^ *(RESULT|saved mode|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
      )
      Checks  = @(
        # 1080p60 打开 HDR：当场生效，180 秒不换回 SDR，线路 rgb 10-bit cs 12（testing.md“打开 HDR 的判据”第 1、2 条）。
        @{ Id = 'on.hdr'; From = 'on'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=10 .*activeColorMode=HDR\(2\)' }
        @{ Id = 'stay'; From = 'stay'; Kind = 'match'; Pattern = '^HDR-STAY samples=(1[7-9]|[2-9][0-9]) reverts=0$' }
        @{ Id = 'on.set'; From = 'on:klog'; Kind = 'match'; Pattern = 'set timings: .*target {pixio} .*rgb 10-bit cs 12' }
        @{ Id = 'on.mode'; From = 'on:klog'; Kind = 'match'; Pattern = 'port {port} wire depth: 10 bit \(selected by the os: SetTimingBits\)' }
        @{ Id = 'on.switch'; From = 'on:klog'; Kind = 'match'; Pattern = 'output color space 0 -> 12 \(G2084_P2020\): switched; avi rewritten \(colorimetry 1\), drm infoframe on' }
        # 两个口的颜色行写法与取值相同（位深字段在 VO1_GRF 的 CON3 与 CON6，布局相同；PHY 0x218 按码率写），只换口号。
        @{ Id = 'on.color'; From = 'stay'; Kind = 'match'; Pattern = 'port{port} 10 bit, vo_grf\[7:0\] 0x60, phy 0x218 0x33, tmds 1856250 khz, dither \[20:16\] 0x00' }
        # 关 HDR：回到 SDR，线路与打开前相同（testing.md“打开 HDR 的判据”第 4 条）。
        @{ Id = 'off.hdr'; From = 'off'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=8 .*activeColorMode=SDR\(0\)' }
        @{ Id = 'off.switch'; From = 'off:klog'; Kind = 'match'; Pattern = 'output color space 12 -> 0 \(G22_P709\): switched' }
        # 提交行回到不带 pinned fmt 31 的 fmt 21（testing.md“打开 HDR 的判据”第 4 条）。
        @{ Id = 'off.commit'; From = 'off:klog'; Kind = 'match'; Pattern = 'commit: source {source} .*fmt 21 rot ' }
        @{ Id = 'off.nopin'; From = 'off:klog'; Kind = 'absent'; Pattern = 'fmt 21 \(pinned fmt 31' }
        # 3840x2160 桌面：先保存，再打开 HDR；系统 pin 10 位源模式、选 rgb 8-bit cs 12，主表面走 10 位 AFBC。
        @{ Id = 'mode4k.saved'; From = 'mode4k'; Kind = 'match'; Pattern = '^MODE RESULT .*saved=yes' }
        @{ Id = 'mode4k.same'; From = 'mode4k'; Kind = 'match'; Pattern = '^MODE saved mode of .*same=yes' }
        @{ Id = 'on4k.hdr'; From = 'on4k'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=8 .*activeColorMode=HDR\(2\)' }
        @{ Id = 'on4k.set'; From = 'on4k:klog'; Kind = 'match'; Pattern = 'set timings: .*target {pixio} .*rgb 8-bit cs 12' }
        @{ Id = 'on4k.switch'; From = 'on4k:klog'; Kind = 'match'; Pattern = 'output color space 0 -> 12 \(G2084_P2020\): switched; avi rewritten \(colorimetry 1\), drm infoframe on' }
        # 路径写作 <源号>-><目标号>。
        @{ Id = 'on4k.enum'; From = 'on4k:klog'; Kind = 'match'; Pattern = 'enum: path {source}->{pixio} .*\(\d+ size\(s\) also in fmt 31 for hdr, up to {m4k}\)' }
        @{ Id = 'on4k.pin'; From = 'on4k:klog'; Kind = 'match'; Pattern = 'is supported: path {source}->{pixio} .*src {m4k} fmt 31' }
        @{ Id = 'on4k.commit'; From = 'on4k:klog'; Kind = 'match'; Pattern = 'commit: source {source} .*fmt 21 \(pinned fmt 31' }
        @{ Id = 'probe.monitor'; From = 'probe'; Kind = 'match'; Pattern = '^PROBE-MONITOR [1-9][0-9]?$' }
        # 探针自己列出的第 n 台显示器就在 display-route.ps1 给 Pixio 的坐标上：两边的序号是同一个次序。
        @{ Id = 'probe.pos'; From = 'probe'; Kind = 'match'; Count = 1; Pattern = '^PROBE hdr10 monitor\[{now_display}\] \d+x\d+ at \({now_pos}\) ' }
        @{ Id = 'probe.test'; From = 'probe'; Kind = 'match'; Pattern = '^PROBE TEST hdr10 +PASS$' }
        @{ Id = 'probe.result'; From = 'probe'; Kind = 'match'; Pattern = '^PROBE RESULT pass=\d+ fail=0 exit=0' }
        @{ Id = 'read4k.color'; From = 'probe'; Kind = 'match'; Pattern = 'port{port} 8 bit, vo_grf\[7:0\] 0x00, phy 0x218 0x[0-9a-f]{2}, tmds 5940000 khz, dither \[20:16\] 0x01' }
        @{ Id = 'read4k.winctl'; From = 'probe'; Kind = 'match'; Pattern = '^{desktop} WIN_CTRL0 \[5:1\]=3$' }
        @{ Id = 'read4k.afbcd'; From = 'probe'; Kind = 'match'; Pattern = '{afbcd} = 0x000000C8' }
        @{ Id = 'off4k.hdr'; From = 'off4k'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=8 .*activeColorMode=SDR\(0\)' }
        @{ Id = 'off4k.switch'; From = 'off4k:klog'; Kind = 'match'; Pattern = 'output color space 12 -> 0 \(G22_P709\): switched' }
        # 关 HDR 之后 Pixio 仍是 3840x2160（testing.md“3840×2160 桌面打开 HDR 的判据”第 6 条）。
        @{ Id = 'off4k.query'; From = 'off4k'; Kind = 'match'; Count = 1; Pattern = '^QUERY .*{m4k} @\d+Hz' }
        # 提交行回到不带 pinned fmt 31 的 fmt 21，且线路仍是 8 位（testing.md“打开 HDR 的判据”第 4 条）。
        @{ Id = 'off4k.commit'; From = 'off4k:klog'; Kind = 'match'; Pattern = 'commit: source {source} .*fmt 21 rot ' }
        @{ Id = 'off4k.nopin'; From = 'off4k:klog'; Kind = 'absent'; Pattern = 'fmt 21 \(pinned fmt 31' }
        @{ Id = 'off4k.color'; From = 'off4k'; Kind = 'match'; Pattern = 'port{port} 8 bit, vo_grf\[7:0\] 0x00, phy 0x218 0x[0-9a-f]{2}, tmds 5940000 khz' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'info'; Pattern = '^MODE RESULT .*target={t1080}( |$)' }
      )
    }
    # 回退：HdrCaps 写 0（重启 GPU 设备）。开关由运行器在本组开头写入并在末尾删去、重启一次；切片自己另重启一次，
    # 为的是把启动日志收进本步的内核日志。
    @{
      Name     = 'caps-off'
      Minutes  = 2
      Seconds  = 120
      Why      = 'diagnostic: the rollback switch HdrCaps = 0 takes effect only when the GPU device restarts, and the slice restarts it once more to collect the start-up lines in its own kernel log (46 s measured on the board); the route step about 40 s (78.5 s measured on the board with the shorter adv step)'
      Switches = @(@{ Name = 'HdrCaps'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' })
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on each HDMI port: Pixio and Linkr, either one on either port (the Linkr target is judged too)' })
      # 开关关掉了 HDR 能力位，advcolor 与 link info 的 hdr 都是 no：Pixio 按 EDID 认，即 link info 一行括号里 HDR 静态
      # 元数据块报 st2084 1 的那个目标（只有这一种读数）。
      Steps    = @(
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'adv'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps .*\(hdr static metadata block 1: st2084 1 '; Premise = 'Pixio is on an HDMI target: its kernel log link info line shows an hdr static metadata block with st2084 1 (the edid of an HDR monitor).'; Carry = $true }
            @{ Name = 'linkr'; Pattern = '^ROUTE target=(?!{pixio} )(?<value>\d+) '; Premise = 'Linkr is on the other HDMI target: display-route.ps1 prints a ROUTE line for it.' }
            @{ Name = 'gdi'; Pattern = '^ROUTE target={pixio} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'Pixio has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
          ) }
      )
      Checks   = @(
        @{ Id = 'startup'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp: HdrCaps 0 \(registry\): display driver caps extension bits 0x00000000 .* stays off' }
        # 两个目标的 link info 都是 caps 0x0，中间各块写 no，末尾 dithering rgb 8bpc（格式串见 dispout_vidpn.c）。
        @{ Id = 'link'; From = 'restart:klog'; Kind = 'match'; Count = 2; Pattern = 'link info: target \d+ caps 0x0, .*, dithering rgb 8bpc' }
        @{ Id = 'adv.pixio'; From = 'adv'; Kind = 'match'; Count = 1; Pattern = '^ADV {pixio} .*supported=0 .*hdrSupported=0' }
        @{ Id = 'adv.linkr'; From = 'adv'; Kind = 'match'; Count = 1; Pattern = '^ADV {linkr} .*supported=0 .*hdrSupported=0' }
        # 类型 19 按未知类型拒绝（testing.md 回退表 HdrCaps = 0 一行的读数）。
        @{ Id = 'type19'; From = 'restart:klog'; Kind = 'info'; Pattern = 'qai unknown types: QUERYCOLORIMETRYOVERRIDES\(19\)=2' }
      )
    }
    # 回退：SetTimings 写 0（HdrCaps 不写）。有效值按 0 处理，启动日志另写一行 W。
    @{
      Name     = 'settimings-off'
      Minutes  = 2
      Seconds  = 120
      Why      = 'diagnostic: the rollback switch SetTimings = 0 takes effect only when the GPU device restarts, and the slice restarts it once more to collect the start-up lines in its own kernel log (47 s measured on the board); the route step about 40 s (80.4 s measured on the board with the shorter adv step)'
      Switches = @(@{ Name = 'SetTimings'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' })
      Needs    = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on each HDMI port: Pixio and Linkr, either one on either port (the Linkr target is judged too)' })
      # HdrCaps 按 0 处理，Pixio 同 caps-off 一样按 EDID 认。
      Steps    = @(
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'adv'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps .*\(hdr static metadata block 1: st2084 1 '; Premise = 'Pixio is on an HDMI target: its kernel log link info line shows an hdr static metadata block with st2084 1 (the edid of an HDR monitor).'; Carry = $true }
            @{ Name = 'linkr'; Pattern = '^ROUTE target=(?!{pixio} )(?<value>\d+) '; Premise = 'Linkr is on the other HDMI target: display-route.ps1 prints a ROUTE line for it.' }
            @{ Name = 'gdi'; Pattern = '^ROUTE target={pixio} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'Pixio has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
          ) }
      )
      Checks   = @(
        @{ Id = 'startup'; From = 'restart:klog'; Kind = 'match'; Pattern = 'HdrCaps 1 \(default\) ignored, treated as 0: DxgkDdiSetTimingsFromVidPn is not hooked \(SetTimings 0\)' }
        @{ Id = 'link'; From = 'restart:klog'; Kind = 'match'; Count = 2; Pattern = 'link info: target \d+ caps 0x0, .*, dithering rgb 8bpc' }
        @{ Id = 'adv.pixio'; From = 'adv'; Kind = 'match'; Count = 1; Pattern = '^ADV {pixio} .*supported=0 .*hdrSupported=0' }
        @{ Id = 'adv.linkr'; From = 'adv'; Kind = 'match'; Count = 1; Pattern = '^ADV {linkr} .*supported=0 .*hdrSupported=0' }
      )
    }
    # 回退：DeepColor 写 0（HdrCaps 不写）。HDR 输出保持 8 位线路，10 位扫描经抖动降到 8 位。
    @{
      Name     = 'deepcolor-off'
      Minutes  = 4
      Seconds  = 270
      Why      = 'diagnostic: the rollback switch DeepColor = 0 takes effect only when the GPU device restarts, and the slice restarts it once more to collect the start-up lines in its own kernel log (47 s measured on the board); then the route step (about 40 s) and three console steps that switch the mode, open HDR with the gpudiag read and restore (36 to 58 s each measured on the board; 190.8 s for the slice before the read step was merged and the route step was added)'
      Switches = @(@{ Name = 'DeepColor'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' })
      Steps    = @(
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # 认出 Pixio 并取它的目标号、口号与 GDI 名（HdrCaps 是缺省的 1，两种读数都有）。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'gdi'; Pattern = '^ROUTE target={pixio} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'Pixio has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
            @{ Name = 'port'; Pattern = '^ROUTE target={pixio} port=(?<value>\d+) ' }
          ) }
        @{ Name = 'mode'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1280 -Height 720 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 10') }
        # 打开 HDR，同一步末尾读 gpudiag 的颜色行（控制台会话以最高权限运行，gpudiag 可用）。
        @{ Name = 'hdr'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set on -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 6; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
      )
      Checks   = @(
        @{ Id = 'startup'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp: DeepColor 0 \(registry\): 10-bit output is off' }
        @{ Id = 'startup.hdr'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp: DeepColor 0 \(registry\) with HdrCaps 1: hdr output keeps an 8-bit wire, a 10-bit scan is dithered' }
        @{ Id = 'hdr.set'; From = 'hdr:klog'; Kind = 'match'; Pattern = 'set timings: .*target {pixio} .*rgb 8-bit cs 12' }
        @{ Id = 'color'; From = 'hdr'; Kind = 'match'; Pattern = 'port{port} 8 bit, vo_grf\[7:0\] 0x00, phy 0x218 0x[0-9a-f]{2}, tmds 1485000 khz, dither \[20:16\] 0x01' }
        @{ Id = 'hdr.adv'; From = 'hdr'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=8 .*activeColorMode=HDR\(2\)' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*activeColorMode=SDR\(0\)' }
      )
    }
    # 4K HDR 的画面：与 wb-hdr1080 同一组判据，模式换成 3840×2160@60 并保存；线路是 8 位（码率容不下 10 位）。
    # wire 一步另读 gpudiag vop2（主表面与窗口写表），只记录。末步关 HDR、恢复 1920×1080@60 并保存。
    # 判据与出处见 testing.md 的“4K HDR 的画面回读”一节。
    @{
      Name    = 'wb-hdr4k'
      Minutes = 10
      Seconds = 270
      Why     = 'three console steps (pick Pixio with the advcolor read, switch to 3840x2160@60 and open HDR with 13 s of waits, close HDR and restore 1920x1080@60) and two service steps (the gpudiag disp, wire and vop2 reads, one hdr10 probe run held 20 s with the write-back capture); estimated from the per-step times measured on the board for the other slices of this module (36 to 58 s per console step that switches modes or HDR, about 10 s per kernel log read), not yet measured as a whole'
      Visible = 'static'
      Screen  = 'Pixio shows a full-screen dark grey HDR window with four 200x200 grey blocks at 3840x2160 for 20 s; each mode or HDR switch blanks it once; the main display keeps its desktop.'
      Steps   = @(
        # 按能力认 Pixio：恰好一个目标的 color2 行 hdrSupported=1；它的 GDI 名由 -Query 的 path 行取（target 号即目标号）。
        @{ Name = 'pick'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Capture = @{ Name = 'odesk'; Pattern = '^DESK-ORIG (?<value>[0-9]+x[0-9]+@[0-9]+)$'
                       Premise = 'The path of Pixio in display-mode.ps1 -Query lists the desktop mode and target timing (needed to restore the mode).' }
          Args = @('-NoProfile', '-Command',
            '$d = ''C:\rock5t\tmp\hdr10-wb''; $null = New-Item -ItemType Directory -Force $d; $cur = -1; $hdr = @(); foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target ([0-9]+):'') { $cur = [int]$Matches[1] } elseif ($l -match ''^  color2: '' -and $l -match '' hdrSupported=1 '') { $hdr += $cur; ''ADV '' + $cur + '' '' + $l.Trim() } }; if (@($hdr).Count -eq 1) { Set-Content -LiteralPath "$d\t.txt" -Value $hdr[0]; ''HDR-TARGET '' + $hdr[0] } else { ''HDR-TARGET ?''; ''ERROR: want exactly one target with hdrSupported=1, found '' + @($hdr).Count }; $t = if (@($hdr).Count -eq 1) { $hdr[0] } else { -1 }; $before = ''''; $g = ''''; foreach ($l in @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream)) { if ($l -match (''gdi=(\S+) source=[0-9]+ target='' + $t + '' '')) { $g = $Matches[1]; $before = $l.Trim(); break } }; Set-Content -LiteralPath "$d\g.txt" -Value $g; ''MODE-BEFORE '' + $before; if ($before -match ''sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=[0-9]+x[0-9]+@([0-9.]+)'') { ''DESK-ORIG '' + $Matches[1] + ''x'' + $Matches[2] + ''@'' + [int][math]::Round([double]$Matches[3]) }') }
        # 3840x2160@60 并保存（同原切片换 4K，显式指定 60 Hz 与 -Native），等 8 s，打开该目标的 HDR，等 5 s。
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$d = ''C:\rock5t\tmp\hdr10-wb''; $t = [int](Get-Content -LiteralPath "$d\t.txt"); $g = Get-Content -LiteralPath "$d\g.txt"; & ''{pkg}\display-mode.ps1'' -Display $g -Width 3840 -Height 2160 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(RESULT|saved mode|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 8; $o = @(& ''{pkg}\advcolor.ps1'' -Set on -Target $t *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 5') }
        # 该口的三组读数：disp 的颜色行、wire 的 AVI 与 DRM 信息帧、vop2 的主表面与窗口写表（后者只记录）。
        @{ Name = 'wire'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '& ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' wire -Port ([int](Get-Content -LiteralPath ''C:\rock5t\tmp\hdr10-wb\t.txt'')) *>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' vop2 *>&1 | Out-String -Stream') }
        # 截屏脚本按 -NonPrimary 选不是主屏的那一台（Pixio），hdr10 场景盖住它，画面由 capprobe 经写回取帧判。
        @{ Name = 'picture'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'hdr10', '-Method', 'wb', '-NonPrimary') }
        # 关 HDR，恢复 1920x1080@60 并保存（同原切片），再读一次该目标的 path 行。
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$d = ''C:\rock5t\tmp\hdr10-wb''; $t = [int](Get-Content -LiteralPath "$d\t.txt"); $g = Get-Content -LiteralPath "$d\g.txt"; $p = ''{odesk}'' -split ''[x@]''; $o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target $t *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; & ''{pkg}\display-mode.ps1'' -Display $g -Width $p[0] -Height $p[1] -Hz $p[2] -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(RESULT|saved mode|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5; foreach ($l in @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream)) { if ($l -match (''path\[[0-9]+\] gdi='' + [regex]::Escape($g) + '' '')) { ''MODE-AFTER '' + $l.Trim(); break } }') }
      )
      Extract = @(
        # Pixio 的目标号由 pick 打出的 HDR-TARGET 取；活动路径的目标号即端口号（driver\dispout_calc.h 第 19～20 行）。
        @{ Name = 'pixio'; From = 'pick'; Pattern = '^HDR-TARGET (?<t>[01])$' }
      )
      Checks  = @(
        @{ Id = 'target'; From = 'pick'; Kind = 'match'; Count = 1; Pattern = '^HDR-TARGET [01]$' }
        @{ Id = 'hdr'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*activeColorMode=HDR\(2\)' }
        # 4K60 无论 SDR 还是 HDR 都是 RGB 8 位（testing.md 的“打开 HDR 的判据”第 2 条与第 4 条）。
        @{ Id = 'depth'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = 'port{t} 8 bit, .* tmds 5940000 khz' }
        @{ Id = 'depth.raw'; From = 'wire'; Kind = 'info'; ForEach = 'pixio'; Pattern = 'port{t} 8 bit, ' }
        @{ Id = 'avi'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^wire port{t} avi .* checksum=ok Y=0 C=3 EC=6 ' }
        @{ Id = 'drm'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^wire port{t} drm .* checksum=ok eotf=2\(ST2084\) smd=0 ' }
        @{ Id = 'r2y'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^wire port{t} dsp_ctrl .* r2y=0 ' }
        @{ Id = 'pkt'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^wire port{t} vp\d pkt_en .* avi_tx=1 drmi_tx=1$' }
        # 主表面与窗口写表的读数只记录（AFBC 的判据仍按 testing.md 的 3840x2160 判据第 3 条）。
        @{ Id = 'vop2'; From = 'wire'; Kind = 'info'; Pattern = '^  win CLUSTER1 ' }
        @{ Id = 'picture'; From = 'picture'; Kind = 'match'; Count = 1; Pattern = '^CAPCHECK scene=hdr10 method=wb .* verdict=PASS ' }
        @{ Id = 'port'; From = 'picture'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^CAPOUT capprobe wb display \d+ .* target={t} port={t}$' }
        @{ Id = 'underrun'; From = 'picture'; Kind = 'info'; Pattern = '^CAPOUT capprobe wb capture ' }
        @{ Id = 'klog-clean'; From = 'picture:klog'; Kind = 'klog-clean' }
        # 写回逐步追踪（只记录，不判）：同 DSP-MPO-YUV:wb-nv12 的两条：events 行写组 0 写缺页落在哪两步之间与 STATUS 的 page_fault_bus_id，regs 行写四个写回寄存器在各步的生效值。
        @{ Id = 'wb-trace-events'; From = 'picture:klog'; Kind = 'info'; Pattern = 'disp\.wb: trace port=\d+ vp=\d+ \w+ events ' }
        @{ Id = 'wb-trace-regs'; From = 'picture:klog'; Kind = 'info'; Pattern = 'disp\.wb: trace port=\d+ vp=\d+ \w+ regs ' }
        @{ Id = 'mode.before'; From = 'pick'; Kind = 'info'; Pattern = '^MODE-BEFORE ' }
        @{ Id = 'mode.after'; From = 'restore'; Kind = 'info'; Pattern = '^MODE-AFTER ' }
        # 末步恢复 1920x1080@60 并保存（原切片的写法）。display-mode.ps1 的 -Action size 在换之前、换之后各打一行
        # saved mode（setup 一步存过 4K，换之前那一行也是 same=yes），所以只认换之后那一行：保存的与当前的都是 1920x1080。
        @{ Id = 'restore.mode'; From = 'restore'; Kind = 'match'; Count = 1; Pattern = '^MODE RESULT .*target={odesk}( |$)' }
        @{ Id = 'restore.saved'; From = 'restore'; Kind = 'match'; Count = 1; Pattern = '^MODE saved mode of .*\): {odesk}Hz/\S+; current {odesk}Hz/\S+; same=yes$' }
      )
    }
  )
}
