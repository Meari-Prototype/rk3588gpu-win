# 截屏与录屏的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板判据"与"判据汇总"两节，切片与条目的对应也写在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 拓扑：照开发板实测写，切片不改拓扑、不插拔。两个口扩展，主屏（源 0，1920x1080）在第二个口（端口 1），Pixio 在第一个口
#   （端口 0，源 1 的 1920x1080 拉伸到 3840x2160）；DeskCluster 缺省、目标 2 不在已提交拓扑，第二个口的图层池是桌面 CLUSTER1、
#   层 1 CLUSTER0、层 2 ESMART0，第一个口是桌面 CLUSTER2、第一层叠加 CLUSTER3。-dflip 与 -mpo 都在主屏上运行。
# 画面（docs/testing/display-safety.md 逐条核对过，都不闪烁，按 slow 记；插拔 0 次，不需要人在场）：
#   d3d11probe -dflip  盖住主屏的无边框窗口，固定深灰底（约 26,26,31），一个 48x48 青绿方块按时间水平平移；中段盖一个
#                      320x200 深灰小窗 2 秒后撤掉；不做整屏换色。
#   d3d11probe -mpo    主屏正中的 960x540 无边框窗口，出现时就是深灰（约 26,26,31）；一个 48x48 青绿方块按时间水平平移；
#                      不做整屏换色。
#   d3d11probe -fsfront -hold 12  进独占全屏：整屏静止纯色深灰（26,26,31），窗口类背景刷与清屏色同色，缓冲与主屏桌面同尺寸；
#                      在全屏里保持 12 秒（每 100 ms 清成同一底色再交一帧），随后退出全屏、换一条 FLIP_DISCARD 交换链再进
#                      全屏一次并退出。从窗口出现到退出全屏一直是同一种颜色、不移动。
#   重启 GPU 设备时整屏黑一下再亮。
# 用户态驱动的日志写在 C:\rock5t\tmp\d3d10umd-<进程号>.log，不进探针的标准输出。
#   dflip-overlay 的两步因此不直接以探针为步骤程序：控制台一步里的 pwsh 以 Start-Process 启动探针、拿到进程号，探针退出
#   后先原样打印它的输出，再从它的日志里取本进程这一段（同一进程号复用时文件是追加的，取最后一个以 '=== d3d10umd ' 开头、
#   写有本进程号的文件头行之后的行），把 AFBC 判定的几类行加前缀 'CAPT-UMD ' 打印出来，最后以探针的退出码退出。不开详细
#   日志：这几类行是关键行，缺省就写。
# 截屏与录屏五个切片调用驱动包根的 capture-check.ps1（tools\board\capture-check.ps1 进包根，探针取包根的 d3d11probe.exe、
#   capprobe.exe 与 probe-x64\capprobe.exe，判法库取包根的 lib\kernel-faults.ps1）。它在会话 0 被调用时自己经计划任务
#   映射到会话 1，每个截法一行 CAPCHECK，末行 RESULT pass=<n> fail=<n> skip=<n>。判读规则见 testing.md
#   "capture-check.ps1 的判读"：整屏场景要求每个截法的 verdict 都是 PASS，不能只看退出码（SKIP 不计入失败）。
@{
  Schema  = 2
  Module  = 'D3D-PRES-CAPT'
  Title   = 'Screen capture and the AFBC choice of application swap chains: overlay scanout with linear buffers and three capture methods'
  Minutes = 3
  Visible = 'slow'
  Screen  = 'A dark grey background (about 26,26,31) with a 48x48 teal square that pans slowly, full screen or in a centred 960x540 window; no full-screen colour change.'
  # 用户态驱动的修复与截屏都在两种驱动包上同样成立，不依赖接口级别 3.2。
  Package = 'any'
  Paths   = @('tools/board/capture-check.ps1', 'mesa/tests/capprobe/')
  Needs   = @(@{ Fact = 'display.paths'; Min = 1; Text = 'at least one HDMI port shows the desktop' })
  Slices  = @(
    # AFBC 缺省（不设 RK_UMD_AFBC_PRIMARY）时，内核的回答是可以扫描（第二个口的第一层叠加窗口是 CLUSTER0，hw flags 0x3f），
    # 应用的翻页模型交换链缓冲按 AFBC 建，叠加核对放行、dwm 把它放上叠加层：探针进程的用户态日志有 OpenAdapter: afbc scanout
    # read 一行（hw flags 0x3f）与 CreateSharedResource #n: AFBC primary 一行，没有 afbc displayable: off 一行；内核日志没有
    # AFBC 可显示分配被拒的行，也没有 an afbc plane needs a cluster window；-dflip 第 2、3 段与 -mpo 的呈现方式里有 overlay。
    # 先重启 GPU 设备：叠加核对的拒绝行每个源每个字段只写第一次、取证行每源前 8 次，重启后从头计，本切片两步的拒绝一定
    # 写得出来；内核的回答行（qai: afbc overlay scanout …）也在重启后 dwm 重开适配器时写出。读法与判读表见 testing.md 的
    # dflip-overlay 一条。
    @{
      Name     = 'dflip-overlay'
      Seconds  = 60
      Why      = 'diagnostic: the restart-gpu step clears the per-source, first-write-only overlay rejection lines and the AFBC answer lines so this slice reads them from a clean start (testing.md dflip-overlay); the GPU device restart blacks the screen once. Budget: seven PASS runs on the board measured 162.7, 137.8, 56.8, 49.8, 46.3, 50.8 and 42.6 s (median 50.8 s), budget 60 s'
      Screen   = 'A dark grey background (about 26,26,31) with a 48x48 teal square that pans slowly, full screen and then in a centred 960x540 window; the GPU device restart blacks the screen once.'
      Steps    = @(
        @{ Name = 'r'; Action = 'restart-gpu' }
        @{ Name = 'dflip'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = ''C:\rock5t\tmp\capt-dflip-{0}.txt'' -f $PID; $e = $o + ''.err'';',
            '$p = Start-Process -FilePath ''{probe}\d3d11probe.exe'' -ArgumentList ''-dflip'' -PassThru -Wait -NoNewWindow -RedirectStandardOutput $o -RedirectStandardError $e;',
            'Get-Content -LiteralPath $o, $e -ErrorAction SilentlyContinue;',
            '$log = ''C:\rock5t\tmp\d3d10umd-{0}.log'' -f $p.Id; $t = @(Get-Content -LiteralPath $log -ErrorAction SilentlyContinue); $i = 0;',
            'for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -like (''=== d3d10umd * log, pid {0},*'' -f $p.Id)) { $i = $j; break } };',
            '''CAPT-UMDLOG {0} pid {1} lines {2}'' -f $log, $p.Id, ($t.Count - $i);',
            'if ($t.Count -gt 0) { $t[$i..($t.Count - 1)] | Where-Object { $_ -match ''afbc (primary|displayable): |OpenAdapter: afbc scanout |CreateSharedResource #\d+: (AFBC primary |displayable surface)|AFBC primary not eligible'' } | ForEach-Object { ''CAPT-UMD '' + $_ } };',
            'Remove-Item -LiteralPath $o, $e -ErrorAction SilentlyContinue; exit $p.ExitCode') }
        @{ Name = 'mpo'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$o = ''C:\rock5t\tmp\capt-mpo-{0}.txt'' -f $PID; $e = $o + ''.err'';',
            '$p = Start-Process -FilePath ''{probe}\d3d11probe.exe'' -ArgumentList ''-mpo'', ''-seconds'', ''10'' -PassThru -Wait -NoNewWindow -RedirectStandardOutput $o -RedirectStandardError $e;',
            'Get-Content -LiteralPath $o, $e -ErrorAction SilentlyContinue;',
            '$log = ''C:\rock5t\tmp\d3d10umd-{0}.log'' -f $p.Id; $t = @(Get-Content -LiteralPath $log -ErrorAction SilentlyContinue); $i = 0;',
            'for ($j = $t.Count - 1; $j -ge 0; $j--) { if ($t[$j] -like (''=== d3d10umd * log, pid {0},*'' -f $p.Id)) { $i = $j; break } };',
            '''CAPT-UMDLOG {0} pid {1} lines {2}'' -f $log, $p.Id, ($t.Count - $i);',
            'if ($t.Count -gt 0) { $t[$i..($t.Count - 1)] | Where-Object { $_ -match ''afbc (primary|displayable): |OpenAdapter: afbc scanout |CreateSharedResource #\d+: (AFBC primary |displayable surface)|AFBC primary not eligible'' } | ForEach-Object { ''CAPT-UMD '' + $_ } };',
            'Remove-Item -LiteralPath $o, $e -ErrorAction SilentlyContinue; exit $p.ExitCode') }
        @{ Name = 'disp'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'disp'); TimeoutSec = 120 }
      )
      Checks   = @(
        # 内核的回答与两个口的池只记录：拓扑照实测，不作判据（回答按每个有叠加池的口算、不看拓扑）。
        @{ Id = 'pool'; From = 'r:klog'; Kind = 'info'; Pattern = 'disp\.mpo: port \d pool ok: ' }
        @{ Id = 'answer'; From = 'r:klog'; Kind = 'info'; Pattern = 'qai: afbc overlay scanout ' }
        # ---- -dflip：全屏无边框窗口上的翻页模型交换链 ----
        @{ Id = 'dflip.result'; From = 'dflip'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'dflip.umdlog'; From = 'dflip'; Kind = 'info'; Pattern = '^CAPT-UMDLOG ' }
        @{ Id = 'dflip.read'; From = 'dflip'; Kind = 'match'
          Pattern = '^CAPT-UMD .*OpenAdapter: afbc scanout read: .* hw flags 0x3f' }
        @{ Id = 'dflip.notread'; From = 'dflip'; Kind = 'absent'; Pattern = '^CAPT-UMD .*OpenAdapter: afbc scanout not read: ' }
        @{ Id = 'dflip.nooff'; From = 'dflip'; Kind = 'absent'; Pattern = '^CAPT-UMD .*afbc displayable: off ' }
        @{ Id = 'dflip.afbc'; From = 'dflip'; Kind = 'match'; Pattern = '^CAPT-UMD .*CreateSharedResource #\d+: AFBC primary ' }
        @{ Id = 'dflip.buffers'; From = 'dflip'; Kind = 'info'; Pattern = '^CAPT-UMD .*CreateSharedResource #\d+: displayable surface' }
        @{ Id = 'dflip.seg1'; From = 'dflip'; Kind = 'info'; Pattern = 'dflip seg1 mode composed=' }
        @{ Id = 'dflip.seg2'; From = 'dflip'; Kind = 'match'; Pattern = 'dflip seg2 mode composed=\d+ overlay=[1-9]\d*' }
        @{ Id = 'dflip.seg3'; From = 'dflip'; Kind = 'match'; Pattern = 'dflip seg3 mode composed=\d+ overlay=[1-9]\d*' }
        @{ Id = 'dflip.noafbcplane'; From = 'dflip:klog'; Kind = 'absent'
          Pattern = 'disp\.mpo: check source \d+ rejected plane \d+: layer [12] .*layout 1, .*kind displayable allocation' }
        @{ Id = 'dflip.nocluster'; From = 'dflip:klog'; Kind = 'absent'; Pattern = 'an afbc plane needs a cluster window' }
        @{ Id = 'dflip.check'; From = 'dflip:klog'; Kind = 'info'; Pattern = 'disp\.mpo: check source \d+ (pass|rejected)' }
        @{ Id = 'dflip.klog'; From = 'dflip:klog'; Kind = 'klog-clean' }
        # ---- -mpo：主屏正中 960x540 窗口上的翻页模型交换链 ----
        @{ Id = 'mpo.result'; From = 'mpo'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'mpo.monitors'; From = 'mpo'; Kind = 'info'; Pattern = 'mpo monitor\[\d+\] ' }
        @{ Id = 'mpo.umdlog'; From = 'mpo'; Kind = 'info'; Pattern = '^CAPT-UMDLOG ' }
        @{ Id = 'mpo.read'; From = 'mpo'; Kind = 'match'
          Pattern = '^CAPT-UMD .*OpenAdapter: afbc scanout read: .* hw flags 0x3f' }
        @{ Id = 'mpo.notread'; From = 'mpo'; Kind = 'absent'; Pattern = '^CAPT-UMD .*OpenAdapter: afbc scanout not read: ' }
        @{ Id = 'mpo.nooff'; From = 'mpo'; Kind = 'absent'; Pattern = '^CAPT-UMD .*afbc displayable: off ' }
        @{ Id = 'mpo.afbc'; From = 'mpo'; Kind = 'match'; Pattern = '^CAPT-UMD .*CreateSharedResource #\d+: AFBC primary ' }
        @{ Id = 'mpo.buffers'; From = 'mpo'; Kind = 'info'; Pattern = '^CAPT-UMD .*CreateSharedResource #\d+: displayable surface' }
        @{ Id = 'mpo.mode'; From = 'mpo'; Kind = 'match'; Pattern = 'mpo mode composed=\d+ overlay=[1-9]\d*' }
        @{ Id = 'mpo.noafbcplane'; From = 'mpo:klog'; Kind = 'absent'
          Pattern = 'disp\.mpo: check source \d+ rejected plane \d+: layer [12] .*layout 1, .*kind displayable allocation' }
        @{ Id = 'mpo.nocluster'; From = 'mpo:klog'; Kind = 'absent'; Pattern = 'an afbc plane needs a cluster window' }
        @{ Id = 'mpo.check'; From = 'mpo:klog'; Kind = 'info'; Pattern = 'disp\.mpo: check source \d+ (pass|rejected)' }
        @{ Id = 'mpo.klog'; From = 'mpo:klog'; Kind = 'klog-clean' }
        # 核对调了几次、放行与拒绝各几次（拒绝行只写第一次，计数看这一行）。
        @{ Id = 'calls'; From = 'disp'; Kind = 'info'; Pattern = 'mpo check: .*source \d+ calls \d+' }
      )
    }
    # 合成窗口场景（capture-check.ps1 的 mpo 场景：主屏正中 960x540 的置顶窗口）的三种截法。
    @{
      Name     = 'window-capture'
      Minutes  = 2
      Seconds  = 85
      Why      = 'the capprobe self-test and one service step with three captures (dda, wgc, gdi), each waiting for the whole 12 s mpo scene of capture-check.ps1 (6 s moving, 6 s still) after capprobe start-up, its 6 s capture and the session teardown; measured 67.6 s and 71.6 s as a whole on the board on 2026-12-07'
      Screen   = 'A centred 960x540 dark grey window (about 26,26,31) with a 48x48 teal square that pans slowly; it opens and closes once for each capture method.'
      Steps    = @(
        @{ Name = 'self'; Session = 'service'; Exe = '{probe}\capprobe.exe'; Args = @('-selftest'); TimeoutSec = 60 }
        @{ Name = 'cap'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'mpo', '-Method', 'dda,wgc,gdi') }
      )
      Checks   = @(
        @{ Id = 'self'; From = 'self'; Kind = 'probe-result' }
        @{ Id = 'result'; From = 'cap'; Kind = 'probe-result' }
        @{ Id = 'dda'; From = 'cap'; Kind = 'match'; Pattern = '^CAPCHECK scene=mpo method=dda .* verdict=PASS ' }
        @{ Id = 'wgc'; From = 'cap'; Kind = 'match'; Pattern = '^CAPCHECK scene=mpo method=wgc .* verdict=PASS ' }
        @{ Id = 'gdi'; From = 'cap'; Kind = 'match'; Pattern = '^CAPCHECK scene=mpo method=gdi .* verdict=PASS ' }
        @{ Id = 'logs'; From = 'cap'; Kind = 'info'; Pattern = '^CAPLOG ' }
        @{ Id = 'klog'; From = 'cap:klog'; Kind = 'klog-clean' }
      )
    }
    # 整屏翻转场景（dflip 场景：盖住主屏的无边框窗口）的三种截法。截屏期间系统把整屏翻转的应用退回合成，三种截法的帧都由
    # dwm 重画；场景程序的 dflip seg<N> mode 行只记录。前台被别的顶层窗口占着时这一行判 SKIP，本切片按 verdict=PASS 判。
    @{
      Name     = 'dflip-capture'
      Minutes  = 2
      Seconds  = 100
      Why      = 'the capprobe self-test and one service step with three captures (dda, wgc, gdi), each waiting for the whole d3d11probe -dflip -seconds 12 run (the 12 s first segment that is captured for 6 s, then the overlay segments); measured 84.8 s and 84.9 s as a whole on the board on 2026-12-07'
      Screen   = 'A full-screen dark grey window (about 26,26,31) with a 48x48 teal square that pans slowly; it opens and closes once for each capture method.'
      Steps    = @(
        @{ Name = 'self'; Session = 'service'; Exe = '{probe}\capprobe.exe'; Args = @('-selftest'); TimeoutSec = 60 }
        @{ Name = 'cap'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'dflip', '-Method', 'dda,wgc,gdi') }
      )
      Checks   = @(
        @{ Id = 'self'; From = 'self'; Kind = 'probe-result' }
        @{ Id = 'result'; From = 'cap'; Kind = 'probe-result' }
        @{ Id = 'dda'; From = 'cap'; Kind = 'match'; Pattern = '^CAPCHECK scene=dflip method=dda .* verdict=PASS ' }
        @{ Id = 'wgc'; From = 'cap'; Kind = 'match'; Pattern = '^CAPCHECK scene=dflip method=wgc .* verdict=PASS ' }
        @{ Id = 'gdi'; From = 'cap'; Kind = 'match'; Pattern = '^CAPCHECK scene=dflip method=gdi .* verdict=PASS ' }
        @{ Id = 'foreground'; From = 'cap'; Kind = 'info'; Pattern = '^CAPFG ' }
        @{ Id = 'logs'; From = 'cap'; Kind = 'info'; Pattern = '^CAPLOG ' }
        @{ Id = 'klog'; From = 'cap:klog'; Kind = 'klog-clean' }
      )
    }
    # 独占全屏保持段（fsfront 场景，d3d11probe -fsfront -hold 12）的两种截法：桌面复制与屏幕 DC 的 BitBlt。截屏只落在保持段
    # 里；每一帧的底色占比都不低于 90 才判通过（capture-check.ps1 的加严）。
    @{
      Name     = 'fsfront-hold'
      Minutes  = 2
      Seconds  = 75
      Why      = 'the capprobe self-test and one service step with two captures (dda, gdi), each waiting for the whole d3d11probe -fsfront -hold 12 run (the 12 s exclusive full-screen hold that is captured for 6 s, then leaving and re-entering full screen); measured 62.0 s and 62.2 s as a whole on the board on 2026-12-07'
      Screen   = 'Exclusive full screen in one static dark grey (26,26,31), held 12 s for each capture method; leaving and re-entering full screen keeps the same colour.'
      Steps    = @(
        @{ Name = 'self'; Session = 'service'; Exe = '{probe}\capprobe.exe'; Args = @('-selftest'); TimeoutSec = 60 }
        @{ Name = 'cap'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'fsfront', '-Method', 'dda,gdi') }
      )
      Checks   = @(
        @{ Id = 'self'; From = 'self'; Kind = 'probe-result' }
        @{ Id = 'result'; From = 'cap'; Kind = 'probe-result' }
        @{ Id = 'dda'; From = 'cap'; Kind = 'match'; Pattern = '^CAPCHECK scene=fsfront method=dda .* verdict=PASS ' }
        @{ Id = 'gdi'; From = 'cap'; Kind = 'match'; Pattern = '^CAPCHECK scene=fsfront method=gdi .* verdict=PASS ' }
        @{ Id = 'foreground'; From = 'cap'; Kind = 'info'; Pattern = '^CAPFG ' }
        @{ Id = 'logs'; From = 'cap'; Kind = 'info'; Pattern = '^CAPLOG ' }
        @{ Id = 'klog'; From = 'cap:klog'; Kind = 'klog-clean' }
      )
    }
    # 录屏（缺省开关）：三种组合各录一段 dflip 场景，判取帧、DXGI 表面输入与写 MP4 本身可用。缺省开关下本驱动的
    # D3D12 视频编码关着，rec-hw 找不到硬件 H.264 编码器、判 SKIP，只记录。三种组合的判读与根因见 testing.md
    # "录屏（rec-*）"一节与 troubleshooting.md "系统录屏失败"一节的判读表。
    # rec-sw-gpu 只交 D3D11 设备管理器、不开硬件变换开关，选中硬件编码器即判 FAIL，结果不随板上视频编码开关变。
    # CAPUMD 行只记录：配软件编码器时视频处理器经拷贝与映射读回、在 CPU 上换色，vpblt 为 0（30.0.1207.2222 实测）。
    @{
      Name     = 'record'
      Minutes  = 5
      Seconds  = 150
      Why      = 'one service step with three recordings (rec-sw-cpu, rec-sw-gpu, rec-hw), each a 10 s capprobe recording over the 20 s dflip scene followed by reading the MP4 back, then the kernel log read; estimated from the scene length and the per-step overhead measured on the board (about 25 s per step, 10 s per kernel log read), not yet measured as a whole'
      Screen   = 'The main display shows a full-screen dark grey window with a 48x48 teal square panning for about 20 s per recording; no full-screen colour change.'
      Steps    = @(
        @{ Name = 'rec'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'dflip', '-Method', 'rec-sw-cpu,rec-sw-gpu,rec-hw') }
      )
      Checks   = @(
        @{ Id = 'sw-cpu'; From = 'rec'; Kind = 'match'; Count = 1; Pattern = '^CAPCHECK scene=dflip method=rec-sw-cpu .* verdict=PASS ' }
        @{ Id = 'sw-gpu'; From = 'rec'; Kind = 'match'; Count = 1; Pattern = '^CAPCHECK scene=dflip method=rec-sw-gpu .* verdict=PASS ' }
        @{ Id = 'umd'; From = 'rec'; Kind = 'info'; Pattern = '^CAPUMD ' }
        # 缺省开关下 rec-hw 应为 SKIP：原样记录，不参与判定。
        @{ Id = 'hw'; From = 'rec'; Kind = 'info'; Pattern = '^CAPCHECK scene=dflip method=rec-hw ' }
        @{ Id = 'enum'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC-ENUM ' }
        @{ Id = 'apprec'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC-APPREC ' }
        @{ Id = 'transform'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC transform' }
        @{ Id = 'klog'; From = 'rec:klog'; Kind = 'klog-clean' }
      )
    }
    # 录屏的硬件编码：本驱动 D3D12 视频编码的三项开关——服务的 VideoEnable 与 VideoEnc（没写或为 1 即按需上电）、
    # 适配器类键的 VideoEncodeH264（公开包缺省关，测试板装包时补写 1）都已启用，本切片不写开关、不重启 GPU 设备，从缺省状态
    # 直接跑 rec-hw-gpu：硬件变换开关 + D3D11 设备管理器 + RGB32 的 GPU 输入，Sink Writer 插入视频处理器换色、选本项目的
    # Microsoft AVC DX12 Encoder HMFT 编码（开发板实测选中）。这正是普通应用走 Sink Writer 硬件编码的
    # 接法，HMFT 走它的 D3D11 输入路径：把视频处理器的输出拷进可共享的 NV12、在 D3D12 一侧打开、经共享栅栏同步。
    # 判两项，都要满足：选中的编码器是本项目的 HMFT（不是时 FAIL，不再以"HMFT 接受同一组设置"代替）；录屏通过——
    # 首末两帧与写出时的同一帧对照、读回视频逐帧判读：起步段的边界取第一帧读回的探针画面（前 16 帧里最后一帧不是
    # 探针画面的帧之后那一帧，CAP_REC_WARMUP_FRAMES 只是这个上界），起点之后场景画面不少于 95%，全程没有黑帧、
    # 起步段里没有 stale（cap_rec.c 的 cap_rec_frames_verdict 与 cap_rec.h 的 CAP_REC_WARMUP_FRAMES；依据是开关开
    # 与关两种情形的坏帧都落在头一个 GOP 里、都不是黑帧或 stale）。REC color 与 REC frames 两行
    # 只记录，读错时用来分开读到全 0（绿色）、色彩换算不符与旧帧。
    # 不再跑 rec-hw（D3D12 设备管理器）：开发板实测那一种接法下 Sink Writer 不选本项目 HMFT，判不到 HMFT 的
    # 录屏画面。
    # 包要求：硬件编码 MFT（rk3588gpu_hmft_h264.dll 及其注册键）目前未随基础 INF 缺省注册（未加 -WithHmft 时，
    # driver\rk3588gpu.inf 的 [Hmft_Device_DelReg] 会删去相关注册键），需要带 tools\build.ps1 -WithHmft 的驱动包。
    # 前提由切片的 Preflight 读 gpudiag video units、三项视频开关与适配器类键下 H.264 编码 MFT 变换键核对（未启用开关、
    # 单元失效或未装 -WithHmft 包时判 INVALID）。
    # 本片没有 SkipWhen：前提是编码单元在位，由 Preflight 的 units 一步读 gpudiag video units 的编码单元行
    # （UNIT VEPU580=ok (…)）判，读法与 VID-TEST-APPS:regress-d3d12 前置的 units 相同，不在位时整片 INVALID。
    # HwSch（硬件调度）不再是前提：混合调度下编码节点仍走软件调度，驱动不再按 HwSch 跳过编码核上电
    # （driver/video_venc_calc.h 的 RkgVidVencChainSkip 不看 HwSch，driver/video_venc_hw.c:524），HwSch 非 0 时
    # 照常上报编码单元与编码能力，所以不再读 prep 的 HWSCH 行、也不再按它整片 SKIP。
    @{
      Name      = 'record-hwenc'
      Minutes   = 2
      Seconds   = 100
      Why       = 'runs from the default state with no switches or GPU device restart (VideoEnable and VideoEnc are on by default, VideoEncodeH264 is set to 1 when the test board installs a package; requires a -WithHmft package with the AVC DX12 encoder HMFT registered, checked by Preflight) to make one rec-hw-gpu recording over the 20 s dflip scene: 10 s capture through the D3D11 video processor into the HMFT, finalize, MP4 readback with every frame judged (measured on the board: 129 frames read back in 13.9 s), plus kernel log read; about 100 s, not yet measured as a whole'
      Screen    = 'The main display shows a full-screen dark grey window with a 48x48 teal square panning for about 20 s per recording; no full-screen colour change.'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              '$hm = if ($c) { Get-ItemProperty -LiteralPath (Join-Path $c ''MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8'') -ErrorAction SilentlyContinue } else { $null };',
              '''UNIT VDPU381='' + (Read-Unit $lines 0 ''VDPU381'');',
              '''UNIT VEPU580='' + (Read-Unit $lines 2 ''VEPU580'');',
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'');',
              '''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc'');',
              '''SWITCH VideoEncodeH264='' + (Read-Sw $c ''VideoEncodeH264'');',
              '''HMFT avc='' + $(if (-not $c) { ''nokey'' } elseif ($null -eq $hm) { ''absent'' } else { [string]$hm.''(default)'' })') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'unit.vdec0.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU381=' }
          @{ Id = 'unit.vdec0.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU381=(?!ok \()' }
          @{ Id = 'unit.enc.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VEPU580=' }
          @{ Id = 'unit.enc.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VEPU580=(?!ok \()' }
          @{ Id = 'vdec.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'enc-h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeH264=' }
          @{ Id = 'enc-h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeH264=(?!1$)' }
          @{ Id = 'hmft.read'; From = 'units'; Kind = 'match'; Pattern = '^HMFT avc=' }
          @{ Id = 'hmft.registered'; From = 'units'; Kind = 'absent'; Pattern = '^HMFT avc=(?!Microsoft AVC DX12 Encoder HMFT$)' }
        )
      }
      Steps    = @(
        @{ Name = 'rec'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'dflip', '-Method', 'rec-hw-gpu') }
      )
      Checks   = @(
        # 选中的编码器是本项目的 HMFT，设备管理器是 D3D11：不是时整片 FAIL（录屏判不到 HMFT 的画面）。
        @{ Id = 'encoder'; From = 'rec'; Kind = 'match'; Count = 1; Pattern = '^CAPOUT REC encoder="Microsoft AVC DX12 Encoder HMFT" hardware_url=\S.* manager=d3d11$' }
        # HMFT 编出的画面对：首末两帧对照与读回视频的逐帧判读都通过。
        @{ Id = 'hmft'; From = 'rec'; Kind = 'match'; Count = 1; Pattern = '^CAPCHECK scene=dflip method=rec-hw-gpu .* verdict=PASS ' }
        @{ Id = 'enum'; From = 'rec'; Kind = 'match'; Min = 1; Pattern = '^CAPOUT REC-ENUM hardware count=[1-9]' }
        # 诊断只记录：首末两帧的底色与逐帧计数（读错时分开全 0、色彩换算与旧帧），变换链，批准的插件策略下列出的
        # 硬件编码器数；没选中本项目 HMFT 时探针以同一个 D3D11 设备管理器逐步试它的结论。
        @{ Id = 'color'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC color=' }
        @{ Id = 'frames'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC frames ' }
        @{ Id = 'transform'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC transform' }
        @{ Id = 'approved'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC-ENUM approved count=' }
        @{ Id = 'hwtry'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC-HWTRY ' }
      )
    }
    # 录屏硬件编码在 VideoEncodeH264Ltr=1 下的回归：与 record-hwenc 跑同一组
    # 步骤与判据（rec-hw-gpu：Sink Writer 须选中本项目 HMFT、录屏画面须通过；逐帧判读用同一个起步段边界（第一帧读回的
    # 探针画面）与同一门槛 95%），
    # 额外经 Switches 打开适配器类键
    # VideoEncodeH264Ltr=1（用户态驱动在 OpenAdapter 读取，不重启 GPU 设备，切片结束后恢复）。核对 H.264 报
    # MaxDPBCapacity=2、MaxLongTermReferences=1 时 HMFT 录屏路径不退化（含 HMFT 描述符带当前帧时的兼容处理）。
    @{
      Name      = 'record-hwenc-h264ltr'
      Minutes   = 2
      Seconds   = 100
      Why       = 'subject under test: enables ClassKey\VideoEncodeH264Ltr=1 (Restart=none, read on OpenAdapter) to run the same rec-hw-gpu HMFT recording as record-hwenc when H.264 reports MaxDPBCapacity=2 and MaxLongTermReferences=1; budget matches record-hwenc (100 s).'
      Screen    = 'The main display shows a full-screen dark grey window with a 48x48 teal square panning for about 20 s per recording; no full-screen colour change.'
      Switches  = @(
        @{ Name = 'VideoEncodeH264Ltr'; Value = 1; Scope = 'ClassKey'; Restart = 'none' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              '$hm = if ($c) { Get-ItemProperty -LiteralPath (Join-Path $c ''MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8'') -ErrorAction SilentlyContinue } else { $null };',
              '''UNIT VDPU381='' + (Read-Unit $lines 0 ''VDPU381'');',
              '''UNIT VEPU580='' + (Read-Unit $lines 2 ''VEPU580'');',
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'');',
              '''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc'');',
              '''SWITCH VideoEncodeH264='' + (Read-Sw $c ''VideoEncodeH264'');',
              '''HMFT avc='' + $(if (-not $c) { ''nokey'' } elseif ($null -eq $hm) { ''absent'' } else { [string]$hm.''(default)'' })') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'unit.vdec0.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU381=' }
          @{ Id = 'unit.vdec0.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU381=(?!ok \()' }
          @{ Id = 'unit.enc.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VEPU580=' }
          @{ Id = 'unit.enc.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VEPU580=(?!ok \()' }
          @{ Id = 'vdec.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'enc-h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeH264=' }
          @{ Id = 'enc-h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeH264=(?!1$)' }
          @{ Id = 'hmft.read'; From = 'units'; Kind = 'match'; Pattern = '^HMFT avc=' }
          @{ Id = 'hmft.registered'; From = 'units'; Kind = 'absent'; Pattern = '^HMFT avc=(?!Microsoft AVC DX12 Encoder HMFT$)' }
        )
      }
      Steps    = @(
        @{ Name = 'rec'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'dflip', '-Method', 'rec-hw-gpu') }
      )
      Checks   = @(
        @{ Id = 'encoder'; From = 'rec'; Kind = 'match'; Count = 1; Pattern = '^CAPOUT REC encoder="Microsoft AVC DX12 Encoder HMFT" hardware_url=\S.* manager=d3d11$' }
        @{ Id = 'hmft'; From = 'rec'; Kind = 'match'; Count = 1; Pattern = '^CAPCHECK scene=dflip method=rec-hw-gpu .* verdict=PASS ' }
        @{ Id = 'enum'; From = 'rec'; Kind = 'match'; Min = 1; Pattern = '^CAPOUT REC-ENUM hardware count=[1-9]' }
        @{ Id = 'color'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC color=' }
        @{ Id = 'frames'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC frames ' }
        @{ Id = 'transform'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC transform' }
        @{ Id = 'approved'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC-ENUM approved count=' }
        @{ Id = 'hwtry'; From = 'rec'; Kind = 'info'; Pattern = '^CAPOUT REC-HWTRY ' }
      )
    }
    # 桌面复制在换模式之后重建（testing.md“开发板判据”的 dda-recreate 一条）。控制台一步：display-mode.ps1 -Query 读主屏的
    # 当前模式，-ListModes 选一个宽高不同的逐行模式（同刷新率、面积小于当前者里最大的一个优先），把原模式写进
    # C:\rock5t\tmp\capdda-orig.txt；后台起 capprobe -method dda（主屏），4 秒后换到那个模式（不加 -Save，只在当次生效），
    # 再过 5 秒换回原模式，等 capprobe 退出后原样打印它的输出（前缀 CAP）。两次换模式各让桌面复制失效一次，-maxlost 2 允许
    # 重建两次，第三次失效即停，屏上的重建轮数因此有界。换模式期间截到黑帧与超时是预期的，TEST cap_dda 一行只记录。
    # 还原步无论前面成败都运行：读那个文件，当前模式与原模式不同就换回去。
    @{
      Name     = 'dda-recreate'
      Minutes  = 2
      Seconds  = 90
      Why      = 'estimated, not yet measured on the board: the console step round trip (25 to 33 s measured for other console steps), two display-mode.ps1 reads, two mode changes with their read-back polling (a few seconds each), the 4 s and 5 s waits around them and the capprobe run of up to 30 s, plus the restore step'
      Visible  = 'static'
      Screen   = 'The desktop as it is; the primary display changes to a smaller mode and back about 5 s later, so it goes dark for about 1 s twice; no test picture.'
      Needs    = @(@{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (desktop duplication and display-mode.ps1 run there)' })
      Steps    = @(
        @{ Name = 'cap'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'alt'; Pattern = '^CAPMODE alt=(?<value>[0-9]+x[0-9]+@[0-9]+)$'
                       Premise = 'The primary display lists a second progressive mode of a different size: display-mode.ps1 -ListModes on the display that -Query reports.' }
          Args = @('-NoProfile', '-Command',
            '$dm = ''{pkg}\display-mode.ps1''; $f = ''C:\rock5t\tmp\capdda-orig.txt''; $o = ''C:\rock5t\tmp\capdda'';',
            '$q = @(& $dm -Query *>&1 | Out-String -Stream); $r = $q | Select-String -Pattern ''^ *RESULT action=query .* display=(\S+) mode=([0-9]+)x([0-9]+)@([0-9]+)Hz/'' | Select-Object -First 1;',
            'if (-not $r) { ''CAPMODE query failed''; $q | Select-Object -Last 6 | ForEach-Object { ''CAPMODE-Q '' + $_ }; exit 2 };',
            '$g = $r.Matches[0].Groups; $disp = $g[1].Value; $w = [int]$g[2].Value; $h = [int]$g[3].Value; $hz = [int]$g[4].Value; ''CAPMODE from display='' + $disp + '' mode='' + $w + ''x'' + $h + ''@'' + $hz;',
            '$l = @(& $dm -ListModes -Display $disp *>&1 | Out-String -Stream);',
            '$c = @($l | Select-String -Pattern ''^ *MODE ([0-9]+)x([0-9]+)@([0-9]+)$'' | ForEach-Object { $m = $_.Matches[0].Groups; [pscustomobject]@{ W = [int]$m[1].Value; H = [int]$m[2].Value; Hz = [int]$m[3].Value } } | Where-Object { ($_.W -ne $w -or $_.H -ne $h) -and $_.W -ge 1024 });',
            '$a = @(@($c | Where-Object { $_.Hz -eq $hz -and $_.W * $_.H -lt $w * $h } | Sort-Object { $_.W * $_.H } -Descending) + @($c | Sort-Object { $_.W * $_.H } -Descending)) | Select-Object -First 1;',
            'if (-not $a) { ''CAPMODE no alternative mode among '' + $l.Count + '' line(s)''; exit 3 }; ''CAPMODE alt='' + $a.W + ''x'' + $a.H + ''@'' + $a.Hz;',
            'Set-Content -LiteralPath $f -Value ($disp + '' '' + $w + '' '' + $h + '' '' + $hz); Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue;',
            '$p = Start-Process -FilePath ''{probe}\capprobe.exe'' -ArgumentList ''-method'', ''dda'', ''-expect'', ''none'', ''-seconds'', ''30'', ''-every'', ''100'', ''-maxlost'', ''2'' -NoNewWindow -PassThru -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err";',
            'Start-Sleep -Seconds 4; & $dm -Display $disp -Width ([int]$a.W) -Height ([int]$a.H) -Hz ([int]$a.Hz) *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''CAPMODE-SET '' + $_.Line.Trim() };',
            'Start-Sleep -Seconds 5; & $dm -Display $disp -Width $w -Height $h -Hz $hz *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''CAPMODE-BACK '' + $_.Line.Trim() };',
            'if (-not $p.WaitForExit(60000)) { ''CAPPROBE-TIMEOUT''; Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue };',
            'Get-Content -LiteralPath "$o.out" -ErrorAction SilentlyContinue | ForEach-Object { ''CAP '' + $_ }; Get-Content -LiteralPath "$o.err" -ErrorAction SilentlyContinue | ForEach-Object { ''CAPERR '' + $_ }; ''EXIT '' + $p.ExitCode') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; Finally = $true
          Args = @('-NoProfile', '-Command',
            '$dm = ''{pkg}\display-mode.ps1''; $f = ''C:\rock5t\tmp\capdda-orig.txt''; if (-not (Test-Path -LiteralPath $f)) { ''RESTORE nothing recorded''; exit 0 };',
            '$v = (Get-Content -LiteralPath $f -TotalCount 1) -split '' ''; $q = @(& $dm -Query -Display $v[0] *>&1 | Out-String -Stream);',
            'if ($q -match (''^ *RESULT action=query .* mode='' + $v[1] + ''x'' + $v[2] + ''@'' + $v[3] + ''Hz/'')) { ''RESTORE already '' + $v[1] + ''x'' + $v[2] + ''@'' + $v[3] }',
            'else { & $dm -Display $v[0] -Width ([int]$v[1]) -Height ([int]$v[2]) -Hz ([int]$v[3]) *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''RESTORE '' + $_.Line.Trim() } };',
            'Remove-Item -LiteralPath $f -ErrorAction SilentlyContinue') }
      )
      Checks   = @(
        # 两次换模式都换成了（读回的模式是请求的那个）。
        @{ Id = 'set'; From = 'cap'; Kind = 'match'; Count = 1; Pattern = '^CAPMODE-SET RESULT action=size .* changed=yes .*failed=no$' }
        @{ Id = 'back'; From = 'cap'; Kind = 'match'; Count = 1; Pattern = '^CAPMODE-BACK RESULT action=size .* changed=yes .*failed=no$' }
        # 桌面复制至少失效一次，失效之后重建成功，没有重建失败的判定。
        @{ Id = 'lost'; From = 'cap'; Kind = 'match'; Pattern = '^CAP TEST cap_dda \S+ .* lost=[1-9][0-9]* ' }
        @{ Id = 'recreate'; From = 'cap'; Kind = 'match'; Min = 1; Pattern = '^CAP +capprobe dda recreate after ACCESS_LOST try [0-9]+/[0-9]+ hr=0x00000000' }
        @{ Id = 'norecreatefail'; From = 'cap'; Kind = 'absent'; Pattern = 'desktop duplication lost, recreate failed' }
        @{ Id = 'notimeout'; From = 'cap'; Kind = 'absent'; Pattern = '^CAPPROBE-TIMEOUT' }
        # 换模式期间截到的黑帧与超时是预期的：判定行、各次重建的尝试与模式行只记录。
        @{ Id = 'verdict'; From = 'cap'; Kind = 'info'; Pattern = '^CAP TEST cap_dda ' }
        @{ Id = 'tries'; From = 'cap'; Kind = 'info'; Pattern = '^CAP +capprobe dda recreate ' }
        @{ Id = 'modes'; From = 'cap'; Kind = 'info'; Pattern = '^CAPMODE' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'info'; Pattern = '^RESTORE ' }
        @{ Id = 'klog'; From = 'cap:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
