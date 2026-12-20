# 视口号与渲染目标层号（顶点、域着色器写两个下标）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；
# 由 tools\ci\board-run.ps1 读取。判据的文字说明在同目录 testing.md 的“开发板切片”一节。
# 各切片都运行 fl11probe -opt 组的子测试：负载画在离屏目标上再读回比对，不建窗口，屏幕上不画任何内容。
# 探针进程设 RK_UMD_ALLOW=fl11probe.exe（探针说明 fl11probe 一节的写法），不设功能等级的测试开关：-opt 不带 -fl 时
# 请求 11_1，缺省档已报到 11_1。
# fl11probe 自己的看门狗是整次运行 60 秒（-t 的缺省），到时以 4 退出；各步的 120 秒在它之外留出建设备与退出的时间。
# 用户态驱动的 mesa_log 行写在探针进程的标准错误里，步骤脚本以 2>&1 收进程序输出，判据直接读程序输出。
# 探针打出 opt_device 行，说明一对设备被移除或换新设备失败，各切片都判不通过。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D11-OPT-VPRT'
  Title   = 'Viewport and render target array index from any shader: fl11probe -opt, the single-viewport runs, the shrunk tiler heap and a suspend shortly after a no-chunk tiler OOM reply'
  Minutes = 4
  Visible = 'none'
  Paths   = @('mesa/tests/fl11probe/')
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # opt：每个探针架构运行一次整组 -opt。24 项子测试（fl11probe_opt.h 的 t_opt_all 项表）加两项框架自检
    # （compare_selfcheck、device_created）全部 PASS，末行 pass=26 fail=0 skip=0；电脑上 x64 版 -opt -warp 实测同值。
    @{
      Name    = 'opt'
      # 开发板实测 83.8 s（30.0.1207.147，三个探针架构各约 28 s）。
      Seconds = 100
      Why     = 'three probe architectures: the whole -opt group (24 items and two self checks) runs once per staged architecture (arm64, x64, x86), about 28 s each with device creation and the readback compares (83.8 s measured on 30.0.1207.147)'
      Steps   = @(
        @{ Name = 'opt'; Session = 'service'; PerArch = $true; Exe = '{probe}\fl11probe.exe'; Args = @('-opt')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'opt-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.count'; ForEach = 'arch'; From = 'opt-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=26 fail=0 skip=0 exit=0 fl=11_1 ' }
        @{ Id = '{arch}.allpass'; ForEach = 'arch'; From = 'opt-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+(FAIL|SKIP)' }
        @{ Id = '{arch}.device'; ForEach = 'arch'; From = 'opt-{arch}'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'opt-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.tests'; ForEach = 'arch'; From = 'opt-{arch}'; Kind = 'info'; Pattern = '^TEST ' }
      )
    }
    # opt-only：ARM64 单独运行三个分层项与一个四项列表，各在自己的进程里。panfrost 的活动视口个数只增不减，整组运行时
    # opt_vp16 之后的分层项都按多视口变体画，单视口的路径只在列表不带 opt_vp16 时覆盖。-only 仍运行两项框架自检，
    # 所以单项是 pass=3、四项列表是 pass=6（电脑上 x64 版 -warp 实测同值）。视口变体由 panfrost 按绘制的视口槽数选，
    # 与进程是哪个架构无关，三个架构的整组运行已在 opt 一片里，这里只运行 ARM64。
    @{
      Name    = 'opt-only'
      # 开发板实测 35.8 s（30.0.1207.147，四个进程）。
      Seconds = 50
      Steps   = @(
        @{ Name = 'gs'; Session = 'service'; Exe = '{pkg}\fl11probe.exe'; Args = @('-opt', '-only', 'opt_rtidx_gs')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'ir'; Session = 'service'; Exe = '{pkg}\fl11probe.exe'; Args = @('-opt', '-only', 'opt_rtidx_ir')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'cube'; Session = 'service'; Exe = '{pkg}\fl11probe.exe'; Args = @('-opt', '-only', 'opt_rtidx_cube')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'four'; Session = 'service'; Exe = '{pkg}\fl11probe.exe'; Args = @('-opt', '-only', 'opt_rtidx_ir,opt_rtidx_cube,opt_rtidx_gs,opt_vprt_vs')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'gs.result'; From = 'gs'; Kind = 'probe-result' }
        @{ Id = 'gs.count'; From = 'gs'; Kind = 'match'; Pattern = '^RESULT pass=3 fail=0 skip=0 exit=0 ' }
        @{ Id = 'gs.item'; From = 'gs'; Kind = 'match'; Pattern = '^TEST opt_rtidx_gs +PASS' }
        @{ Id = 'gs.device'; From = 'gs'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = 'gs.klog'; From = 'gs:klog'; Kind = 'klog-clean' }
        @{ Id = 'ir.result'; From = 'ir'; Kind = 'probe-result' }
        @{ Id = 'ir.count'; From = 'ir'; Kind = 'match'; Pattern = '^RESULT pass=3 fail=0 skip=0 exit=0 ' }
        @{ Id = 'ir.item'; From = 'ir'; Kind = 'match'; Pattern = '^TEST opt_rtidx_ir +PASS' }
        @{ Id = 'ir.device'; From = 'ir'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = 'ir.klog'; From = 'ir:klog'; Kind = 'klog-clean' }
        @{ Id = 'cube.result'; From = 'cube'; Kind = 'probe-result' }
        @{ Id = 'cube.count'; From = 'cube'; Kind = 'match'; Pattern = '^RESULT pass=3 fail=0 skip=0 exit=0 ' }
        @{ Id = 'cube.item'; From = 'cube'; Kind = 'match'; Pattern = '^TEST opt_rtidx_cube +PASS' }
        @{ Id = 'cube.device'; From = 'cube'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = 'cube.klog'; From = 'cube:klog'; Kind = 'klog-clean' }
        @{ Id = 'four.result'; From = 'four'; Kind = 'probe-result' }
        @{ Id = 'four.count'; From = 'four'; Kind = 'match'; Pattern = '^RESULT pass=6 fail=0 skip=0 exit=0 ' }
        @{ Id = 'four.items'; From = 'four'; Kind = 'match'; Pattern = '^TEST opt_(rtidx_ir|rtidx_cube|rtidx_gs|vprt_vs) +PASS'; Count = 4 }
        @{ Id = 'four.device'; From = 'four'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = 'four.klog'; From = 'four:klog'; Kind = 'klog-clean' }
      )
    }
    # tiler-shrink：每个探针架构用三组缩小的 tiler 堆（pan_csf_chunk_size / pan_csf_initial_chunks / pan_csf_max_chunks
    # 取 262144/1/2、262144/1/8、2097152/1/2）各运行一次四项列表，逼压力批在一批之内多次触发 tiler OOM、走增量渲染。
    # 三个值是 panfrost 的 driconf 选项（driinfo_panfrost.h），建屏时 driParseOptionInfo 用同名的环境变量覆盖缺省值，
    # 所以写成步骤的环境变量。每组判四项 PASS（pass=6）、内核日志有 heap 的 not grown (chunk limit reached) 一行、
    # 没有 pagefault:、job timeout、tdr: 行，探针没有设备移除。用户态的 tiler OOM 行（每批增量渲染处理程序
    # 的运行次数）只记录。三个架构的用户态驱动各自编译，增量渲染只在这一片里走到，所以三个架构都运行。
    # stall kick 只记录：环里的作业连续 StallKickMs（缺省 10 ms）没完成就写一次全局门铃，增量渲染的批本来就要几十到
    # 几百毫秒（开发板实测 64～345 ms），日志行只在第 1 次与每第 64 次写，出现与否取决于开机以来的计数；真的卡住由
    # job timeout、tdr: 与 opt_device 三条判出。tiler OOM 回复前后挂起暂缓、放行与不回复的行也只记录。
    @{
      Name    = 'tiler-shrink'
      # 开发板实测 162.6 s（30.0.1207.147，九次运行各约 18 s）。
      Seconds = 200
      Why     = 'nine probe runs: three tiler heap configurations (256 KiB up to 2 chunks, 256 KiB up to 8, 2 MiB up to 2) on each of the three probe architectures, each run grows the heap to its limit and goes through the incremental-rendering cycles, about 18 s per run (162.6 s measured on 30.0.1207.147)'
      Minutes = 6
      Steps   = @(
        @{ Name = 'c256k-max2'; Session = 'service'; PerArch = $true; Exe = '{probe}\fl11probe.exe'
          Args = @('-opt', '-only', 'opt_rtidx_ir,opt_rtidx_cube,opt_rtidx_gs,opt_vprt_vs')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe'; pan_csf_chunk_size = '262144'; pan_csf_initial_chunks = '1'; pan_csf_max_chunks = '2' }
          TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'c256k-max8'; Session = 'service'; PerArch = $true; Exe = '{probe}\fl11probe.exe'
          Args = @('-opt', '-only', 'opt_rtidx_ir,opt_rtidx_cube,opt_rtidx_gs,opt_vprt_vs')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe'; pan_csf_chunk_size = '262144'; pan_csf_initial_chunks = '1'; pan_csf_max_chunks = '8' }
          TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'c2m-max2'; Session = 'service'; PerArch = $true; Exe = '{probe}\fl11probe.exe'
          Args = @('-opt', '-only', 'opt_rtidx_ir,opt_rtidx_cube,opt_rtidx_gs,opt_vprt_vs')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe'; pan_csf_chunk_size = '2097152'; pan_csf_initial_chunks = '1'; pan_csf_max_chunks = '2' }
          TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        # ---- 262144/1/2 ----
        @{ Id = '{arch}.c256k-max2.result'; ForEach = 'arch'; From = 'c256k-max2-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.c256k-max2.count'; ForEach = 'arch'; From = 'c256k-max2-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=6 fail=0 skip=0 exit=0 ' }
        @{ Id = '{arch}.c256k-max2.items'; ForEach = 'arch'; From = 'c256k-max2-{arch}'; Kind = 'match'
          Pattern = '^TEST opt_(rtidx_ir|rtidx_cube|rtidx_gs|vprt_vs) +PASS'; Count = 4 }
        @{ Id = '{arch}.c256k-max2.device'; ForEach = 'arch'; From = 'c256k-max2-{arch}'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = '{arch}.c256k-max2.grow'; ForEach = 'arch'; From = 'c256k-max2-{arch}:klog'; Kind = 'match'; Pattern = 'not grown \(chunk limit reached' }
        @{ Id = '{arch}.c256k-max2.stall'; ForEach = 'arch'; From = 'c256k-max2-{arch}:klog'; Kind = 'absent'; Pattern = 'pagefault:|job timeout|tdr:' }
        @{ Id = '{arch}.c256k-max2.kick'; ForEach = 'arch'; From = 'c256k-max2-{arch}:klog'; Kind = 'info'; Pattern = 'sched: stall kick #' }
        @{ Id = '{arch}.c256k-max2.hold'; ForEach = 'arch'; From = 'c256k-max2-{arch}:klog'; Kind = 'info'
          Pattern = 'SUSPEND \(origin [0-9a-f]+\) held|held SUSPEND|TILER_OOM .* not replied' }
        @{ Id = '{arch}.c256k-max2.klog'; ForEach = 'arch'; From = 'c256k-max2-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.c256k-max2.ir'; ForEach = 'arch'; From = 'c256k-max2-{arch}'; Kind = 'info'
          Pattern = 'panfrost: tiler OOM: batch \d+ (ran the incremental-rendering handler|left the report queue unread)' }
        # ---- 262144/1/8 ----
        @{ Id = '{arch}.c256k-max8.result'; ForEach = 'arch'; From = 'c256k-max8-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.c256k-max8.count'; ForEach = 'arch'; From = 'c256k-max8-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=6 fail=0 skip=0 exit=0 ' }
        @{ Id = '{arch}.c256k-max8.items'; ForEach = 'arch'; From = 'c256k-max8-{arch}'; Kind = 'match'
          Pattern = '^TEST opt_(rtidx_ir|rtidx_cube|rtidx_gs|vprt_vs) +PASS'; Count = 4 }
        @{ Id = '{arch}.c256k-max8.device'; ForEach = 'arch'; From = 'c256k-max8-{arch}'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = '{arch}.c256k-max8.grow'; ForEach = 'arch'; From = 'c256k-max8-{arch}:klog'; Kind = 'match'; Pattern = 'not grown \(chunk limit reached' }
        @{ Id = '{arch}.c256k-max8.stall'; ForEach = 'arch'; From = 'c256k-max8-{arch}:klog'; Kind = 'absent'; Pattern = 'pagefault:|job timeout|tdr:' }
        @{ Id = '{arch}.c256k-max8.kick'; ForEach = 'arch'; From = 'c256k-max8-{arch}:klog'; Kind = 'info'; Pattern = 'sched: stall kick #' }
        @{ Id = '{arch}.c256k-max8.hold'; ForEach = 'arch'; From = 'c256k-max8-{arch}:klog'; Kind = 'info'
          Pattern = 'SUSPEND \(origin [0-9a-f]+\) held|held SUSPEND|TILER_OOM .* not replied' }
        @{ Id = '{arch}.c256k-max8.klog'; ForEach = 'arch'; From = 'c256k-max8-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.c256k-max8.ir'; ForEach = 'arch'; From = 'c256k-max8-{arch}'; Kind = 'info'
          Pattern = 'panfrost: tiler OOM: batch \d+ (ran the incremental-rendering handler|left the report queue unread)' }
        # ---- 2097152/1/2 ----
        @{ Id = '{arch}.c2m-max2.result'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.c2m-max2.count'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=6 fail=0 skip=0 exit=0 ' }
        @{ Id = '{arch}.c2m-max2.items'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'match'
          Pattern = '^TEST opt_(rtidx_ir|rtidx_cube|rtidx_gs|vprt_vs) +PASS'; Count = 4 }
        @{ Id = '{arch}.c2m-max2.device'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = '{arch}.c2m-max2.grow'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'match'; Pattern = 'not grown \(chunk limit reached' }
        @{ Id = '{arch}.c2m-max2.stall'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'absent'; Pattern = 'pagefault:|job timeout|tdr:' }
        @{ Id = '{arch}.c2m-max2.kick'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'info'; Pattern = 'sched: stall kick #' }
        @{ Id = '{arch}.c2m-max2.hold'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'info'
          Pattern = 'SUSPEND \(origin [0-9a-f]+\) held|held SUSPEND|TILER_OOM .* not replied' }
        @{ Id = '{arch}.c2m-max2.klog'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.c2m-max2.ir'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'info'
          Pattern = 'panfrost: tiler OOM: batch \d+ (ran the incremental-rendering handler|left the report queue unread)' }
      )
    }
    # ir-susp：tiler OOM 回复之后很快到来的 CSG 挂起的回归切片。诊断注入开关 OomSuspendTestUs = 200 让内核每次回 0 块之后
    # 200 µs 请求一次挂起（发起方 80），把开发板上随机到来的抢占（回 0 块之后 116 µs 与 379 µs 的两次出事）变成每个增量渲染
    # 周期都有一次；挂起照样经过暂缓：回 0 块之后等这个 CS 再报 TILER_OOM 或环里的作业完成（driver\suspack.h）。只在 ARM64
    # 上用 2048 KiB、上限 2 的堆运行 opt_rtidx_ir（九层的批 13 个增量渲染周期）：挂起与恢复由内核与固件完成，与探针是哪个
    # 架构无关。通过：三项 PASS、没有设备移除，内核没有复位与作业超时，注入发过挂起（trigger）且至少一次被暂缓（hold）；
    # 只有注入没有暂缓时这一次运行不能证明暂缓生效。放行、不回复与暂缓到上限的行只记录。
    @{
      Name     = 'ir-susp'
      # 开发板实测 10.4 s（30.0.1207.147，一次 ARM64 运行）。
      Seconds  = 60
      Why      = 'fault injection: the diagnostic switch OomSuspendTestUs = 200 makes the kernel request a CSG suspend 200 us after each no-chunk tiler OOM reply, turning the random preemption seen on the board into one per incremental-rendering cycle; the switch takes effect after one GPU device restart'
      Minutes  = 2
      Switches = @(
        @{ Name = 'OomSuspendTestUs'; Value = 200; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'c2m-max2'; Session = 'service'; PerArch = $true; Arches = @('arm64'); Exe = '{probe}\fl11probe.exe'
          Args = @('-opt', '-only', 'opt_rtidx_ir')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe'; pan_csf_chunk_size = '2097152'; pan_csf_initial_chunks = '1'; pan_csf_max_chunks = '2' }
          TimeoutSec = 120; KernelLog = $true }
      )
      Checks   = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.count'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=3 fail=0 skip=0 exit=0 ' }
        @{ Id = '{arch}.item'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'match'; Pattern = '^TEST opt_rtidx_ir +PASS' }
        @{ Id = '{arch}.device'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = '{arch}.reset'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'absent'; Pattern = 'tdr: ResetEngine|job timeout' }
        @{ Id = '{arch}.trigger'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'match'; Pattern = 'sched: oom suspend test #\d+' }
        @{ Id = '{arch}.hold'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'match'; Pattern = 'SUSPEND \(origin [0-9a-f]+\) held' }
        @{ Id = '{arch}.released'; ForEach = 'arch'; From = 'c2m-max2-{arch}:klog'; Kind = 'info'
          Pattern = 'held SUSPEND|the cap of|TILER_OOM .* not replied' }
        @{ Id = '{arch}.ir'; ForEach = 'arch'; From = 'c2m-max2-{arch}'; Kind = 'info'
          Pattern = 'panfrost: tiler OOM: batch \d+ (ran the incremental-rendering handler|left the report queue unread)' }
      )
    }
  )
}
