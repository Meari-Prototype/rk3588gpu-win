# 多平面翻页的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的开发板判据一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-MPO-FLIP'
  Title   = 'Multiplane flip: overlay windows are closed by the TDR reset while an overlay is open'
  Minutes = 4
  # d3d11probe -mpo 的画面见同目录 testing.md：屏幕正中一个 960×540 的深灰窗口，窗口里一个 48×48 的青绿方块
  # 缓慢平移，1 秒内的大面积变化少于 3 次，按 slow 记；每次整卡复位屏幕黑一次（约 1～2 秒，两个渲染适配器各一次，
  # 相隔数秒），之后 Linkr 截一张图核对回到桌面。
  Visible = 'slow'
  # 屏幕上画的是什么（一句话英文），有画面的切片必写。
  Screen  = 'A 960x540 dark grey window with a 48x48 teal square that pans slowly; each full TDR reset (one per render adapter, a few seconds apart) blanks the screen once for 1 to 2 s, then the desktop returns.'
  # 同目录 README.md 的“代码位置”一节不是表格：超时恢复时关叠加窗口在 dispout_mpo.c（RkgDispMpoPlanesReset），
  # 关窗口的写表在 dispout_mpo_calc.c。
  Paths   = @('driver/dispout_mpo.c', 'driver/dispout_mpo_calc.c')
  Slices  = @(
    # 超时恢复时关闭打开着的叠加窗口。经 PnP 重启 GPU 设备时系统先送"全部平面关闭"再停设备，停止路径上
    # 已经没有打开的叠加窗口，这一项走不到，因此改走超时恢复（ResetFromTimeout 的 (tdr reset) 与
    # RestartFromTimeout 的 (tdr restart) 两个调用点）。
    # 造法同 docs\display\scanout\hw-flip-queue\board-checks.psd1 的 tdr-flush（docs\kmd\recovery\tdr\testing.md 的
    # "造整卡复位"）：开关 EngineReset = 0（设备启动时读，组首由运行器重启 GPU 设备生效），复位核心对系统的单引擎
    # 复位回 STATUS_UNSUCCESSFUL，系统升级整卡复位；d3d12probe -hang 在每个渲染适配器上各挂起一次，每次整卡复位一次。
    # 两种调度走到复位 DDI 的路不同（docs\kmd\recovery\tdr\testing.md 第 5 条与"造整卡复位"第 2 步），前提各写各的，
    # 所以按 HwSch 拆成两片，场景一步与判据相同：
    #  - tdr-close：HwSch 取缺省 1（硬件调度，不写开关）。系统不判单个上下文的超时，挂死由驱动的作业超时抓到：5 s 到期、
    #    组里有 CS 在执行时先发抢占探测，探测不确认、或挂起在途期间出 CS 故障就杀组，报 GPU_ENGINE_TIMEOUT（内核日志
    #    hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (<原因>)），系统随后调 ResetHwEngine（每次
    #    一行总结 hwq: reset hw engine node 0: <n> group(s) terminated, …）；开关为 0 时复位核心回失败，总结行以
    #    escalate to adapter reset 结尾，系统升级整卡复位。前提 recovered 要这两种行至少一行。开发板实测（2026-12-26，
    #    HwSch 1）：探测挂起期间各 CS 报 CS_FAULT 0x69、驱动判 probe passed，两种行都没有、也没有整卡复位，片判
    #    INVALID（探测判定漏看了挂起在途期间已被应答的 CS_FAULT，后来的修正改的就是这一处）。
    #  - tdr-close-hwsch0：开关 HwSch = 0 强制软件调度，系统按节点的 TdrDelay 判超时、调 ResetEngine，前提照旧要
    #    E tdr: ResetFromTimeout 行（12-07 软件调度下的通过即这一路）。
    # Mpo 取缺省值 1，不写开关。
    # 叠加平面落在哪个源、哪个口、哪个窗口随接线与窗口分配变（开发板实测：主显示器在源 0、第二个口，叠加窗口是
    # ESMART0），所以不写死：场景一步从内核日志取探针那个 960x540 平面（src 0,0,960,540，-size 给出）在层 1 或层 2
    # 开着的平面行，与同一笔的首行（pass 或 set 两种，同一个格式串：叠加层打开或关掉的那一笔每次都写 set 行，pass
    # 行每源前 16 笔逐笔写、之后每 256 笔写一笔，见 dispout_mpo.c 的 RkgDispMpoFlipLogWrite 与 dispout_mpo_calc.c 的
    # RkgDispCalcMpoFlipLogDue），写一行 overlay on screen: source <n> port <p> window <窗口>；Extract 取出口与窗口，
    # closed 按它们判。只认探针自己的平面：开发板实测探针启动前后另有一个 524x472 的叠加平面开了约 3 秒又关掉，
    # 按它注入时复位那一刻已没有开着的叠加窗口。
    # 注入之前另读一次 gpudiag disp：它的 mpo port<P> 行是驱动当时报的口与叠加窗口，记为 disp 一行，与 overlay 对照。
    # 三种不能判的情形不判 FAIL：叠加平面被多平面核对拒绝（例如第二个口没有 Cluster 窗口时 AFBC 平面被拒）判 SKIP，
    # 原文接被拒的那一行；30 秒内探针的叠加平面没有上屏，或注入之后没有走到前提要的那一路（tdr-close：没有
    # GPU_ENGINE_TIMEOUT 行也没有 ResetHwEngine 总结行；tdr-close-hwsch0：没有 ResetFromTimeout 行），由场景一步的两个
    # 前提判 INVALID，原文接场景输出的读数；没有显示路径由 Preflight 判 INVALID。
    # 判：hang_submit PASS；tdr: ResetFromTimeout done；复位关掉记下的 port <p> <窗口>，tdr-close（HwSch 1）除复位这一行
    # 的清单之外还认“复位前已被同口的 close flip 关掉”（见 tdr-close 的 closed 注释），tdr-close-hwsch0 只认复位清单；
    # 之后有 planes reset (tdr restart) 一行与 RestartFromTimeout done，Linkr 截图为桌面。两片的场景脚本逐字相同
    # （tools\test\cases\board-run\02-module-slices.ps1 核对），改一处要两处一起改。
    @{
      Name      = 'tdr-close'
      Minutes   = 2
      Seconds   = 90
      Why       = 'fault injection under the default hardware scheduling (HwSch 1): EngineReset = 0 turns the d3d12probe -hang on each render adapter into a whole adapter reset (testing.md step 10) by way of the driver job timeout, GPU_ENGINE_TIMEOUT and a failing ResetHwEngine; the runner restarts the GPU device for the switch before the slice. 90 s: about 11 s to start the console step, the overlay of d3d11probe -mpo (8 s measured on the board, at most 30 s), one gpudiag disp read, the hangs with their resets, a wait of at most 65 s (normally a few seconds) for one RestartFromTimeout done line per hung adapter, the kernel log read (9 s measured) and one Linkr snapshot (4 s measured); the earlier form with its own GPU device restart and a fixed wait for the probe took 137.8 s on the board'
      Preflight = @{
        Checks = @(
          @{ Id = 'display'; Kind = 'value'; Value = '{fact:display.paths}'; Min = 1 }
        )
      }
      Switches  = @(
        @{ Name = 'EngineReset'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # gpudiag.ps1 开头是 #Requires -Version 7.0：Windows PowerShell 5.1 下报 ScriptRequiresUnmatchedPSVersion。
        # 这一整步改用 pwsh 7；它不在 PATH 里，写明绝对路径。控制台会话的步骤由运行器以 RunLevel Highest 的计划任务运行。
        # 等叠加平面与超时恢复都读内核日志文件（运行器取 scene:klog 的同一份），不读 gpudiag log：gpudiag 经
        # [Console]::Out 直接写标准输出，同一进程里经管道取不到（开发板实测：日志全文进了 scene.txt，比较的变量为空）。
        # 同样的原因，gpudiag disp 在子进程里运行，只留 mpo port 两行。读文件从记下的长度读起；文件变短说明轮转过，
        # 从新文件开头读。
        # 等叠加平面最多 30 秒，期间见到多平面核对的拒绝行就记下；30 秒内没有上屏时不注入，写一行
        # no hang injected: 与原因（有拒绝行时接那一行）。上屏之后运行一次 d3d12probe -hang，等到 -hang 之后的
        # RestartFromTimeout done 行数达到挂起的适配器数（每秒查一次，至多 65 秒），写一行 MPO-TDR 读数（ResetFromTimeout、
        # RestartFromTimeout done、硬件调度的 GPU_ENGINE_TIMEOUT 与 ResetHwEngine 总结行合计与各几行、升级整卡复位与
        # 单引擎复位各几行；硬件调度的合计排在前面，前提判 INVALID 时原文只带每行前 200 个字符），再结束探针，不等它的
        # 静止段走完。
        # -hold 40 只是上限：叠加平面上屏到第一次整卡复位不过数秒，探针在此之前不会自己退出。脚本正文只用 ASCII：
        # 它经命令行传给 pwsh。
        @{ Name = 'scene'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
if (-not (Test-Path -LiteralPath $L)) { 'no hang injected: no kernel log file ' + $L; return }
$since = { param($o) $f = [IO.File]::Open($L, 'Open', 'Read', 'ReadWrite, Delete'); try { if ($f.Length -lt $o) { $o = 0 }; [void]$f.Seek([long]$o, 'Begin'); (New-Object IO.StreamReader($f)).ReadToEnd() } finally { $f.Dispose() } }
$count = { param($t, $x) [regex]::Matches($t, $x).Count }
$o = (Get-Item -LiteralPath $L).Length
$p = Start-Process -PassThru -FilePath '{probe}\d3d11probe.exe' -ArgumentList '-mpo', '-size', '960x540', '-hold', '40'
$plane = 'disp\.mpo: flip3 source (\d+) (pass|set) #(\d+) plane \d+: layer [12] enabled 1 \(InputFlags 0x[0-9a-f]+\) Flags 0x[0-9a-f]+ window ([A-Z]+[0-9]),[^\r\n]* src 0,0,960,540 dst '
$src = ''; $port = ''; $win = ''; $at = ''; $rej = ''
$deadline = (Get-Date).AddSeconds(30)
while (-not $win -and (Get-Date) -lt $deadline) {
  $t = & $since $o
  foreach ($m in [regex]::Matches($t, $plane)) {
    $g = $m.Groups
    $h = [regex]::Match($t, 'disp\.mpo: flip3 source ' + $g[1].Value + ' ' + $g[2].Value + ' #' + $g[3].Value + ' \(Mpo \d+\): (overlay layers 0x[0-9a-f]+ -> 0x[0-9a-f]+, )?\d+ plane\(s\) in the call, port (\d+),')
    if ($h.Success) { $src = $g[1].Value; $port = $h.Groups[2].Value; $win = $g[4].Value; $at = $g[2].Value + ' #' + $g[3].Value; break }
  }
  if (-not $win) {
    $j = [regex]::Match($t, 'disp\.mpo: check source \d+ rejected \(Mpo [^\r\n]*')
    if ($j.Success) { $rej = $j.Value }
    Start-Sleep -Milliseconds 500
  }
}
if (-not $win) {
  if ($rej) { 'no hang injected: the overlay plane was rejected: ' + $rej }
  else { 'no hang injected: no flip3 pass or set line of the 960x540 plane of d3d11probe -mpo on layer 1 or 2 (enabled 1) in ' + $L + ' within 30 s' }
} else {
  'overlay on screen: source ' + $src + ' port ' + $port + ' window ' + $win + ' (flip3 ' + $at + ')'
  & (Join-Path $PSHOME 'pwsh.exe') -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | Where-Object { "$_" -match '^mpo port\d+: ' }
  $o = (Get-Item -LiteralPath $L).Length
  $env:RK_D3D12 = '1'
  $hang = @(& '{pkg}\d3d12probe.exe' -hang 2>&1 | ForEach-Object { "$_" })
  $x = $LASTEXITCODE
  $n = @($hang | Where-Object { $_ -match '^D12P-HANG \S+ step=hang_submit PASS ' }).Count
  $w = [Diagnostics.Stopwatch]::StartNew()
  do { $t = & $since $o; $r = & $count $t 'tdr: RestartFromTimeout done'; if ($r -ge $n) { break }; Start-Sleep -Seconds 1 } while ($w.Elapsed.TotalSeconds -lt 65)
  $ge = & $count $t 'hwq: GPU_ENGINE_TIMEOUT \(node \d+ engine \d+\): '
  $rh = & $count $t 'hwq: reset hw engine node \d+: \d+ group\(s\) terminated, '
  'MPO-TDR d3d12probe -hang exit {0}, {1} hung adapter(s); after {2:N0} s: {3} ResetFromTimeout line(s), {4} RestartFromTimeout done line(s), {7} GPU_ENGINE_TIMEOUT or ResetHwEngine line(s) ({8} GPU_ENGINE_TIMEOUT, {9} ResetHwEngine), {5} ResetEngine escalated to adapter reset, {6} single-engine reset(s) done' -f $x, $n, $w.Elapsed.TotalSeconds, (& $count $t '\] E tdr: ResetFromTimeout: '), $r, (& $count $t 'tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL [^\r\n]*escalate to adapter reset'), (& $count $t 'tdr: ResetEngine node \d+: done in '), ($ge + $rh), $ge, $rh
  $hang | Where-Object { $_ -match '^(D12P-HANG \S+ step=(hang_submit|fence_wait|removed_reason) |RESULT )' }
}
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
'MPO-TDR done'
'@)
          # 两个前提：探针的叠加平面上了屏；注入之后驱动走到了硬件调度的挂死路径（GPU_ENGINE_TIMEOUT 上报或 ResetHwEngine，
          # 驱动的日志原文见 driver\hwq.c 的 RkgHwqReportEngineTimeout 与 RkgDxgkResetHwEngine）。取不到时切片判 INVALID，
          # 原文接场景输出的前几行读数。
          Capture = @(
            @{ Name = 'onscreen'; Pattern = '^overlay on screen: source (?<value>\d+) port \d+ window [A-Z]+[0-9]'; Premise = 'The 960x540 overlay plane of d3d11probe -mpo is on screen (a flip3 pass or set line with it on layer 1 or 2) before the hang is injected.' }
            @{ Name = 'recovered'; Pattern = '^MPO-TDR d3d12probe -hang .*, (?<value>[1-9]\d*) GPU_ENGINE_TIMEOUT or ResetHwEngine line\(s\)'; Premise = 'Under hardware scheduling the d3d12probe -hang injection reached the driver hang path: a hwq: GPU_ENGINE_TIMEOUT line or a ResetHwEngine summary line in the kernel log after the hang.' }
          ) }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      # 叠加平面被多平面核对拒绝、没有上屏：这台显示器与接口的组合测不了本项，判 SKIP，原文接被拒的那一行。
      SkipWhen = @(
        @{ Id = 'rejected'; From = 'scene'; Present = @('(?m)^no hang injected: the overlay plane was rejected: '); Quote = '^no hang injected: the overlay plane was rejected: '
          Text = 'the multiplane check rejected the overlay plane of d3d11probe -mpo (for example an AFBC plane on a port with no cluster window), so there was no open overlay window to close and no hang was injected' }
      )
      # 场景一步写的那一行：叠加平面所在的源、口与窗口，closed 按它判。
      Extract  = @(
        @{ Name = 'overlay'; From = 'scene'; Pattern = '^overlay on screen: source (?<source>\d+) port (?<port>\d+) window (?<win>[A-Z]+[0-9])' }
      )
      Checks   = @(
        @{ Id = 'hang'; From = 'scene'; Kind = 'match'; Pattern = '^D12P-HANG a\d+ step=hang_submit PASS ' }
        @{ Id = 'reset'; From = 'scene:klog'; Kind = 'match'; Pattern = 'tdr: ResetFromTimeout done' }
        # 关掉的窗口清单写作 port <口> <窗口>[, …]，以分号结束；记下的口与窗口在清单里任一位置都算。
        # 硬件调度下驱动报 GPU_ENGINE_TIMEOUT 后约 41 ms，系统把挂死进程的设备标成挂死、DWM 重新合成并自己发一次 flip
        # 关掉叠加层，这比整卡复位早约 300 ms；复位时已经没有开着的叠加窗口，驱动只清掉那条记录（12-26 19:17 实测：
        # 694 报 GPU_ENGINE_TIMEOUT，699 是 set #2 关掉 port 1 CLUSTER0，730 的 (tdr reset) 报 none 并清掉 1 条记录）。
        # 所以 tdr-close 的 closed 判定两种情形任一成立即可：(A) 复位这一行的清单里有记下的 port <p> <窗口>；
        # (B) 复位前系统已用同口的 close flip 把叠加层关掉：同一口上 overlay layers 0x… -> 0x0 的 set 行在挂死前提行
        # （hwq: GPU_ENGINE_TIMEOUT (node N engine N): 或 hwq: reset hw engine node N: …）之后、planes reset (tdr reset)
        # 行之前，且复位行报 [1-9]\d* overlay record(s) cleared（三条都满足）。Of 里两条 order 表达 (B) 的先后与复位清
        # 记录数，末尾两条 info 只记录证据：FAIL 原文据此区分“复位时还开着却没被关掉”（有开着的 flip 行、没有 close
        # flip）；“复位前已关掉但 (B) 的某项不满足”（有同口 close flip，次序或清记录数不符）；“从头就没打开”（连开着的
        # flip 行也没有）。tdr-close-hwsch0 没有 GPU_ENGINE_TIMEOUT 这一步、复位时叠加层还开着，它那一片的 closed 保持
        # 原样，只认 (A)。
        @{ Id = 'closed'; ForEach = 'overlay'; From = 'scene:klog'; Kind = 'any'
          Of = @(
            @{ Label = 'the reset closed the overlay window (the overlay windows closed list has port {port} {win})'
               Kind = 'match'
               Pattern = 'disp\.mpo: planes reset \(tdr reset\): overlay windows closed: (port \d+ [A-Z]+[0-9], )*port {port} {win}[,;]' }
            @{ Label = 'the overlay window was closed by a close flip on port {port} before the reset'
               Kind = 'all'
               Of = @(
                 @{ Label = 'a close flip of the overlay layers on port {port} comes after a GPU_ENGINE_TIMEOUT or reset hw engine premise line'
                    Kind = 'order'
                    Before = 'hwq: (?:GPU_ENGINE_TIMEOUT \(node \d+ engine \d+\)|reset hw engine node \d+): '
                    After = 'disp\.mpo: flip3 source \d+ set #\d+ \(Mpo 1\): overlay layers 0x[0-9a-f]+ -> 0x0, .* port {port},' }
                 @{ Label = 'that close flip comes before a planes reset (tdr reset) line that reports cleared overlay records'
                    Kind = 'order'
                    Before = 'disp\.mpo: flip3 source \d+ set #\d+ \(Mpo 1\): overlay layers 0x[0-9a-f]+ -> 0x0, .* port {port},'
                    After = 'disp\.mpo: planes reset \(tdr reset\): overlay windows closed: .*[1-9]\d* overlay record\(s\) cleared' }
               ) }
            @{ Label = 'evidence: the overlay window was open on port {port}'
               Kind = 'info'
               Pattern = 'disp\.mpo: flip3 source \d+ set #\d+ \(Mpo 1\): overlay layers 0x0 -> 0x[1-9a-f][0-9a-f]*, .* port {port},' }
            @{ Label = 'evidence: a close flip of the overlay layers exists on port {port}'
               Kind = 'info'
               Pattern = 'disp\.mpo: flip3 source \d+ set #\d+ \(Mpo 1\): overlay layers 0x[0-9a-f]+ -> 0x0, .* port {port},' }
          ) }
        @{ Id = 'restart'; From = 'scene:klog'; Kind = 'match'; Pattern = 'disp\.mpo: planes reset \(tdr restart\): overlay windows closed: ' }
        @{ Id = 'recovery'; From = 'scene:klog'; Kind = 'match'; Pattern = 'tdr: RestartFromTimeout done' }
        @{ Id = 'overlay'; From = 'scene'; Kind = 'info'; Pattern = '^overlay on screen: ' }
        # 注入前 gpudiag disp 读回的口与叠加窗口（驱动当时的状态），与 overlay 一行对照。
        @{ Id = 'disp'; From = 'scene'; Kind = 'info'; Pattern = '^mpo port\d+: source \d+, [1-9]\d* plane\(s\), overlay [A-Z]+[0-9] \(enabled 1\)' }
        @{ Id = 'flip3'; From = 'scene:klog'; Kind = 'info'; Pattern = 'disp\.mpo: flip3 source \d+ (?:pass|set) #\d+ \(' }
        # 注入之后的读数：几次超时恢复、几次升级整卡复位、几次单引擎复位（开关没有生效时只有单引擎复位）。
        @{ Id = 'tdr'; From = 'scene'; Kind = 'info'; Pattern = '^MPO-TDR d3d12probe -hang ' }
        @{ Id = 'escalate'; From = 'scene:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL .*escalate to adapter reset' }
      )
    }
    # 软件调度的一片（HwSch = 0，开关组首由运行器重启 GPU 设备生效）：场景一步同上一片，closed 照旧只认复位清单
    # (A)，不放宽；前提 recovered 照旧要 E tdr: ResetFromTimeout 行。
    @{
      Name      = 'tdr-close-hwsch0'
      Minutes   = 2
      Seconds   = 90
      Why       = 'fault injection under software scheduling (HwSch 0): EngineReset = 0 turns the d3d12probe -hang on each render adapter into a whole adapter reset (testing.md step 10) by way of the OS timeout and a failing ResetEngine; the runner restarts the GPU device for both switches before the slice. 90 s: about 11 s to start the console step, the overlay of d3d11probe -mpo (8 s measured on the board, at most 30 s), one gpudiag disp read, the hangs with their resets, a wait of at most 65 s (normally a few seconds) for one RestartFromTimeout done line per hung adapter, the kernel log read (9 s measured) and one Linkr snapshot (4 s measured); the earlier form with its own GPU device restart and a fixed wait for the probe took 137.8 s on the board'
      Preflight = @{
        Checks = @(
          @{ Id = 'display'; Kind = 'value'; Value = '{fact:display.paths}'; Min = 1 }
        )
      }
      Switches  = @(
        @{ Name = 'EngineReset'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'HwSch'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # gpudiag.ps1 开头是 #Requires -Version 7.0：Windows PowerShell 5.1 下报 ScriptRequiresUnmatchedPSVersion。
        # 这一整步改用 pwsh 7；它不在 PATH 里，写明绝对路径。控制台会话的步骤由运行器以 RunLevel Highest 的计划任务运行。
        # 等叠加平面与超时恢复都读内核日志文件（运行器取 scene:klog 的同一份），不读 gpudiag log：gpudiag 经
        # [Console]::Out 直接写标准输出，同一进程里经管道取不到（开发板实测：日志全文进了 scene.txt，比较的变量为空）。
        # 同样的原因，gpudiag disp 在子进程里运行，只留 mpo port 两行。读文件从记下的长度读起；文件变短说明轮转过，
        # 从新文件开头读。
        # 等叠加平面最多 30 秒，期间见到多平面核对的拒绝行就记下；30 秒内没有上屏时不注入，写一行
        # no hang injected: 与原因（有拒绝行时接那一行）。上屏之后运行一次 d3d12probe -hang，等到 -hang 之后的
        # RestartFromTimeout done 行数达到挂起的适配器数（每秒查一次，至多 65 秒），写一行 MPO-TDR 读数（ResetFromTimeout、
        # RestartFromTimeout done、硬件调度的 GPU_ENGINE_TIMEOUT 与 ResetHwEngine 总结行合计与各几行、升级整卡复位与
        # 单引擎复位各几行；硬件调度的合计排在前面，前提判 INVALID 时原文只带每行前 200 个字符），再结束探针，不等它的
        # 静止段走完。
        # -hold 40 只是上限：叠加平面上屏到第一次整卡复位不过数秒，探针在此之前不会自己退出。脚本正文只用 ASCII：
        # 它经命令行传给 pwsh。
        @{ Name = 'scene'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
if (-not (Test-Path -LiteralPath $L)) { 'no hang injected: no kernel log file ' + $L; return }
$since = { param($o) $f = [IO.File]::Open($L, 'Open', 'Read', 'ReadWrite, Delete'); try { if ($f.Length -lt $o) { $o = 0 }; [void]$f.Seek([long]$o, 'Begin'); (New-Object IO.StreamReader($f)).ReadToEnd() } finally { $f.Dispose() } }
$count = { param($t, $x) [regex]::Matches($t, $x).Count }
$o = (Get-Item -LiteralPath $L).Length
$p = Start-Process -PassThru -FilePath '{probe}\d3d11probe.exe' -ArgumentList '-mpo', '-size', '960x540', '-hold', '40'
$plane = 'disp\.mpo: flip3 source (\d+) (pass|set) #(\d+) plane \d+: layer [12] enabled 1 \(InputFlags 0x[0-9a-f]+\) Flags 0x[0-9a-f]+ window ([A-Z]+[0-9]),[^\r\n]* src 0,0,960,540 dst '
$src = ''; $port = ''; $win = ''; $at = ''; $rej = ''
$deadline = (Get-Date).AddSeconds(30)
while (-not $win -and (Get-Date) -lt $deadline) {
  $t = & $since $o
  foreach ($m in [regex]::Matches($t, $plane)) {
    $g = $m.Groups
    $h = [regex]::Match($t, 'disp\.mpo: flip3 source ' + $g[1].Value + ' ' + $g[2].Value + ' #' + $g[3].Value + ' \(Mpo \d+\): (overlay layers 0x[0-9a-f]+ -> 0x[0-9a-f]+, )?\d+ plane\(s\) in the call, port (\d+),')
    if ($h.Success) { $src = $g[1].Value; $port = $h.Groups[2].Value; $win = $g[4].Value; $at = $g[2].Value + ' #' + $g[3].Value; break }
  }
  if (-not $win) {
    $j = [regex]::Match($t, 'disp\.mpo: check source \d+ rejected \(Mpo [^\r\n]*')
    if ($j.Success) { $rej = $j.Value }
    Start-Sleep -Milliseconds 500
  }
}
if (-not $win) {
  if ($rej) { 'no hang injected: the overlay plane was rejected: ' + $rej }
  else { 'no hang injected: no flip3 pass or set line of the 960x540 plane of d3d11probe -mpo on layer 1 or 2 (enabled 1) in ' + $L + ' within 30 s' }
} else {
  'overlay on screen: source ' + $src + ' port ' + $port + ' window ' + $win + ' (flip3 ' + $at + ')'
  & (Join-Path $PSHOME 'pwsh.exe') -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | Where-Object { "$_" -match '^mpo port\d+: ' }
  $o = (Get-Item -LiteralPath $L).Length
  $env:RK_D3D12 = '1'
  $hang = @(& '{pkg}\d3d12probe.exe' -hang 2>&1 | ForEach-Object { "$_" })
  $x = $LASTEXITCODE
  $n = @($hang | Where-Object { $_ -match '^D12P-HANG \S+ step=hang_submit PASS ' }).Count
  $w = [Diagnostics.Stopwatch]::StartNew()
  do { $t = & $since $o; $r = & $count $t 'tdr: RestartFromTimeout done'; if ($r -ge $n) { break }; Start-Sleep -Seconds 1 } while ($w.Elapsed.TotalSeconds -lt 65)
  $ge = & $count $t 'hwq: GPU_ENGINE_TIMEOUT \(node \d+ engine \d+\): '
  $rh = & $count $t 'hwq: reset hw engine node \d+: \d+ group\(s\) terminated, '
  'MPO-TDR d3d12probe -hang exit {0}, {1} hung adapter(s); after {2:N0} s: {3} ResetFromTimeout line(s), {4} RestartFromTimeout done line(s), {7} GPU_ENGINE_TIMEOUT or ResetHwEngine line(s) ({8} GPU_ENGINE_TIMEOUT, {9} ResetHwEngine), {5} ResetEngine escalated to adapter reset, {6} single-engine reset(s) done' -f $x, $n, $w.Elapsed.TotalSeconds, (& $count $t '\] E tdr: ResetFromTimeout: '), $r, (& $count $t 'tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL [^\r\n]*escalate to adapter reset'), (& $count $t 'tdr: ResetEngine node \d+: done in '), ($ge + $rh), $ge, $rh
  $hang | Where-Object { $_ -match '^(D12P-HANG \S+ step=(hang_submit|fence_wait|removed_reason) |RESULT )' }
}
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
'MPO-TDR done'
'@)
          # 两个前提：探针的叠加平面上了屏，注入之后有超时恢复（软件调度由系统判超时）。取不到时切片判 INVALID，原文接场景输出的前几行读数。
          Capture = @(
            @{ Name = 'onscreen'; Pattern = '^overlay on screen: source (?<value>\d+) port \d+ window [A-Z]+[0-9]'; Premise = 'The 960x540 overlay plane of d3d11probe -mpo is on screen (a flip3 pass or set line with it on layer 1 or 2) before the hang is injected.' }
            @{ Name = 'recovered'; Pattern = '^MPO-TDR d3d12probe -hang .*: (?<value>[1-9]\d*) ResetFromTimeout line\(s\)'; Premise = 'The d3d12probe -hang injection led to a TDR recovery: at least one E tdr: ResetFromTimeout line in the kernel log after the hang.' }
          ) }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      # 叠加平面被多平面核对拒绝、没有上屏：这台显示器与接口的组合测不了本项，判 SKIP，原文接被拒的那一行。
      SkipWhen = @(
        @{ Id = 'rejected'; From = 'scene'; Present = @('(?m)^no hang injected: the overlay plane was rejected: '); Quote = '^no hang injected: the overlay plane was rejected: '
          Text = 'the multiplane check rejected the overlay plane of d3d11probe -mpo (for example an AFBC plane on a port with no cluster window), so there was no open overlay window to close and no hang was injected' }
      )
      # 场景一步写的那一行：叠加平面所在的源、口与窗口，closed 按它判。
      Extract  = @(
        @{ Name = 'overlay'; From = 'scene'; Pattern = '^overlay on screen: source (?<source>\d+) port (?<port>\d+) window (?<win>[A-Z]+[0-9])' }
      )
      Checks   = @(
        @{ Id = 'hang'; From = 'scene'; Kind = 'match'; Pattern = '^D12P-HANG a\d+ step=hang_submit PASS ' }
        @{ Id = 'reset'; From = 'scene:klog'; Kind = 'match'; Pattern = 'tdr: ResetFromTimeout done' }
        # 关掉的窗口清单写作 port <口> <窗口>[, …]，以分号结束；记下的口与窗口在清单里任一位置都算。
        @{ Id = 'closed'; ForEach = 'overlay'; From = 'scene:klog'; Kind = 'match'
          Pattern = 'disp\.mpo: planes reset \(tdr reset\): overlay windows closed: (port \d+ [A-Z]+[0-9], )*port {port} {win}[,;]' }
        @{ Id = 'restart'; From = 'scene:klog'; Kind = 'match'; Pattern = 'disp\.mpo: planes reset \(tdr restart\): overlay windows closed: ' }
        @{ Id = 'recovery'; From = 'scene:klog'; Kind = 'match'; Pattern = 'tdr: RestartFromTimeout done' }
        @{ Id = 'overlay'; From = 'scene'; Kind = 'info'; Pattern = '^overlay on screen: ' }
        # 注入前 gpudiag disp 读回的口与叠加窗口（驱动当时的状态），与 overlay 一行对照。
        @{ Id = 'disp'; From = 'scene'; Kind = 'info'; Pattern = '^mpo port\d+: source \d+, [1-9]\d* plane\(s\), overlay [A-Z]+[0-9] \(enabled 1\)' }
        @{ Id = 'flip3'; From = 'scene:klog'; Kind = 'info'; Pattern = 'disp\.mpo: flip3 source \d+ (?:pass|set) #\d+ \(' }
        # 注入之后的读数：几次超时恢复、几次升级整卡复位、几次单引擎复位（开关没有生效时只有单引擎复位）。
        @{ Id = 'tdr'; From = 'scene'; Kind = 'info'; Pattern = '^MPO-TDR d3d12probe -hang ' }
        @{ Id = 'escalate'; From = 'scene:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL .*escalate to adapter reset' }
      )
    }
    # 源只接 Type-C 的 DP 输出时的多平面（目标 2 没有叠加图层池）。开发板实测的接法：Linkr 接第二个 HDMI 口作主显示器
    # （源 0），Pixio 经 USB-C 接 DP（源 1、目标 2），扩展模式。驱动对只接目标 2 的源不给叠加平面：多平面核对求不到端口，
    # 写一次 W 行 "has no port: … the source feeds target 2 (displayport) only and has no overlay pool"（每个源每次加载
    # 只写第一次，所以只记 INFO），源 2 自己的单平面放行一次写 "check source 2 accepted"。系统随之全程合成。
    # 一步做完：display-topo 取目标 2 活动路径的源号与 gdi 名，按 System.Windows.Forms.Screen 的次序（与探针的
    # EnumDisplayMonitors 同一次序）换成显示器序号，写 DP-ROUTE；再在这台显示器上运行 d3d11probe -mpo（移动 6 s、静止 10 s）。
    # 判：探针 PASS；呈现统计全是合成（overlay=0，composed 大于 0）；这个源没有任何层 1 以上开着的翻页；内核日志干净。
    # 目标 2 不在桌面里时判 SKIP。用时估算：display-topo 约 5 s，探针约 20 s，开发板未实测，预算取 60 s。
    @{
      Name      = 'dp-source'
      Minutes   = 2
      Seconds   = 60
      Visible   = 'slow'
      Screen    = 'On the display on the Type-C DP output: a 960x540 dark grey window with a 48x48 teal square that pans slowly for 6 s, then rests for 10 s; no reset'
      Preflight = @{
        Checks = @(
          @{ Id = 'display'; Kind = 'value'; Value = '{fact:display.paths}'; Min = 1 }
        )
      }
      Steps    = @(
        @{ Name = 'probe'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$pw = Join-Path $PSHOME 'pwsh.exe'
$t = @(& $pw -NoProfile -File (Join-Path '{pkg}' 'display-topo.ps1') -Mode query 2>&1 | ForEach-Object { "$_" })
$src = $null; $tgt = $null; $gdi = $null
foreach ($l in $t) { if ($l -match '\bpath\[\d+\] rk=yes .* source=(\d+) target=(\d+) active=True .* output=DISPLAYPORT_\w+ .* gdi=(\S+)') { $src = $Matches[1]; $tgt = $Matches[2]; $gdi = $Matches[3] } }
if ($null -eq $gdi) { 'DP-ROUTE none: display-topo lists no active path on the DisplayPort output'; exit 0 }
Add-Type -AssemblyName System.Windows.Forms
$sc = @([System.Windows.Forms.Screen]::AllScreens)
$idx = 0
for ($i = 0; $i -lt $sc.Count; $i++) { if ($sc[$i].DeviceName -eq $gdi) { $idx = $i + 1 } }
if ($idx -eq 0) { "DP-ROUTE none: $gdi is not among $($sc.Count) screen(s)"; exit 0 }
"DP-ROUTE source=$src target=$tgt display=$idx gdi=$gdi"
& (Join-Path '{pkg}' 'd3d11probe.exe') -mpo -display $idx -seconds 6 -hold 10 2>&1 | ForEach-Object { "$_" }
"exit=$LASTEXITCODE"
'@) }
      )
      SkipWhen = @(
        @{ Id = 'no-dp'; From = 'probe'; Present = @('(?m)^DP-ROUTE none'); Quote = '^DP-ROUTE none'
          Text = 'no display on the Type-C DP output is in the desktop, so no source feeds target 2 only' }
      )
      Extract  = @(
        @{ Name = 'dp'; From = 'probe'; Pattern = '^DP-ROUTE source=(?<source>\d+) target=(?<target>\d+) display=(?<display>\d+) ' }
      )
      Checks   = @(
        @{ Id = 'result'; From = 'probe'; Kind = 'match'; Pattern = '^TEST mpo +PASS$' }
        # 呈现统计：目标 2 没有叠加平面，探针的交换链全程合成。
        @{ Id = 'composed'; From = 'probe'; Kind = 'match'; Pattern = '^\s+mpo mode composed=[1-9]\d* overlay=0 ' }
        # 这个源没有任何层 1 以上开着的翻页（只有桌面一层）。
        @{ Id = 'nooverlay'; ForEach = 'dp'; From = 'probe:klog'; Kind = 'absent'
          Pattern = 'disp\.mpo: flip\d+ source {source} (?:pass|set) #\d+ plane \d+: layer [1-9]\d* enabled 1 ' }
        @{ Id = 'clean'; From = 'probe:klog'; Kind = 'klog-clean' }
        @{ Id = 'route'; From = 'probe'; Kind = 'info'; Pattern = '^DP-ROUTE ' }
        @{ Id = 'outputs'; From = 'probe'; Kind = 'info'; Pattern = '^\s+mpo output\[\d+\] ' }
        # 每个源每次加载只写第一次的两行：这一次运行之前写过时这里读不到，只记录。按 DP-ROUTE 的每一项各记一行（ForEach：
        # {source}、{target} 是 Extract dp 的逐项变量，不写 ForEach 时展开不出来，整片判 INVALID）。
        @{ Id = 'noport.{source}'; ForEach = 'dp'; From = 'probe:klog'; Kind = 'info'; Pattern = 'disp\.mpo: \w+ source {source} has no port: .*target {target} \(displayport\)|disp\.mpo: check source {source} accepted' }
        @{ Id = 'rejects'; From = 'probe:klog'; Kind = 'info'; Pattern = 'disp\.mpo: check source \d+ rejected ' }
      )
    }
  )
}
