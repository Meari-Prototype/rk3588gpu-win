# 硬件呈现的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 四条前提：驱动包已安装；控制台会话已登录；第一个口的桌面上是 1920x1080@60 的单屏；窗口在会话 1 里呈现。
# path、concurrency、twowin-lock 与 resize 四个切片的窗口都用 vkswap 的深灰底加一个 48x48 灰块，按慢速画面记；
# resize 的窗口中途缩小一次；twowin-lock 是同一进程里并排的两个窗口。
# cts-wsi 的 CTS 交换链用例整组在 paint-screen.ps1 的静止深灰（202020）全屏置顶盖板下运行，屏上只有盖板出现与撤去，
# 按慢速画面记，无人值守运行。
@{
  Schema  = 2
  Module  = 'VK-WSI-HWP'
  Title   = 'Hardware present: the D3D11 shared-texture path presents, falls back to software, and passes the swapchain CTS cases in session 1'
  Minutes = 10
  # 各个切片自己的画面写在切片里；interop 不建窗口。
  Visible = 'none'
  # 同目录 README.md 的“代码位置”表：本模块自己的三个文件，另加公共层的 wsi_common.c（它建交换链图像、
  # 调导入回调，改动时同样要重跑），以及呈现等待的纯函数头 wsi_common_win32_pwait.h（它定合成链的限流，
  # 改它会改变每帧路径在取锁之前的限速）。d3d10umd 的合成交换链交帧归 D3D 用户态驱动几个模块，不在这里列。
  # 另加 cts-wsi 的盖板脚本 paint-screen.ps1（出包时放进驱动包根目录，切片取 {pkg} 里的一份）。
  Paths   = @(
    'mesa/src/vulkan/wsi/wsi_common.h'
    'mesa/src/vulkan/wsi/wsi_common_private.h'
    'mesa/src/vulkan/wsi/wsi_common_win32.cpp'
    'mesa/src/vulkan/wsi/wsi_common_win32_pwait.h'
    'mesa/src/vulkan/wsi/wsi_common.c'
    'mesa/src/panfrost/vulkan/panvk_wsi.c'
    'tools/board/paint-screen.ps1'
  )
  Slices  = @(
    # testing.md“开发板测试”第 1～5 与第 7 步：硬件路线跑 1800 帧、强制软件路线跑一遍，两类日志都要干净。
    # 判据与 testing.md 的步骤一一对应：
    #   第 1 步：RESULT pass exit=0；STATS 的 mode=FIFO d3d11=yes dcomp=yes。
    #   第 2 步：设备级选路一行 present path d3d11, reason: none, session 1。
    #   第 3 步：导入成功一行；没有 vkAllocateMemory import rejected；没有链级退回软件路线。
    #   第 4 步：MESA_VK_WSI_DEBUG=sw 的设备级选路一行；STATS 的 d3d11=no dcomp=no；RESULT pass exit=0。
    #   第 5 步：没有 Assertion failed 与两个 D3DKMT 地址入口的失败行；两次运行的内核日志没有 E 行、页错误与超时恢复。
    #   第 7 步：60 Hz 输出上帧率不低于 55（板上实测 59.39～59.89 帧/秒）；每帧 CPU 时间硬件路线小于门槛
    #           （现在是 2.0 ms，待按板上实测重定，见下面 hw.cpu 的 Source），软件路线不低于
    #           硬件路线加 0.5 ms（两条 STATS 的 cpu_per_frame_ms 各经一步的 Capture 取到，判据按差值判，见
    #           下面 sw.cpu 的 Source；不再用硬编码下限，软件路径变快不会被判红）。
    @{
      Name    = 'path'
      Minutes = 4
      Seconds = 140
      Why     = 'measured on the board: 122.0 s in all; the two console steps render 1800 frames each, hw 30.2 s and sw 27.6 s (STATS wall_ms), the rest is the session 1 hand-off and the two kernel log reads, plus about 5 s for the added route step that reads the desktop mode'
      Visible = 'slow'
      Screen  = 'A dark grey window at the screen''s current mode with a 48x48 grey block panning left and right; the software run shows the same picture.'
      Needs   = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (vkswap shows a window in session 1)' }
      )
      # hw.cpu 的门槛判定要一个数：从 hw 那一行的 STATS 里取每帧 CPU 时间（命名组 cpu）。
      # 门槛只有一个数（见 hw.cpu 的 Max），变量经 ForEach 传进去。
      Extract = @(
        @{ Name = 'hwcpu'; From = 'hw'
          # 小数位可选：历史读数里出现过整数（例如 cpu_per_frame_ms=2），只认带小数点的
          # 正则会把那种行判成取不到（INVALID）。
          Pattern = '^STATS .* cpu_per_frame_ms=(?<cpu>[0-9]+(?:\.[0-9]+)?) ' }
      )
      Steps   = @(
        # 窗口取桌面当前模式：route 一步只读地查到该显示器的模式，hw/sw 用它的宽高建窗口（不写死分辨率）。
        @{ Name = 'route'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream')
          Capture = @(
            @{ Name = 'dpy_w'; Pattern = '^RESULT action=query .*mode=(?<value>\d+)x\d+@' }
            @{ Name = 'dpy_h'; Pattern = '^RESULT action=query .*mode=\d+x(?<value>\d+)@' }
          ) }
        @{ Name = 'hw'; Session = 'console'; Exe = '{pkg}\vulkan\vkswap.exe'
          Args = @('-show', '-frames', '1800', '-size', '{dpy_w}x{dpy_h}'); TimeoutSec = 600; KernelLog = $true
          # 每帧 CPU 时间（ms）：sw.cpu 的判据按它与软件路线那一行的差判，所以两边各取一个切片级变量。
          Capture = @(
            @{ Name = 'hw_cpu'; Pattern = '^STATS .* cpu_per_frame_ms=(?<value>[0-9]+(?:\.[0-9]+)?)' }
          ) }
        @{ Name = 'sw'; Session = 'console'; Exe = '{pkg}\vulkan\vkswap.exe'
          Args = @('-show', '-frames', '1800', '-size', '{dpy_w}x{dpy_h}'); Env = @{ MESA_VK_WSI_DEBUG = 'sw' }
          TimeoutSec = 600; KernelLog = $true
          Capture = @(
            @{ Name = 'sw_cpu'; Pattern = '^STATS .* cpu_per_frame_ms=(?<value>[0-9]+(?:\.[0-9]+)?)' }
          ) }
      )
      Checks  = @(
        @{ Id = 'hw.route'; From = 'hw'; Kind = 'match'; Count = 1
          Pattern = '^wsi: device: present path d3d11, reason: none, step result 0x00000000, session 1 ' }
        @{ Id = 'hw.import'; From = 'hw'; Kind = 'match'
          Pattern = '^MESA: info: OpenResourceFromNtHandle: imported [0-9]+x[0-9]+ pitch [0-9]+ size [0-9]+ format 87 ' }
        @{ Id = 'hw.noreject'; From = 'hw'; Kind = 'absent'; Pattern = 'vkAllocateMemory import rejected' }
        @{ Id = 'hw.nosoftware'; From = 'hw'; Kind = 'absent'; Pattern = '^wsi: swapchain: present path software, ' }
        @{ Id = 'hw.result'; From = 'hw'; Kind = 'match'; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'hw.stats'; From = 'hw'; Kind = 'match'
          Pattern = '^STATS .* mode=FIFO size=[0-9]+x[0-9]+ d3d11=yes dcomp=yes$' }
        @{ Id = 'hw.fps'; From = 'hw'; Kind = 'match'; Pattern = '^STATS .* fps=(5[5-9]\.|6[0-9]\.)' }
        # 每帧 CPU 时间的门槛：一个数，写在 Max 里，读一次就进结果行。
        # 2.0 ms 取自 10-25/11-25 那两代读数（0.530 与 1.250 ms），是暂定值：那时 vblank 等待记在 Present1 里
        # （d3b16539d 之前 present_avg_ms 一直是 16.05 ms 一档），今天那次等待已经挪到取图像，口径不完全可比。
        # 重定时同包连跑 3 次，取 ceil0.1( max(1.15 x 三次最大值, 三次最大值 + 三次极差) )；
        # 两个取较大者：2026-12-15 之前同类读数的极差已达最小值的 70%（2.274～3.863 ms），只用 15% 会贴脸。
        @{ Id = 'hw.cpu'; Kind = 'value'; ForEach = 'hwcpu'; Value = '{cpu}'; Max = '2.0'
          Source = 'threshold 2.0 ms is provisional: it is the 10-25 and 11-25 reading (0.530 and 1.250 ms) taken before d3b16539d moved the vblank wait out of Present1, so it is not fully comparable with today; when re-deriving it, take three runs in one package and use ceil0.1(max(1.15 x the largest, the largest + their range))' }
        @{ Id = 'hw.log'; From = 'hw'; Kind = 'absent'
          Pattern = '(Assertion failed|D3DKMTMapGpuVirtualAddress failed|D3DKMTFreeGpuVirtualAddress failed)' }
        @{ Id = 'hw.klog'; From = 'hw:klog'; Kind = 'klog-clean' }
        @{ Id = 'sw.route'; From = 'sw'; Kind = 'match'; Count = 1
          Pattern = '^wsi: device: present path software, reason: MESA_VK_WSI_DEBUG=sw forces the software path, step result 0x00000000, session 1 ' }
        @{ Id = 'sw.noreject'; From = 'sw'; Kind = 'absent'; Pattern = 'vkAllocateMemory import rejected' }
        @{ Id = 'sw.result'; From = 'sw'; Kind = 'match'; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'sw.stats'; From = 'sw'; Kind = 'match'; Pattern = '^STATS .* d3d11=no dcomp=no$' }
        # 软件读回路径（MESA_VK_WSI_DEBUG=sw）的每帧 CPU 时间判据：不低于硬件路线的每帧 CPU 时间加 0.5 ms。
        # 两条读数是同一片里相邻两笔 vkswap 的 STATS 行，各由上面一步的 Capture 取成切片级变量（{hw_cpu}、
        # {sw_cpu}），这里只判它们的差，不再写硬编码下限——软件路径被正面提速到 4 ms 以下时旧判据会判红
        # （20261216-1521 实测 path/sw 3.273 ms、fps 146.86；旧判据是 >= 4.0）。
        # 0.5 ms 的门槛取自同批硬件路线的读数：分段计时探针三次 1.806 / 1.762 / 2.179 ms（各次的
        # STATS 行），三次极差 0.417 ms；软件那一次按 3.273 ms 算差 1.094 ms，比门槛高 0.594 ms。判据原意是
        # "软件读回的 CPU 开销还在场"：读回退化成没有时两条路线的差会缩到噪声以内。
        @{ Id = 'sw.cpu'; Kind = 'value'; Value = '{sw_cpu} - {hw_cpu}'; Min = '0.5'
          Source = '0.5 ms from the same batch: hardware runs 1.806/1.762/2.179 ms (range 0.417 ms) against the software run 3.273 ms in path/sw.txt of the same package, so the measured gap is 1.094 ms; the check keeps the software read-back cost visible without pinning an absolute floor that a faster software path would trip' }
        @{ Id = 'sw.log'; From = 'sw'; Kind = 'absent'
          Pattern = '(Assertion failed|D3DKMTMapGpuVirtualAddress failed|D3DKMTFreeGpuVirtualAddress failed)' }
        @{ Id = 'sw.klog'; From = 'sw:klog'; Kind = 'klog-clean' }
      )
    }
    # testing.md“开发板测试”第 6 步：会话 0 的 vkinterop。五项 TEST 行全 PASS，末行 RESULT 的 pass=5 fail=0 exit=0
    # 与 tiling=linear；tiling=linear 是本项目驱动的预期布局（见图形测试程序的 vkinterop 一节）。
    # 程序不在驱动包里，经 Upload 取电脑上 mesa\tests\out\arm64\vkinterop.exe 的一份。
    @{
      Name    = 'interop'
      Minutes = 2
      Seconds = 15
      Visible = 'none'
      Steps   = @(
        @{ Name = 'interop'; Session = 'service'; Upload = 'arm64\vkinterop.exe'
          Exe = '{stage}\arm64\vkinterop.exe'; TimeoutSec = 180; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'shared'; From = 'interop'; Kind = 'match'; Pattern = '^TEST d3d11_shared\s+PASS$' }
        @{ Id = 'vkdev'; From = 'interop'; Kind = 'match'; Pattern = '^TEST vk_device\s+PASS$' }
        @{ Id = 'import'; From = 'interop'; Kind = 'match'; Pattern = '^TEST vk_import\s+PASS$' }
        @{ Id = 'd2v'; From = 'interop'; Kind = 'match'; Pattern = '^TEST d3d11_to_vk\s+PASS$' }
        @{ Id = 'v2d'; From = 'interop'; Kind = 'match'; Pattern = '^TEST vk_to_d3d11\s+PASS$' }
        @{ Id = 'result'; From = 'interop'; Kind = 'match'; Pattern = '^RESULT pass=5 fail=0 exit=0 .* tiling=linear$' }
        @{ Id = 'klog'; From = 'interop:klog'; Kind = 'klog-clean' }
      )
    }
    # testing.md“开发板测试”第 8 步：多窗口并发呈现。开发板上没有 vkcube（验证记录写明），按验证记录的做法
    # 用两个并发的 vkswap -show 各跑 3600 帧代替，窗口约 140 秒。vkswap 经 Upload 取电脑上 mesa\tests\out\arm64
    # 的一份，两个进程都运行 {stage} 里的这一份。判据是没有以 VK_ERROR_DEVICE_LOST 退出、
    # 没有 the D3D11 device is removed、内核日志没有引擎复位与页错误；still pending 一行表示拷贝排在长作业后，
    # 只记录。两个进程的 RESULT 行按行匹配（输出是多行拼接的字符串），缺 RESULT 时打印 -RESULT missing count=0。
    # 长时间计算一项要 llama-bench 与模型，它们不在驱动包里，本切片不跑，见 testing.md 的“开发板判据”。
    @{
      Name    = 'concurrency'
      Minutes = 5
      Seconds = 95
      Why     = 'measured on the board: 83.3 s for the one console step that runs two vkswap windows side by side and waits for both, plus its kernel log read'
      Visible = 'slow'
      Screen  = 'Two small dark grey windows, each with a 48x48 grey block panning left and right.'
      Needs   = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (both vkswap windows run in session 1)' }
      )
      Steps   = @(
        @{ Name = 'two'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Upload = 'arm64\vkswap.exe'
          Args = @('-NoProfile', '-Command',
            '$d = ''C:\rock5t\tmp\vkwsi''; New-Item -ItemType Directory -Force $d | Out-Null; Stop-Process -Name vkswap -Force -ErrorAction SilentlyContinue; $a = Start-Process -FilePath ''{stage}\arm64\vkswap.exe'' -ArgumentList ''-show'',''-frames'', ''3600'' -RedirectStandardOutput "$d\a.out" -RedirectStandardError "$d\a.err" -PassThru; $b = Start-Process -FilePath ''{stage}\arm64\vkswap.exe'' -ArgumentList ''-show'',''-frames'', ''3600'' -RedirectStandardOutput "$d\b.out" -RedirectStandardError "$d\b.err" -PassThru; $a | Wait-Process -Timeout 240 -ErrorAction SilentlyContinue; if (-not $a.HasExited) { Stop-Process -Id $a.Id -Force -ErrorAction SilentlyContinue; $a.WaitForExit() }; $b | Wait-Process -Timeout 240 -ErrorAction SilentlyContinue; if (-not $b.HasExited) { Stop-Process -Id $b.Id -Force -ErrorAction SilentlyContinue; $b.WaitForExit() }; ''A-EXIT '' + $a.ExitCode; ''B-EXIT '' + $b.ExitCode; foreach ($n in ''a'', ''b'') { $t = (Get-Content -LiteralPath "$d\$n.err", "$d\$n.out" -ErrorAction SilentlyContinue) -join "`n"; if ($t -match ''VK_ERROR_DEVICE_LOST'') { $n + ''-LOST yes'' } else { $n + ''-LOST no'' }; if ($t -match ''the D3D11 device is removed'') { $n + ''-REMOVED yes'' } else { $n + ''-REMOVED no'' }; if ($t -match ''still pending, waiting until it completes or the device is removed'') { $n + ''-PENDING yes'' } else { $n + ''-PENDING no'' }; $hits = @($t -split "`n" | Where-Object { $_ -match ''^RESULT pass exit=0$'' }); if ($hits.Count -ge 1) { $n + ''-RESULT pass'' } else { $n + ''-RESULT missing count='' + $hits.Count } }') }
      )
      Checks  = @(
        @{ Id = 'a.exit'; From = 'two'; Kind = 'match'; Pattern = '^A-EXIT 0$' }
        @{ Id = 'b.exit'; From = 'two'; Kind = 'match'; Pattern = '^B-EXIT 0$' }
        @{ Id = 'a.result'; From = 'two'; Kind = 'match'; Pattern = '^a-RESULT pass$' }
        @{ Id = 'b.result'; From = 'two'; Kind = 'match'; Pattern = '^b-RESULT pass$' }
        @{ Id = 'a.lost'; From = 'two'; Kind = 'match'; Pattern = '^a-LOST no$' }
        @{ Id = 'b.lost'; From = 'two'; Kind = 'match'; Pattern = '^b-LOST no$' }
        @{ Id = 'a.removed'; From = 'two'; Kind = 'match'; Pattern = '^a-REMOVED no$' }
        @{ Id = 'b.removed'; From = 'two'; Kind = 'match'; Pattern = '^b-REMOVED no$' }
        @{ Id = 'a.pending'; From = 'two'; Kind = 'info'; Pattern = '^a-PENDING yes$' }
        @{ Id = 'b.pending'; From = 'two'; Kind = 'info'; Pattern = '^b-PENDING yes$' }
        @{ Id = 'klog'; From = 'two:klog'; Kind = 'klog-clean' }
      )
    }
    # testing.md“开发板测试”第 8 步的同进程一半：一个进程两个窗口、两条线程各自呈现，量共用即时上下文的锁等待。
    # - 为什么用 vkswap -twowin：同一进程的两条合成链共用设备级那一份即时上下文与它的锁（wsi_win32_d3d11_ctx）；
    #   concurrency 切片起的是两个进程，各有自己的 D3D11 设备，不共用这把锁，量不出锁里的等待。
    # - 为什么 -images 4：取图像先等这张图像上一次的拷贝完成，图像数不超过 3 时节奏先卡在取图像上，DXGI 的
    #   缺省最大帧延迟 3 不一定填满；图像数为 4 时应用能领先 4 帧，先碰到 DXGI 的 3 帧上限，不限流的链 Present1
    #   会在锁里阻塞。合成链都带帧延迟等待对象、在取锁之前限流之后，锁里只剩不阻塞的单次调用。
    # - 为什么读 lock 段：每帧两次取锁（拷贝那一次与 Present1 那一次）的等待都记在 MESA_VK_WSI_DEBUG=t450 的
    #   lock 一段；每条链销毁时各打一行 X-T450 pres=lock at=destroy，两条链共两行（Min = 2）。直方图每格 50 us、
    #   覆盖 0～16 ms，落进溢出格时 p99 报实测最大值。
    # - 画面同 concurrency：两个并排的深灰窗口各有一个 48x48 慢速平移灰块，整轮不消失，按 docs/testing/display-safety.md
    #   记慢速画面，不新增任何换色或闪动。
    @{
      Name    = 'twowin-lock'
      Minutes = 2
      Seconds = 100
      Why     = 'estimate before the first board run: about 30 s to start vkswap and build the two swapchains (each vkswap process in VK-WSI-SWAP:latest-ready takes about 30 s), 1800 frames per thread at 60 Hz is 30 s, the session 1 hand-off about 7 s and the kernel log read about 7 s; replace with the measured time after the first run'
      Visible = 'slow'
      Screen  = 'Two dark grey windows side by side, each with a 48x48 grey block panning left and right.'
      Needs   = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (vkswap shows both windows in session 1)' }
      )
      # 两条链各一行销毁时的 lock 分布；two.lock 对每一行判 p99。
      Extract = @(
        @{ Name = 'lock'; From = 'two'; Min = 2
          Pattern = '^X-T450 pres=lock at=destroy avg_us=(?<avg>[0-9.]+) p50_us=(?<p50>[0-9]+) p99_us=(?<p99>[0-9]+) max_us=(?<max>[0-9]+) ' }
      )
      Steps   = @(
        @{ Name = 'two'; Session = 'console'; Exe = '{pkg}\vulkan\vkswap.exe'
          Args = @('-twowin', '-images', '4', '-frames', '1800'); Env = @{ MESA_VK_WSI_DEBUG = 't450' }
          TimeoutSec = 300; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'two.result'; From = 'two'; Kind = 'match'
          Pattern = '^RESULT twowin windows=2 threads=2 frames=1800 failures=0 exit=0$' }
        @{ Id = 'two.route'; From = 'two'; Kind = 'match'; Count = 1
          Pattern = '^wsi: device: present path d3d11, reason: none, step result 0x00000000, session 1 ' }
        @{ Id = 'two.nosoftware'; From = 'two'; Kind = 'absent'; Pattern = '^wsi: swapchain: present path software, ' }
        # 两条链都带着帧延迟等待对象建成（没有退回不带标志的链），限流也没有因 2 s 没有进展而放行。
        @{ Id = 'two.waitable'; From = 'two'; Kind = 'absent'
          Pattern = 'rebuilding the composition swapchain without the frame latency waitable object' }
        @{ Id = 'two.nothrottlestall'; From = 'two'; Kind = 'absent'
          Pattern = 'the throttle released frames after 2 s without progress' }
        # 锁等待的门槛：每条链 lock 段的 p99 不超过 2000 us。暂定值，第一次上板的改前、改后两组读数回来后重定。
        @{ Id = 'two.lock'; Kind = 'value'; ForEach = 'lock'; Value = '{p99}'; Max = '2000'
          Source = 'provisional: 2 ms is one eighth of a 16.7 ms refresh at 60 Hz; before the throttle covered these chains, Present1 could block in the lock for about one refresh, so the other window''s lock wait p99 is expected near 16 ms (the histogram''s overflow bucket reports the measured maximum); after it, the lock only covers single non-blocking calls (CopyResource, Signal, Present1, GetData). Re-derive from the before and after readings of the first board run' }
        @{ Id = 'two.lockinfo'; From = 'two'; Kind = 'info'; Pattern = '^X-T450 pres=lock at=destroy ' }
        @{ Id = 'two.present1'; From = 'two'; Kind = 'info'; Pattern = '^X-T450 pres=present1 at=destroy ' }
        @{ Id = 'two.log'; From = 'two'; Kind = 'absent'
          Pattern = '(Assertion failed|D3DKMTMapGpuVirtualAddress failed|D3DKMTFreeGpuVirtualAddress failed)' }
        @{ Id = 'two.klog'; From = 'two:klog'; Kind = 'klog-clean' }
      )
    }
    # 会话 1 的 WSI 一致性测试。注册表写整体审查改了 WSI 呈现的锁之后要重跑它；注册表的中模块文档把它写成
    # “会话 1 的 WSI 一致性测试”。用例范围取 CTS 的 dEQP-VK.wsi.win32.swapchain.* 整组（不从 vk-default 跑整套），
    # 组文件是 CTS 产物目录的 vk-default\wsi.txt；本地与板上的产物里这一组都是 52 条。
    # 会话 1 里成交替链走硬件路线，组证据要有一条 swapchain 的 present path d3d11, reason: none，证明这一遍测的是硬件路线，
    # 不是退回软件路线后的结果。
    # 期望：组里没有 Fail、Crash、Timeout、ResourceError、InternalError 与 DeviceLost；会话 0 的同一组里此前失败的
    # 六条（render.10swapchains、render.2swapchains2、render.device_group 与 private_data.min_image_count、
    # image_format、composite_alpha）在会话 1 里同样要 Pass（判法与 session-display 的 testing.md 相同）。
    # 画面：整组在盖板下运行，无人值守（testing.md“开发板判据”的 cts-wsi 一条）。盖板与 VID-TEST-APPS:apps、
    # VID-REG-AV1:edge-av1web 同一套（vid-apps.ps1 的 Start-VidAppCover 与 Stop-VidAppTask）：驱动包根目录的
    # paint-screen.ps1 -Screen primary -Color 202020 -ReadyFile，在主屏开静止的深灰全屏置顶窗口（第一次显示就是深灰），
    # 等它写出 ReadyFile（最多 30 秒，打印 COVER-SHOWN）才运行 CTS；等不到时结束盖板进程、不运行 CTS，打印
    # CTS-WSI-COVER-FAIL 与原因。CTS 结束、残留的 deqp-vk 进程结束之后停 1 秒再结束盖板进程（打印 COVER-REMOVED）；
    # 盖板在这之前自己退出时打印 COVER-ENDED-EARLY，cover.removed 判 FAIL。与先例只差起法：先例的运行器在会话 0，
    # 要经一次性交互计划任务把盖板转进会话 1；这一步本身在会话 1，直接 Start-Process -NoNewWindow 起盖板，盖板进程与
    # 本步骤共用控制台，不另出控制台窗口。盖板的时限与步骤时限同为 3600 秒、晚于步骤起点开始：步骤到时，运行器结束
    # 整棵进程树（含盖板与 deqp-vk）。
    # 盖板下用例的语义不变（CTS 源码取 VK-GL-CTS 的标签 vulkan-cts-1.4.4.2，与板上产物 build-info.txt 的
    # 提交相同）：
    # - 用例窗口从不显示：win32 窗口以 WS_CLIPCHILDREN | WS_POPUP 建、不带 WS_VISIBLE
    #   [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/platform/win32/tcuWin32Window.cpp:64-65]，只有 setVisible 与 setMinimized
    #   调 ShowWindow [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/platform/win32/tcuWin32Window.cpp:95-99,125-129]；
    #   vktWsiSwapchainTests.cpp 整份没有调用 setVisible、setForeground、setMinimized，窗口只经 createSurface 取句柄。
    #   调 setVisible 与 setForeground 的是全屏独占与 maintenance1 两组
    #   [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/wsi/vktWsiFullScreenExclusiveTests.cpp:317-322]
    #   [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/wsi/vktWsiMaintenance1Tests.cpp:349-352]，不在这
    #   52 条里。窗口隐藏、不在前台、没有全屏独占，有没有盖板都一样。
    # - 没有用例依赖窗口可见：win32 的链尺寸取 currentExtent
    #   [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkWsiUtil.cpp:120-123]
    #   [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/wsi/vktWsiSwapchainTests.cpp:1164-1165]，本项目的
    #   Mesa 在 wsi_win32_surface_get_capabilities 里按 GetClientRect 报它，与 Z 序、遮挡无关；modify.resize 在 win32 上
    #   不生成 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/wsi/vktWsiSwapchainTests.cpp:2764]。
    #   隐藏或被遮住的窗口呈现时 DXGI 回 DXGI_STATUS_OCCLUDED，Mesa 的 wsi_win32_present_result_for_hr（wsi_common.h）
    #   按成功返回；Mesa 的 WSI 不调 ShowWindow、SetWindowPos。
    # - 因此判据不放宽：六项硬失败一条都不许有，六条点名用例照旧判 Pass。
    # 屏上：经常驻代理时没有控制台窗口（lc-agent-run.ps1 的 ensure 以 -WindowStyle Hidden 起代理；步骤、盖板与
    # run-deqp-vk.ps1 都共用它隐藏的控制台；run-deqp-vk.ps1 以 CreateNoWindow 起 deqp-vk.exe），大面积变化只有盖板出现
    # 与撤去两次，相隔一分钟以上。代理不在、退回计划任务时（board-agent.ps1 的 task-start 不隐藏窗口），步骤开头另有
    # 一个深色、没有文字的控制台窗口：它不是置顶窗口，盖板在它出现 1 秒以后才起、盖在它上面；撤盖板 2 秒后它随步骤
    # 结束消失。任意 1 秒内至多 1 次变化，按 slow 记；CTS 的窗口不出现在屏上。
    # 时长预算的出处写在 Why：会话 1 的整组还没有在开发板上运行过，按会话 0 的实测与 FIFO 的节拍估计。
    # CTS 产物不在驱动包里，事先放到开发板的 C:\cts 下；找不到时记 SKIP，不判失败（先查产物，再开盖板）。
    @{
      Name     = 'cts-wsi'
      Minutes  = 30
      Seconds  = 180
      Why      = 'The time is not measured on the board in session 1 yet, so this is an estimate: the 52 cases took 71.6 s in session 0 (2026-11-12, four jobs, frames dropped there; simulate_oom.min_image_count alone 47.4 s), plus about 29 s if the seven render cases pace at 60 Hz in FIFO here (basic, basic2 and device_group 600 frames each, the four multi-swapchain cases 180 presents each), plus about 10 s for the deqp-vk start and run-deqp-vk.ps1, about 10 s for the cover (a 1 s wait, the pwsh start and the Windows Forms load, 1 s before and 2 s after it goes) and about 10 s for the kernel log: about 130 s. Replace it with the measured time after the first board run.'
      Visible  = 'none'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the swapchain cases run in session 1)' }
      )
      Steps    = @(
        @{ Name = 'cts'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 3600; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName ''deqp-vk.exe'') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if (-not $pkg) { ''CTS-WSI-MISSING deqp-vk.exe under C:\cts''; exit 3 }; $run = ''C:\cts\run-deqp-vk.ps1''; if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName ''run-deqp-vk.ps1'' }; $group = Join-Path $pkg.FullName ''vk-default\wsi.txt''; if (-not (Test-Path -LiteralPath $group)) { ''CTS-WSI-MISSING vk-default\wsi.txt under '' + $pkg.FullName; exit 3 }; $wd = Join-Path $env:TEMP (''cts-wsi-'' + (Get-Date -Format yyyyMMdd-HHmmss)); New-Item -ItemType Directory -Force $wd | Out-Null; $list = Join-Path $wd ''cases.txt''; $cases = @(Select-String -LiteralPath $group -Pattern ''^dEQP-VK\.wsi\.win32\.swapchain\.'' | ForEach-Object { $_.Line }); Set-Content -LiteralPath $list -Encoding ascii -Value $cases; try { ''CTS-WSI-RUN '' + $pkg.FullName + '' '' + $cases.Count + '' case(s)''; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 1 -BatchSize 52 -WorkDir (Join-Path $wd ''run''); ''RUNNER-EXIT '' + $LASTEXITCODE } finally { $left = @(Get-Process -Name deqp-vk -ErrorAction SilentlyContinue); if ($left.Count) { $left | Stop-Process -Force -ErrorAction SilentlyContinue; ''CTS-WSI-LEFTOVER '' + $left.Count + '' deqp-vk process(es) ended'' } }; Get-Content -LiteralPath (Join-Path $wd ''run\results.csv''); $hit = Select-String -Path (Join-Path $wd ''run\logs\*.err'') -Pattern ''present path d3d11, reason: none'' -ErrorAction SilentlyContinue | Select-Object -First 1; if ($hit) { ''CTS-WSI-ROUTE d3d11'' } else { ''CTS-WSI-ROUTE none'' }') }
      )
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-WSI-MISSING ')
          Text = 'the CTS artifacts are not staged under C:\cts; copy the package with deqp-vk.exe and vk-default\wsi.txt there before running this slice' }
      )
      Checks   = @(
        @{ Id = 'run'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-WSI-RUN ' }
        # results.csv 的行是 <用例>,<结果>,<秒数>；六项硬失败都不许出现，NotSupported 与 Pass 以外的读数另行记录。
        @{ Id = 'nohard'; From = 'cts'; Kind = 'absent'
          Pattern = ',(Fail|Crash|Timeout|ResourceError|InternalError|DeviceLost),' }
        @{ Id = 'render.10'; From = 'cts'; Kind = 'match'
          Pattern = '^dEQP-VK\.wsi\.win32\.swapchain\.render\.10swapchains,Pass,' }
        @{ Id = 'render.2'; From = 'cts'; Kind = 'match'
          Pattern = '^dEQP-VK\.wsi\.win32\.swapchain\.render\.2swapchains2,Pass,' }
        @{ Id = 'render.dg'; From = 'cts'; Kind = 'match'
          Pattern = '^dEQP-VK\.wsi\.win32\.swapchain\.render\.device_group,Pass,' }
        @{ Id = 'private.min'; From = 'cts'; Kind = 'match'
          Pattern = '^dEQP-VK\.wsi\.win32\.swapchain\.private_data\.min_image_count,Pass,' }
        @{ Id = 'private.fmt'; From = 'cts'; Kind = 'match'
          Pattern = '^dEQP-VK\.wsi\.win32\.swapchain\.private_data\.image_format,Pass,' }
        @{ Id = 'private.alpha'; From = 'cts'; Kind = 'match'
          Pattern = '^dEQP-VK\.wsi\.win32\.swapchain\.private_data\.composite_alpha,Pass,' }
        @{ Id = 'route'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-WSI-ROUTE d3d11$' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
      )
    }
    # resize：窗口改尺寸之后呈现的返回码（testing.md“单元测试”的 wsi_win32_present 一组在开发板上的对应）。会话 1 里一个
    # pwsh 起 vkswap -show -frames 600 -size 600x400（窗口尺寸任取、不对应显示模式；硬件路线，约 10 s），窗口出现 3 s 后经 SetWindowPos 把窗口宽高各
    # 缩 64 像素一次（SWP_ASYNCWINDOWPOS：vkswap 每帧泵消息时才改，跨进程不阻塞），再读回客户区写一行 RESIZE。
    # 期望值由读数推出：链的尺寸取 vkswap 打出的 currentExtent，客户区取 RESIZE 一行；改尺寸之后的第一次呈现，驱动写一行
    # wsi: present: the window client area is <客户区>, the swapchain is <链>, returning VK_SUBOPTIMAL_KHR
    # (this reason 1 times)，vkswap 照常跑完（它接受 VK_SUBOPTIMAL_KHR）。另判这一遍走的是硬件路线、退出时没有
    # Assertion failed 与两个 D3DKMT 地址入口的失败行（第 5 步，预留区内的映射解除之后进程照常退出）。
    @{
      Name    = 'resize'
      Seconds = 60
      Why     = 'subject under test: the window is resized while vkswap presents, so the step waits a fixed 3 s after the window appears (the swapchain is built and frames are flowing) and 0.5 s after the asynchronous SetWindowPos (vkswap applies it at its next message pump); not yet measured on the board, a 10 s vkswap run plus the session 1 hand-off and one kernel log read'
      Visible = 'slow'
      Screen  = 'A 600x400 dark grey window with a 48x48 grey block panning left and right; after about 3 s the window shrinks once by 64 pixels in each direction.'
      Needs   = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (vkswap shows a window in session 1)' }
      )
      Steps   = @(
        @{ Name = 'resize'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @(
            @{ Name = 'client'; Pattern = '^RESIZE set=True client=(?<value>[0-9]+x[0-9]+)$' }
            @{ Name = 'chain'; Pattern = 'currentExtent (?<value>[0-9]+x[0-9]+),' }
          )
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class HwpResize {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll", CharSet = CharSet.Ansi)] public static extern IntPtr FindWindowA(string cls, string title);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
}
"@
$wd = Join-Path $env:TEMP ('hwp-resize-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$out = Join-Path $wd 'vkswap.out'
$err = Join-Path $wd 'vkswap.err'
$p = Start-Process -FilePath '{pkg}\vulkan\vkswap.exe' -ArgumentList '-show -frames 600 -size 600x400' -NoNewWindow -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
$null = $p.Handle
$h = [IntPtr]::Zero
$sw = [Diagnostics.Stopwatch]::StartNew()
while ($h -eq [IntPtr]::Zero -and -not $p.HasExited -and $sw.Elapsed.TotalSeconds -lt 30) { Start-Sleep -Milliseconds 200; $h = [HwpResize]::FindWindowA('vkswap', 'vkswap') }
if ($h -eq [IntPtr]::Zero) { 'RESIZE-FAIL no vkswap window within 30 s (exited=' + $p.HasExited + ')' } else {
  Start-Sleep -Seconds 3
  $c = New-Object HwpResize+RECT
  $w = New-Object HwpResize+RECT
  [void][HwpResize]::GetClientRect($h, [ref]$c)
  [void][HwpResize]::GetWindowRect($h, [ref]$w)
  'RESIZE before client=' + ($c.R - $c.L) + 'x' + ($c.B - $c.T)
  $ok = [HwpResize]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, ($w.R - $w.L) - 64, ($w.B - $w.T) - 64, 0x4016)
  Start-Sleep -Milliseconds 500
  [void][HwpResize]::GetClientRect($h, [ref]$c)
  'RESIZE set=' + $ok + ' client=' + ($c.R - $c.L) + 'x' + ($c.B - $c.T)
}
if (-not $p.WaitForExit(120000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; 'VKSWAP-EXIT timeout' } else { 'VKSWAP-EXIT ' + $p.ExitCode }
Get-Content -LiteralPath $out, $err -ErrorAction SilentlyContinue
'@) }
      )
      Checks  = @(
        @{ Id = 'window'; From = 'resize'; Kind = 'absent'; Pattern = '^RESIZE-FAIL ' }
        @{ Id = 'before'; From = 'resize'; Kind = 'info'; Pattern = '^RESIZE before ' }
        @{ Id = 'route'; From = 'resize'; Kind = 'match'; Count = 1
          Pattern = '^wsi: device: present path d3d11, reason: none, step result 0x00000000, session 1 ' }
        # 改尺寸之后的第一次呈现返回 VK_SUBOPTIMAL_KHR，两边的尺寸是读回的客户区与链的尺寸。
        @{ Id = 'suboptimal'; From = 'resize'; Kind = 'match'
          Pattern = '^wsi: present: the window client area is {client}, the swapchain is {chain}, returning VK_SUBOPTIMAL_KHR \(this reason 1 times\)$' }
        @{ Id = 'exit'; From = 'resize'; Kind = 'match'; Pattern = '^VKSWAP-EXIT 0$' }
        @{ Id = 'result'; From = 'resize'; Kind = 'match'; Pattern = '^RESULT pass exit=0$' }
        @{ Id = 'log'; From = 'resize'; Kind = 'absent'
          Pattern = '(Assertion failed|D3DKMTMapGpuVirtualAddress failed|D3DKMTFreeGpuVirtualAddress failed)' }
        @{ Id = 'klog'; From = 'resize:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
