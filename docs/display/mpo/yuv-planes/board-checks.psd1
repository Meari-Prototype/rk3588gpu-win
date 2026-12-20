# YUV 平面的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”一节；每个切片的注释写明它判的是第几步。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 前提：两个 HDMI 口一个接 Pixio、一个接 Linkr，哪台接哪个口不固定；扩展模式、控制台会话已登录、桌面 1920x1080@60；
# 注册表里不写 Mpo 与 DeskCluster，取缺省值（Mpo = 1，DeskCluster 跟着取 3）。切片按口命名、按口判：除 wb-nv12 外，
# 各切片先运行 display-route.ps1，认出 Pixio（advcolor 报 hdrSupported=1 或内核日志 link info 报 hdr yes 的目标），
# 再从 ROUTE 行推出每个口的源号与显示器序号（探针的 -display 取这个序号）；窗口名按口固定（第二个口 ESMART0，第一个口
# YUV 用 ESMART2、RGB 用 CLUSTER3）。认不出 Pixio 或某个口没有显示器时这一步的 Premise 判 INVALID，切片不往下运行（认 Pixio 的写了 Carry，同批后面的切片不再运行）。
# caps-rgb 自己重启一次 GPU 设备，取驱动启动时写出的能力行（testing.md 第 1 步）；yuv-port1 末尾重启一次 GPU 设备，
# 判重启之后两个叠加窗口都关（testing.md 第 4 步）；其余切片在开发板当时的桌面上运行，不重启。
# wb-nv12 不运行 display-route.ps1：它用 capture-check.ps1 -NonPrimary 在不是主屏的那一台（Pixio；主显示器是 Linkr）上运行，端口与窗口按内核日志判（ESMART2 或 ESMART0，不写死）。
#
# 画面：d3d11probe -mpo 与 -mpoyuv 是深灰底（约 26,26,31）加一个 48x48 的青绿方块（0,204,179），方块先平移后静止，
# 1 秒内的大面积变化少于 3 次，按 slow 记。重启 GPU 设备时屏上黑一下再亮。
#
# 两项判据要到电脑上判，切片只取读数：
#   - ETW 的 MMIOFlipMultiPlaneOverlay3（平面数 2）要用 tools\board\dflip-trace.ps1 在板上录、dflip-decode.ps1 在
#     电脑上解，切片不写这一项；内核日志的 check 与 flip3 平面行已给出同一次调用里的平面数。
#   - Linkr 截图的方块与底色按 testing.md 的 ±8 判，用 tools\board\linkr-pix.py 在电脑上取值；切片在静止段截图，
#     截图本身只记录。
# testing.md 第 6 步的 6.1（HDR10 与 -cs 16）与 6.2（浏览器播放）标为可选，要 advcolor 或浏览器，不写成切片。
@{
  Schema  = 2
  Module  = 'DSP-MPO-YUV'
  Title   = 'YUV planes on Esmart windows: capability, NV12 and YUY2 overlays on both ports, and the first-port dispatch'
  Minutes = 25
  Visible = 'slow'
  Screen  = 'A dark grey window with one 48x48 teal square that pans for a few seconds and then rests; each GPU device restart blanks both displays once and the desktops return.'
  Paths   = @('driver/dispout_mpo.c', 'driver/dispout_mpo_calc.c', 'driver/dispout_mpo.h')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 2; Text = 'both HDMI ports show the desktop (Pixio and Linkr, either one on either port; the main display is Linkr), extended mode' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the probes create windows there)' }
  )
  Slices  = @(
    # 开发板判据第 1 步：驱动启动时给出两个口的能力行（只在启动时写出，所以先重启一次 GPU 设备），再各运行一次 RGB
    # 探针，确认改了 RGB 写表的掩码与关窗之后 RGB 平面不退步（第二个口 CLUSTER0、第一个口 CLUSTER3，拒绝 0）。
    # Linkr 截图只记录；方块颜色按 testing.md 在电脑上判。
    @{
      Name    = 'caps-rgb'
      Minutes = 4
      Seconds = 240
      Why     = 'platform constraint: the two caps lines are written only when the driver starts, so the slice restarts the GPU device once (46 s measured on the board) instead of rebooting the board; then the route step (about 40 s), two RGB probe runs of 6 + 10 s each (54 to 56 s each measured on the board, the second one with the gpudiag disp read) and one Linkr snapshot'
      Steps   = @(
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # 认出 Pixio，并取两个口各自的源号与显示器序号（探针的 -display 按序号选显示器）。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'second_display'; Pattern = '^ROUTE target=\d+ port=1 .* display=(?<value>\d+) '; Premise = 'A monitor is active on the second HDMI port (port 1): display-route.ps1 gives its monitor number.' }
            @{ Name = 'second_source'; Pattern = '^ROUTE target=\d+ port=1 source=(?<value>\d+) ' }
            @{ Name = 'first_display'; Pattern = '^ROUTE target=\d+ port=0 .* display=(?<value>\d+) '; Premise = 'A monitor is active on the first HDMI port (port 0): display-route.ps1 gives its monitor number.' }
            @{ Name = 'first_source'; Pattern = '^ROUTE target=\d+ port=0 source=(?<value>\d+) ' }
          ) }
        @{ Name = 'rgb2'; Session = 'console'; Exe = '{pkg}\d3d11probe.exe'; Args = @('-mpo', '-display', '{second_display}', '-seconds', '6', '-hold', '10'); TimeoutSec = 120; KernelLog = $true }
        # 第一个口的 RGB 探针，结束后同一步读 gpudiag disp 的 mpo caps 一行（控制台会话以最高权限运行，gpudiag 可用）。
        @{ Name = 'rgb1'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\d3d11probe.exe'' -mpo -display {first_display} -seconds 6 -hold 10 2>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream') }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      Checks  = @(
        # 两个口的能力行（testing.md 第 1 步）：MaxYUVPlanes 1、OverlayCaps 0xf4（RkgDispCalcMpoCaps 的缺省能力位加拉伸 YUV）。
        @{ Id = 'caps0'; From = 'restart:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: caps source 0 call \d+ \(Mpo 1, port \d\)(, changed)?: MaxPlanes \d+, MaxRGBPlanes \d+, MaxYUVPlanes 1, OverlayCaps 0x000000f4, ' }
        @{ Id = 'caps1'; From = 'restart:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: caps source 1 call \d+ \(Mpo 1, port \d\)(, changed)?: MaxPlanes \d+, MaxRGBPlanes \d+, MaxYUVPlanes 1, OverlayCaps 0x000000f4, ' }
        # gpudiag disp 的 mpo caps 一行同值。
        @{ Id = 'disp.caps'; From = 'rgb1'; Kind = 'match'
          Pattern = '^  mpo caps: source 0 calls \d+, last MaxPlanes \d+ MaxRGBPlanes \d+ MaxYUVPlanes 1 OverlayCaps 0x000000f4 .*; source 1 calls \d+, last MaxPlanes \d+ MaxRGBPlanes \d+ MaxYUVPlanes 1 OverlayCaps 0x000000f4 ' }
        # 第二个口的 RGB 探针：叠加上屏一次、窗口是 CLUSTER0（内核回答可以扫描 AFBC，这块缓冲按 AFBC 建，
        # 层 1 落第二个口的 CLUSTER0），拒绝 0。平面行取 pass 或 set 两种：同一个格式串，
        # pass 行每源前 16 次之后每 256 次才写一次，叠加层打开那一次的 set 行每次都写（RkgDispMpoFlipLogWrite）。
        @{ Id = 'rgb2.result'; From = 'rgb2'; Kind = 'match'; Pattern = '^TEST mpo +PASS$' }
        @{ Id = 'rgb2.window'; From = 'rgb2:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: flip3 source {second_source} (?:pass|set) #\d+ plane \d+: layer \d+ enabled 1 \([^)]*\) .* window CLUSTER0' }
        @{ Id = 'rgb2.noreject'; From = 'rgb2:klog'; Kind = 'absent'; Pattern = 'disp\.mpo: flip3 source {second_source} rejected' }
        # 第一个口的 RGB 探针：窗口仍是 CLUSTER3，拒绝 0。
        @{ Id = 'rgb1.result'; From = 'rgb1'; Kind = 'match'; Pattern = '^TEST mpo +PASS$' }
        @{ Id = 'rgb1.window'; From = 'rgb1:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: flip3 source {first_source} (?:pass|set) #\d+ plane \d+: layer \d+ enabled 1 \([^)]*\) .* window CLUSTER3' }
        @{ Id = 'rgb1.noreject'; From = 'rgb1:klog'; Kind = 'absent'; Pattern = 'disp\.mpo: flip3 source {first_source} rejected' }
      )
    }
    # 开发板判据第 2 步：第二个口的 NV12（颜色空间 8）。探针在静止段读 gpudiag vop2，Linkr 截图在静止段取。判：
    # 探针 PASS、CheckOverlaySupport 的 flags 非 0、颜色空间 flags 为 1、overlay 计数大于 0；用户态日志
    # class=displayable primary=1；核对的 ColorSpaceType 8；flip3 的窗口 ESMART0、yuv NV12；ESMART0 开着且 uv_swap 1。
    # 探针放后台：本步只把它拉起来并在静止段读 vop2，截图与收尾各一步，让截图落在静止段。
    # gpudiag 用 [Console]::Out 直接写控制台，不经 PowerShell 管道，管道上加不了前缀：vop2 的窗口行按原样以
    # '  win <窗口>' 开头回来（12-07 开发板实测），判据按这个行首取，与 yuv-port1 的 after 一步同一写法。
    @{
      Name    = 'nv12-port2'
      Minutes = 3
      Seconds = 180
      Why     = 'the route step, one NV12 probe run of 6 + 20 s with the vop2 read in its rest phase, one Linkr snapshot and the collect step; 97.5 s measured on the board without the route step, plus about 40 s for it'
      Steps   = @(
        # 认出 Pixio，并取第二个口的源号与显示器序号。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'second_display'; Pattern = '^ROUTE target=\d+ port=1 .* display=(?<value>\d+) '; Premise = 'A monitor is active on the second HDMI port (port 1): display-route.ps1 gives its monitor number.' }
            @{ Name = 'second_source'; Pattern = '^ROUTE target=\d+ port=1 source=(?<value>\d+) ' }
          ) }
        @{ Name = 'probe'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$p = Start-Process -PassThru -NoNewWindow -FilePath ''{pkg}\d3d11probe.exe'' -ArgumentList @(''-mpoyuv'',''-display'',''{second_display}'',''-fmt'',''nv12'',''-cs'',''8'',''-seconds'',''6'',''-hold'',''20'') -RedirectStandardOutput ''C:\rock5t\tmp\yuv-nv12-port2.out'' -RedirectStandardError ''C:\rock5t\tmp\yuv-nv12-port2.err''; ''PROBE-PID '' + $p.Id; Set-Content -LiteralPath ''C:\rock5t\tmp\yuv-nv12-port2.pid'' -Value $p.Id; Start-Sleep -Seconds 8; & ''{pkg}\gpudiag.ps1'' vop2 -raw *>&1 | Out-String -Stream') }
        @{ Name = 'snap'; Action = 'linkr-snap' }
        @{ Name = 'collect'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$id = [int](Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-nv12-port2.pid''); Wait-Process -Id $id -Timeout 40 -ErrorAction SilentlyContinue; Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-nv12-port2.out'' -ErrorAction SilentlyContinue | ForEach-Object { ''PROBE '' + $_ }; Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-nv12-port2.err'' -ErrorAction SilentlyContinue | ForEach-Object { ''PROBEERR '' + $_ }; $log = ''C:\rock5t\tmp\d3d10umd-'' + $id + ''.log''; if (Test-Path -LiteralPath $log) { Select-String -LiteralPath $log -Pattern ''class=displayable'' | ForEach-Object { ''UMD '' + $_.Line } } else { ''UMD-MISSING '' + $log }') }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'collect'; Kind = 'match'; Pattern = '^PROBE TEST mpoyuv +PASS$' }
        @{ Id = 'support'; From = 'collect'; Kind = 'match'
          Pattern = '^PROBE\s+mpoyuv output\[\d+\] .*CheckOverlaySupport\(NV12\)=0x00000000 flags=0x(?!0)' }
        @{ Id = 'colorspace'; From = 'collect'; Kind = 'match'
          Pattern = '^PROBE\s+mpoyuv output\[\d+\] .*CheckOverlayColorSpaceSupport\(NV12, 8\)=0x00000000 flags=0x1$' }
        @{ Id = 'overlay'; From = 'collect'; Kind = 'match'
          Pattern = '^PROBE\s+mpoyuv mode composed=\d+ overlay=[1-9]\d* none=\d+ failure=\d+ n/a=\d+$' }
        @{ Id = 'umd'; From = 'collect'; Kind = 'match'
          Pattern = '^UMD video: CreateResource #\d+: .*primary=1 class=displayable ' }
        # 内核的核对与翻页：ColorSpaceType 8 收下，窗口 ESMART0，yuv NV12（第二个口是 YCbCr 线路时为 y2r 0 直通）。
        @{ Id = 'check'; From = 'probe:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: check source {second_source} pass \d+ .*format 842094158 \(NV12\) .* window ESMART0 .*ColorSpaceType 8 ' }
        @{ Id = 'flip'; From = 'probe:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: flip3 source {second_source} port 1: plane \d+ layer \d+ window ESMART0 yuv NV12 y2r [01] csc bt709l uv 0x[0-9A-F]{8}' }
        @{ Id = 'vop2'; From = 'probe'; Kind = 'match'
          Pattern = '^  win ESMART0\s+on\s+.*\byuv NV12 uv_swap 1\b' }
      )
    }
    # 开发板判据第 3 步：第二个口换格式与颜色空间。依次 yuy2/cs6、nv12/cs7、nv12/cs9；前两个判矩阵行，
    # cs9 判核对拒绝的原因（一次之后只计数）与探针的 composed 大于 0。每个格式在静止段截一张 Linkr 图，
    # 颜色按 testing.md 在电脑上判。探针同样放后台，截图一步；前一个格式的收尾并进下一个格式的启动一步，最后一个
    # 格式单独收尾。
    @{
      Name    = 'fmt-port2'
      Minutes = 5
      Seconds = 300
      Why     = 'three probe runs of 3 + 10 s each on the second port with a Linkr snapshot in the rest phase of each, plus the route step; estimated from the per-step times measured on the board (about 25 s of runner overhead per console step and 10 s per kernel log read), not yet measured as a whole'
      Steps   = @(
        # 认出 Pixio，并取第二个口的源号与显示器序号。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'second_display'; Pattern = '^ROUTE target=\d+ port=1 .* display=(?<value>\d+) '; Premise = 'A monitor is active on the second HDMI port (port 1): display-route.ps1 gives its monitor number.' }
            @{ Name = 'second_source'; Pattern = '^ROUTE target=\d+ port=1 source=(?<value>\d+) ' }
          ) }
        @{ Name = 'yuy2'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$p = Start-Process -PassThru -NoNewWindow -FilePath ''{pkg}\d3d11probe.exe'' -ArgumentList @(''-mpoyuv'',''-display'',''{second_display}'',''-fmt'',''yuy2'',''-cs'',''6'',''-seconds'',''3'',''-hold'',''10'') -RedirectStandardOutput ''C:\rock5t\tmp\yuv-fmt-yuy2.out'' -RedirectStandardError ''C:\rock5t\tmp\yuv-fmt-yuy2.err''; Set-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-yuy2.pid'' -Value $p.Id; Start-Sleep -Seconds 4') }
        @{ Name = 'yuy2snap'; Action = 'linkr-snap' }
        # 上一个探针的收尾与下一个探针的启动并成一步：先等上一个探针退出并取它的输出（PROBE 行），再起下一个。
        @{ Name = 'nv12cs7'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$id = [int](Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-yuy2.pid''); Wait-Process -Id $id -Timeout 30 -ErrorAction SilentlyContinue; Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-yuy2.out'' -ErrorAction SilentlyContinue | ForEach-Object { ''PROBE '' + $_ }; $p = Start-Process -PassThru -NoNewWindow -FilePath ''{pkg}\d3d11probe.exe'' -ArgumentList @(''-mpoyuv'',''-display'',''{second_display}'',''-fmt'',''nv12'',''-cs'',''7'',''-seconds'',''3'',''-hold'',''10'') -RedirectStandardOutput ''C:\rock5t\tmp\yuv-fmt-cs7.out'' -RedirectStandardError ''C:\rock5t\tmp\yuv-fmt-cs7.err''; Set-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-cs7.pid'' -Value $p.Id; Start-Sleep -Seconds 4') }
        @{ Name = 'cs7snap'; Action = 'linkr-snap' }
        @{ Name = 'nv12cs9'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$id = [int](Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-cs7.pid''); Wait-Process -Id $id -Timeout 30 -ErrorAction SilentlyContinue; Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-cs7.out'' -ErrorAction SilentlyContinue | ForEach-Object { ''PROBE '' + $_ }; $p = Start-Process -PassThru -NoNewWindow -FilePath ''{pkg}\d3d11probe.exe'' -ArgumentList @(''-mpoyuv'',''-display'',''{second_display}'',''-fmt'',''nv12'',''-cs'',''9'',''-seconds'',''3'',''-hold'',''10'') -RedirectStandardOutput ''C:\rock5t\tmp\yuv-fmt-cs9.out'' -RedirectStandardError ''C:\rock5t\tmp\yuv-fmt-cs9.err''; Set-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-cs9.pid'' -Value $p.Id; Start-Sleep -Seconds 4') }
        @{ Name = 'cs9snap'; Action = 'linkr-snap' }
        @{ Name = 'cs9done'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$id = [int](Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-cs9.pid''); Wait-Process -Id $id -Timeout 30 -ErrorAction SilentlyContinue; Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-fmt-cs9.out'' -ErrorAction SilentlyContinue | ForEach-Object { ''PROBE '' + $_ }') }
      )
      Checks  = @(
        # yuy2 / cs6：YUY2 平面、bt601l 有限范围矩阵，探针 PASS。
        @{ Id = 'yuy2.result'; From = 'nv12cs7'; Kind = 'match'; Pattern = '^PROBE TEST mpoyuv +PASS$' }
        @{ Id = 'yuy2.matrix'; From = 'yuy2:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: flip3 source {second_source} port 1: plane \d+ layer \d+ window ESMART0 yuv YUY2 y2r [01] csc bt601l uv 0x[0-9A-F]{8}' }
        # nv12 / cs7：bt601f 全范围矩阵。
        @{ Id = 'cs7.result'; From = 'nv12cs9'; Kind = 'match'; Pattern = '^PROBE TEST mpoyuv +PASS$' }
        @{ Id = 'cs7.matrix'; From = 'nv12cs7:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: flip3 source {second_source} port 1: plane \d+ layer \d+ window ESMART0 yuv NV12 y2r [01] csc bt601f uv 0x[0-9A-F]{8}' }
        # nv12 / cs9：核对拒绝一次、原因 full-range bt.709 has no esmart matrix；探针仍 PASS 且 composed 大于 0
        # （桌面窗口管理器合成），截图颜色按 testing.md 在电脑上判。
        @{ Id = 'cs9.result'; From = 'cs9done'; Kind = 'match'; Pattern = '^PROBE TEST mpoyuv +PASS$' }
        @{ Id = 'cs9.reject'; From = 'nv12cs9:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: check source {second_source} rejected .*full-range bt\.709 has no esmart matrix' }
        @{ Id = 'cs9.composed'; From = 'cs9done'; Kind = 'match'
          Pattern = '^PROBE\s+mpoyuv mode composed=[1-9]\d* overlay=\d+ none=\d+ failure=\d+ n/a=\d+$' }
      )
    }
    # 开发板判据第 4 步：第一个口的分派。NV12 先在 ESMART2 上扫描；紧接着的 RGB 探针回到 CLUSTER3。
    # 两次之间层 1 关过时不该有 moved 行，没关过时要有 moved 行：系统是否在两次之间关层由它自己决定，
    # 两种都在 testing.md 的允许范围内，所以两行都只记录。最后重启一次 GPU 设备（约 1 秒开机画面），
    # 起来后两个叠加窗口都关、ESMART2 的 uv_swap 与 y2r 都是 0。两次读 vop2 的窗口行都按原样的 '  win <窗口>' 行首判
    # （gpudiag 不经管道写，见 nv12-port2 的说明）。
    @{
      Name    = 'yuv-port1'
      Minutes = 4
      Seconds = 260
      Why     = 'subject under test: the GPU device restart is what the slice judges (testing.md step 4: both overlay windows off after it); 171.6 s measured on the board without the route step (NV12 probe 3 + 15 s, RGB probe 3 + 5 s, the restart about 50 s, the read after it), plus about 40 s for the route step'
      Steps   = @(
        # 认出 Pixio，并取第一个口的源号与显示器序号。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'pixio'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'pixio'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'Pixio is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'first_display'; Pattern = '^ROUTE target=\d+ port=0 .* display=(?<value>\d+) '; Premise = 'A monitor is active on the first HDMI port (port 0): display-route.ps1 gives its monitor number.' }
            @{ Name = 'first_source'; Pattern = '^ROUTE target=\d+ port=0 source=(?<value>\d+) ' }
          ) }
        @{ Name = 'yuv'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$p = Start-Process -PassThru -NoNewWindow -FilePath ''{pkg}\d3d11probe.exe'' -ArgumentList @(''-mpoyuv'',''-display'',''{first_display}'',''-fmt'',''nv12'',''-cs'',''8'',''-seconds'',''3'',''-hold'',''15'') -RedirectStandardOutput ''C:\rock5t\tmp\yuv-port1.out'' -RedirectStandardError ''C:\rock5t\tmp\yuv-port1.err''; Set-Content -LiteralPath ''C:\rock5t\tmp\yuv-port1.pid'' -Value $p.Id; Start-Sleep -Seconds 5; & ''{pkg}\gpudiag.ps1'' vop2 -raw *>&1 | Out-String -Stream; Wait-Process -Id $p.Id -Timeout 40 -ErrorAction SilentlyContinue; Get-Content -LiteralPath ''C:\rock5t\tmp\yuv-port1.out'' -ErrorAction SilentlyContinue | ForEach-Object { ''PROBE '' + $_ }') }
        @{ Name = 'rgb'; Session = 'console'; Exe = '{pkg}\d3d11probe.exe'; Args = @('-mpo', '-display', '{first_display}', '-seconds', '3', '-hold', '5'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 10; & ''{pkg}\gpudiag.ps1'' vop2 -raw *>&1 | Out-String -Stream') }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'yuv'; Kind = 'match'; Pattern = '^PROBE TEST mpoyuv +PASS$' }
        @{ Id = 'check'; From = 'yuv:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: check source {first_source} pass \d+ .*format 842094158 \(NV12\) .* window ESMART2 .*ColorSpaceType 8 ' }
        @{ Id = 'flip'; From = 'yuv:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: flip3 source {first_source} port 0: plane \d+ layer \d+ window ESMART2 yuv NV12 y2r 1 csc bt709l uv 0x[0-9A-F]{8}' }
        @{ Id = 'vop2.yuv'; From = 'yuv'; Kind = 'match'
          Pattern = '^  win ESMART2\s+on\s+.*\byuv NV12 uv_swap 1\b' }
        @{ Id = 'vop2.cluster'; From = 'yuv'; Kind = 'match'; Pattern = '^  win CLUSTER3\s+off\s' }
        # 紧接着的 RGB 探针回到 CLUSTER3，拒绝 0。前一步的 YUV 探针已把本源的 pass 行用过了前 16 次，这里主要靠
        # 叠加层重新打开那一次的 set 行（每次都写）。
        @{ Id = 'rgb.result'; From = 'rgb'; Kind = 'match'; Pattern = '^TEST mpo +PASS$' }
        @{ Id = 'rgb.window'; From = 'rgb:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: flip3 source {first_source} (?:pass|set) #\d+ plane \d+: layer \d+ enabled 1 \([^)]*\) .* window CLUSTER3' }
        @{ Id = 'rgb.noreject'; From = 'rgb:klog'; Kind = 'absent'; Pattern = 'disp\.mpo: flip3 source {first_source} rejected' }
        # 两次之间系统关没关层 1，两种都记录（testing.md 第 4 步）。
        @{ Id = 'moved'; From = 'rgb:klog'; Kind = 'info'; Pattern = 'layer 1 moved from ESMART2 to CLUSTER3' }
        @{ Id = 'closed'; From = 'rgb:klog'; Kind = 'info'; Pattern = 'overlay ESMART2 closed, no layer lands on it' }
        # 重启 GPU 设备之后两个叠加窗口都关，ESMART2 关窗的笔清掉了 uv_swap 与 y2r。gpudiag 的 win 行只在格式是 YUV
        # 时才写 uv_swap 与 y2r，关窗后格式回到 0，行里没有这两项（12-07 实测 'win ESMART2 off … fmt 0'），所以这两位
        # 按同一次 -raw 读数的寄存器原值判（位域同 gpudiag 的 Get-Vop2Decoded，ESMART2 块从 0x1C00 起）：
        # +0x10 的 bit0 win_en 与 bit16 uv_swap 都是 0；+0x00 的 bit0 y2r 是 0。
        @{ Id = 'after.esmart'; From = 'after'; Kind = 'match'; Pattern = '^  win ESMART2\s+off\s' }
        @{ Id = 'after.esmart.uvswap'; From = 'after'; Kind = 'match'
          Pattern = '^  0x1C10 = 0x[0-9A-F]{3}[02468ACE][0-9A-F]{3}[02468ACE]$' }
        @{ Id = 'after.esmart.y2r'; From = 'after'; Kind = 'match'; Pattern = '^  0x1C00 = 0x[0-9A-F]{7}[02468ACE]$' }
        @{ Id = 'after.cluster'; From = 'after'; Kind = 'match'; Pattern = '^  win CLUSTER3\s+off\s' }
      )
    }
    # 开发板判据第 5 步的画面由写回取帧判：切片在不是主屏的那一台（Pixio）上运行 NV12 探针，capprobe 从写回通道
    # 连拍 12 帧判“先动后停”并要求方块居中；内核日志的 flip3 行给出窗口、y2r 与 csc。两种接法下 Pixio 的 YUV 窗口
    # 分别是 ESMART2 与 ESMART0，端口号不写死。判据与出处见 testing.md 第 5 步；画面判读规则见
    # docs\display\scanout\writeback\testing.md 的“capprobe -method wb 的判读”。
    @{
      Name    = 'wb-nv12'
      Minutes = 5
      Seconds = 110
      Why     = 'one service step: the NV12 probe run on Pixio (4 s panning, 40 s rest, plus the 2 s start wait) with the write-back burst of 12 frames, then the kernel log read; 30.0.1207.1657 measured 42.4 s for this step with an 18 s scene that failed at the first frame, so about 22 s of runner overhead; 46 s of scene plus the overhead is about 68 s'
      Visible = 'slow'
      Screen  = 'Pixio shows a 960x540 dark grey window with one 48x48 teal square that pans for 4 s and rests for 40 s; the main display keeps its desktop.'
      Steps   = @(
        @{ Name = 'picture'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-File', '{pkg}\capture-check.ps1', '-Scene', 'mpoyuv', '-Method', 'wb', '-NonPrimary') }
      )
      Checks  = @(
        # 画面由写回取帧判：连拍 12 帧，先动后停，方块居中（testing.md 第 5 步）。
        @{ Id = 'picture'; From = 'picture'; Kind = 'match'; Count = 1; Pattern = '^CAPCHECK scene=mpoyuv method=wb .* verdict=PASS ' }
        # NV12 960x540 的叠加写入：yuv NV12、y2r 1、bt709 有限范围；端口与窗口按接法（ESMART2 或 ESMART0）。
        @{ Id = 'flip'; From = 'picture:klog'; Kind = 'match'; Pattern = 'disp\.mpo: flip3 source \d+ port \d: plane \d+ layer \d+ window ESMART[02] yuv NV12 y2r 1 csc bt709l ' }
        @{ Id = 'klog-clean'; From = 'picture:klog'; Kind = 'klog-clean' }
        # 写回逐步追踪（只记录，不判）：第一行是校准那一次。events 行写组 0 写缺页落在哪两步之间与 STATUS 的
        #   page_fault_bus_id，regs 行写四个写回寄存器在各步的生效值。info 判据让这一步的内核日志整份取回（D 级照筛）。
        @{ Id = 'wb-trace-events'; From = 'picture:klog'; Kind = 'info'; Pattern = 'disp\.wb: trace port=\d+ vp=\d+ \w+ events ' }
        @{ Id = 'wb-trace-regs'; From = 'picture:klog'; Kind = 'info'; Pattern = 'disp\.wb: trace port=\d+ vp=\d+ \w+ regs ' }
      )
    }
  )
}
