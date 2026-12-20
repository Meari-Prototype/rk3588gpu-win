# AV1 解码寄存器库的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板"一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-REG-AV1'
  Title   = 'AV1 register library: four synthetic clips play once in Edge under a dark cover, the probe decodes eight vectors and the four D3D11 items, two Argon segments cover the chroma restoration unit 32 and the zero segment map, the error resilient bit is flipped for comparison, and the two remaining write-table differences from MPP are flipped one at a time on the same two segments'
  Minutes = 3
  # 本模块的缺省不出画面：各探针切片离屏解码，屏幕上不绘制任何内容。出画面的是两个浏览器播放切片，它们各自写
  # Visible = 'slow'、Screen 与 Needs。
  Visible = 'none'
  # 寄存器库本身在 mesa 源码树里（不入本仓库）；这里写本模块的切片依赖的运行器、片源脚本、盖板脚本、播放页、探针，
  # 以及 argon-regs 一片的码流名单与运行脚本。
  Paths   = @('tools/board/vid-apps.ps1', 'tools/board/vid-av1web.py', 'tools/board/paint-screen.ps1', 'mesa/tests/vidapps/vid-play.html', 'mesa/tests/vdecprobe/',
              'tools/board/vconf-av1-regs.txt', 'tools/vconf/run-vconf.ps1')
  # 前提（Preflight）：各切片都从缺省状态验证，不写开关、不重启 GPU 设备。AV1 解码按驱动缺省就是开的——注册表里没有
  # Parameters\VideoAv1 时为 AV1 上电，写成 0 才不上电（docs\kmd\diagnostics\registry\reference.md 的表格）。整批开始时
  # 先读这一项与 GPU 设备状态：这一项是 absent 或 1 时按缺省开着跑；写成 0（或其它非 1 的取值）、读不出、键不在时
  # 不是被测功能的错，各切片都判 INVALID，原文写出读到的值。只读，不写开关、不重启。
  Preflight = @{
    Steps  = @(
      @{ Name = 'gpu-device'; Action = 'pnp-check' }
      @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
        Args = @('-NoProfile', '-Command',
          '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'')') }
    )
    Checks = @(
      @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      # 读到了这一项（absent 也算读到：按驱动缺省上电）；只有写成 0、读不出或键不在时才拦下各切片。
      @{ Id = 'av1.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
      @{ Id = 'av1.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
    )
  }
  Slices  = @(
    # Edge 放四段合成 AV1 片源（8 位与 10 位、带与不带胶片颗粒、1280×720 与 1920×1080 两列 tile），每段只放一遍。
    # 片源与清单由电脑上的 tools\board\vid-av1web.py 生成并打成 mesa\tests\out\vidapps\av1web.zip（上板前在电脑上运行
    # 一次）；stage 一步把它传到板上展开到 C:\rock5t\tmp\vidapps-av1web\，并打印各文件的 SHA-256 与清单原文。
    # 每段由应用验证运行器 vid-apps.ps1 在会话 1 运行（计划任务直接启动 Edge），判定在运行器里：页面帧数等于片源的
    # 显示帧数（清单 shown=），gpudiag state 的 video_jobs_av1 done 增量等于片源要解码的帧数（清单 coded=，一帧一个
    # 硬件作业，show_existing_frame 不解码），各段 fail、timeout、reset、fault 增量为 0，CDP 报的解码器名不是软件
    # 解码器；末行 APP <项> RESULT pass。门槛的出处是片源本身（vid-av1web.py 用 trace_headers 数帧），没有估算的门槛。
    # 内核日志另核没有 E 级行、页错误与超时恢复；最后核 GPU 设备的状态，拍一张 Linkr 截图只作记录。
    # AV1 解码按驱动缺省上电（注册表里没写 VideoAv1 时即上电，AV1 上电链完成才报出节点 2）：本切片不写开关、
    # 不重启 GPU 设备，前提由模块顶层的 Preflight 读 Parameters\VideoAv1 判（写成 0 时各切片都判 INVALID）。
    # 画面见同目录 testing.md 与 docs\video\testing\apps\design.md 的"AV1 网页片源"与"盖板"两节：每项先在主屏开一块
    # 静止的深灰（202020）全屏置顶窗口（paint-screen.ps1，第一次显示就是深灰），浏览器整项在它下面运行，浏览器结束后
    # 撤去。屏上的大面积变化每项只有盖板脚本的控制台窗口出现、盖板出现、盖板与控制台窗口一起消失，相邻两项之间桌面停
    # 3 秒以上，按 slow 记。浏览器的窗口（第一帧是否深色未核实）不出现在屏上，不需要有人在场或遮挡 Linkr 画面。
    @{
      Name     = 'edge-av1web'
      # 开发板实测 301.8 s（包 30.26.1210.1154，20261210-1201 一批，按各步输出文件的写入时刻分步）：上传 1.3 s，
      # stage 12.5 s，四段片源连同各自的内核日志 71.4、70.7、70.9、71.0 s，device 3.7 s，snap 0.3 s。每段都是
      # vid-apps.ps1 的固定流程（前后两次 gpudiag state、开盖板、新配置启动 Edge、放完 10 s 片源、关 Edge 与盖板、收
      # CDP 与代码完整性日志、桌面停 3 s），四段各判自己的输出，不能合成一步，也没有重复或空等的步骤。此前的 240 s 是
      # 从带开关重启的 256.5 s 减去重启约 47 s 推算的，不是实测。预算取实测加约一成。
      Seconds  = 330
      Why      = 'measured 301.8 s on 30.26.1210.1154 (board run 20261210-1201, step times from the output file times): upload 1.3 s and staging the clip package 12.5 s; four Edge clips of 71.4, 70.7, 70.9 and 71.0 s with their kernel logs, each reading gpudiag state before and after, opening the cover, starting Edge with a fresh profile, playing the 10 s AV1 clip to its end, closing Edge and the cover, collecting the CDP and code integrity logs and keeping the desktop still for 3 s; device check 3.7 s and snapshot 0.3 s; budget is the measured time plus about a tenth; the driver powers AV1 up by default, so the slice writes no switch and restarts nothing'
      Minutes  = 6
      Visible  = 'slow'
      # 屏幕上画的是什么（一句话英文），有画面的切片必写。
      Screen   = 'Edge window playing four AV1 test clips once each (slowly panning dark grey gradient with a 48x48 grey square).'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (Edge runs on the console desktop)' }
      )
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vidapps/av1web.zip'; Make = 'python -I tools/board/vid-av1web.py (in the packaging tree; FFmpeg and options in docs/video/testing/apps/reference.md, vid-av1web.py)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vidapps\av1web.zip''; $d = ''C:\rock5t\tmp\vidapps-av1web''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; foreach ($f in @(Get-ChildItem -LiteralPath $d -File)) { ''STAGED '' + $f.Name + '' '' + $f.Length + '' sha256='' + (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash.ToLower() }; Get-Content -LiteralPath (Join-Path $d ''av1web-manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d') }
        @{ Name = 'p720-8bit'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps-av1web\vid-apps.ps1', 'run', 'edge-av1web-720p-8bit', '-AppsDir', 'C:\rock5t\tmp\vidapps-av1web', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'p1080-8bit-grain'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps-av1web\vid-apps.ps1', 'run', 'edge-av1web-1080p-8bit-grain', '-AppsDir', 'C:\rock5t\tmp\vidapps-av1web', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'p720-10bit-grain'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps-av1web\vid-apps.ps1', 'run', 'edge-av1web-720p-10bit-grain', '-AppsDir', 'C:\rock5t\tmp\vidapps-av1web', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'p1080-10bit'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps-av1web\vid-apps.ps1', 'run', 'edge-av1web-1080p-10bit', '-AppsDir', 'C:\rock5t\tmp\vidapps-av1web', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'device'; Action = 'pnp-check' }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'stage.clips'; From = 'stage'; Kind = 'info'; Pattern = '^CLIP ' }
        # 每段：运行器的末行判 pass（帧数与作业数都与片源相等、故障类增量 0、不是软件解码器）；内核日志干净。
        @{ Id = 'p720-8bit'; From = 'p720-8bit'; Kind = 'match'; Pattern = '^APP edge-av1web-720p-8bit RESULT pass ' }
        @{ Id = 'p720-8bit.klog'; From = 'p720-8bit:klog'; Kind = 'klog-clean' }
        @{ Id = 'p720-8bit.jobs'; From = 'p720-8bit'; Kind = 'info'; Pattern = '^jobs: video_jobs_av1 ' }
        @{ Id = 'p720-8bit.cdp'; From = 'p720-8bit'; Kind = 'info'; Pattern = '^cdp( sysinfo)?: ' }
        @{ Id = 'p1080-8bit-grain'; From = 'p1080-8bit-grain'; Kind = 'match'; Pattern = '^APP edge-av1web-1080p-8bit-grain RESULT pass ' }
        @{ Id = 'p1080-8bit-grain.klog'; From = 'p1080-8bit-grain:klog'; Kind = 'klog-clean' }
        @{ Id = 'p1080-8bit-grain.jobs'; From = 'p1080-8bit-grain'; Kind = 'info'; Pattern = '^jobs: video_jobs_av1 ' }
        @{ Id = 'p1080-8bit-grain.cdp'; From = 'p1080-8bit-grain'; Kind = 'info'; Pattern = '^cdp( sysinfo)?: ' }
        @{ Id = 'p720-10bit-grain'; From = 'p720-10bit-grain'; Kind = 'match'; Pattern = '^APP edge-av1web-720p-10bit-grain RESULT pass ' }
        @{ Id = 'p720-10bit-grain.klog'; From = 'p720-10bit-grain:klog'; Kind = 'klog-clean' }
        @{ Id = 'p720-10bit-grain.jobs'; From = 'p720-10bit-grain'; Kind = 'info'; Pattern = '^jobs: video_jobs_av1 ' }
        @{ Id = 'p720-10bit-grain.cdp'; From = 'p720-10bit-grain'; Kind = 'info'; Pattern = '^cdp( sysinfo)?: ' }
        @{ Id = 'p1080-10bit'; From = 'p1080-10bit'; Kind = 'match'; Pattern = '^APP edge-av1web-1080p-10bit RESULT pass ' }
        @{ Id = 'p1080-10bit.klog'; From = 'p1080-10bit:klog'; Kind = 'klog-clean' }
        @{ Id = 'p1080-10bit.jobs'; From = 'p1080-10bit'; Kind = 'info'; Pattern = '^jobs: video_jobs_av1 ' }
        @{ Id = 'p1080-10bit.cdp'; From = 'p1080-10bit'; Kind = 'info'; Pattern = '^cdp( sysinfo)?: ' }
      )
    }
    # 诊断用：同一段 720p 片源关 GPU 沙箱放一遍。沙箱里的 GPU 进程写不出用户态驱动日志（C:\rock5t\tmp\d3d10umd-<pid>.log），
    # 上一切片失败时用这一项取驱动一侧的原文；运行器把命中的日志复制进它在板上的输出目录。画面与判定同上一切片，
    # 前提也同上（模块顶层的 Preflight）；本片只有一步 stage 与一段片源，不写开关、不重启。
    # 本片自身还没有 PASS 的实测（一次旧写法 FAIL 72.6 s，一次因 edge-av1web 通过而按 OnlyIfFail 跳过），
    # 预算由同批 edge-av1web 的分步实测推出（见下）。
    @{
      Name       = 'edge-av1web-nosb'
      # 预算出处：包 30.26.1210.1154（20261210-1201）里 edge-av1web 的四段片源各 70.7～71.4 s（每段同样是
      # stage 之后一次 vid-apps.ps1 的固定流程加盖板），stage 12.5 s、device 3.7 s；本片一步 stage 加一段
      # 片源与一次 device，约 88 s。预算取 120 s。
      Seconds    = 120
      Why        = 'not measured on this slice; derived from edge-av1web on 30.26.1210.1154 (run 20261210-1201), where each clip (the same stage, the vid-apps.ps1 flow with the cover, and the kernel log) took 70.7 to 71.4 s, the stage 12.5 s and the device check 3.7 s; this slice has one stage, one clip and one device check, about 88 s, and the budget is 120 s'
      Minutes    = 2
      OnlyIfFail = 'edge-av1web'
      Visible  = 'slow'
      # 屏幕上画的是什么（一句话英文），有画面的切片必写。
      Screen   = 'Edge window playing the 720p 8-bit AV1 clip once without the GPU sandbox.'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (Edge runs on the console desktop)' }
      )
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vidapps/av1web.zip'; Make = 'python -I tools/board/vid-av1web.py (in the packaging tree; FFmpeg and options in docs/video/testing/apps/reference.md, vid-av1web.py)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vidapps\av1web.zip''; $d = ''C:\rock5t\tmp\vidapps-av1web''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; foreach ($f in @(Get-ChildItem -LiteralPath $d -File)) { ''STAGED '' + $f.Name + '' '' + $f.Length + '' sha256='' + (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash.ToLower() }; Get-Content -LiteralPath (Join-Path $d ''av1web-manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d') }
        @{ Name = 'p720-8bit-nosb'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps-av1web\vid-apps.ps1', 'run', 'edge-av1web-720p-8bit-nosb', '-AppsDir', 'C:\rock5t\tmp\vidapps-av1web', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'p720-8bit-nosb'; From = 'p720-8bit-nosb'; Kind = 'match'; Pattern = '^APP edge-av1web-720p-8bit-nosb RESULT pass ' }
        @{ Id = 'p720-8bit-nosb.klog'; From = 'p720-8bit-nosb:klog'; Kind = 'klog-clean' }
        @{ Id = 'p720-8bit-nosb.umd'; From = 'p720-8bit-nosb'; Kind = 'info'; Pattern = '^gpu process pid' }
        @{ Id = 'p720-8bit-nosb.cdp'; From = 'p720-8bit-nosb'; Kind = 'info'; Pattern = '^cdp( sysinfo)?: ' }
      )
    }
    # 直接提交路径：八段码流每帧 PASS（`-av1` 组），末行 RESULT fail=0；gpudiag state 的 video_jobs_av1 写 fail 0、
    # timeout 0；内核日志有 AV1 作业的 done (done) 行，没有超时、页错误与引擎复位。AV1 解码按驱动缺省上电：
    # 本切片不写开关、不重启 GPU 设备，前提是模块顶层的 Preflight。
    @{
      Name     = 'direct'
      # 开发板实测 4.4 s（六次 PASS 的中位数：包 30.0.1205.820 起，最近四次 4.3、4.3、4.5、4.3 s，
      # 更早两次 7.6 与 14.3 s；包 30.26.1213.442 一次 11.9 s）。一次 vdecprobe -av1 解八段码流，每帧比 CRC 并查内核日志完成行。
      # 时间都在探针自身，没有重复或空等的步骤；中位数之外偶有 12～14 s 的一次，预算取 20 s。
      Seconds  = 20
      Why      = 'measured 4.4 s median over six passing runs (packages 30.0.1205.820 to 30.26.1212.1321: 4.3, 4.3, 4.5 and 4.3 s in the last four, 7.6 and 14.3 s in the two before, 11.9 s once on 30.26.1213.442); one vdecprobe -av1 run decoding the eight vectors with a per-frame CRC comparison and the kernel log check; budget 20 s covers the occasional 12 to 14 s run'
      Minutes  = 1
      Steps    = @(
        @{ Name = 'av1'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-av1'); TimeoutSec = 600; KernelLog = $true }
      )
      Checks   = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip=；这里按原文匹配，同时核对 fail=0 与 exit=0（probe-result 把缺省的 skip= 按 0 算，口径更宽）。
        @{ Id = 'result'; From = 'av1'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'klog'; From = 'av1:klog'; Kind = 'klog-clean' }
      )
    }
    # D3D11 视频接口一侧：探针 -d3d11dec 的十九项里 AV1 的四项（8 位两段与 10 位一段的数组与单层两种输出排法，
    # 以及计数）。四种格式共用同批里的这一次探针运行（Share = 'vdec-d3d11dec'），各片只按本格式的行判；
    # 开发板实测 18.5 s（包 30.26.1210.1631），单跑预算 30 s（四片同批合计不足 1 分钟）。
    @{
      Name     = 'd3d11dec'
      Minutes  = 1
      Seconds  = 30
      Why      = 'measured 18.5 s on the board (package 30.26.1210.1631); shares vdec-d3d11dec across AV1, H264, HEVC and VP9 so the four slices judge one vdecprobe -d3d11dec run'
      Steps    = @(
        @{ Name = 'd11dec'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11dec'); TimeoutSec = 600; KernelLog = $true; Share = 'vdec-d3d11dec' }
      )
      Checks   = @(
        @{ Id = 'array'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_av1_array PASS' }
        @{ Id = 'separate'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_av1_separate PASS' }
        @{ Id = '10bit'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_av1_10bit PASS' }
        @{ Id = 'counters'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_av1_counters PASS' }
        @{ Id = 'klog'; From = 'd11dec:klog'; Kind = 'klog-clean' }
      )
    }
    # 寄存器规则里两项要专门的码流：色度环路恢复单位 32（亮度单位 64、lr_uv_shift 为 1）与尺寸不同的 primary ref 的段图
    # （段图读解码器级块里的全 0 区）。名单 tools\board\vconf-av1-regs.txt 的两段 Argon 由写表扫描挑出（挑法写在名单里）：
    # test656 有两帧 U 或 V 的恢复单位写 0，test219 有两帧段图读地址落在全 0 区。上传件 vconf\vconf-av1-regs.zip 在电脑上
    # 生成（上板前运行一次，命令见 testing.md"开发板"一节），包的组织与 VID-TEST-CONF:argon-smoke 相同。
    # scan656 与 scan219 两步直接运行包里的 vdecprobe.exe -scan（只走分帧与寄存器库、不建设备），取每段的输出帧数
    # （电脑上的读数是 6 与 5），也让运行器把 vdecprobe 列为本切片取自包的程序。
    # lib 一步用同一个探针对两段各做一次 -scan -regs -mem，按写表数出两类帧，判这一包的库对这两段确实写出了这两条规则：
    # 寄存器 18（0x048）bit26 起每平面两位的方式不为 0、寄存器 19（0x04C）同一平面的单位为 0 记一帧 lr-uv32；寄存器 81
    # （0x144）的地址落在 DUMPMAP 的 dec 块里记一帧 segmap-zero。它另按提交帧逐行打出 `REG005 <段> frame=<号>
    # value=.. bit0=.. bit2=..`（寄存器 5：bit0 参考缩放开关、bit2 错误恢复），只作读数，用来核这一位是不是真在这一包
    # 的写表里：用到参考的帧 bit0 应为 1、帧内帧 0，与电脑上同一段 -scan 的转储逐帧相同。
    # run 一步以 run-vconf.ps1 解码方式逐段解码（-md5all 给上游套件定义的整段摘要），再逐行打印 results.tsv：两段都要 pass，
    # 输出帧数等于扫描一步取到的帧数，整段 MD5 等于上游的 result。门槛是上游的 MD5 与扫描的帧数，没有估算的门槛。
    # frames 一步只取读数：每个输出帧的分平面摘要，整段不符时拿到电脑上找首个不符的帧。
    # 本片的判据只有整段 MD5（run 一步的末行与两条 ROW）；曾加的 `ab` 一步与库里的两个只供测试的环境变量
    # 一并删掉——两处候选位在板上各解一次，整段 MD5 与逐帧分面摘要都没有动，它们不是这两段输出不符的原因。
    # 时间：run 一步两段合计约 1 s（板上实测 0.43 + 0.34 s），其余各步都是短时进程；切片 60 s。
    # 离屏解码，屏幕上不绘制任何内容；不写注册表开关、不重启 GPU 设备，前提是模块顶层的 Preflight。
    @{
      Name     = 'argon-regs'
      Minutes  = 2
      Seconds  = 60
      Why      = 'measured 0.77 s of decoding on the board (package 30.26.1214.921, run 20261214-1051: test219 0.430 s and test656 0.336 s) for the run step plus six short PowerShell and probe steps, no step waits or repeats; 60 s is what this slice had before the ab step was added and what it has again now that the ab step is gone'
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vconf/vconf-av1-regs.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/board/vconf-av1-regs.txt -PackTo tmp/vconf/vconf-av1-regs, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-av1-regs --out mesa/tests/out/vconf/vconf-av1-regs.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-av1-regs.zip''; $d = ''C:\rock5t\tmp\vconf-av1-regs''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'scan656'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; TimeoutSec = 60
          Args = @('-scan', '-av1', '-file', 'C:\rock5t\tmp\vconf-av1-regs\suite\streams\AV1-ARGON-PROFILE0-CORE-ANNEX-B\test656.obu', '-obu', 'annexb')
          Capture = @{ Name = 'out656'; Pattern = '^CONF-SCAN test656 codec=av1 result=ok .* output=(?<value>[1-9][0-9]*) ' } }
        @{ Name = 'scan219'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; TimeoutSec = 60
          Args = @('-scan', '-av1', '-file', 'C:\rock5t\tmp\vconf-av1-regs\suite\streams\AV1-ARGON-PROFILE0-CORE-ANNEX-B\test219.obu', '-obu', 'annexb')
          Capture = @{ Name = 'out219'; Pattern = '^CONF-SCAN test219 codec=av1 result=ok .* output=(?<value>[1-9][0-9]*) ' } }
        @{ Name = 'lib'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', @'
$probe = '{pkg}\vdecprobe.exe'
$root = 'C:\rock5t\tmp\vconf-av1-regs\suite\streams\AV1-ARGON-PROFILE0-CORE-ANNEX-B'
foreach ($n in @('test656', 'test219')) {
  $f = Join-Path $root ($n + '.obu')
  if (-not (Test-Path -LiteralPath $f)) { "REGRULE $n missing $f"; continue }
  $out = @(& $probe -scan -av1 -file $f -obu annexb -regs -mem 2>&1 | ForEach-Object { "$_" })
  $dec = $null; $type = @{}; $unit = @{}; $seg = @{}; $flags = @{}
  foreach ($l in $out) {
    if ($l -match '^DUMPMAP \S+: block dec gpu=0x([0-9A-Fa-f]+) size=(\d+)') {
      $dec = @([Convert]::ToUInt64($Matches[1], 16), [uint64]$Matches[2])
    } elseif ($l -match '^DUMP \S+ frame (\d+): entry \d+ reg=0x(014|048|04C|144) flags=0x[0-9A-F]+ value=0x([0-9A-F]+)$') {
      $fr = $Matches[1]; $rg = $Matches[2]; $v = [Convert]::ToUInt64($Matches[3], 16)
      if ($rg -eq '014') { $flags[$fr] = $v }
      elseif ($rg -eq '048') { $type[$fr] = $v } elseif ($rg -eq '04C') { $unit[$fr] = $v } else { $seg[$fr] = $v }
    }
  }
  $lr = 0; $zero = 0
  foreach ($k in $type.Keys) {
    $t = $type[$k] -shr 26; $u = if ($unit.ContainsKey($k)) { $unit[$k] -shr 26 } else { 63 }
    foreach ($p in 1, 2) { if (((($t -shr (2 * $p)) -band 3) -ne 0) -and ((($u -shr (2 * $p)) -band 3) -eq 0)) { $lr++; break } }
  }
  foreach ($k in $seg.Keys) { if ($dec -and ($seg[$k] -ge $dec[0]) -and ($seg[$k] -lt ($dec[0] + $dec[1]))) { $zero++ } }
  @($out | Where-Object { $_ -like 'CONF-SCAN *' }) | Select-Object -Last 1
  "REGRULE $n frames=$($type.Count) lr-uv32=$lr segmap-zero=$zero dec=$(if ($dec) { 'yes' } else { 'no' })"
  foreach ($k in ($flags.Keys | Sort-Object { [int]$_ })) {
    'REG005 {0} frame={1} value=0x{2:X8} bit0={3} bit2={4}' -f $n, $k, $flags[$k], ($flags[$k] -band 1), (($flags[$k] -shr 2) -band 1)
  }
  foreach ($l in $out) {
    if ($l -match '^DUMP \S+ frame \d+: buffers: ') { 'BUF ' + ($l -replace '^DUMP \S+ frame ', '') }
  }
}
'@) }
        @{ Name = 'run'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\vconf-av1-regs'
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$d\run-vconf.ps1" -Mode decode -Exe '{pkg}\vdecprobe.exe' -SuiteDir "$d\suite" -WorkDir "$d\run"
$rc = $LASTEXITCODE
$r = "$d\run\results.tsv"
if (Test-Path -LiteralPath $r) { Get-Content -LiteralPath $r | ForEach-Object { 'ROW ' + $_ } } else { 'ROW none: no ' + $r }
exit $rc
'@) }
        @{ Name = 'frames'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$l = ''C:\rock5t\tmp\vconf-av1-regs\run\logs''; if (-not (Test-Path -LiteralPath $l)) { ''FRAMES FAIL no '' + $l; exit 2 }; $n = 0; Get-ChildItem -LiteralPath $l -Recurse -File -Filter ''*.txt'' | Sort-Object FullName | ForEach-Object { $s = $_.Directory.Name + ''/'' + $_.BaseName; Select-String -LiteralPath $_.FullName -SimpleMatch -Pattern '': diag: output frame '', '': conf: '' | ForEach-Object { $n++; ''FRAME '' + $s + '' '' + $_.Line.Trim() } }; ''FRAMES DONE '' + $n + '' line(s)''') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        # 这一包的库对两段确实写出了被测的规则（电脑扫描：test656 两帧 lr-uv32，test219 两帧 segmap-zero）。
        @{ Id = 'lib.lr-uv32'; From = 'lib'; Kind = 'match'; Pattern = '^REGRULE test656 frames=[0-9]+ lr-uv32=[1-9][0-9]* segmap-zero=[0-9]+ dec=yes$' }
        @{ Id = 'lib.segmap-zero'; From = 'lib'; Kind = 'match'; Pattern = '^REGRULE test219 frames=[0-9]+ lr-uv32=[0-9]+ segmap-zero=[1-9][0-9]* dec=yes$' }
        @{ Id = 'lib.scan'; From = 'lib'; Kind = 'info'; Pattern = '^CONF-SCAN ' }
        # 寄存器 5（0x014）逐帧的取值，只作读数：参考缩放开关是 bit0、错误恢复是 bit2。这两件事都在这一行上
        # （20-12-14：这一包的库在用到参考的帧上把 bit0 写 1、帧内帧写 0，与电脑上的转储逐帧相同，说明这一位确实在写表里）。
        @{ Id = 'lib.reg005'; From = 'lib'; Kind = 'info'; Pattern = '^REG005 ' }
        # 缓冲线的逐帧读数（只作读数）：每帧一行 `BUF <段> frame=<号>: buffers: …`，含 CDF 的来源（默认表还是
        # primary ref 那一帧的副本及纹理号、primary ref 的参考名与槽号）、`refs=` 本帧的参考帧数（寄存器 4 的
        # bit0～3：帧内帧 0、帧间帧是七个参考用到的不同帧缓冲数；帧内块复制的帧按库写 1）、两张 CDF 表与段图的地址、运动场（colmv）的
        # 写回地址与七个参考的读取地址、表面表里这七个参考自己的 mv 区地址（写表应与它逐项相同）、三组投影的
        # 开关字与寄存器 9。帧内帧那一行按文档把七个参考填当前帧，所以它的 colmv-surface-read 与写表不同、refs=0，
        # 两处一起看就知道这一帧没有用参考。板上按同一行与电脑上的读数逐帧对。
        @{ Id = 'lib.buffers'; From = 'lib'; Kind = 'info'; Pattern = '^BUF ' }
        @{ Id = 'run'; From = 'run'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran=2 skipped=0 total=2 pass=2 fail=0 unsupported=0 parser=0 other=0$' }
        # 输出帧数取扫描一步的 output=，整段 MD5 取上游套件定义（AV1-ARGON-PROFILE0-CORE-ANNEX-B.json）的 result。
        @{ Id = 'lr-uv32'; From = 'run'; Kind = 'match'; Pattern = '^ROW AV1-ARGON-PROFILE0-CORE-ANNEX-B\s+test656\s+decode\s+pass\s+{out656}/-\s+-\s+44947482fa5b67c70ce0c614f4c4465d/44947482fa5b67c70ce0c614f4c4465d\s' }
        @{ Id = 'segmap-zero'; From = 'run'; Kind = 'match'; Pattern = '^ROW AV1-ARGON-PROFILE0-CORE-ANNEX-B\s+test219\s+decode\s+pass\s+{out219}/-\s+-\s+5f2713a144c4109d53bcd40268b0cd58/5f2713a144c4109d53bcd40268b0cd58\s' }
        @{ Id = 'run.rows'; From = 'run'; Kind = 'info'; Pattern = '^ROW ' }
        @{ Id = 'run.klog'; From = 'run:klog'; Kind = 'klog-clean' }
        @{ Id = 'frames'; From = 'frames'; Kind = 'info'; Pattern = '^FRAME ' }
        # 判据只有整段 MD5 这一条（`run` 与上面两条 ROW）。`frames` 一步只取逐帧分面摘要：
        # 整段不符时用它在本机上找首个不符的输出帧，不进判据。
      )
    }
    # 错误恢复位的推断：帧间帧 primary_ref_frame 为 7、use_ref_frame_mvs 为 1 时库写 0（规范 5.9.2 的必然结论）。第一段
    # av1-1-b8-01-size-66x66 的第一个帧间帧就是这样（寄存器 5 为 0x0005FF80）。default 一步按库的写法解八段，每帧与向量头
    # 的参照 MD5 相同，末行 fail=0：写 0 的一次与参考相同。forced 一步加 -av1exp errres1，探针在提交之前把这类帧的这一位
    # 改成 1，每改一帧写一行 exp: error_resilient 0 -> 1；判它至少改了第一段的那一帧（改写确实发生），改写之后各帧的 TEST
    # 行与末行只作记录：判 FAIL 说明硬件读这一位、输出不同，判 PASS 说明不受影响，两种都是对照，不当判据。forced 一步的
    # 内核日志里的 E 行、超时与复位也只记录（硬件见到规范上不可能的组合时的反应同样是对照）。
    # 离屏解码，不写开关、不重启 GPU 设备，前提是模块顶层的 Preflight。两次 -av1 各约 4.5 s（direct 一片的开发板实测）。
    @{
      Name     = 'errres'
      Minutes  = 1
      Seconds  = 60
      Steps    = @(
        @{ Name = 'default'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-av1'); TimeoutSec = 600; KernelLog = $true }
        @{ Name = 'forced'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-av1', '-av1exp', 'errres1'); TimeoutSec = 600; KernelLog = $true }
      )
      Checks   = @(
        @{ Id = 'default.result'; From = 'default'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'default.klog'; From = 'default:klog'; Kind = 'klog-clean' }
        @{ Id = 'forced.applied'; From = 'forced'; Kind = 'match'; Pattern = '^INFO +av1-1-b8-01-size-66x66-[0-9]+: exp: error_resilient 0 -> 1 \(reg 0x014 0x[0-9A-F]{8} -> 0x[0-9A-F]{8}; ' }
        @{ Id = 'forced.exp'; From = 'forced'; Kind = 'info'; Pattern = '^INFO +\S+: exp: error_resilient ' }
        @{ Id = 'forced.tests'; From = 'forced'; Kind = 'info'; Pattern = '^TEST av1-1-b8-01-size-66x66-[0-9]+ ' }
        @{ Id = 'forced.result'; From = 'forced'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = 'forced.klog'; From = 'forced:klog'; Kind = 'info'; Pattern = '(\] E |engine reset|timeout|page fault)' }
      )
    }
  )
}
