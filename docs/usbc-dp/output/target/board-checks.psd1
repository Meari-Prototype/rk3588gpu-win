# 显示目标接入的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的开发板测试一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DPA-OUT-TGT'
  Title   = 'The second HDMI port keeps its picture while the USB-C DP output starts and changes mode.'
  Minutes = 15
  # 屏幕只显示桌面，不出测试画面。DP 显示器在换模式与显示器关开时黑一下再亮，相邻两次之间隔 10 s 以上；
  # 第二个口（Linkr）在整个切片里应一直显示桌面。
  Visible = 'static'
  # 屏幕上画的是什么（一句话英文），有画面的切片必写。
  Screen  = 'The desktop on both HDMI ports; the DP display blanks once and comes back when it changes mode or is switched off and on.'
  # 本切片判的是 DP 设模式、关输出与控制器上下电对第二个口的影响，代码在下面几个文件，
  # 不取同目录 README.md“代码位置”表的第一列（那一列从连接器绑定的文件开始）。
  Paths   = @('driver/dispout_dptgt.c', 'driver/dispout_vop2.c', 'driver/dispout_dp.c', 'driver/dispout_regs.h', 'driver/rk_hw_map.h', 'driver/dispout_dpsurf.c')
  Slices  = @(
    # 第二个口在 DP 出图、换模式、显示器关开时保持画面。接法与插拔次数与发现问题的那一场相同：
    #   开始前 Pixio 接第一个 HDMI 口，Linkr 接第二个 HDMI 口，USB-C 不接。
    #   1. 测试者拔下第一个 HDMI 口上 Pixio 的线（步骤 hdmi0-off 等内核日志的 hdmi0 断开行）。
    #   2. 测试者把 Pixio 改接开发板的 USB-C（步骤 dp-plug 等 DP 点亮行）。
    #   3. 测试者把 USB-C 拔下，翻转后插回（步骤 dp-flip 等断开行与再次点亮行），之后设成第二个口加 DP 的扩展桌面。
    #   4. 以下自动：DP 换到接收端的首选模式、换回它下面最大的一个模式、显示器关开一次、再换首选、再换回；每步之后 Linkr 截一张图。
    #   5. 测试者拔下 USB-C，把 Pixio 接回第一个 HDMI 口（步骤 restore 等两行，之后恢复两个 HDMI 口的扩展桌面）。
    # 等待插拔的步骤自己轮询 gpudiag.ps1 log（只返回上一次调用之后的新行，先调一次清掉旧行），不用 AfterMatch：
    # AfterMatch 从上一步开始的位置读日志，而 DP 点亮的行在接上之后 0.2 s 内写出，会落在本步的内核日志之前。
    # gpudiag.ps1 与 display-topo.ps1 都要求 pwsh 7，它不在 PATH 里，写绝对路径。
    # 显示器名不按 DISPLAY1～DISPLAY16 逐个试：板上反复插拔之后系统给的编号会一直往上涨（开发板实测到 DISPLAY27，
    # 驱动包 30.0.1208.2132），旧编号都是 not attached to the desktop，按固定区间找会一台都找不到。
    # gpudiag.ps1 用 [Console]::Out 直接写标准输出，在同一进程里 & 调用时这些行不进 PowerShell 管道，
    # `| Out-String` 拿到的是空串，等待永远等不到；所以清旧行与等待都把它当子进程（pwsh -File）运行，取子进程的标准输出。
    # DP 的显示器名（DISPLAYn）不固定，换哪种模式也不写死：步骤 dp-native、dp-alt 在控制台会话里各调用一次
    # display-mode.ps1 -ListModes（输出契约：每项一行 MODE <宽>x<高>[i]@<刷新率>，随后 MODES count=<n> display=<设备名>
    # 与 RESULT 一行；见 docs/testing/helpers/board-scripts/README.md 的 -ListModes 一节），逐个列当前桌面上各显示器（[System.Windows.Forms.Screen]::AllScreens 的 DeviceName，去掉前缀 \\.\）的
    # 模式表。取"模式里最大像素面积最大"的那台当作 USB-C 的 DP 接收端（本场先拔下第一个口的 Pixio，桌面上只剩 Linkr
    # （最高 1920x1080）与 DP 接收端）；首选模式取该台面积最大的模式（同面积取刷新率最高的），备选模式取面积小于首选
    # 的最大一个。dp-native 打印 DP-DISPLAY、DP-NATIVE 与 DP-NATIVE-ARGS（后者由 Capture 交给换模式的步骤），dp-alt 打印
    # DP-ALT 与 DP-ALT-ARGS；判据的 Pattern 用 Extract 取这两行里的宽、高与刷新率，不写死常数。判据另核内核日志里
    # 目标 2 的点亮行，防止换错了显示器。
    # 第二个口的状态由 GPU 内核驱动在 DP 每次换模式、关输出、控制器上下电的前后各读一次，写 port 1 check 一行：
    # 全部相同时是 I 级的 "… field(s) unchanged"，有变化时是 W 级的 "… changed"（格式见同目录 reference.md 的日志行一节）。
    # 判据只核寄存器层面没有被改、DP 的模式切换成功；Linkr 有没有画面看截图判，不靠人看屏幕。
    @{
      Name     = 'linkr-keep'
      Seconds  = 900
      Why      = 'measured 575.4 s on the board (package 30.0.1208.2355): the tester moves the cables at each of five steps (unplug the first HDMI port, plug USB-C, flip, unplug USB-C, plug the HDMI back), each wait ending at the kernel log line it needs; the automatic part (two mode-list reads, four mode changes with 10 s settles, the monitor power off and on with 30 s of waits, and six Linkr snapshots) takes about 190 s; the margin covers slower calls'
      Attended = 'The tester unplugs and replugs the USB-C cable and the Pixio monitor, and switches the monitor input, while the slice runs.'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-mode.ps1 changes the DP display mode there)' }
      )
      Preflight = @{
        Checks = @(
          @{ Id = 'paths'; Kind = 'value'; Value = '{fact:display.paths}'; Min = 2 }
        )
      }
      Switches = @()
      Steps    = @(
        @{ Name = 'base'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\display-topo.ps1', '-Mode', 'query') }
        @{ Name = 'snap0'; Action = 'linkr-snap' }
        # 等日志行：每次读到的新行先攒进 $script:acc，匹配到就只消耗到匹配处为止。同一次读到的后面几行（例如断开之后
        # 紧跟着的重新设模式）留给下一次等待，不会因为一次读走而等满上限。
        @{ Name = 'hdmi0-off'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 700; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''{pkg}\gpudiag.ps1''; $pw = ''C:\Program Files\PowerShell\7\pwsh.exe''; $null = & $pw -NoProfile -File $d log; $script:acc = [string]::Empty; function Wait-DiagLine($p, $s) { $t = (Get-Date).AddSeconds($s); while ($true) { $script:acc += (& $pw -NoProfile -File $d log | Out-String); $m = [regex]::Match($script:acc, $p); if ($m.Success) { $script:acc = $script:acc.Substring($m.Index + $m.Length); return 1 }; if ((Get-Date) -ge $t) { return 0 }; Start-Sleep -Seconds 2 } }; $a = Wait-DiagLine ''disp\.hpd: hdmi0 status change: .* -> connected 0'' 600; Start-Sleep -Seconds 10; ''HDMI0-OFF {0}'' -f $a') }
        @{ Name = 'dp-plug'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 700; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''{pkg}\gpudiag.ps1''; $pw = ''C:\Program Files\PowerShell\7\pwsh.exe''; $null = & $pw -NoProfile -File $d log; $script:acc = [string]::Empty; function Wait-DiagLine($p, $s) { $t = (Get-Date).AddSeconds($s); while ($true) { $script:acc += (& $pw -NoProfile -File $d log | Out-String); $m = [regex]::Match($script:acc, $p); if ($m.Success) { $script:acc = $script:acc.Substring($m.Index + $m.Length); return 1 }; if ((Get-Date) -ge $t) { return 0 }; Start-Sleep -Seconds 2 } }; $a = Wait-DiagLine ''disp\.dp: target 2 mode set: '' 600; Start-Sleep -Seconds 20; ''DP-LIT {0}'' -f $a') }
        @{ Name = 'dp-flip'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1400; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''{pkg}\gpudiag.ps1''; $pw = ''C:\Program Files\PowerShell\7\pwsh.exe''; $null = & $pw -NoProfile -File $d log; $script:acc = [string]::Empty; function Wait-DiagLine($p, $s) { $t = (Get-Date).AddSeconds($s); while ($true) { $script:acc += (& $pw -NoProfile -File $d log | Out-String); $m = [regex]::Match($script:acc, $p); if ($m.Success) { $script:acc = $script:acc.Substring($m.Index + $m.Length); return 1 }; if ((Get-Date) -ge $t) { return 0 }; Start-Sleep -Seconds 2 } }; $a = Wait-DiagLine ''disp\.dp: target 2 disconnected'' 600; $b = Wait-DiagLine ''disp\.dp: target 2 mode set: '' 600; Start-Sleep -Seconds 20; & ''{pkg}\display-topo.ps1'' -Mode extend -Targets 1,2; Start-Sleep -Seconds 10; ''DP-FLIP disconnected={0} lit={1}'' -f $a, $b') }
        @{ Name = 'snap-desk'; Action = 'linkr-snap' }
        # 从接收端的模式表推出首选与备选模式；两步都只读模式表，不改模式。Capture 交出的参数串由后面的换模式步骤使用。
        @{ Name = 'dp-native'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$m = ''{pkg}\display-mode.ps1''; $best = [long]0; $bestDev = $null; $bestList = @();',
            'Add-Type -AssemblyName System.Windows.Forms; foreach ($sc in [System.Windows.Forms.Screen]::AllScreens) { $x = $sc.DeviceName.Substring(4); $o = & $m -ListModes -Display $x 6>&1 2>&1 | Out-String;',
            '$ms = @([regex]::Matches($o, ''(?m)^MODE (\d+x\d+i?@\d+)'') | ForEach-Object { $_.Groups[1].Value });',
            'if (-not $ms.Count) { continue }; $a = [long]0;',
            'foreach ($k in $ms) { if ($k -match ''^(\d+)x(\d+)'') { $v = [long]$Matches[1] * [long]$Matches[2]; if ($v -gt $a) { $a = $v } } };',
            'if (-not $bestDev -or $a -gt $best) { $best = $a; $bestDev = $x; $bestList = $ms } };',
            'if (-not $bestDev) { ''DP-MODES none: no display listed modes''; exit 1 };',
            '$nat = $null; $natA = [long]0; $natHz = 0;',
            'foreach ($k in $bestList) { if ($k -match ''^(\d+)x(\d+)(i?)@(\d+)'') { $v = [long]$Matches[1] * [long]$Matches[2]; $hz = [int]$Matches[4];',
            'if ($v -gt $natA -or ($v -eq $natA -and $hz -gt $natHz)) { $natA = $v; $natHz = $hz; $nat = $k } } };',
            'if ($nat -match ''^(\d+)x(\d+)i?@(\d+)'') { $nw = $Matches[1]; $nh = $Matches[2]; $nhz = $Matches[3] } else { ''DP-MODES none: no native mode''; exit 1 };',
            '"DP-DISPLAY $bestDev"; "DP-NATIVE $nat"; "DP-NATIVE-ARGS -Width $nw -Height $nh -Hz $nhz -Native -Display $bestDev"')
          Capture = @{ Name = 'native_args'; Pattern = 'DP-NATIVE-ARGS (?<value>-Width \d+ -Height \d+ -Hz \d+ -Native -Display DISPLAY\d+)' } }
        @{ Name = 'dp-alt'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$m = ''{pkg}\display-mode.ps1''; $best = [long]0; $bestDev = $null; $bestList = @();',
            'Add-Type -AssemblyName System.Windows.Forms; foreach ($sc in [System.Windows.Forms.Screen]::AllScreens) { $x = $sc.DeviceName.Substring(4); $o = & $m -ListModes -Display $x 6>&1 2>&1 | Out-String;',
            '$ms = @([regex]::Matches($o, ''(?m)^MODE (\d+x\d+i?@\d+)'') | ForEach-Object { $_.Groups[1].Value });',
            'if (-not $ms.Count) { continue }; $a = [long]0;',
            'foreach ($k in $ms) { if ($k -match ''^(\d+)x(\d+)'') { $v = [long]$Matches[1] * [long]$Matches[2]; if ($v -gt $a) { $a = $v } } };',
            'if (-not $bestDev -or $a -gt $best) { $best = $a; $bestDev = $x; $bestList = $ms } };',
            'if (-not $bestDev) { ''DP-MODES none: no display listed modes''; exit 1 };',
            '$natA = [long]0; $natHz = 0;',
            'foreach ($k in $bestList) { if ($k -match ''^(\d+)x(\d+)(i?)@(\d+)'') { $v = [long]$Matches[1] * [long]$Matches[2]; $hz = [int]$Matches[4];',
            'if ($v -gt $natA -or ($v -eq $natA -and $hz -gt $natHz)) { $natA = $v; $natHz = $hz } } };',
            '$alt = $null; $altA = [long]0; $altHz = 0;',
            'foreach ($k in $bestList) { if ($k -match ''^(\d+)x(\d+)(i?)@(\d+)'') { $v = [long]$Matches[1] * [long]$Matches[2]; $hz = [int]$Matches[4];',
            'if ($v -lt $natA -and ($v -gt $altA -or ($v -eq $altA -and $hz -gt $altHz))) { $altA = $v; $altHz = $hz; $alt = $k } } };',
            'if ($alt -match ''^(\d+)x(\d+)i?@(\d+)'') { $aw = $Matches[1]; $ah = $Matches[2]; $ahz = $Matches[3] } else { ''DP-MODES none: no mode below the native one''; exit 1 };',
            '"DP-ALT $alt"; "DP-ALT-ARGS -Width $aw -Height $ah -Hz $ahz -Native -Display $bestDev"')
          Capture = @{ Name = 'alt_args'; Pattern = 'DP-ALT-ARGS (?<value>-Width \d+ -Height \d+ -Hz \d+ -Native -Display DISPLAY\d+)' } }
        @{ Name = 'dp-4k'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$m = ''{pkg}\display-mode.ps1''; & $m {native_args}; Start-Sleep -Seconds 10') }
        @{ Name = 'snap-4k'; Action = 'linkr-snap' }
        @{ Name = 'dp-1080'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$m = ''{pkg}\display-mode.ps1''; & $m {alt_args}; Start-Sleep -Seconds 10') }
        @{ Name = 'snap-1080'; Action = 'linkr-snap' }
        @{ Name = 'power'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\monitor-power.ps1'' -Off; Start-Sleep -Seconds 10; & ''{pkg}\monitor-power.ps1'' -On; Start-Sleep -Seconds 20') }
        @{ Name = 'snap-power'; Action = 'linkr-snap' }
        # 显示器关开之后重新找 USB-C 那台：Pixio 在没有视频约 15 s 后进待机，HPD 拉低约 2 s 再回高，驱动按断开、接上
        # 报给系统，系统重新枚举，显示器名变了（开发板实测，驱动包 30.0.1208.2355：DISPLAY59 之后找不到）。按 dp-native
        # 同一判法（模式表里最大像素面积最大的那台）当场找，最多等 30 s；模式仍取前面 Capture 的宽、高与刷新率。
        @{ Name = 'dp-4k2'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$m = ''{pkg}\display-mode.ps1''; $dev = $null; $t = (Get-Date).AddSeconds(30); Add-Type -AssemblyName System.Windows.Forms;',
            'while (-not $dev) { $best = [long]0; foreach ($sc in [System.Windows.Forms.Screen]::AllScreens) { $x = $sc.DeviceName.Substring(4); $o = & $m -ListModes -Display $x 6>&1 2>&1 | Out-String;',
            '$a = [long]0; foreach ($k in [regex]::Matches($o, ''(?m)^MODE (\d+)x(\d+)'')) { $v = [long]$k.Groups[1].Value * [long]$k.Groups[2].Value; if ($v -gt $a) { $a = $v } }; if ($a -gt $best) { $best = $a; $dev = $x } };',
            'if (-not $dev) { if ((Get-Date) -ge $t) { ''DP-DISPLAY none: no display listed modes''; exit 1 }; Start-Sleep -Seconds 2 } };',
            '''DP-DISPLAY '' + $dev; $s = ''{native_args}''; if ($s -notmatch ''^-Width (\d+) -Height (\d+) -Hz (\d+)'') { ''DP-ARGS bad: '' + $s; exit 1 };',
            '& $m -Width ([int]$Matches[1]) -Height ([int]$Matches[2]) -Hz ([int]$Matches[3]) -Native -Display $dev; Start-Sleep -Seconds 10') }
        @{ Name = 'snap-4k2'; Action = 'linkr-snap' }
        @{ Name = 'dp-1080b'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$m = ''{pkg}\display-mode.ps1''; $dev = $null; $t = (Get-Date).AddSeconds(30); Add-Type -AssemblyName System.Windows.Forms;',
            'while (-not $dev) { $best = [long]0; foreach ($sc in [System.Windows.Forms.Screen]::AllScreens) { $x = $sc.DeviceName.Substring(4); $o = & $m -ListModes -Display $x 6>&1 2>&1 | Out-String;',
            '$a = [long]0; foreach ($k in [regex]::Matches($o, ''(?m)^MODE (\d+)x(\d+)'')) { $v = [long]$k.Groups[1].Value * [long]$k.Groups[2].Value; if ($v -gt $a) { $a = $v } }; if ($a -gt $best) { $best = $a; $dev = $x } };',
            'if (-not $dev) { if ((Get-Date) -ge $t) { ''DP-DISPLAY none: no display listed modes''; exit 1 }; Start-Sleep -Seconds 2 } };',
            '''DP-DISPLAY '' + $dev; $s = ''{alt_args}''; if ($s -notmatch ''^-Width (\d+) -Height (\d+) -Hz (\d+)'') { ''DP-ARGS bad: '' + $s; exit 1 };',
            '& $m -Width ([int]$Matches[1]) -Height ([int]$Matches[2]) -Hz ([int]$Matches[3]) -Native -Display $dev; Start-Sleep -Seconds 10') }
        @{ Name = 'snap-1080b'; Action = 'linkr-snap' }
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1400; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''{pkg}\gpudiag.ps1''; $pw = ''C:\Program Files\PowerShell\7\pwsh.exe''; $null = & $pw -NoProfile -File $d log; $script:acc = [string]::Empty; function Wait-DiagLine($p, $s) { $t = (Get-Date).AddSeconds($s); while ($true) { $script:acc += (& $pw -NoProfile -File $d log | Out-String); $m = [regex]::Match($script:acc, $p); if ($m.Success) { $script:acc = $script:acc.Substring($m.Index + $m.Length); return 1 }; if ((Get-Date) -ge $t) { return 0 }; Start-Sleep -Seconds 2 } }; $a = Wait-DiagLine ''disp\.dp: target 2 disconnected'' 600; $b = Wait-DiagLine ''disp\.hpd: hdmi0 status change: .* -> connected 1'' 600; Start-Sleep -Seconds 20; & ''{pkg}\display-topo.ps1'' -Mode extend; Start-Sleep -Seconds 10; ''RESTORE dp-off={0} hdmi0-on={1}'' -f $a, $b') }
        @{ Name = 'snap-end'; Action = 'linkr-snap' }
      )
      # 接收端模式表推出的宽、高与刷新率：dp-native 与 dp-alt 各一行，由判据按 ForEach 读入，Pattern 不写死常数。
      Extract  = @(
        @{ Name = 'dpnat'; From = 'dp-native'; Pattern = '^DP-NATIVE (?<dp_w>\d+)x(?<dp_h>\d+)i?@(?<dp_hz>\d+)' }
        @{ Name = 'dpalt'; From = 'dp-alt'; Pattern = '^DP-ALT (?<alt_w>\d+)x(?<alt_h>\d+)i?@(?<alt_hz>\d+)' }
      )
      Checks   = @(
        # 插拔与拓扑：每一步等到了对应的内核日志行，扩展桌面设成并核对一致。
        @{ Id = 'hdmi0-off'; From = 'hdmi0-off'; Kind = 'match'; Pattern = '^HDMI0-OFF 1$' }
        @{ Id = 'dp-lit'; From = 'dp-plug'; Kind = 'match'; Pattern = '^DP-LIT 1$' }
        @{ Id = 'dp-flip'; From = 'dp-flip'; Kind = 'match'; Pattern = '^DP-FLIP disconnected=1 lit=1$' }
        @{ Id = 'extend'; From = 'dp-flip'; Kind = 'match'; Pattern = '^RESULT mode=extend .*verify=ok' }
        # DP 两次换到接收端的首选模式、两次换回备选模式：系统一侧读回的目标模式与内核日志里目标 2 的点亮行都要有，
        # 期望值取自 dp-native/dp-alt 读到的模式表（本机实测首选 3840x2160@60、备选 1920x1080@60）。
        @{ Id = 'set-4k'; From = 'dp-4k'; Kind = 'match'; ForEach = 'dpnat'; Pattern = 'target={dp_w}x{dp_h}@{dp_hz}' }
        @{ Id = 'lit-4k'; From = 'dp-4k:klog'; Kind = 'match'; ForEach = 'dpnat'; Pattern = 'disp\.dp: target 2 mode set: {dp_w}x{dp_h}' }
        @{ Id = 'lit-1080'; From = 'dp-1080:klog'; Kind = 'match'; ForEach = 'dpalt'; Pattern = 'disp\.dp: target 2 mode set: {alt_w}x{alt_h}' }
        @{ Id = 'set-4k2'; From = 'dp-4k2'; Kind = 'match'; ForEach = 'dpnat'; Pattern = 'target={dp_w}x{dp_h}@{dp_hz}' }
        @{ Id = 'lit-4k2'; From = 'dp-4k2:klog'; Kind = 'match'; ForEach = 'dpnat'; Pattern = 'disp\.dp: target 2 mode set: {dp_w}x{dp_h}' }
        @{ Id = 'lit-1080b'; From = 'dp-1080b:klog'; Kind = 'match'; ForEach = 'dpalt'; Pattern = 'disp\.dp: target 2 mode set: {alt_w}x{alt_h}' }
        # 第二个口的状态：DP 每次点亮、换模式都有 port 1 check 行，没有一行报告变化。
        @{ Id = 'p1-check-plug'; From = 'dp-plug:klog'; Kind = 'match'; Pattern = 'disp\.dp: port 1 check \(' }
        @{ Id = 'p1-kept-plug'; From = 'dp-plug:klog'; Kind = 'absent'; Pattern = 'W disp\.dp: port 1 check' }
        @{ Id = 'p1-check-flip'; From = 'dp-flip:klog'; Kind = 'match'; Pattern = 'disp\.dp: port 1 check \(' }
        @{ Id = 'p1-kept-flip'; From = 'dp-flip:klog'; Kind = 'absent'; Pattern = 'W disp\.dp: port 1 check' }
        @{ Id = 'p1-check-4k'; From = 'dp-4k:klog'; Kind = 'match'; Pattern = 'disp\.dp: port 1 check \(' }
        @{ Id = 'p1-kept-4k'; From = 'dp-4k:klog'; Kind = 'absent'; Pattern = 'W disp\.dp: port 1 check' }
        @{ Id = 'p1-kept-1080'; From = 'dp-1080:klog'; Kind = 'absent'; Pattern = 'W disp\.dp: port 1 check' }
        @{ Id = 'p1-kept-power'; From = 'power:klog'; Kind = 'absent'; Pattern = 'W disp\.dp: port 1 check' }
        @{ Id = 'p1-check-4k2'; From = 'dp-4k2:klog'; Kind = 'match'; Pattern = 'disp\.dp: port 1 check \(' }
        @{ Id = 'p1-kept-4k2'; From = 'dp-4k2:klog'; Kind = 'absent'; Pattern = 'W disp\.dp: port 1 check' }
        @{ Id = 'p1-kept-1080b'; From = 'dp-1080b:klog'; Kind = 'absent'; Pattern = 'W disp\.dp: port 1 check' }
        # 第二个口在 DP 的各步里没有被重新点亮、关停或断开（显示器关开那一步本来就关停再点亮，不核）。
        @{ Id = 'p1-alone-plug'; From = 'dp-plug:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 1 mode change|set timings: power: target 1 active|disp\.hpd: hdmi1 status change' }
        @{ Id = 'p1-alone-flip'; From = 'dp-flip:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 1 mode change|set timings: power: target 1 active|disp\.hpd: hdmi1 status change' }
        @{ Id = 'p1-alone-4k'; From = 'dp-4k:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 1 mode change|set timings: power: target 1 active|disp\.hpd: hdmi1 status change' }
        @{ Id = 'p1-alone-4k2'; From = 'dp-4k2:klog'; Kind = 'absent'; Pattern = 'disp\.mode: port 1 mode change|set timings: power: target 1 active|disp\.hpd: hdmi1 status change' }
        @{ Id = 'p1-woken'; From = 'power:klog'; Kind = 'info'; Pattern = 'set timings: power: target 1 active 0 -> 1' }
        @{ Id = 'klog-flip'; From = 'dp-flip:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog-4k'; From = 'dp-4k:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog-4k2'; From = 'dp-4k2:klog'; Kind = 'klog-clean' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'match'; Pattern = '^RESTORE dp-off=1 hdmi0-on=1$' }
        @{ Id = 'dp-display'; From = 'dp-native'; Kind = 'info'; Pattern = '^DP-DISPLAY ' }
      )
    }
  )
}
