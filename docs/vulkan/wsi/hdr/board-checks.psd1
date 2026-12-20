# HDR 与 10 位交换链的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”一节，画面内容写在同一文件的“可见画面”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# stutter 切片的前提：任一 HDMI 口接支持 HDR 的显示器（不写死口号与分辨率），扩展模式，控制台会话已登录。
# route 一步运行 display-route.ps1（与其他 WSI 切片共用写法）与 gpudiag.ps1 ports：从 advcolor（hdrSupported=1）或内核日志
# link info（hdr yes）认出 HDR 目标号与 GDI 名，再从 gpudiag ports 的 preferred 行取其原生分辨率；没有 HDR 输出时
# 经 Capture 的 Premise 停在这一步并列出读到的输出（stutter-diag 与 dda-reset 仍按原写法）。
# setup 一步在控制台会话里：存档当前拓扑（目录里已有存档时保留，那是上一次中断前的原状），换原生分辨率并打开 HDR；
# restore 一步关 HDR、按存档恢复拓扑，恢复成功后删去存档。
# 中间每一步在控制台会话里先起 vkswap（窗口放在该 HDR 显示器上），再起 capprobe 的桌面复制跟踪：等 vkswap 的窗口
# 出现灰块后截 8 秒，逐帧找出灰块的横坐标，判有没有往回跳；vkswap 结束后把它的标准错误与标准输出一并打印到这一步。
# 8 秒内灰块往返不少于 4 次（行程 480-48=432 像素，240 像素/秒，半个来回 1.8 秒），两端的折返都经过。
# capprobe 用电脑上 mesa\tests\out\arm64\ 的那一份（Upload），vkswap 用驱动包里的 vulkan\vkswap.exe。
# P0：dwm 拆设备重建的缺陷没修好之前，Pixio 开 HDR 时每建一次桌面复制 dwm 就拆设备重建一轮（两个源不可见约 0.7 s），
# capprobe 失效即重建会让一秒内可见性变化超过 3 次。stutter 与 stutter-diag 的 capprobe 都带 -maxlost 0：第一次失效即停，每步最多黑一轮。
# display-topo.ps1、display-mode.ps1 要求 pwsh 7，它不在 PATH 里，写绝对路径。
@{
  Schema  = 2
  Module  = 'VK-WSI-HDR'
  Title   = 'The sRGB, scRGB and HDR10 vkswap windows on the HDR monitor advance without stepping back.'
  Minutes = 3
  # 显示器换原生模式与打开、关闭 HDR 各黑一下再亮（每次之间隔 3 秒以上）；之后是 480x270 的深灰窗口，
  # 一个 48x48 的灰块按时间慢速左右平移（背景 40 尼特、灰块 80 尼特），不换色、不闪烁。
  Visible = 'slow'
  # 屏幕上画的是什么（一句话英文），有画面的切片必写。
  Screen  = 'The HDR monitor blanks once while it switches to its native mode and HDR; then a 480x270 dark grey window with a 48x48 grey block panning left and right.'
  Needs   = @(
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (vkswap shows a window and the HDR state is read there)' }
  )
  Slices  = @(
    # 判修复的切片：三种交换链各运行 900 帧，桌面复制跟踪灰块，三项都要 TEST cap_track PASS（没有一次往回跳）。
    # sRGB 一项是对照：它与 HDR10 用同一 DXGI 格式，只差色彩空间；对照也出现回退时问题不限于 HDR 的两种链。
    @{
      Name     = 'stutter'
      Seconds  = 150
      Why      = 'measured 104.0 s on the board for the five console steps (setup 9 s with mode switch, HDR on and 3 s settle sleep, srgb/scrgb/hdr10 18 s each with 900-frame vkswap and 8 s capprobe tracking, restore 11 s, ~6 s between steps), plus the route step (~25 s) querying display-route.ps1 and gpudiag.ps1 ports'
      Switches = @()
      Steps    = @(
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\gpudiag.ps1'' ports 2>&1 | ForEach-Object { "$_" }')
          Capture = @(
            @{ Name = 'hdr_target'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'An HDR-capable display is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'hdr_target'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'An HDR-capable display is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'hdr_gdi'; Pattern = '^ROUTE target={hdr_target} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'The HDR display has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
            @{ Name = 'native_w'; Pattern = '^\s*port {hdr_target}\s+.*; preferred (?<value>\d+)x\d+@\d+,'; Premise = 'gpudiag ports reports a preferred (native) mode for the HDR target.' }
            @{ Name = 'native_h'; Pattern = '^\s*port {hdr_target}\s+.*; preferred \d+x(?<value>\d+)@\d+,'; Premise = 'gpudiag ports reports a preferred (native) mode for the HDR target.' }
          ) }
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $null = New-Item -ItemType Directory -Force $d; Stop-Process -Name vkswap, capprobe -Force -ErrorAction SilentlyContinue; if (-not (Test-Path -LiteralPath "$d\topo.json")) { & ''{pkg}\display-topo.ps1'' -Mode save -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() } } else { ''TOPO keep the saved file from an earlier run'' }; $g = ''{hdr_gdi}''; ''G0 '' + $g; & ''{pkg}\display-mode.ps1'' -Display $g -Width {native_w} -Height {native_h} -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(RESULT|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; & ''{pkg}\advcolor.ps1'' -Set on -Target {hdr_target} *>&1 | Out-String -Stream | Select-String -Pattern ''activeColorMode|^RESULT'' | ForEach-Object { ''ADV '' + $_.Line.Trim() }; Start-Sleep -Seconds 3') }
        @{ Name = 'srgb'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\srgb"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''rgb10'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; $u = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; if (Test-Path -LiteralPath $u) { Select-String -LiteralPath $u -Pattern ''AcquireResource|ReleaseResource'' | Select-Object -First 8 | ForEach-Object { ''UMD '' + $_.Line } } else { ''UMD no log '' + $u }; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'scrgb'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\scrgb"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''fp16'', ''-cs'', ''scrgb'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; $u = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; if (Test-Path -LiteralPath $u) { Select-String -LiteralPath $u -Pattern ''AcquireResource|ReleaseResource'' | Select-Object -First 8 | ForEach-Object { ''UMD '' + $_.Line } } else { ''UMD no log '' + $u }; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'hdr10'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\hdr10"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''rgb10'', ''-cs'', ''hdr10'', ''-hdrmeta'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; $u = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; if (Test-Path -LiteralPath $u) { Select-String -LiteralPath $u -Pattern ''AcquireResource|ReleaseResource'' | Select-Object -First 8 | ForEach-Object { ''UMD '' + $_.Line } } else { ''UMD no log '' + $u }; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; Stop-Process -Name vkswap, capprobe -Force -ErrorAction SilentlyContinue; & ''{pkg}\advcolor.ps1'' -Set off -Target {hdr_target} *>&1 | Out-String -Stream | Select-String -Pattern ''activeColorMode|^RESULT'' | ForEach-Object { ''ADV-OFF '' + $_.Line.Trim() }; $t = & ''{pkg}\display-topo.ps1'' -Mode restore -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() }; $t; if (($t | Out-String) -match ''verify=ok'') { Remove-Item -LiteralPath "$d\topo.json" } else { ''TOPO the saved file is kept for the next run'' }') }
      )
      Checks   = @(
        @{ Id = 'route.hdr'; From = 'route'; Kind = 'info'; Pattern = '^(ROUTE target=|  port [01] )' }
        @{ Id = 'setup.g0'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^G0 \\\\\.\\DISPLAY\d+$' }
        @{ Id = 'setup.hdr'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^ADV color2: .*activeColorMode=HDR\(2\)' }
        @{ Id = 'setup.mode'; From = 'setup'; Kind = 'info'; Pattern = '^(MODE|TOPO) ' }
        # 三种交换链：建链走硬件路线、取到要求的格式与色彩空间、vkswap 正常结束、桌面复制没有看到回退。
        # synctoken 只记录：运行时在交帧前后经同步令牌入口要本设备排 GPU 等待与信号（dwm 读完这张缓冲之前
        # 应用的拷贝不许写进去），用户态驱动把令牌交给运行时的那一行写明资源、令牌、上下文与回调的 hr。
        @{ Id = 'srgb.path'; From = 'srgb'; Kind = 'match'; Count = 1; Pattern = '^wsi: device: present path d3d11, reason: none,' }
        @{ Id = 'srgb.format'; From = 'srgb'; Kind = 'match'; Count = 1; Pattern = 'picked format 64 \(A2B10G10R10_UNORM_PACK32\) with colorSpace 0 ' }
        @{ Id = 'srgb.track'; From = 'srgb'; Kind = 'match'; Count = 1; Pattern = '^TEST cap_track PASS ' }
        @{ Id = 'srgb.exit'; From = 'srgb'; Kind = 'match'; Count = 1; Pattern = '^VKSWAP-EXIT 0$' }
        @{ Id = 'srgb.result'; From = 'srgb'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'srgb.klog'; From = 'srgb:klog'; Kind = 'klog-clean' }
        @{ Id = 'srgb.reading'; From = 'srgb'; Kind = 'info'; Pattern = '^(TEST cap_track|STATS|capprobe track lag) ' }
        @{ Id = 'srgb.synctoken'; From = 'srgb'; Kind = 'info'; Pattern = '^UMD (AcquireResource|ReleaseResource) ' }
        @{ Id = 'scrgb.path'; From = 'scrgb'; Kind = 'match'; Count = 1; Pattern = '^wsi: device: present path d3d11, reason: none,' }
        @{ Id = 'scrgb.format'; From = 'scrgb'; Kind = 'match'; Count = 1; Pattern = 'picked format 97 \(R16G16B16A16_SFLOAT\) with colorSpace 1000104002 ' }
        @{ Id = 'scrgb.track'; From = 'scrgb'; Kind = 'match'; Count = 1; Pattern = '^TEST cap_track PASS ' }
        @{ Id = 'scrgb.exit'; From = 'scrgb'; Kind = 'match'; Count = 1; Pattern = '^VKSWAP-EXIT 0$' }
        @{ Id = 'scrgb.result'; From = 'scrgb'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'scrgb.klog'; From = 'scrgb:klog'; Kind = 'klog-clean' }
        @{ Id = 'scrgb.reading'; From = 'scrgb'; Kind = 'info'; Pattern = '^(TEST cap_track|STATS|capprobe track lag) ' }
        @{ Id = 'scrgb.synctoken'; From = 'scrgb'; Kind = 'info'; Pattern = '^UMD (AcquireResource|ReleaseResource) ' }
        @{ Id = 'hdr10.path'; From = 'hdr10'; Kind = 'match'; Count = 1; Pattern = '^wsi: device: present path d3d11, reason: none,' }
        @{ Id = 'hdr10.format'; From = 'hdr10'; Kind = 'match'; Count = 1; Pattern = 'picked format 64 \(A2B10G10R10_UNORM_PACK32\) with colorSpace 1000104008 ' }
        @{ Id = 'hdr10.metadata'; From = 'hdr10'; Kind = 'absent'; Pattern = 'HDR metadata for swapchain .* was not set' }
        @{ Id = 'hdr10.track'; From = 'hdr10'; Kind = 'match'; Count = 1; Pattern = '^TEST cap_track PASS ' }
        @{ Id = 'hdr10.exit'; From = 'hdr10'; Kind = 'match'; Count = 1; Pattern = '^VKSWAP-EXIT 0$' }
        @{ Id = 'hdr10.result'; From = 'hdr10'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'hdr10.klog'; From = 'hdr10:klog'; Kind = 'klog-clean' }
        @{ Id = 'hdr10.reading'; From = 'hdr10'; Kind = 'info'; Pattern = '^(TEST cap_track|STATS|capprobe track lag) ' }
        @{ Id = 'hdr10.synctoken'; From = 'hdr10'; Kind = 'info'; Pattern = '^UMD (AcquireResource|ReleaseResource) ' }
        @{ Id = 'restore.hdr'; From = 'restore'; Kind = 'match'; Count = 1; Pattern = '^ADV-OFF color2: .*activeColorMode=SDR\(0\)' }
        @{ Id = 'restore.topo'; From = 'restore'; Kind = 'match'; Count = 1; Pattern = '^TOPO RESULT mode=restore .*verify=ok' }
      )
    }
    # 查原因的切片：只记录读数，供定修法。每一步另打开 WSI 的逐帧记录（MESA_VK_WSI_DEBUG=frames），vkswap 加 -trace；
    # copysync 一步让 WSI 每帧等 D3D11 拷贝完成再 Present1，img3 一步让交换链用 3 张图像（合成交换链 3 个缓冲）。
    # vkswap 结束后从 D3D 用户态驱动的进程日志（C:\rock5t\tmp\d3d10umd-<vkswap 进程号>.log）取前 60 行呈现、轮换与同步令牌的行。
    # 出现过回退的 srgb-trace、scrgb-trace、scrgb-img3 三步给 vkswap 设 RK_UMD_PRESENT_TRACE=1：用户态驱动每次交帧写一行
    # PresentSync（本上下文最后一次提交的点与写行时刻 qpc_us），全部原样打成 UMDPS 行，用来把每一帧对到它的拷贝是哪一次内核提交。
    # 每一步打印 vkswap 与 dwm 的进程号（PIDS），六个 vkswap 步的内核日志另留提交与完成上报的行；hdr10-trace 只给 vkswap
    # 打开用户态驱动的详细日志，按 DDI 入口名计数；restore 先取 dwm 用户态驱动日志里同步令牌两个入口的关键行（DWMSYNC）。
    # 判据只核每一次运行正常结束与开关生效，回退的次数与幅度都是 info。
    @{
      Name       = 'stutter-diag'
      Minutes    = 5
      Seconds    = 240
      Why        = 'measured 172.8 s, 182.0 s and 179.3 s on the board for the eight console steps through scheduled tasks, plus about 20 s for the added route step that reads the HDR target, its GDI name and native mode'
      OnlyIfFail = 'stutter'
      Switches = @()
      Steps    = @(
        # 前提：任一 HDMI 口接支持 HDR 的显示器（不写死口号与分辨率）。route 一步从 advcolor 或内核日志认出
        # HDR 目标号，从 display-route.ps1 取它的 GDI 名，从 gpudiag.ps1 ports 取原生分辨率；后面的步骤都用这三个值。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\gpudiag.ps1'' ports 2>&1 | ForEach-Object { "$_" }')
          Capture = @(
            @{ Name = 'hdr_target'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'An HDR-capable display is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'hdr_target'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'An HDR-capable display is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'hdr_gdi'; Pattern = '^ROUTE target={hdr_target} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'The HDR display has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
            @{ Name = 'native_w'; Pattern = '^\s*port {hdr_target}\s+.*; preferred (?<value>\d+)x\d+@\d+,'; Premise = 'gpudiag ports reports a preferred (native) mode for the HDR target.' }
            @{ Name = 'native_h'; Pattern = '^\s*port {hdr_target}\s+.*; preferred \d+x(?<value>\d+)@\d+,'; Premise = 'gpudiag ports reports a preferred (native) mode for the HDR target.' }
          ) }
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $null = New-Item -ItemType Directory -Force $d; Stop-Process -Name vkswap, capprobe -Force -ErrorAction SilentlyContinue; if (-not (Test-Path -LiteralPath "$d\topo.json")) { & ''{pkg}\display-topo.ps1'' -Mode save -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() } } else { ''TOPO keep the saved file from an earlier run'' }; $g = ''{hdr_gdi}''; ''G0 '' + $g; & ''{pkg}\display-mode.ps1'' -Display $g -Width {native_w} -Height {native_h} -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(RESULT|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; & ''{pkg}\advcolor.ps1'' -Set on -Target {hdr_target} *>&1 | Out-String -Stream | Select-String -Pattern ''activeColorMode|^RESULT'' | ForEach-Object { ''ADV '' + $_.Line.Trim() }; Start-Sleep -Seconds 3') }
        @{ Name = 'srgb-trace'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\srgb-trace"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $env:MESA_VK_WSI_DEBUG = ''frames''; $env:RK_UMD_PRESENT_TRACE = ''1''; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''rgb10'', ''-trace'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; Remove-Item Env:RK_UMD_PRESENT_TRACE; ''PIDS vkswap {0} dwm {1}'' -f $p.Id, (Get-Process -Name dwm | Where-Object SessionId -eq (Get-Process -Id $PID).SessionId | Select-Object -First 1).Id; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; $u = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; if (Test-Path -LiteralPath $u) { Select-String -LiteralPath $u -Pattern ''Present #|PresentCb|PresentMiss|PresentCompose|Rotate|AcquireResource|ReleaseResource'' | Select-Object -First 60 | ForEach-Object { ''UMD '' + $_.Line }; Select-String -LiteralPath $u -Pattern ''PresentSync #'' | ForEach-Object { ''UMDPS '' + $_.Line } } else { ''UMD no log '' + $u }; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'scrgb-trace'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\scrgb-trace"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $env:MESA_VK_WSI_DEBUG = ''frames''; $env:RK_UMD_PRESENT_TRACE = ''1''; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''fp16'', ''-cs'', ''scrgb'', ''-trace'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; Remove-Item Env:RK_UMD_PRESENT_TRACE; ''PIDS vkswap {0} dwm {1}'' -f $p.Id, (Get-Process -Name dwm | Where-Object SessionId -eq (Get-Process -Id $PID).SessionId | Select-Object -First 1).Id; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; $u = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; if (Test-Path -LiteralPath $u) { Select-String -LiteralPath $u -Pattern ''Present #|PresentCb|PresentMiss|PresentCompose|Rotate|AcquireResource|ReleaseResource'' | Select-Object -First 60 | ForEach-Object { ''UMD '' + $_.Line }; Select-String -LiteralPath $u -Pattern ''PresentSync #'' | ForEach-Object { ''UMDPS '' + $_.Line } } else { ''UMD no log '' + $u }; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'scrgb-copysync'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\scrgb-copysync"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $env:MESA_VK_WSI_DEBUG = ''frames,copysync''; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''fp16'', ''-cs'', ''scrgb'', ''-trace'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; ''PIDS vkswap {0} dwm {1}'' -f $p.Id, (Get-Process -Name dwm | Where-Object SessionId -eq (Get-Process -Id $PID).SessionId | Select-Object -First 1).Id; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'scrgb-img3'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\scrgb-img3"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $env:MESA_VK_WSI_DEBUG = ''frames''; $env:RK_UMD_PRESENT_TRACE = ''1''; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''fp16'', ''-cs'', ''scrgb'', ''-images'', ''3'', ''-trace'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; Remove-Item Env:RK_UMD_PRESENT_TRACE; ''PIDS vkswap {0} dwm {1}'' -f $p.Id, (Get-Process -Name dwm | Where-Object SessionId -eq (Get-Process -Id $PID).SessionId | Select-Object -First 1).Id; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; $u = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; if (Test-Path -LiteralPath $u) { Select-String -LiteralPath $u -Pattern ''PresentSync #'' | ForEach-Object { ''UMDPS '' + $_.Line } } else { ''UMD no log '' + $u }; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'hdr10-trace'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\hdr10-trace"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $env:MESA_VK_WSI_DEBUG = ''frames''; $env:RK_UMD_VERBOSE = ''1''; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''rgb10'', ''-cs'', ''hdr10'', ''-hdrmeta'', ''-trace'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; Remove-Item Env:RK_UMD_VERBOSE; ''PIDS vkswap {0} dwm {1}'' -f $p.Id, (Get-Process -Name dwm | Where-Object SessionId -eq (Get-Process -Id $PID).SessionId | Select-Object -First 1).Id; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; $u = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; if (Test-Path -LiteralPath $u) { $a = @(Get-Content -LiteralPath $u); ''UMDLINES '' + $a.Count; $a | Where-Object { $_ -match ''#'' -and $_ -match ''Present|Rotate|AcquireResource|ReleaseResource'' } | Select-Object -First 60 | ForEach-Object { ''UMD '' + $_ }; $a | Where-Object { $_ -match ''^[A-Za-z_]\w*$'' } | Group-Object | Sort-Object Count -Descending | Select-Object -First 40 | ForEach-Object { ''UMDN {0} {1}'' -f $_.Count, $_.Name }; $m = [int]($a.Count / 2); if ($a.Count) { $a[$m..([Math]::Min($a.Count, $m + 150) - 1)] | ForEach-Object { ''UMDSEQ '' + $_ } } } else { ''UMD no log '' + $u }; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'hdr10-copysync'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; $o = "$d\hdr10-copysync"; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $env:MESA_VK_WSI_DEBUG = ''frames,copysync''; $p = Start-Process -FilePath ''{pkg}\vulkan\vkswap.exe'' -ArgumentList ''-show'', ''-frames'', ''900'', ''-t'', ''60000'', ''-size'', ''480x270'', ''-fmt'', ''rgb10'', ''-cs'', ''hdr10'', ''-hdrmeta'', ''-trace'', ''-monitor'', $g -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err" -PassThru; ''PIDS vkswap {0} dwm {1}'' -f $p.Id, (Get-Process -Name dwm | Where-Object SessionId -eq (Get-Process -Id $PID).SessionId | Select-Object -First 1).Id; & ''{stage}\arm64\capprobe.exe'' -method dda -track vkswap -wait 20 -seconds 8 -every 50 -maxlost 0; $p.WaitForExit(); ''VKSWAP-EXIT {0}'' -f $p.ExitCode; Get-Content -LiteralPath "$o.err", "$o.out"') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; Stop-Process -Name vkswap, capprobe -Force -ErrorAction SilentlyContinue; $s = (Get-Process -Id $PID).SessionId; $w = Get-Process -Name dwm | Where-Object SessionId -eq $s | Select-Object -First 1; $u = ''C:\rock5t\tmp\d3d10umd-'' + $w.Id + ''.log''; if (Test-Path -LiteralPath $u) { $f = [IO.File]::Open($u, ''Open'', ''Read'', ''ReadWrite''); $r = New-Object IO.StreamReader($f); $t = $r.ReadToEnd(); $r.Dispose(); $l = @($t -split "`r?`n" | Where-Object { $_ -match ''(AcquireResource|ReleaseResource) #'' }); ''DWMSYNC pid '' + $w.Id + '' lines '' + $l.Count + '' log bytes '' + $t.Length; $l | Select-Object -First 6 | ForEach-Object { ''DWMSYNC '' + $_ }; if ($l.Count -gt 6) { $l | Select-Object -Last ([Math]::Min(6, $l.Count - 6)) | ForEach-Object { ''DWMSYNC '' + $_ } } } else { ''DWMSYNC no log '' + $u }; & ''{pkg}\advcolor.ps1'' -Set off -Target {hdr_target} *>&1 | Out-String -Stream | Select-String -Pattern ''activeColorMode|^RESULT'' | ForEach-Object { ''ADV-OFF '' + $_.Line.Trim() }; $t = & ''{pkg}\display-topo.ps1'' -Mode restore -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() }; $t; if (($t | Out-String) -match ''verify=ok'') { Remove-Item -LiteralPath "$d\topo.json" } else { ''TOPO the saved file is kept for the next run'' }') }
      )
      Checks   = @(
        @{ Id = 'setup.hdr'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^ADV color2: .*activeColorMode=HDR\(2\)' }
        @{ Id = 'srgb-trace.result'; From = 'srgb-trace'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'srgb-trace.frames'; From = 'srgb-trace'; Kind = 'match'; Min = 1; Pattern = '^wsi: frame 1 image ' }
        @{ Id = 'scrgb-trace.result'; From = 'scrgb-trace'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'scrgb-copysync.result'; From = 'scrgb-copysync'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'scrgb-copysync.on'; From = 'scrgb-copysync'; Kind = 'match'; Count = 1; Pattern = '^wsi: MESA_VK_WSI_DEBUG=copysync: ' }
        @{ Id = 'scrgb-img3.result'; From = 'scrgb-img3'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        # 合成交换链的缓冲数是 MAX2(minImageCount, 2)，请求 3 张即 3 个缓冲；Vulkan 侧实际的图像数只记录。
        @{ Id = 'scrgb-img3.images'; From = 'scrgb-img3'; Kind = 'match'; Count = 1; Pattern = '^\s+minImageCount 3, ' }
        @{ Id = 'scrgb-img3.count'; From = 'scrgb-img3'; Kind = 'info'; Pattern = '^\s+\d+ images$' }
        @{ Id = 'hdr10-trace.result'; From = 'hdr10-trace'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'hdr10-copysync.result'; From = 'hdr10-copysync'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'hdr10-copysync.on'; From = 'hdr10-copysync'; Kind = 'match'; Count = 1; Pattern = '^wsi: MESA_VK_WSI_DEBUG=copysync: ' }
        # 逐帧交帧记录生效：vkswap 交 900 帧，每帧一行 PresentSync；只在抽样帧写时最多几行。
        @{ Id = 'srgb-trace.present-trace'; From = 'srgb-trace'; Kind = 'match'; Min = 300; Pattern = '^UMDPS PresentSync #\d+: .* qpc_us=\d+ ' }
        @{ Id = 'scrgb-trace.present-trace'; From = 'scrgb-trace'; Kind = 'match'; Min = 300; Pattern = '^UMDPS PresentSync #\d+: .* qpc_us=\d+ ' }
        @{ Id = 'scrgb-img3.present-trace'; From = 'scrgb-img3'; Kind = 'match'; Min = 300; Pattern = '^UMDPS PresentSync #\d+: .* qpc_us=\d+ ' }
        # 读数：每一次的跟踪汇总、WSI 帧序核对的异常行、D3D 用户态驱动的呈现、轮换与同步令牌行。
        @{ Id = 'srgb-trace.reading'; From = 'srgb-trace'; Kind = 'info'; Pattern = '^(TEST cap_track|capprobe track lag|wsi: frame order|UMD|UMDLINES|PIDS) ' }
        @{ Id = 'scrgb-trace.reading'; From = 'scrgb-trace'; Kind = 'info'; Pattern = '^(TEST cap_track|capprobe track lag|wsi: frame order|UMD|UMDLINES|PIDS) ' }
        @{ Id = 'scrgb-copysync.reading'; From = 'scrgb-copysync'; Kind = 'info'; Pattern = '^(TEST cap_track|capprobe track lag|wsi: frame order|PIDS) ' }
        @{ Id = 'scrgb-img3.reading'; From = 'scrgb-img3'; Kind = 'info'; Pattern = '^(TEST cap_track|capprobe track lag|wsi: frame order|PIDS) ' }
        @{ Id = 'hdr10-trace.reading'; From = 'hdr10-trace'; Kind = 'info'; Pattern = '^(TEST cap_track|capprobe track lag|wsi: frame order|UMD|UMDLINES|PIDS) ' }
        @{ Id = 'hdr10-copysync.reading'; From = 'hdr10-copysync'; Kind = 'info'; Pattern = '^(TEST cap_track|capprobe track lag|wsi: frame order|PIDS) ' }
        # 内核日志留下六个 vkswap 步每次提交与完成上报的行（D 级，缺省被筛掉）：fence、上下文、组与时刻。按 PIDS 行与
        # 建上下文行的 pid 分出 vkswap、capprobe 与其余（dwm）的包，在回退帧前后核对应用的拷贝交进内核时 dwm 此前的包
        # 是否已经完成上报、是否被抢占扣留（preempt 行是 I 级，原本就留着）。
        @{ Id = 'srgb-trace.ksubmit'; From = 'srgb-trace:klog'; Kind = 'info'; Pattern = 'ddi: submit fence \d+ context ' }
        @{ Id = 'srgb-trace.kdone'; From = 'srgb-trace:klog'; Kind = 'info'; Pattern = 'retire: DMA_COMPLETED fence ' }
        @{ Id = 'scrgb-trace.ksubmit'; From = 'scrgb-trace:klog'; Kind = 'info'; Pattern = 'ddi: submit fence \d+ context ' }
        @{ Id = 'scrgb-trace.kdone'; From = 'scrgb-trace:klog'; Kind = 'info'; Pattern = 'retire: DMA_COMPLETED fence ' }
        @{ Id = 'hdr10-trace.ksubmit'; From = 'hdr10-trace:klog'; Kind = 'info'; Pattern = 'ddi: submit fence \d+ context ' }
        @{ Id = 'hdr10-trace.kdone'; From = 'hdr10-trace:klog'; Kind = 'info'; Pattern = 'retire: DMA_COMPLETED fence ' }
        @{ Id = 'scrgb-copysync.ksubmit'; From = 'scrgb-copysync:klog'; Kind = 'info'; Pattern = 'ddi: submit fence \d+ context ' }
        @{ Id = 'scrgb-copysync.kdone'; From = 'scrgb-copysync:klog'; Kind = 'info'; Pattern = 'retire: DMA_COMPLETED fence ' }
        @{ Id = 'scrgb-img3.ksubmit'; From = 'scrgb-img3:klog'; Kind = 'info'; Pattern = 'ddi: submit fence \d+ context ' }
        @{ Id = 'scrgb-img3.kdone'; From = 'scrgb-img3:klog'; Kind = 'info'; Pattern = 'retire: DMA_COMPLETED fence ' }
        @{ Id = 'hdr10-copysync.ksubmit'; From = 'hdr10-copysync:klog'; Kind = 'info'; Pattern = 'ddi: submit fence \d+ context ' }
        @{ Id = 'hdr10-copysync.kdone'; From = 'hdr10-copysync:klog'; Kind = 'info'; Pattern = 'retire: DMA_COMPLETED fence ' }
        # dwm 是缓冲的消费者：同步令牌的信号应由 dwm 读完之后经 ReleaseResource 排在它的上下文上。restore 一步先从 dwm
        # 自己的用户态驱动日志取两个入口的关键行（前 6 行与后 6 行，日志按上限截断时只剩前面的），看 dwm 调没调、交的是哪个上下文。
        @{ Id = 'restore.dwm-sync'; From = 'restore'; Kind = 'info'; Pattern = '^DWMSYNC ' }
        # hdr10-trace 只给 vkswap 打开用户态驱动的详细日志（每个 DDI 入口一行）：按入口名计数，看运行时每帧是否调
        # 同步令牌两个入口（AcquireResource、ReleaseResource）；UMDSEQ 是日志中段的一段入口顺序，留在证据文件里。
        @{ Id = 'hdr10-trace.umd-count'; From = 'hdr10-trace'; Kind = 'info'; Pattern = '^UMDN ' }
        @{ Id = 'restore.topo'; From = 'restore'; Kind = 'match'; Count = 1; Pattern = '^TOPO RESULT mode=restore .*verify=ok' }
      )
    }
    # 只读诊断：不开 vkswap、不动窗口，只建一次桌面复制，看 dwm 会不会因此拆掉并重建设备。
    # 开发板读数：Pixio 4K、HDR 打开时每建一次 DuplicateOutput1，dwm 先建一张 3840x2160 的 FP16 表面，约 75 ms 后
    # 关平面、两个源关可见性、销毁并重建两台设备，约 0.5～0.7 s 后可见性恢复；整段没有 CommitVidPn。
    # hdr-dda 与 sdr-dda 各建一次复制（capprobe 格式表只给 B8G8R8A8，-maxlost 0：第一次失效即停，最多一轮黑屏），
    # 之间关 HDR，作对照。复制之前打开用户态驱动的详细日志开关（dwm 不能设环境变量，用开关文件，进程内每 5 秒复核），
    # 之后从 dwm 的 C:\rock5t\tmp\d3d10umd-<进程号>.log 取这一段的增量：第一处 DestroyDevice 之前 150 行（DWMUMD）
    # 与含失败字样的行（DWMERR）。内核日志数可见性关闭行、dwm 建设备行（admin 0）与提交行。
    # 判据只核前提与复制建成，其余都是 info。
    @{
      Name     = 'dda-reset'
      Minutes  = 2
      Seconds  = 120
      Why      = 'measured 75.0 s on the board for the five console steps (20261207-0543), plus about 20 s for the added route step that reads the HDR target, its GDI name and native mode'
      Screen   = 'The monitor blanks while it switches to its native mode with HDR on, at most once more when each desktop duplication starts, and once for HDR off; no window is opened.'
      Switches = @()
      Steps    = @(
        # 前提：任一 HDMI 口接支持 HDR 的显示器（不写死口号与分辨率）。route 一步从 advcolor 或内核日志认出
        # HDR 目标号，从 display-route.ps1 取它的 GDI 名，从 gpudiag.ps1 ports 取原生分辨率；后面的步骤都用这三个值。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-route.ps1'' *>&1 | Out-String -Stream; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\gpudiag.ps1'' ports 2>&1 | ForEach-Object { "$_" }')
          Capture = @(
            @{ Name = 'hdr_target'; Pattern = '^ADV (?<value>\d+) color2: .*\bhdrSupported=1\b'; Premise = 'An HDR-capable display is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'hdr_target'; Pattern = '^KLOG disp\.vidpn: link info: target (?<value>\d+) caps 0x[0-9a-f]+, .*, hdr yes \('; Premise = 'An HDR-capable display is on an HDMI target: advcolor reports hdrSupported=1 for it, or its kernel log link info line says hdr yes.'; Carry = $true }
            @{ Name = 'hdr_gdi'; Pattern = '^ROUTE target={hdr_target} .* gdi=(?<value>\S+) display=\d+ '; Premise = 'The HDR display has an active display path: display-route.ps1 gives its GDI device name and monitor number.' }
            @{ Name = 'native_w'; Pattern = '^\s*port {hdr_target}\s+.*; preferred (?<value>\d+)x\d+@\d+,'; Premise = 'gpudiag ports reports a preferred (native) mode for the HDR target.' }
            @{ Name = 'native_h'; Pattern = '^\s*port {hdr_target}\s+.*; preferred \d+x(?<value>\d+)@\d+,'; Premise = 'gpudiag ports reports a preferred (native) mode for the HDR target.' }
          ) }
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $null = New-Item -ItemType Directory -Force $d; Stop-Process -Name vkswap, capprobe -Force -ErrorAction SilentlyContinue; if (-not (Test-Path -LiteralPath "$d\topo.json")) { & ''{pkg}\display-topo.ps1'' -Mode save -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() } } else { ''TOPO keep the saved file from an earlier run'' }; $g = ''{hdr_gdi}''; ''G0 '' + $g; & ''{pkg}\display-mode.ps1'' -Display $g -Width {native_w} -Height {native_h} -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(RESULT|ERROR)'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; & ''{pkg}\advcolor.ps1'' -Set on -Target {hdr_target} *>&1 | Out-String -Stream | Select-String -Pattern ''activeColorMode|^RESULT'' | ForEach-Object { ''ADV '' + $_.Line.Trim() }; Start-Sleep -Seconds 3') }
        @{ Name = 'hdr-dda'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; Stop-Process -Name capprobe -Force -ErrorAction SilentlyContinue; $v = ''C:\rock5t\tmp\rk_umd_verbose.txt''; if (-not (Test-Path -LiteralPath $v)) { $null = New-Item -ItemType File -Path $v; Set-Content -LiteralPath "$d\verbose-made.txt" -Value 1; Start-Sleep -Seconds 6 }; Add-Type -AssemblyName System.Windows.Forms; $n = 1 + [array]::IndexOf(@([System.Windows.Forms.Screen]::AllScreens | ForEach-Object DeviceName), $g); ''DDA display '' + $n + '' '' + $g; $s = (Get-Process -Id $PID).SessionId; $w = Get-Process -Name dwm | Where-Object SessionId -eq $s | Select-Object -First 1; $u = ''C:\rock5t\tmp\d3d10umd-'' + $w.Id + ''.log''; $a = 0; if (Test-Path -LiteralPath $u) { $a = (Get-Item -LiteralPath $u).Length }; & ''{stage}\arm64\capprobe.exe'' -method dda -display $n -expect none -minframes 0 -seconds 5 -every 100 -maxlost 0; Start-Sleep -Seconds 2; $x = Get-Process -Name dwm | Where-Object SessionId -eq $s | Select-Object -First 1; ''DWM pid '' + $w.Id + '' -> '' + $x.Id + '' log '' + $u + '' from byte '' + $a; if (Test-Path -LiteralPath $u) { $f = [IO.File]::Open($u, ''Open'', ''Read'', ''ReadWrite''); $f.Position = $a; $r = New-Object IO.StreamReader($f); $t = $r.ReadToEnd(); $r.Dispose(); $l = @($t -split "`r?`n" | Where-Object { $_ -ne '''' }); $k = -1; for ($j = 0; $j -lt $l.Count; $j++) { if ($l[$j] -match ''DestroyDevice'') { $k = $j; break } }; ''DWM new lines '' + $l.Count + '' first DestroyDevice at '' + $k; if ($l.Count) { $lo = 0; $hi = [Math]::Min($l.Count, 150) - 1; if ($k -ge 0) { $lo = [Math]::Max(0, $k - 150); $hi = $k }; $l[$lo..$hi] | ForEach-Object { ''DWMUMD '' + $_ } }; $l | Select-String -Pattern ''fail|reject|unsupported|invalid|removed|E_OUTOFMEMORY|SetError'' | Select-Object -First 40 | ForEach-Object { ''DWMERR '' + $_.Line } } else { ''DWM no log '' + $u }') }
        @{ Name = 'hdr-off'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Stop-Process -Name capprobe -Force -ErrorAction SilentlyContinue; & ''{pkg}\advcolor.ps1'' -Set off -Target {hdr_target} *>&1 | Out-String -Stream | Select-String -Pattern ''activeColorMode|^RESULT'' | ForEach-Object { ''ADV-OFF '' + $_.Line.Trim() }; Start-Sleep -Seconds 3') }
        @{ Name = 'sdr-dda'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true; Upload = 'arm64\capprobe.exe'
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; $g = ''{hdr_gdi}''; Stop-Process -Name capprobe -Force -ErrorAction SilentlyContinue; $v = ''C:\rock5t\tmp\rk_umd_verbose.txt''; if (-not (Test-Path -LiteralPath $v)) { $null = New-Item -ItemType File -Path $v; Set-Content -LiteralPath "$d\verbose-made.txt" -Value 1; Start-Sleep -Seconds 6 }; Add-Type -AssemblyName System.Windows.Forms; $n = 1 + [array]::IndexOf(@([System.Windows.Forms.Screen]::AllScreens | ForEach-Object DeviceName), $g); ''DDA display '' + $n + '' '' + $g; $s = (Get-Process -Id $PID).SessionId; $w = Get-Process -Name dwm | Where-Object SessionId -eq $s | Select-Object -First 1; $u = ''C:\rock5t\tmp\d3d10umd-'' + $w.Id + ''.log''; $a = 0; if (Test-Path -LiteralPath $u) { $a = (Get-Item -LiteralPath $u).Length }; & ''{stage}\arm64\capprobe.exe'' -method dda -display $n -expect none -minframes 0 -seconds 5 -every 100 -maxlost 0; Start-Sleep -Seconds 2; $x = Get-Process -Name dwm | Where-Object SessionId -eq $s | Select-Object -First 1; ''DWM pid '' + $w.Id + '' -> '' + $x.Id + '' log '' + $u + '' from byte '' + $a; if (Test-Path -LiteralPath $u) { $f = [IO.File]::Open($u, ''Open'', ''Read'', ''ReadWrite''); $f.Position = $a; $r = New-Object IO.StreamReader($f); $t = $r.ReadToEnd(); $r.Dispose(); $l = @($t -split "`r?`n" | Where-Object { $_ -ne '''' }); $k = -1; for ($j = 0; $j -lt $l.Count; $j++) { if ($l[$j] -match ''DestroyDevice'') { $k = $j; break } }; ''DWM new lines '' + $l.Count + '' first DestroyDevice at '' + $k; if ($l.Count) { $lo = 0; $hi = [Math]::Min($l.Count, 150) - 1; if ($k -ge 0) { $lo = [Math]::Max(0, $k - 150); $hi = $k }; $l[$lo..$hi] | ForEach-Object { ''DWMUMD '' + $_ } }; $l | Select-String -Pattern ''fail|reject|unsupported|invalid|removed|E_OUTOFMEMORY|SetError'' | Select-Object -First 40 | ForEach-Object { ''DWMERR '' + $_.Line } } else { ''DWM no log '' + $u }') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vkhdr''; Stop-Process -Name vkswap, capprobe -Force -ErrorAction SilentlyContinue; if (Test-Path -LiteralPath "$d\verbose-made.txt") { Remove-Item -LiteralPath ''C:\rock5t\tmp\rk_umd_verbose.txt'', "$d\verbose-made.txt" -ErrorAction SilentlyContinue; ''VERBOSE switch file removed'' }; & ''{pkg}\advcolor.ps1'' -Set off -Target {hdr_target} *>&1 | Out-String -Stream | Select-String -Pattern ''activeColorMode|^RESULT'' | ForEach-Object { ''ADV-OFF '' + $_.Line.Trim() }; $t = & ''{pkg}\display-topo.ps1'' -Mode restore -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() }; $t; if (($t | Out-String) -match ''verify=ok'') { Remove-Item -LiteralPath "$d\topo.json" } else { ''TOPO the saved file is kept for the next run'' }') }
      )
      Checks   = @(
        @{ Id = 'setup.g0'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^G0 \\\\\.\\DISPLAY\d+$' }
        @{ Id = 'setup.hdr'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^ADV color2: .*activeColorMode=HDR\(2\)' }
        # 复制建在目标 0 那块 3840x2160 的显示器上，第一次 DuplicateOutput1 成功。
        @{ Id = 'hdr-dda.monitor'; From = 'hdr-dda'; Kind = 'match'; Count = 1; Pattern = '^\s+capprobe mode method=dda monitor\[\d\] {native_w}x{native_h} ' }
        @{ Id = 'hdr-dda.session'; From = 'hdr-dda'; Kind = 'match'; Count = 1; Pattern = '^\s+capprobe dda session via IDXGIOutput5::DuplicateOutput1 hr=0x00000000$' }
        # 读数：TEST 行的 lost（1 = 建成之后失效过）、dwm 进程号前后（变了即 dwm 重启而非设备重建）、日志增量。
        @{ Id = 'hdr-dda.reading'; From = 'hdr-dda'; Kind = 'info'; Pattern = '^(TEST cap_dda|DWM (pid|new lines|no log)) ' }
        @{ Id = 'hdr-dda.umd-error'; From = 'hdr-dda'; Kind = 'info'; Pattern = '^DWMERR ' }
        @{ Id = 'hdr-dda.umd'; From = 'hdr-dda'; Kind = 'info'; Pattern = '^DWMUMD ' }
        @{ Id = 'hdr-dda.hidden'; From = 'hdr-dda:klog'; Kind = 'info'; Pattern = 'disp\.vidpn: visibility: source \d+ -> visible 0 ' }
        @{ Id = 'hdr-dda.dwm-device'; From = 'hdr-dda:klog'; Kind = 'info'; Pattern = 'I ddi: create device .*, admin 0, ' }
        @{ Id = 'hdr-dda.commit'; From = 'hdr-dda:klog'; Kind = 'info'; Pattern = 'disp\.vidpn: commit: source \d+ ' }
        @{ Id = 'hdr-off.sdr'; From = 'hdr-off'; Kind = 'match'; Count = 1; Pattern = '^ADV-OFF color2: .*activeColorMode=SDR\(0\)' }
        @{ Id = 'sdr-dda.monitor'; From = 'sdr-dda'; Kind = 'match'; Count = 1; Pattern = '^\s+capprobe mode method=dda monitor\[\d\] {native_w}x{native_h} ' }
        @{ Id = 'sdr-dda.session'; From = 'sdr-dda'; Kind = 'match'; Count = 1; Pattern = '^\s+capprobe dda session via IDXGIOutput5::DuplicateOutput1 hr=0x00000000$' }
        @{ Id = 'sdr-dda.reading'; From = 'sdr-dda'; Kind = 'info'; Pattern = '^(TEST cap_dda|DWM (pid|new lines|no log)) ' }
        @{ Id = 'sdr-dda.umd-error'; From = 'sdr-dda'; Kind = 'info'; Pattern = '^DWMERR ' }
        @{ Id = 'sdr-dda.umd'; From = 'sdr-dda'; Kind = 'info'; Pattern = '^DWMUMD ' }
        @{ Id = 'sdr-dda.hidden'; From = 'sdr-dda:klog'; Kind = 'info'; Pattern = 'disp\.vidpn: visibility: source \d+ -> visible 0 ' }
        @{ Id = 'sdr-dda.dwm-device'; From = 'sdr-dda:klog'; Kind = 'info'; Pattern = 'I ddi: create device .*, admin 0, ' }
        @{ Id = 'sdr-dda.commit'; From = 'sdr-dda:klog'; Kind = 'info'; Pattern = 'disp\.vidpn: commit: source \d+ ' }
        @{ Id = 'restore.topo'; From = 'restore'; Kind = 'match'; Count = 1; Pattern = '^TOPO RESULT mode=restore .*verify=ok' }
      )
    }
  )
}
