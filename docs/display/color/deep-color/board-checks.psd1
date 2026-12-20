# 输出位深与抖动的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”“抖动位的开发板判据”与“现行提交入口的线路位深”三节。
# 切片组织：其它文档引用写 '<文档号>:<切片名>'，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 前提：两个 HDMI 口各接一台显示器（Linkr 与 Pixio），哪个口接哪台不固定；扩展模式，控制台会话已登录；注册表里不写
# DeepColor、HdrCaps，即缺省值。wire-depth 与 settimings-off 先运行 display-route.ps1，从读数认出 Pixio（advcolor 报
# hdrSupported=1 的目标，或内核日志 link info 一行报 hdr yes 的目标），再推出它的目标号、口号、GDI 名与 DSP_CTRL 地址；
# 认不出 Pixio 时这一步的 Premise 判 INVALID，切片不往下运行（写了 Carry，同批后面的切片不再运行）。wb-hdr1080 自己按能力认 Pixio（恰好一个目标的 color2 行
# hdrSupported=1），截屏取不是主屏的那一台，所以另要求主屏是 Linkr。
# 切片自己会换分辨率、开关 HDR，并在末尾恢复 1920x1080@60 并保存。
# 读数工具：gpudiag 的 disp 颜色行（每口位深、GRF、0x218、码率与抖动位）、wire 的 AVI 与 DRM 信息帧、DSP_CTRL 与
# PKT_EN，rphys 的 Pixio 所在 VP 的 DSP_CTRL；advcolor 的 color1/color2 行（系统读到的每通道位数）；capture-check.ps1 的
# hdr10 场景（d3d11probe -hdr10 画画面，capprobe -method wb 从写回通道取帧判画面）。wire-depth、settimings-off 与
# deepcolor-off 只判位深、码率与抖动位，activeColorMode 不是它们的判据（testing.md 的“10 位线路与高级颜色的区别”一节）；
# wb-hdr1080 同时判位深与 HDR 信令（activeColorMode、AVI 与 DRM 信息帧）。
# 屏幕上每次换模式、开关 HDR 与重启 GPU 设备各黑一下再亮；wb-hdr1080 由探针在 Pixio 上画 HDR 画面，画面由写回
# 取帧判，本文件的切片都不需要人在场。
@{
  Schema  = 2
  Module  = 'DSP-CLR-DEEP'
  Title   = 'Output depth and dithering: the wire depth the system selects on Pixio and the DSP_CTRL dither bit'
  Minutes = 8
  Visible = 'static'
  Screen  = 'The desktops on both displays; each mode switch and HDR toggle blanks them once.'
  # 模块的前提只要求至少一个口出桌面，Pixio 接哪个口不论，由 Capture 的 Premise 认；判 Linkr 那一口的 wire-depth 与
  # settimings-off 各自再写两条路径，在重启 GPU 之前拦下。
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'at least one HDMI port shows the desktop (Pixio, on either port)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the display tools run there)' }
  )
  Slices  = @(
    # 现行提交入口的线路位深由系统选：1080p60 SDR 8 位、1080p60 HDR 10 位、4K60 HDR 与 SDR 都 8 位。抖动位按线路格式：
    # RGB 8 位线路置 bit16，10 位线路不置；开关 HDR 不改变位深处（4K60）的 bit16，也没有像装表、关表那样的跟随写。
    # 步骤在控制台会话里换分辨率与开关 HDR，并在同一步末尾读 gpudiag 的颜色行与 rphys 的 DSP_CTRL。
    @{
      Name    = 'wire-depth'
      Minutes = 8
      Seconds = 480
      Needs   = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on each HDMI port: Pixio and Linkr, either one on either port (the Linkr port is judged too)' })
      Why     ='platform constraint: the DeepColor line and the wire depth line of each lit port are written only when the driver starts, so the slice restarts the GPU device once (50 s measured on the board); then the route step (about 40 s) and seven console steps that switch modes and HDR on Pixio with the gpudiag reads at their end (about 37 to 63 s each measured on the board; 407.8 s for the slice before the read steps were merged and the route step was added)'
      Steps   = @(
        # 缺省开关的启动日志，同时是 Linkr 那一口的 8 位读数（GPU 重启后每个点亮的口各写一行结论，沿用原时序的口也写）。
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # 认出 Pixio 与 Linkr 的目标号、口号，Pixio 的 GDI 名与它所在 VP 的 DSP_CTRL 地址。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'linkr'; Pattern = '^ROUTE target=(?!{pixio} )(?<value>\d+) '; Premise = 'Linkr is on the other HDMI target: display-route.ps1 prints a ROUTE line for it.' }
            @{ Name = 'lport'; Pattern = '^ROUTE target={linkr} port=(?<value>\d+) ' }
            @{ Name = 'gdi'; Pattern = '^ROUTE target={pixio} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'Pixio has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
            @{ Name = 'port'; Pattern = '^ROUTE target={pixio} port=(?<value>\d+) ' }
            @{ Name = 'dsp_ctrl'; Pattern = '^ROUTE target={pixio} .* dsp_ctrl=(?<value>0x[0-9A-F]{8}) ' }
          ) }
        # 先换 1280x720 再换 1920x1080@60，保证 Pixio 那一口真的重新点亮一次（同模式不重配时没有结论行）。各步末尾就地读
        # gpudiag 的颜色行与 DSP_CTRL（控制台会话以最高权限运行，gpudiag 可用），不另起一步。
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1280 -Height 720 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 10; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' rphys {dsp_ctrl} 24 *>&1 | Out-String -Stream') }
        # Linkr 那一口的画面就是桌面（只记录）。
        @{ Name = 'snap'; Action = 'linkr-snap' }
        # 4K60 SDR：8 位，抖动位按 8 位线路置 bit16。模式要 -Save：开关 HDR 时系统按保存的显示配置重新套用模式
        # （display-mode.ps1 文件头“保存与不保存”一段），不保存时下一步打开 HDR 回到保存的 1080p（开发板实测
        # 20261207-0047：mode4k saved=no，hdr4k 的提交是 source 1 1920x1080、wire depth 10 bit、char 185625 khz）。
        @{ Name = 'mode4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 3840 -Height 2160 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 12; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' rphys {dsp_ctrl} 24 *>&1 | Out-String -Stream') }
        # 4K60 打开 HDR：线路仍是 RGB 8 位（码率容不下 10 位），抖动位不变。
        @{ Name = 'hdr4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set on -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 6; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' rphys {dsp_ctrl} 24 *>&1 | Out-String -Stream') }
        # 关 HDR 之后同一个 4K60 线路的抖动位仍为 1。
        @{ Name = 'off4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 5; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }; & ''{pkg}\gpudiag.ps1'' rphys {dsp_ctrl} 24 *>&1 | Out-String -Stream') }
        # 回到 1080p60，再打开 HDR：系统选 RGB 10 位线路，抖动位清零。同样 -Save，否则打开 HDR 回到上面保存的 4K60。
        @{ Name = 'mode1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 10') }
        @{ Name = 'hdr1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set on -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 6; $cur = -1; foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target (\d+):'') { $cur = [int]$Matches[1]; ''ADV '' + $l.Trim() } elseif ($l -match ''^  color2: '') { ''ADV '' + $cur + '' '' + $l.Trim() } }; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' rphys {dsp_ctrl} 24 *>&1 | Out-String -Stream') }
        # 关 HDR、回到 1080p60 并保存，留给下一次与其它切片一个相同的起点。
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
      )
      Checks  = @(
        # 缺省开关（testing.md“缺省（注册表没有 DeepColor）的判据”第 1 条）。编号 port0 沿用旧名：现在是 Linkr 那一口。
        @{ Id = 'startup'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp: DeepColor 1 \(default\): the per-port output depth comes from the deep color policy' }
        @{ Id = 'port0'; From = 'restart:klog'; Kind = 'match'; Pattern = 'port {lport} wire depth: 8 bit' }
        # 1080p60 SDR：系统选 8 位（testing.md“现行提交入口的线路位深”一节）。
        @{ Id = 'sdr.mode'; From = 'setup:klog'; Kind = 'match'; Pattern = 'port {port} wire depth: 8 bit \(selected by the os: SetTimingBits\)' }
        @{ Id = 'sdr.set'; From = 'setup:klog'; Kind = 'match'; Pattern = 'set timings: .*target {pixio} .*rgb 8-bit cs 0' }
        @{ Id = 'sdr.color'; From = 'setup'; Kind = 'match'; Pattern = 'port{port} 8 bit, vo_grf\[7:0\] 0x00, phy 0x218 0x31, tmds 1485000 khz, dither \[20:16\] 0x01' }
        # 系统读到的每通道位数：1080p60 SDR 8 位。activeColorMode 不判（testing.md“10 位线路与高级颜色的区别”）。
        @{ Id = 'sdr.adv'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^ADV {pixio} .*bitsPerColorChannel=8 ' }
        @{ Id = 'sdr.first'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^ADV {linkr} .*bitsPerColorChannel=8 ' }
        # 4K60 SDR：8 位，bit16 = 1（testing.md“抖动位的开发板判据”第 1 条）。系统选的位深行在换到 4K 的这一步。
        @{ Id = '4k.mode'; From = 'mode4k:klog'; Kind = 'match'; Pattern = 'port {port} wire depth: 8 bit \(selected by the os: SetTimingBits\), encoding 0, char 594000 khz' }
        @{ Id = '4k.color'; From = 'mode4k'; Kind = 'match'; Pattern = 'port{port} 8 bit, vo_grf\[7:0\] 0x00, phy 0x218 0x[0-9a-f]{2}, tmds 5940000 khz, dither \[20:16\] 0x01' }
        @{ Id = '4k.dither'; From = 'mode4k'; Kind = 'match'; Count = 1; Pattern = '{dsp_ctrl} = 0x[0-9A-F]{3}1[0-9A-F]{4}' }
        # 4K60 打开 HDR：线路仍 8 位（testing.md“现行提交入口”一节的 4K60 HDR 8 位）。线路不变时这次提交不重新点亮
        # （'port N commit: 3840x2160 ... unchanged ...: no register written'），没有 wire depth 行；系统选的线路记在
        # set timings 行（开发板实测 DSP-HDR-HDR10:wb-hdr4k：'[1] target 0 update 2 active 1 rgb 8-bit cs 12'）。
        @{ Id = 'hdr4k.mode'; From = 'hdr4k:klog'; Kind = 'match'; Pattern = 'set timings: .*target {pixio} .*rgb 8-bit cs 12' }
        @{ Id = 'hdr4k.color'; From = 'hdr4k'; Kind = 'match'; Pattern = 'port{port} 8 bit, vo_grf\[7:0\] 0x00, phy 0x218 0x[0-9a-f]{2}, tmds 5940000 khz, dither \[20:16\] 0x01' }
        @{ Id = 'hdr4k.adv'; From = 'hdr4k'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=8 ' }
        @{ Id = 'hdr4k.dither'; From = 'hdr4k'; Kind = 'match'; Count = 1; Pattern = '{dsp_ctrl} = 0x[0-9A-F]{3}1[0-9A-F]{4}' }
        # 关 HDR 之后同一线路的 bit16 仍为 1，且没有颜色模块的跟随写入（testing.md 抖动判据第 2 条）。
        @{ Id = 'off4k.adv'; From = 'off4k'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=8 ' }
        @{ Id = 'off4k.dither'; From = 'off4k'; Kind = 'match'; Count = 1; Pattern = '{dsp_ctrl} = 0x[0-9A-F]{3}1[0-9A-F]{4}' }
        # 颜色模块写 DSP_CTRL 时打一行 'disp.color: … dsp_ctrl <写前> -> <写后>'（装表与关表各一种，%08x 小写）；
        # bit16 是第 4 位十六进制数的最低位，写前写后奇偶不同就是颜色模块改了抖动位。
        @{ Id = 'off4k.nodither'; From = 'hdr4k:klog'; Kind = 'absent'; Pattern = 'disp\.color: .*dsp_ctrl 0x[0-9a-f]{3}(?:[02468ace][0-9a-f]{4} -> 0x[0-9a-f]{3}[13579bdf]|[13579bdf][0-9a-f]{4} -> 0x[0-9a-f]{3}[02468ace])' }
        @{ Id = 'off4k.nodither2'; From = 'off4k:klog'; Kind = 'absent'; Pattern = 'disp\.color: .*dsp_ctrl 0x[0-9a-f]{3}(?:[02468ace][0-9a-f]{4} -> 0x[0-9a-f]{3}[13579bdf]|[13579bdf][0-9a-f]{4} -> 0x[0-9a-f]{3}[02468ace])' }
        # 1080p60 打开 HDR：系统选 RGB 10 位线路，bit16 = 0。
        @{ Id = '1080.mode'; From = 'mode1080:klog'; Kind = 'match'; Pattern = 'port {port} wire depth: 8 bit \(selected by the os: SetTimingBits\)' }
        @{ Id = '1080.hdrwire'; From = 'hdr1080:klog'; Kind = 'match'; Pattern = 'port {port} wire depth: 10 bit \(selected by the os: SetTimingBits\)' }
        @{ Id = '1080.color'; From = 'hdr1080'; Kind = 'match'; Pattern = 'port{port} 10 bit, vo_grf\[7:0\] 0x60, phy 0x218 0x33, tmds 1856250 khz, dither \[20:16\] 0x00' }
        @{ Id = '1080.adv'; From = 'hdr1080'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=10 ' }
        @{ Id = '1080.adv2'; From = 'hdr1080'; Kind = 'match'; Count = 1; Pattern = '^ADV {pixio} .*bitsPerColorChannel=10 ' }
        @{ Id = '1080.dither'; From = 'hdr1080'; Kind = 'match'; Count = 1; Pattern = '{dsp_ctrl} = 0x[0-9A-F]{3}0[0-9A-F]{4}' }
        # 关 HDR 之后 1080p60 回到 SDR 的 8 位（testing.md“现行提交入口”一节）。
        @{ Id = 'restore.sdr'; From = 'restore'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*bitsPerColorChannel=8 ' }
      )
    }
    # 旧入口（SetTimings 写 0，DxgkDdiSetTimingsFromVidPn 没挂）：位深策略按显示器能力与开关跑，结论行的原因名照
    # RkgDispCalcDeepColorWhyName。判据是 testing.md“开发板测试”的缺省判据第 1～4 条。
    @{
      Name    = 'settimings-off'
      Minutes = 5
      Seconds = 300
      Why     = 'diagnostic: the rollback switch SetTimings = 0 (the old commit path) takes effect only when the GPU device restarts, and the slice restarts it once more to collect the start-up depth lines in its own kernel log (54 s measured on the board); then the route step (about 40 s) and three console steps that switch modes with the gpudiag reads at their end and restore (36 to 57 s each measured on the board; 216.1 s for the slice before the read steps were merged and the route step was added)'
      Switches = @(@{ Name = 'SetTimings'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' })
      Needs   = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on each HDMI port: Pixio and Linkr, either one on either port (the Linkr port is judged too)' })
      Steps   = @(
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # 认出 Pixio（SetTimings 为 0 时系统不开 HDR，按 EDID 认：link info 一行里 st2084 为 1 的目标）与 Linkr 的口号、
        # Pixio 的 GDI 名。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps .*\(hdr static metadata block 1: st2084 1 '; Premise = 'Pixio is on an HDMI target: its kernel log link info line reports an HDR static metadata block with st2084 1 from its EDID.'; Carry = $true }
            @{ Name = 'linkr'; Pattern = '^ROUTE target=(?!{pixio} )(?<value>\d+) '; Premise = 'Linkr is on the other HDMI target: display-route.ps1 prints a ROUTE line for it.' }
            @{ Name = 'lport'; Pattern = '^ROUTE target={linkr} port=(?<value>\d+) ' }
            @{ Name = 'gdi'; Pattern = '^ROUTE target={pixio} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'Pixio has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
            @{ Name = 'port'; Pattern = '^ROUTE target={pixio} port=(?<value>\d+) ' }
          ) }
        # 先换 1280x720 再换 1920x1080@60，保证 Pixio 那一口真的重新点亮一次；两步末尾就地读 gpudiag 的颜色行。
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1280 -Height 720 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 10; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream') }
        @{ Name = 'snap'; Action = 'linkr-snap' }
        @{ Name = 'mode4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 3840 -Height 2160 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 12; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target {pixio} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width 1920 -Height 1080 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
      )
      Checks  = @(
        # 缺省判据第 1 条。
        @{ Id = 'startup'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp: DeepColor 1 \(default\): the per-port output depth comes from the deep color policy' }
        # 缺省判据第 4 条：Linkr 那一口 8 位，原因“没有声明 dc_30bit”。编号 port0 沿用旧名。
        @{ Id = 'port0'; From = 'restart:klog'; Kind = 'match'; Pattern = 'port {lport} wire depth: 8 bit \(deep color policy: the monitor does not declare dc_30bit\), encoding 0, char 148500 khz, tmds 1485000 khz' }
        # 缺省判据第 2 条：Pixio 那一口 1080p60 10 位、码率 1856250。
        @{ Id = '1080.wire'; From = 'setup:klog'; Kind = 'match'; Pattern = 'port {port} wire depth: 10 bit \(deep color policy: 10 bit\), encoding 0, char 185625 khz, tmds 1856250 khz' }
        @{ Id = '1080.color'; From = 'setup'; Kind = 'match'; Pattern = 'port{port} 10 bit, vo_grf\[7:0\] 0x60, phy 0x218 0x33, tmds 1856250 khz' }
        # 缺省判据第 3 条：Pixio 那一口 4K60 8 位，原因“10 位字符率超过链路上限”。
        @{ Id = '4k.wire'; From = 'mode4k:klog'; Kind = 'match'; Pattern = 'port {port} wire depth: 8 bit \(deep color policy: the 10-bit char rate exceeds min\(the monitor''s link maximum, 600 mhz\)\), encoding 0, char 594000 khz, tmds 5940000 khz' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'info'; Pattern = '^MODE RESULT ' }
      )
    }
    # DeepColor 写 0（重启 GPU 设备生效）：两个口都按 8 位输出。旧入口（SetTimings 写 0）的结论行带原因
    # “the DeepColor switch is 0”；判据是 testing.md 的关闭判据第 1、2 条。
    @{
      Name    = 'deepcolor-off'
      Minutes = 4
      Seconds = 120
      Why     = 'diagnostic: the DeepColor = 0 registry switch is the rollback under test and takes effect only when the GPU device restarts, so the runner applies the two switches with one GPU device restart and the slice restarts the GPU device again for its own start-up lines; then it sets 1080p in session 1, reads gpudiag and restores the mode; 94.1 s measured on the board (30.0.1207.24)'
      Switches = @(
        @{ Name = 'SetTimings'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'DeepColor'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps   = @(
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'mode'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'dtgt'; Pattern = '^DTGT (?<value>[0-9]+)$'
                       Premise = 'A display is connected to the second HDMI port: display-topo -Mode query lists two HDMI targets.' }
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-clr-deep'
$null = New-Item -ItemType Directory -Force $d
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$h = @($q | Select-String -Pattern 'rk target ([0-9]+): .* output=HDMI' | ForEach-Object { $id = [long]$_.Matches[0].Groups[1].Value; if ($_.Line -match ' child=(\d+)\s*$') { $id = [long]$Matches[1] }; $id } | Sort-Object -Unique)
$t = if ($h.Count -ge 2) { $h[1] } else { $null }
if ($null -eq $t) { 'G1 none: display-topo -Mode query lists fewer than two HDMI targets'; return }
$g = & '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream | Select-String -Pattern ('gdi=(\S+) source=[0-9]+ target=' + $t + ' ') | ForEach-Object { $_.Matches[0].Groups[1].Value } | Select-Object -First 1
Set-Content -LiteralPath "$d\g1.txt" -Value $g
'DTGT ' + $t
'G1 ' + $g
& '{pkg}\display-mode.ps1' -Display $g -Width 1280 -Height 720 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
& '{pkg}\display-mode.ps1' -Display $g -Width 1920 -Height 1080 -Hz 60 -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 10
'@) }
        @{ Name = 'read-sdr'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '& ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target {dtgt} *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; & ''{pkg}\display-mode.ps1'' -Display (Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-clr-deep\g1.txt'') -Width 1920 -Height 1080 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 5') }
      )
      Checks  = @(
        # 关闭判据第 1 条。
        @{ Id = 'startup'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp: DeepColor 0 \(registry\): 10-bit output is off' }
        # 关闭判据第 2 条：1080p60 8 位，原因“开关为 0”。
        @{ Id = 'wire'; From = 'mode:klog'; Kind = 'match'; Pattern = 'port {dtgt} wire depth: 8 bit \(deep color policy: the DeepColor switch is 0\), encoding 0, char 148500 khz, tmds 1485000 khz' }
        @{ Id = 'sdr.color'; From = 'read-sdr'; Kind = 'match'; Pattern = 'port{dtgt} 8 bit, vo_grf\[7:0\] 0x00, phy 0x218 0x31, tmds 1485000 khz, dither \[20:16\] 0x01' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'info'; Pattern = '^MODE RESULT ' }
      )
    }
    # 画面由写回取帧判、线上位深与信息帧由寄存器判：切片按能力（advcolor 的 color2 行 hdrSupported=1）与主屏认
    # Pixio，换成 1920x1080@60 并保存、打开 HDR 之后取一帧写回画面，再读该口的线路位深、AVI 与 DRM 信息帧、
    # DSP_CTRL 与 PKT_EN。判据与出处见 testing.md 的“HDR 的画面回读”一节；画面判读的规则见
    # docs\display\scanout\writeback\testing.md 的“capprobe -method wb 的判读”。
    @{
      Name    = 'wb-hdr1080'
      Minutes = 8
      Seconds = 240
      Why     = 'three console steps (pick Pixio with the advcolor read, switch to 1920x1080@60 and open HDR with 13 s of waits, close HDR and restore the mode) and two service steps (the gpudiag disp and wire reads, one hdr10 probe run held 20 s with the write-back capture); estimated from the per-step times measured on the board for the other slices of this module (37 to 63 s per console step that switches modes or HDR, about 10 s per kernel log read), not yet measured as a whole'
      # 画面从不是主屏的那一台（Pixio）取，主屏是 Linkr：两个口都要有显示器，缺一台时在运行之前判 INVALID，不判 FAIL。
      Needs   = @(@{ Fact = 'display.paths'; Min = 2; Text = 'a display on each HDMI port: Pixio and Linkr (the picture is read from Pixio, the display that is not the primary one)' })
      Visible = 'static'
      Screen  = 'Pixio shows a full-screen dark grey HDR window with four 200x200 grey blocks for 20 s; each mode or HDR switch blanks it once; the main display keeps its desktop.'
      Steps   = @(
        # 按能力认 Pixio：恰好一个目标的 color2 行 hdrSupported=1；它的 GDI 名由 -Query 的 path 行取（target 号即目标号）。
        @{ Name = 'pick'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$d = ''C:\rock5t\tmp\dsp-clr-deep-wb''; $null = New-Item -ItemType Directory -Force $d; $cur = -1; $hdr = @(); foreach ($l in @(& ''{pkg}\advcolor.ps1'' *>&1 | Out-String -Stream)) { if ($l -match ''^target ([0-9]+):'') { $cur = [int]$Matches[1] } elseif ($l -match ''^  color2: '' -and $l -match '' hdrSupported=1 '') { $hdr += $cur; ''ADV '' + $cur + '' '' + $l.Trim() } }; if (@($hdr).Count -eq 1) { Set-Content -LiteralPath "$d\t.txt" -Value $hdr[0]; ''HDR-TARGET '' + $hdr[0] } else { ''HDR-TARGET ?''; ''ERROR: want exactly one target with hdrSupported=1, found '' + @($hdr).Count }; $t = if (@($hdr).Count -eq 1) { $hdr[0] } else { -1 }; $before = ''''; $g = ''''; foreach ($l in @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream)) { if ($l -match (''gdi=(\S+) source=[0-9]+ target='' + $t + '' '')) { $g = $Matches[1]; $before = $l.Trim(); break } }; Set-Content -LiteralPath "$d\g.txt" -Value $g; ''MODE-BEFORE '' + $before') }
        # 同原切片：1920x1080@60 并保存，等 8 s，打开该目标的 HDR，等 5 s。
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$d = ''C:\rock5t\tmp\dsp-clr-deep-wb''; $t = [int](Get-Content -LiteralPath "$d\t.txt"); $g = Get-Content -LiteralPath "$d\g.txt"; & ''{pkg}\display-mode.ps1'' -Display $g -Width 1920 -Height 1080 -Hz 60 -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(RESULT|saved mode|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; Start-Sleep -Seconds 8; $o = @(& ''{pkg}\advcolor.ps1'' -Set on -Target $t *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 5') }
        @{ Name = 'wire'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '& ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' wire -Port ([int](Get-Content -LiteralPath ''C:\rock5t\tmp\dsp-clr-deep-wb\t.txt'')) *>&1 | Out-String -Stream') }
        # 截屏脚本按 -NonPrimary 选不是主屏的那一台（Pixio），hdr10 场景盖住它，画面由 capprobe 经写回取帧判。
        @{ Name = 'picture'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'hdr10', '-Method', 'wb', '-NonPrimary') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$d = ''C:\rock5t\tmp\dsp-clr-deep-wb''; $t = [int](Get-Content -LiteralPath "$d\t.txt"); $o = @(& ''{pkg}\advcolor.ps1'' -Set off -Target $t *>&1 | Out-String -Stream); $o | ForEach-Object { ''SET '' + $_ }; Start-Sleep -Seconds 5; $g = Get-Content -LiteralPath "$d\g.txt"; foreach ($l in @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream)) { if ($l -match (''path\[[0-9]+\] gdi='' + [regex]::Escape($g) + '' '')) { ''MODE-AFTER '' + $l.Trim(); break } }') }
      )
      Extract = @(
        # Pixio 的目标号由 pick 打出的 HDR-TARGET 取；活动路径的目标号即端口号（`driver/dispout_calc.h` 的端口号常量）。
        @{ Name = 'pixio'; From = 'pick'; Pattern = '^HDR-TARGET (?<t>[01])$' }
      )
      Checks  = @(
        # 按能力认 Pixio：恰好一个目标的 hdrSupported=1（没有或不止一个时这一行与全部的 {t} 判据都失败）。
        @{ Id = 'target'; From = 'pick'; Kind = 'match'; Count = 1; Pattern = '^HDR-TARGET [01]$' }
        # 打开 HDR 当场生效（HDR10 信令的“打开 HDR 的判据”第 1 条）。
        @{ Id = 'hdr'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^SET +color2: .*activeColorMode=HDR\(2\)' }
        # 现行提交入口下 1080p60 打开 HDR 选 RGB 10 位（testing.md 的“现行提交入口的线路位深”与开发板读数行）。
        @{ Id = 'depth'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = 'port{t} 10 bit, .* tmds 1856250 khz' }
        # GRF 与 PHY 两个值随端口可能不同，原行只记录。
        @{ Id = 'depth.raw'; From = 'wire'; Kind = 'info'; ForEach = 'pixio'; Pattern = 'port{t} 10 bit, ' }
        # AVI 是 BT.2020 RGB（C = 3、EC = 6）；DRM 信息帧 EOTF 是 ST 2084、描述符类型 0；输出是 RGB（不转 YUV）；
        # AVI 与 DRM 两个信息帧都在发（PKTSCHED_PKT_EN 的 bit13 与 bit17）。
        @{ Id = 'avi'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^wire port{t} avi .* checksum=ok Y=0 C=3 EC=6 ' }
        @{ Id = 'drm'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^wire port{t} drm .* checksum=ok eotf=2\(ST2084\) smd=0 ' }
        @{ Id = 'r2y'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^wire port{t} dsp_ctrl .* r2y=0 ' }
        @{ Id = 'pkt'; From = 'wire'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^wire port{t} vp\d pkt_en .* avi_tx=1 drmi_tx=1$' }
        # 画面由写回取帧判；port 行的 target 与 port 都是 Pixio 的目标号。
        @{ Id = 'picture'; From = 'picture'; Kind = 'match'; Count = 1; Pattern = '^CAPCHECK scene=hdr10 method=wb .* verdict=PASS ' }
        @{ Id = 'port'; From = 'picture'; Kind = 'match'; ForEach = 'pixio'; Pattern = '^CAPOUT capprobe wb display \d+ .* target={t} port={t}$' }
        # 欠载与尾段由 capprobe 判（vp_raw 前后没有新置 POST_BUF_EMPTY、tail_dirty=0）；取帧读数原样记录。
        @{ Id = 'underrun'; From = 'picture'; Kind = 'info'; Pattern = '^CAPOUT capprobe wb capture ' }
        @{ Id = 'klog-clean'; From = 'picture:klog'; Kind = 'klog-clean' }
        # 写回逐步追踪（只记录，不判）：同 DSP-MPO-YUV:wb-nv12 的两条：events 行写组 0 写缺页落在哪两步之间与 STATUS 的 page_fault_bus_id，regs 行写四个写回寄存器在各步的生效值。
        @{ Id = 'wb-trace-events'; From = 'picture:klog'; Kind = 'info'; Pattern = 'disp\.wb: trace port=\d+ vp=\d+ \w+ events ' }
        @{ Id = 'wb-trace-regs'; From = 'picture:klog'; Kind = 'info'; Pattern = 'disp\.wb: trace port=\d+ vp=\d+ \w+ regs ' }
        # 换模式前后的行只记录（切片按能力认 Pixio，不假定接法）。
        @{ Id = 'mode.before'; From = 'pick'; Kind = 'info'; Pattern = '^MODE-BEFORE ' }
        @{ Id = 'mode.after'; From = 'restore'; Kind = 'info'; Pattern = '^MODE-AFTER ' }
      )
    }
  )
}
