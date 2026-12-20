# Mali 硬件性能计数器的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”与“判据”两节，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 两个切片都不出画面：kmtprobe 只发 Escape 0x815，vkgfx 在离屏目标上渲染，不建窗口。不需要人在场。
@{
  Schema  = 2
  Module  = 'KMD-DIAG-HWC'
  Title   = 'Mali hardware counters: refused with switch-off by default, sampled with HwCounters 1 and GPU_ACTIVE rising under load'
  Minutes = 3
  Visible = 'none'
  Slices  = @(
    # 开关关闭（缺省）：取 1 个样本，驱动按 switch-off 拒绝，kmtprobe 记 FAIL、末行 exit=1、退出码 1（testing.md
    # “开关关闭”第 2 步）。前提是开发板没有常设 HwCounters：开关不是 0 时这一片测不到缺省行为，判 INVALID。
    # 驱动加载后第一次被拒才写 W 行，同一次加载里更早的拒绝会把它吃掉，所以那一行只记录。
    @{
      Name    = 'switch-off'
      Seconds = 30
      Needs   = @( @{ Fact = 'reg:Parameters\HwCounters'; Equals = 0; Unmet = 'INVALID'
                      Text = 'Parameters\HwCounters is absent or 0 on the board, so the driver runs with the counters off (the default)' } )
      Steps   = @(
        @{ Name = 'off'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('hwcnt', '-Samples', '1'); TimeoutSec = 30; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'refused'; From = 'off'; Kind = 'match'; Pattern = '^HWCNT sample=1 FAIL .*reason=switch-off' }
        # 末行自报 exit=1，与进程退出码 1 相同时运行器不另核对（文件头 probe-result 一段）。
        @{ Id = 'result'; From = 'off'; Kind = 'match'; Pattern = '^RESULT pass=\d+ fail=[1-9]\d* skip=\d+ exit=1$' }
        @{ Id = 'nostart'; From = 'off:klog'; Kind = 'absent'; Pattern = 'start device: hardware counters ' }
        @{ Id = 'nohwc'; From = 'off:klog'; Kind = 'absent'; Pattern = '\] [IWE] hwc: ' }
        @{ Id = 'refusal'; From = 'off:klog'; Kind = 'info'; Pattern = 'escape HWC_SAMPLE refused: HwCounters 0 ' }
      )
    }
    # 开关打开：HwCounters = 1（诊断开关，缺省 0），组首重启 GPU 设备，组末运行器恢复原值并重启。
    #   1. idle：再在桌面静止时取 5 个样本、间隔 1000 ms。前提：开关进了这一次加载。判法不看内核日志的加载行
    #      （几十秒就轮转一次，加载行早被转走，开发板实测因此两次判 INVALID）：0x815 的受理与拒绝都由驱动按 StartDevice
    #      读到的 HwCounters 判，第 1 个样本被受理就是“HwCounters 1 生效于这一次加载”，脚本写出 HWC switch=on；
    #      被拒时写 HWC switch=none reason=<驱动的 reason>（switch-off = 开关没进本次加载、not-active = 环或使能不成），
    #      切片判 INVALID，不跑后面的步骤。HWCLOG 那几行另按跨轮转读取（当前文件与 .log.1..16），只作记录。
    #   2. busy：后台起 vkgfx 的 `--loop`（只提交、不核对的持续负载，见 testing.md 第 5 步），等它的输出里出现第一行
    #      `LOOP submits=<累计提交数>`、且那一刻 vkgfx 进程还在，再取 5 个样本、间隔 500 ms；取样后再读一次同一行里的
    #      提交数。窗口里涨了才算负载成立（这段时间它在一直提交），然后才判计数器读数。原来的负载是 `vkgfx -s 2048`：每项
    #      只提交一次（submit+wait 14～18 ms），之后在 CPU 上逐像素核对 2048×2048（`verify_image`），2.5 秒的窗口落在核对里，
    #      GPU 一行活都不做，判据只能在负载侧判 INVALID（连续两轮）。核对不了的写法（TEST 行、进程在）判不出“负载在窗口里
    #      到底有没有提交”，所以要负载自己的提交计数。
    #      计数不涨、进程/作业停了、出现 TIMEOUT 或 ERROR 时写 HWC busy load=none 与原因，这一步按前提判 INVALID，不判 FAIL：
    #      负载没在提交时读数不说明计数器。计数不涨的那一行原文写明是“负载的提交被挡住”，下一步查 GpuHwcSample 与 Escape
    #      0x815 持有 Dev->ReqLock、CtlLock 的时长。
    # 两步各自从 HWCNT summary 的 gpu_active 列表算数：第 1 个样本累计了从设备启动（或上一次取样之后）到第一次读取
    # 之间的整圈样本（实测 idle 的它 data_samples=32/32、GPU_ACTIVE=41586100，busy 的它 5/5、8793920，都是上一段的
    # 累计），不能与后 4 个同样本尺度的读数一起比，所以两步都丢掉第 1 个样本，其余按 IntervalMs 折算成每毫秒的
    # GPU_ACTIVE（idle 除以 1000、busy 除以 500）。idle 取最大值，busy 取最小值。判据“vkgfx 期间明显增大”写成 busy 的
    # 每毫秒最小值大于 idle 的每毫秒最大值（期望值由同一次运行的静止读数推出，不设固定门槛）。
    @{
      Name     = 'counters'
      Minutes  = 3
      Seconds  = 150
      Why      = 'diagnostic: HwCounters is an experimental switch (default 0, read at device start), so the group restarts the GPU device to set it and again to restore it (about 20 s each); the idle step reads the hardware-counter startup lines across the rotated kernel logs (the current file and .log.1..16, recorded only) and takes 5 samples 1000 ms apart (the first sample is dropped: it covers the whole ring since the device start); the switch, the ring and the enable mask are judged from that first sample, not from the log, which rotates every few tens of seconds; the busy step starts the vkgfx loop (sustained submits, no CPU check), waits for its first LOOP progress line carrying the submit count of the load (up to 20 s), takes 5 samples 500 ms apart (the first sample is dropped) and reads that count again: a count that rose means the load kept submitting, a flat one means its submits were held up; about 100 s in all, budget 150 s.'
      Switches = @(
        @{ Name = 'HwCounters'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'idle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90; KernelLog = $true
           Capture = @(
             # 前提不再从内核日志取：0x815 的受理与拒绝都由驱动按 StartDevice 读到的 HwCounters 判，第 1 个样本被受理
             # 就说明开关进了这一次加载。原来按“加载行之后的 start device: hardware counters on”判，而内核日志几十秒
             # 就写满一份（缺省 64 MiB × 4 份）并轮转，加载行早被转走，开发板实测因此判 INVALID（“HWCLOG none: no
             # driver load line …”），其实那一次的 5 个样本全部取到了。
             @{ Name = 'hwc_on'; Pattern = '^HWC switch=(?<value>on)\b'
                Premise = 'HwCounters 1 reached this driver load: the driver accepted the first sample of this step (it compares the value read at device start, so acceptance means the switch is on for this load).' }
             @{ Name = 'idle_max_per_ms'; Pattern = '^HWC idle gpu_active_per_ms_max=(?<value>\d+)$' }
           )
           Args = @('-NoProfile', '-Command', @'
$f = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
# 驱动日志按 Parameters\LogFileMaxMB 与 LogFilesKeep 轮转（缺省 64 MiB、4 份：rk3588gpu-kernel.log 与 .log.1..N，
# 驱动把当前文件改名为 .log.1、其余后移一位）。内核日志几十秒就写满一份，上一次加载的那几行常常已经被转走：第 0f4d
# 批只读当前文件末 2 MB，写出 “HWCLOG none: no driver load line”。改成跨轮转读：按新到旧逐代（当前文件、.log.1、
# .log.2 …）从尾向前按 1 MiB 块找最后一条加载行，找到就接上其后 64 KiB 取这一段里的 hardware counters 与 hwc: 各行。
# 每代最多扫 64 MiB（一整份）、合计最多 128 MiB，找不到时写原因。这几行只作记录：前提与环、使能改由本次取到的样本核（HWC switch
# 与 HWCNT 行），日志转走也不影响判定。
$pat = [regex]'(?m)^\[[^\]\r\n]*\] I rk3588gpu \S+ loaded \(WDDM'
$keep = [regex]'(start device: hardware counters |\] [IWE] hwc: )'
$found = $false
if (-not (Test-Path -LiteralPath $f -PathType Leaf)) {
  'HWCLOG none: no kernel log file at ' + $f + '; set Parameters\LiveLog = 1 and restart the GPU device'
  $found = $true
}
[long]$scanned = 0
foreach ($g in @('') + @(1..16 | ForEach-Object { '.' + $_ })) {
  if ($found -or $scanned -ge 128MB) { break }
  $p = $f + $g
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { continue }
  $s = [IO.File]::Open($p, 'Open', 'Read', 'ReadWrite, Delete')
  try {
    [long]$len = $s.Length; [long]$back = 0
    while (-not $found -and $back -lt $len -and $back -lt 64MB -and $scanned -lt 128MB) {
      [long]$n = [Math]::Min(1MB, $len - $back)
      [void]$s.Seek($len - $back - $n, 'Begin')
      $b = [byte[]]::new($n); $r = 0
      while ($r -lt $n) { $x = $s.Read($b, $r, $n - $r); if ($x -le 0) { break }; $r += $x }
      $txt = [Text.Encoding]::UTF8.GetString($b, 0, $r)
      $scanned += $n
      $mm = $pat.Matches($txt)
      if ($mm.Count -gt 0) {
        $at = $mm[$mm.Count - 1].Index
        $txt = $txt.Substring($at, [Math]::Min(64KB, $txt.Length - $at))
        [long]$fwd = [Math]::Min(64KB, $back)
        if ($fwd -gt 0) {
          [void]$s.Seek($len - $back, 'Begin')
          $fb = [byte[]]::new([int]$fwd); $fr = 0
          while ($fr -lt $fwd) { $x = $s.Read($fb, $fr, [int]$fwd - $fr); if ($x -le 0) { break }; $fr += $x }
          $txt = $txt + [Text.Encoding]::UTF8.GetString($fb, 0, $fr)
        }
        @($txt -split '\r?\n' | Where-Object { $keep.IsMatch($_) }) | ForEach-Object { 'HWCLOG ' + $_ }
        $found = $true
      }
      $back += $n
    }
  } finally { $s.Dispose() }
}
if (-not $found) {
  'HWCLOG none: no driver load line in the newest 128 MiB of ' + $f + ' and rk3588gpu-kernel.log.1..16 (the log rotated past the load; the switch, the ring and the enable mask are read from the samples below)'
}
$o = @(& '{pkg}\kmtprobe-arm64.exe' hwcnt -Samples 5 -IntervalMs 1000); $c = $LASTEXITCODE
# 前提（开关进了这一次加载）由样本自己说：0x815 的受理与拒绝都由驱动按 StartDevice 读到的 HwCounters 判，第 1 个样本
# 被受理就说明开关是 1。拒绝时把驱动的 reason 写出来：switch-off = 开关没进本次加载；not-active = 开关是 1 但环或使能
# 不成。两种都让本片判 INVALID（读数不说明计数器），不判 FAIL。
$sw = 'none'
$why = 'no HWCNT sample line from the probe'
$bad = @($o | Where-Object { $_ -match '^HWCNT sample=1 FAIL .*reason=(\S+)' })
if ($bad.Count -gt 0) { $why = ($bad[0] -replace '^.*reason=(\S+).*$', '$1') }
elseif (@($o | Where-Object { $_ -match '^HWCNT sample=1 ms=\d+' }).Count -gt 0) { $sw = 'on' }
if ($sw -eq 'on') { 'HWC switch=on first_sample=ok' } else { 'HWC switch=none reason=' + $why }
$o
$m = $o | Where-Object { $_ -match '^HWCNT summary ok=\d+ of \d+ gpu_active=([0-9,]+)' } | Select-Object -Last 1
if ($m -and $Matches[1]) {
  $p = @($Matches[1] -split ',' | Select-Object -Skip 1 | ForEach-Object { [uint64][Math]::Floor([uint64]$_ / 1000) })
  if ($p.Count -ge 1) { 'HWC idle gpu_active_per_ms=' + ($p -join ','); 'HWC idle gpu_active_per_ms_max=' + (($p | Measure-Object -Maximum).Maximum) }
  else { 'HWC idle gpu_active_per_ms_max=none (the summary has no sample after the first one)' }
}
else { 'HWC idle gpu_active_per_ms_max=none (no HWCNT summary line with values)' }
exit $c
'@) }
        @{ Name = 'busy'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
           Capture = @(
             # 前提：负载在窗口里一直在提交——取样前读到一行 LOOP submits=<累计>，取样后同一个数变大，负载还在，没有 TIMEOUT/ERROR。
             # 取不到时这一步 INVALID（不判 FAIL），原文写原因与输出后几行；计数不涨时原文写明是负载的提交被挡住。
             @{ Name = 'load'; Pattern = '^HWC busy load=(?<value>ok) \S+'
                Premise = 'The vkgfx load kept submitting: a submit count before the first sample, a higher one after the 5-sample window, the load still alive afterwards, and no TIMEOUT or ERROR line.' }
             @{ Name = 'busy_min_per_ms'; Pattern = '^HWC busy gpu_active_per_ms_min=(?<value>\d+)$' }
           )
           Args = @('-NoProfile', '-Command', @'
Get-Process -Name vkgfx -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
$e = '{pkg}\vulkan\vkgfx.exe'
# 负载用 vkgfx 的 --loop：只提交、不核对。一次运行里反复提交同一个命令缓冲，按时长结束，每 25 次打一行 LOOP（带累计提交数）。
# 原来用 -s 2048 逐项运行：每项只提交一次（submit+wait 14～18 ms），随后在 CPU 上逐像素核对 2048×2048，2.5 秒的取样窗口落在
# 核对里时 GPU 一行活都不做，“有没有 TEST 行”判不出窗口里到底有没有提交。60 秒盖住启动、等待与 5 个样本（2.5 s）。
$j = Start-Job { param($e) & $e -s 2048 -t 20000 -q --loop 60 --loop-every 25; 'VKGFX run exit=' + $LASTEXITCODE } -ArgumentList $e
$o = @(); $c = 1; $load = 'none'; $why = ''
$first = ''; $before = 0; $after = 0
# 先等负载真的开始提交：输出里第一行 LOOP submits=<n>（最多 20 s），同时那一刻 vkgfx 进程要在。
for ($k = 0; $k -lt 200; $k++) {
  $a = @(Receive-Job -Job $j -Keep -ErrorAction SilentlyContinue)
  $s = @($a | Where-Object { $_ -match '^LOOP submits=(\d+) ' })
  if ($s.Count -ge 1) {
    $first = $s[$s.Count - 1]
    if ($first -match '^LOOP submits=(\d+) ') { $before = [int]$Matches[1] }
    if (Get-Process -Name vkgfx -ErrorAction SilentlyContinue) { $load = 'running'; break }
    if ($j.State -ne 'Running') { $why = 'the vkgfx loop stopped before the first sample'; break }
    Start-Sleep -Milliseconds 100; continue
  }
  if ($j.State -ne 'Running') { $why = 'the vkgfx loop stopped before its first LOOP line: the load never reached a submit'; break }
  Start-Sleep -Milliseconds 100
}
if ($load -ne 'running' -and -not $why) {
  $why = 'the vkgfx loop printed no LOOP line in 20 s: it did not reach its submit loop, so no submission covers the sample window'
}
$alive = $false; $jobRunning = $false
if ($load -eq 'running') {
  $o = @(& '{pkg}\kmtprobe-arm64.exe' hwcnt -Samples 5 -IntervalMs 500); $c = $LASTEXITCODE
  $alive = [bool](Get-Process -Name vkgfx -ErrorAction SilentlyContinue)
  $jobRunning = ($j.State -eq 'Running')
  # 取样后再读一次负载自己的提交计数（同一行 LOOP 里的累计数）：窗口里涨了才算负载成立。
  $t = @(@(Receive-Job -Job $j -Keep -ErrorAction SilentlyContinue) | Where-Object { $_ -match '^LOOP (submits|done)=(\d+) ' })
  $after = $before
  if ($t.Count -ge 1 -and ($t[$t.Count - 1] -match '^LOOP (?:submits|done)=(\d+) ')) { $after = [int]$Matches[1] }
  if (-not $alive -and -not $jobRunning) { $load = 'none'; $why = 'the vkgfx loop stopped during the 5-sample window' }
  elseif ($after -le $before) {
    $load = 'none'
    $why = 'the vkgfx load submitted ' + $before + ' command buffer(s) before the first sample and ' + $after + ' after the last one: no submission went in during the 2.5 s window, so the readings say nothing about the counters. This is the load being held up, not a counter fault: if it repeats, measure how long GpuHwcSample and Escape 0x815 hold Dev->ReqLock and CtlLock'
  }
}
Stop-Job $j; $jo = @(Receive-Job $j -ErrorAction SilentlyContinue); Remove-Job $j -Force
Get-Process -Name vkgfx -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
$fails = @($jo | Where-Object { $_ -match '^TIMEOUT:|^ERROR: |^LOOP .* fail' }).Count
if ($load -eq 'running') {
  if ($fails -ne 0) { $load = 'none'; $why = 'the vkgfx loop printed a TIMEOUT or ERROR line' }
  else { $load = 'ok' }
}
if ($load -eq 'ok') { 'HWC busy load=ok alive_after=' + $(if ($alive) { 'yes' } else { 'no' }) + ' job=' + $(if ($jobRunning) { 'running' } else { 'stopped' }) + ' submits=' + $before + '->' + $after + ' fails=0 first: ' + $first }
else {
  'HWC busy load=none reason=' + $why
  $jo | Where-Object { $_ -match '^VKGFX run |^LOOP |^TEST |^RESULT |^TIMEOUT:|^ERROR: ' } | Select-Object -Last 6
}
$o
$m = $o | Where-Object { $_ -match '^HWCNT summary ok=\d+ of \d+ gpu_active=([0-9,]+)' } | Select-Object -Last 1
if ($m -and $Matches[1]) {
  $p = @($Matches[1] -split ',' | Select-Object -Skip 1 | ForEach-Object { [uint64][Math]::Floor([uint64]$_ / 500) })
  if ($p.Count -ge 1) { 'HWC busy gpu_active_per_ms=' + ($p -join ','); 'HWC busy gpu_active_per_ms_min=' + (($p | Measure-Object -Minimum).Minimum) }
  else { 'HWC busy gpu_active_per_ms_min=none (the summary has no sample after the first one)' }
}
else { 'HWC busy gpu_active_per_ms_min=none (no HWCNT summary line with values)' }
exit $c
'@) }
      )
      Checks   = @(
        # 计数环映射、使能掩码与固件应答：改由本步取到的第 1 个样本核（testing.md “开关打开”第 3 步与第 4 步）。
        # 原来读启动日志的四行（hwc: ring buffer / hwc: enable: / hwc: enabled after / hwc: counters not enabled），
        # 而内核日志几十秒轮转一次，加载时的那四行常常已经转走（开发板实测连前提都没过）。样本行里 ring_gva 非 0 就是
        # 环映射好了、enable 掩码非 0 就是计数器开着、perfcnt_status=0 就是 PERFCNT_EN 应答了；这三项都要一直维持到取样
        # 那一刻，比加载时的日志行更强。启动日志的那几行仍作为 HWCLOG 记录在输出里，供人看。
        @{ Id = 'ring'; From = 'idle'; Kind = 'match'
           Pattern = '^HWCNT sample=1 ms=\d+ .*ring_gva=0x[0-9a-f]*[1-9a-f][0-9a-f]* ' }
        @{ Id = 'enable'; From = 'idle'; Kind = 'match'
           Pattern = '^HWCNT sample=1 ms=\d+ .*\benable=0x[0-9a-f]*[1-9a-f][0-9a-f]* ' }
        @{ Id = 'enabled'; From = 'idle'; Kind = 'match'
           Pattern = '^HWCNT sample=1 ms=\d+ .*\bperfcnt_status=0x0 ' }
        @{ Id = 'notenabled'; From = 'idle'; Kind = 'absent'; Pattern = 'reason=not-active' }
        # 静止与负载期间各 5 次取样都成功：一行汇总 ok=5 of 5，末行 fail=0、exit=0，有块行。
        @{ Id = 'idle.result'; From = 'idle'; Kind = 'probe-result' }
        @{ Id = 'idle.ok'; From = 'idle'; Kind = 'match'; Pattern = '^HWCNT summary ok=5 of 5 ' }
        @{ Id = 'idle.blocks'; From = 'idle'; Kind = 'match'; Pattern = '^HWCNT sample=\d+ block=\S+ ts=0x' }
        @{ Id = 'busy.result'; From = 'busy'; Kind = 'probe-result' }
        @{ Id = 'busy.ok'; From = 'busy'; Kind = 'match'; Pattern = '^HWCNT summary ok=5 of 5 ' }
        @{ Id = 'busy.shader'; From = 'busy'; Kind = 'match'; Pattern = '^HWCNT sample=\d+ block=\S+ .*\b(FRAG_ACTIVE|COMPUTE_ACTIVE|SHADER_CORE_ACTIVE)=[1-9]' }
        @{ Id = 'notimeout'; From = 'busy'; Kind = 'absent'; Pattern = 'reason=timeout' }
        # GPU_ACTIVE 在负载期间增大：两步都丢掉第 1 个样本，其余按 IntervalMs 折算成每毫秒的值，负载期间最小的一个
        # 大于静止时最大的一个。折算前的原值由同一步的 HWCNT summary（readings 两行）与 perms 两行一起记录。
        @{ Id = 'rises'; Kind = 'value'; Value = '{busy_min_per_ms}'; Min = '{idle_max_per_ms}+1' }
        @{ Id = 'readings'; From = 'busy'; Kind = 'info'; Pattern = '^HWCNT summary ' }
        @{ Id = 'idle.readings'; From = 'idle'; Kind = 'info'; Pattern = '^HWCNT summary ' }
        @{ Id = 'idle.perms'; From = 'idle'; Kind = 'info'; Pattern = '^HWC idle gpu_active_per_ms=' }
        @{ Id = 'busy.perms'; From = 'busy'; Kind = 'info'; Pattern = '^HWC busy gpu_active_per_ms=' }
        @{ Id = 'busy.load'; From = 'busy'; Kind = 'info'; Pattern = '^HWC busy load=' }
        # 必须停止的一类：固件超时、CS 故障、超时恢复（klog-clean 按 tools\lib\kernel-faults.ps1 认）。
        @{ Id = 'idle.klog'; From = 'idle:klog'; Kind = 'klog-clean' }
        @{ Id = 'busy.klog'; From = 'busy:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
