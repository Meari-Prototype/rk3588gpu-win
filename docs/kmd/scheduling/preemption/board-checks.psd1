# 抢占的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试：挂起确认永远不来”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-SCH-PRMT'
  Title   = 'Preemption: a CSG suspend whose ack never arrives escalates to TERMINATE, and the TDR then runs the CRU hard reset and the GPU power-domain cycle'
  Minutes = 9
  # 切片本身不建窗口、不读画面；整卡复位与整板重启各让桌面黑一次（设备重启/超时恢复允许的单次，P0 允许）。
  Visible = 'none'
  Slices  = @(
    # 只能走测试开关的恢复路径：TdrSoftResetFail = 2 让 CSG 挂起的确认永远不到——
    # 固件已经确认也当没确认（group.c 的 RkgSuspAckDropArmed），请求到中途抢占的 900 ms 上限后升级成终止，先写
    # “suspend stuck”的现场（停设备时那一类现场），再走整卡复位里的软复位失败（同一个开关值 1 的那一条）。
    # EngineReset = 0 让挂死升级整卡复位，HwSch = 0 强制软件调度、挂死走 ResetEngine 这一路（硬件调度的 ResetHwEngine
    # 与它共用复位核心 engreset.c 的 RkgEngineResetRun，同样读 EngineReset、为 0 时回失败升级整卡复位）。
    # 组首写三个开关并重启 GPU 设备，组末由运行器恢复原值并重启；切片末尾另有一整板重启：升级与复位若在总线空闲闸门
    # 不过时进了 BROKEN，这一次开机不再跑同批其它切片，重启把开发板交回干净状态。
    # 开关只对「设定之后的那一次设备启动」生效（一次失败变成每次开机都蓝屏的由来）：本次开机的第一次 StartDevice 读到残留值
    # 不注入、写一行 left over from the previous boot（device.c 的 GpuReadTdrSoftResetFailSwitch，判据同 StartFailAt），
    # 所以组首的“写开关 + 重启 GPU 设备”照常注入，而开机随系统加载那一次不会。值 2 的那一次丢确认也只丢一次
    # （Dev->TdrSoftResetFailUsed）：丢掉的那笔请求推进到升级，之后的挂起照常确认，一次注入只造一次挂死——否则每次
    # 抢占都重现，系统 60 s 里的 5 次超时恢复会被用光、第 6 次 dxgkrnl 直接蓝屏 0x116（转储与栈见 testing.md 同名一节）。
    #   1. 前提：本次驱动加载读到注入（启动行 `start device: TDR soft reset failure injection 2`）。读不到时本片判
    #      INVALID，不跑后面的步骤（装的驱动不对，不是被测功能的错）。
    #   2. 长任务模式：kmtsmoke -LongMs 3000 用两个上下文逼出 VidSch 对长包的抢占。挂起确认被注入丢弃，组到 900 ms
    #      升级成终止，扣着节点 0 的栅栏等 TDR；系统在 TdrDelay（2 s）之后发整卡复位。
    #   3. 判据是次序：注入行 → 升级行 → 挂起现场的行 → 软复位判失败 → 脉冲 CRU SRST_GPU → 以 GPU 总线空闲为闸门断电
    #      再上电 → 重载固件并启动 MCU → ResetFromTimeout 完成。没有 `fw: Failed to boot MCU`，也没有下一次启动的
    #      残留状态行。
    #   4. 再跑一次普通 kmtsmoke：末行 RESULT PASS，证明复位之后新提交照常完成（TDR 之前打开的句柄已失效）。
    # 这一段在开发板上从没走过（10-21 以来只有一次脉冲，电源域一段一次也没有），所以 verify_tier 是 L3。
    @{
      Name     = 'susp-ack-drop'
      Minutes  = 9
      Seconds  = 300
      Why      = 'fault injection: TdrSoftResetFail = 2 is a test-only value (default 0, no INF value): the firmware-acked CSG suspend is treated as not arrived, so the request escalates to TERMINATE and the suspend-stuck read runs, and the TDR soft reset is reported as timed out so the CRU hard reset and the GPU power-domain cycle run; EngineReset 0 makes the hang escalate to an adapter reset and HwSch 0 forces software scheduling (ResetHwEngine does not read EngineReset); the switch takes effect only for the device start after it is set (a value left over from the previous boot is ignored on the first start of that boot, one line in the kernel log) and value 2 drops exactly one CSG suspend ack per device start, so one injection makes one hang. Estimated ~250 s on the board: one GPU device restart for the three switches (~20 s), one -LongMs 3000 run with a 25 s wait for the adapter reset (~40 s), one plain kmtsmoke (~20 s), three kernel log reads (~30 s), the group restore restart (~20 s) and the closing board reboot (~120 s with the wait for Windows); budget 300 s. The adapter reset blanks the desktop once, which the P0 rule allows for a device restart.'
      Switches = @(
        @{ Name = 'TdrSoftResetFail'; Value = 2; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'EngineReset';      Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'HwSch';            Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # 前提：注入进了这一次驱动加载。只读内核日志（LiveLog = 1 时存在；文件不在时出一行原因，判 INVALID）。
        # 从最后一次驱动加载行起取，避免把上一次开机的启动行当成这次的。
        @{ Name = 'armed'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Capture = @{ Name = 'armed'; Pattern = 'start device: TDR soft reset failure injection 2'
             Premise = 'TdrSoftResetFail = 2 reached this driver load: after the last driver load line the kernel log says "start device: TDR soft reset failure injection 2, CSG suspend ack dropped".' }
           Args = @('-NoProfile', '-Command', @'
$f = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
if (-not (Test-Path -LiteralPath $f)) { 'NO-KLOG: no kernel log file at ' + $f + '; set Parameters\LiveLog = 1 and restart the GPU device'; return }
# 最后一次驱动加载行及其后的各行：驱动写穿内核日志约 300 KB/s（开发板实测：GPU 设备重启后 132 秒长到 48 MB），
# 文件缺省 64 MiB 一份、保留 4 份，几十秒就写满并轮转，只读当前文件末尾 N MB 找加载行时它早已在窗口之外（同一片的
# restart-on-klog 里那行就在当前文件里）。按代（当前文件、.log.1 … .log.16）从尾向前按 1 MiB 块找，合计最多扫 256 MiB；
# 找到后从加载行（Before 大于 0 时从它之前约那么多字节）起取其后 2 MiB：加载行之后一秒内的 start device 各行都在其中。
function Read-FromLoad([string]$p, [long]$Before = 0) {
  $pat = [regex]'(?m)^\[[^\]\r\n]*\] I rk3588gpu [0-9.]+ loaded \('
  [long]$scanned = 0
  foreach ($g in @('') + @(1..16 | ForEach-Object { '.' + $_ })) {
    $q = $p + $g
    if (-not (Test-Path -LiteralPath $q -PathType Leaf)) { continue }
    $f = [IO.File]::Open($q, 'Open', 'Read', 'ReadWrite, Delete')
    try {
      [long]$len = $f.Length; [long]$back = 0
      while ($back -lt $len -and $scanned -lt 256MB) {
        [long]$n = [Math]::Min(1MB, $len - $back); [long]$at = $len - $back - $n; [void]$f.Seek($at, 'Begin')
        $b = [byte[]]::new([int]$n); $r = 0
        while ($r -lt $n) { $x = $f.Read($b, $r, [int]($n - $r)); if ($x -le 0) { break }; $r += $x }
        $scanned += $n
        if (-not $pat.IsMatch([Text.Encoding]::UTF8.GetString($b, 0, $r))) { $back += $n; continue }
        [long]$a0 = [Math]::Max([long]0, $at - $Before); [long]$a1 = [Math]::Min($len, $at + $n + 2MB); [void]$f.Seek($a0, 'Begin')
        $fb = [byte[]]::new([int]($a1 - $a0)); $fr = 0
        while ($fr -lt ($a1 - $a0)) { $x = $f.Read($fb, $fr, [int]($a1 - $a0 - $fr)); if ($x -le 0) { break }; $fr += $x }
        $txt = [Text.Encoding]::UTF8.GetString($fb, 0, $fr); $mm = $pat.Matches($txt)
        return $txt.Substring([Math]::Max(0, $mm[$mm.Count - 1].Index - [int]$Before)) -split '\r?\n'
      }
    } finally { $f.Dispose() }
  }
  return @()
}
$t = @(Read-FromLoad $f)
if ($t.Count -eq 0) { 'NO-KLOG: no driver load line in the newest 256 MiB of ' + $f + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
@($t | Where-Object { $_ -match 'failure injection 2|start device: OK|leftover hard reset' }) | ForEach-Object { 'ARMED ' + $_ }
'@) }
        # 长任务模式逼出抢占：确认被注入丢弃，组到 900 ms 升级成终止，系统 2 s 后发整卡复位。等的时长写在 Why 里；
        # 日志行在后面的判据里读，这一步的输出不判退出码（设备移除时 kmtsmoke 自己会失败）。
        @{ Name = 'load'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150; KernelLog = $true
           Args = @('-NoProfile', '-Command',
             '& ''{pkg}\kmtsmoke-arm64.exe'' -LongMs 3000 -Timeout 10000 | Out-Null; Start-Sleep -Seconds 25; ''PREEMPT-DONE''; exit 0') }
        # 读数窗口：注入不一定是 load 这一步触发的。开关组首重启 GPU 设备之后桌面在一秒内就抢占一次，这一次丢确认被它用掉，
        # 轮不到 load 的 kmtsmoke（load 一步保留：桌面没抢先时仍由它触发）。所以从最后一次驱动加载行起读到内核日志末尾——
        # 跨代按 .log.N 由旧到新接到当前文件，合计最多 16 MiB——只把这一串有关的行写进这一步的输出。
        # 九项判据与 nobootfail、noleftover、readings 都读这一步（读 load:klog 时只看得到 load 那一步期间的几千行）。
        @{ Name = 'load-trace'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
           Args = @('-NoProfile', '-Command', @'
$f = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
if (-not (Test-Path -LiteralPath $f)) { 'KLOG-WINDOW missing: no kernel log file at ' + $f + '; set Parameters\LiveLog = 1 and restart the GPU device'; return }
# 最后一次驱动加载行：按代（当前文件、.log.1 … .log.16）从新到旧、每代从尾向前按 1 MiB 块找，合计最多扫 256 MiB。
$pat = [regex]'(?m)^\[[^\]\r\n]*\] I rk3588gpu [0-9.]+ loaded \('
$gens = @('') + @(1..16 | ForEach-Object { '.' + $_ })
$hit = $null; $hitAt = 0
[long]$scanned = 0
foreach ($g in $gens) {
  $q = $f + $g
  if (-not (Test-Path -LiteralPath $q -PathType Leaf)) { continue }
  $fs = [IO.File]::Open($q, 'Open', 'Read', 'ReadWrite, Delete')
  try {
    [long]$len = $fs.Length; [long]$back = 0
    while ($back -lt $len -and $scanned -lt 256MB) {
      [long]$n = [Math]::Min(1MB, $len - $back); [long]$at = $len - $back - $n; [void]$fs.Seek($at, 'Begin')
      $b = [byte[]]::new([int]$n); $r = 0
      while ($r -lt $n) { $x = $fs.Read($b, $r, [int]($n - $r)); if ($x -le 0) { break }; $r += $x }
      $scanned += $n
      $mm = $pat.Matches([Text.Encoding]::UTF8.GetString($b, 0, $r))
      if ($mm.Count -gt 0) { $hit = $g; $hitAt = $at + $mm[$mm.Count - 1].Index; break }
      $back += $n
    }
  } finally { $fs.Dispose() }
  if ($null -ne $hit) { break }
}
if ($null -eq $hit) { 'KLOG-WINDOW missing: no driver load line in the newest 256 MiB of ' + $f + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)'; return }
# 从加载行读到末尾：先本代从加载行起，再是更新的 .log.N-1 … .log.1 与当前文件；总量到 16 MiB 就停在那一代。
$cap = 16MB
$order = @()
for ($i = [array]::IndexOf($gens, $hit); $i -ge 0; $i--) { $order += $gens[$i] }
$parts = [Collections.Generic.List[string]]::new()
$chain = [Collections.Generic.List[string]]::new()
[long]$used = 0; $cut = $false
foreach ($g in $order) {
  $q = $f + $g
  if (-not (Test-Path -LiteralPath $q -PathType Leaf)) { continue }
  $chain.Add($(if ($g -eq '') { 'current' } else { 'log' + $g }))
  $fs = [IO.File]::Open($q, 'Open', 'Read', 'ReadWrite, Delete')
  try {
    [long]$len = $fs.Length; [long]$at = $(if ($g -eq $hit) { $hitAt } else { 0 })
    while ($at -lt $len) {
      [long]$n = [Math]::Min(1MB, $len - $at); [void]$fs.Seek($at, 'Begin')
      $b = [byte[]]::new([int]$n); $r = 0
      while ($r -lt $n) { $x = $fs.Read($b, $r, [int]($n - $r)); if ($x -le 0) { break }; $r += $x }
      if ($r -le 0) { break }
      if ($used + $r -gt $cap) { $cut = $true; break }
      $parts.Add([Text.Encoding]::UTF8.GetString($b, 0, $r)); $used += $r; $at += $r
    }
  } finally { $fs.Dispose() }
  if ($cut) { break }
}
$lines = @(($parts -join '') -split '\r?\n')
# 只留这一串有关的行：注入、升级、挂起现场、软复位判失败、脉冲 CRU、电源域断电再上电、固件重载与 MCU 启动、
# ResetFromTimeout 完成，以及启动一侧的注入与残留状态行。
$keep = 'sched: fault injection TdrSoftResetFail|suspend request not acked|suspend stuck|MCU halt \+ soft reset failed|SRST_GPU hard reset pulsed|GPU power domain cycled|fw: all sections reloaded|fw: MCU booted after|fw: Failed to boot MCU|ResetFromTimeout done|start device: leftover GPU state|start device: TDR soft reset failure injection'
$sel = @($lines | Where-Object { $_ -match $keep })
'KLOG-WINDOW from-load=' + $hitAt + ' generations=' + ($chain -join ',') + ' bytes=' + $used + ' lines=' + $lines.Count + ' kept=' + $sel.Count + $(if ($cut) { ' (stopped at the 16 MiB cap: the newest part of the log is not in this window)' } else { '' })
if ($sel.Count -eq 0) { 'KLOG-WINDOW none: no relevant line after the last driver load line (the window has ' + $lines.Count + ' line(s))' }
$sel | Select-Object -First 400
if ($sel.Count -gt 400) { 'KLOG-WINDOW cut: ' + ($sel.Count - 400) + ' more matching line(s) not shown' }
'@) }
        # 复位之后新开适配器跑一次普通提交：末行 RESULT PASS 证明整卡回到可用。
        @{ Name = 'again'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Timeout', '10000'); TimeoutSec = 120; KernelLog = $true }
        # 收尾：整板重启。上面任一步失败、或升级在总线空闲闸门不过时进了 BROKEN，都在这里把开发板交回干净状态。
        @{ Name = 'reboot'; Action = 'reboot'; Finally = $true; TimeoutSec = 240 }
      )
      Checks   = @(
        @{ Id = 'inject'; From = 'load-trace'; Kind = 'match'; Pattern = 'sched: fault injection TdrSoftResetFail 2 \(Parameters\\TdrSoftResetFail\): CSG [0-9]+ suspend ack [0-9a-f]+ req [0-9a-f]+ treated as not arrived' }
        @{ Id = 'escalate'; From = 'load-trace'; Kind = 'match'; Pattern = 'sched: CSG [0-9]+ suspend request not acked \(group [0-9]+, origin [0-9a-f]+, field Ack [0-9a-f]+ req [0-9a-f]+' }
        @{ Id = 'stuck'; From = 'load-trace'; Kind = 'match'; Pattern = 'sched: CSG [0-9]+ suspend stuck \(group [0-9]+' }
        @{ Id = 'hardreset'; From = 'load-trace'; Kind = 'match'; Pattern = 'reset: MCU halt \+ soft reset failed 0x[0-9a-f]+ \(HwState [A-Z_]+\): pulsing a CRU SRST_GPU hard reset and retrying once' }
        @{ Id = 'pulse'; From = 'load-trace'; Kind = 'match'; Pattern = 'cru: SRST_GPU hard reset pulsed: softrst66 [0-9a-f]+ -> [0-9a-f]+' }
        @{ Id = 'cycle'; From = 'load-trace'; Kind = 'match'; Pattern = 'reset: hard reset: GPU power domain cycled \(bus idle granted' }
        @{ Id = 'reload'; From = 'load-trace'; Kind = 'match'; Pattern = 'fw: all sections reloaded' }
        @{ Id = 'boot'; From = 'load-trace'; Kind = 'match'; Pattern = 'fw: MCU booted after [0-9]+ us' }
        @{ Id = 'resetdone'; From = 'load-trace'; Kind = 'match'; Pattern = 'tdr: ResetFromTimeout done in [0-9]+ us \(stage 7, failed 0, hard reset 1\)' }
        @{ Id = 'nobootfail'; From = 'load-trace'; Kind = 'absent'; Pattern = 'fw: Failed to boot MCU' }
        @{ Id = 'noleftover'; From = 'load-trace'; Kind = 'absent'; Pattern = 'start device: leftover GPU state not cleared' }
        @{ Id = 'usable'; From = 'again'; Kind = 'match'; Pattern = '^RESULT PASS' }
        # load 一步只判它把长任务跑完并把控制权交回来：这一步的 pwsh 把自己与 kmtsmoke 的输出都丢进 Out-Null，
        # 落盘的只有 'PREEMPT-DONE' 与 'exit=0' 两行（上板 load.txt 逐字如此），没有 SMOKE-/RESULT 可读。
        @{ Id = 'loadrun'; From = 'load'; Kind = 'info'; Pattern = '^PREEMPT-DONE$|^exit=[0-9]+$' }
        @{ Id = 'readings'; From = 'load-trace'; Kind = 'info'; Pattern = 'suspend stuck|hard reset: GPU power domain cycled|fw: MCU booted after|fw: Failed to boot MCU|start device: leftover GPU state' }
      )
    }
    # preempt-load：四条判据在四种负载下一次跑完，判据原文与造法见 testing.md 的“开发板测试：抢占与作业超时的负载切片”。
    # 四条（每条一行内核行）：
    #   1. 挂起异步等待、到上限才升级为终止：`sched: CSG n suspend request not acked (…) escalated to terminate this CSG` 里的
    #      `us` 不小于同一行的 `limit us`；带中途抢占位的请求的 `limit` 就是 900 ms（render.h 的 RKG_PREEMPT_ANSWER_LIMIT_US），
    #      带抢占探测位的 1.7 s（suspack.h 的 RKG_SUSP_PROBE_LIMIT_US），两种都算“900 ms 尺度上的异步等待”。
    #   2. 挂起请求在途的时长不计入作业超时：`sched: job timeout diag #n: group … since its last progress: in slot … ms =
    #      runnable … ms + suspend request in flight N ms (M ms of it not counted against the timeout)` 里 N 与 M 都不为 0
    #      （driver/group.c 的 RkgCsSlotResetLocked 加回、jobtimeout.h 的 RkgJobTimeoutAckCredit）。
    #   3. 作业超时让路与诊断行：`sched: job timeout: group … waits in SYNC_WAIT … progress is judged per group, deadline renewed
    #      by N ms, renewal k of this queue` 这一支（让路，不杀组；submit.c 的 RkgSchedTimeoutExpiryLocked）出现，且杀组时写了
    #      诊断行（submit.c 的 RkgSchedTimeoutDiagLocked）。
    #   4. 等 CSG 确认改用高精度定时器：`sched: group … suspended: … ack <µs> us` 的取值不止落在 15.6 ms 的整数倍附近
    #      （2.1～15 ms 之间的一次确认说明是 2 ms 轮询的第一次醒来、不是按系统时钟节拍睡到 15.6 ms 才看到；
    #      group.c 的 RkgCsgAckSleep 与 RKG_CSG_SUSP_POLL_US），且启动、复位与终止的请求没有新的超时行。
    # 让路与诊断这两条在缺省的 5000 ms 作业超时下打不出来：本片把 `Parameters\JobTimeoutMs` 从缺省 5000 缩到 2000 ms，
    # 使各负载都在短时限内到期、走到续期与诊断行；组末由运行器恢复原值并重启。这是故障注入以外的缩短，不是驱动缺省。
    # 负载：先跑能控单个工作组时长的 vkcompute（另外三种负载单个派发只有几十毫秒，900 ms 的回报期限碰不到）。
    # 时间戳量的是整次派发，别的进程同时压这块 GPU 时会被别人的时间片拉长；硬件调度下 VidSch 不对节点 0 发
    # PreemptCommand，释放 900 ms 上限的 `RKG_SUSP_PREEMPT` 位置不上，腾槽的挂起（origin 01，`RKG_SUSP_SWAP`）挑的是
    # 空闲组、按定义很快确认。所以分两段：单独一轮 `-long-wgs 1 -long-ms 900` 证"一个工作组跑满 900 ms"（`spin-solo` 判据），
    # 再三个进程并发、第 1 个用 8 倍迭代跨过 2000 ms 的作业超时，让驱动自己发抢占探测（`RKG_SUSP_PROBE`，上限 1.7 s）
    # 并把挂起在途的时长记进作业超时诊断行；VidSch 若同时发 PreemptCommand，同一笔请求并入 `RKG_SUSP_PREEMPT` 位，
    # 上限就是 900 ms。benchncnn GPU 档连跑 3 次（本片只判内核行）；会话 1 的 llama-bench 读提示词批次 512（dwm 同时在
    # 合成桌面，原问题的现场）；板上 CTS 包 vk-default\synchronization.txt 的 dEQP-VK.synchronization 用例四进程。
    # 整组同步组太长约 10 分钟以上，这里按固定步长抽到至多 400 条：本片要的是多进程的短提交与资源互等，不是一致性结论，
    # 抽到的条数与步长写在 CTS-CASES 行。
    # benchncnn（ncnn 的基准程序）、llama-bench（llama.cpp 的基准程序）与模型 qwen2.5-1.5b-instruct-q4_0.gguf 是第三方
    # 程序与数据，不随仓库和驱动包提供，由测试者自备 Vulkan 版的 Windows ARM64 构建并放到开发板上：
    # C:\rock5t\ai-bench\<任意目录>\ncnn\benchncnn.exe（同目录带它的 .param 与 .bin）、C:\rock5t\ai-bench\<任意目录>\llama\llama-bench.exe、
    # C:\rock5t\ai-bench\models\qwen2.5-1.5b-instruct-q4_0.gguf；Vulkan CTS 包放在 C:\cts\<目录>\deqp-vk.exe。缺任一样时本片记 SKIP。
    # 判定由一步步增量扫描汇成：第一步 mark 记下内核日志此刻的长度与 NTFS 文件 ID（游标），并把增量扫描器 pl-scan.ps1
    # 写进工作目录、写 acc.json；之后 spin/ncnn/llama/cts 每一步完成时立刻扫“上一步游标→当前尾”的增量段并累加计数
    # （跨轮转按文件 ID 找游标那一代，每段核验从头读到尾、incomplete=0）；末步 scan 补扫最后一段后汇总全部增量段打印
    # 原有 PL-SCAN/PL-SUSP/PL-ESC/PL-DIAG/PL-YIELD/PL-REQ/PL-PREEMPT/PL-READ 行，判据判那几行。只在末步从 mark 读到现在
    # 不够：负载写出的日志超过 4×64 MiB 轮转环时 mark 所在代会被删（incomplete=1 gen=-1），前面几步命中的计数全丢。
    # 也不按 `loaded (` 行猜窗口：组末还原开关的那次设备重启会写最后一行加载行，负载的读数全在它之前。
    # 应用退出码只记录（spin-env、spin-solo-raw、spin-run、ncnn-exit、llama-exit 五条，其中 spin-solo 是负载 0 的判据：
    # 单独一轮里一个工作组跑满 900 ms 的 0.75 倍）；scan-window 与 readings-work 两条判窗口与样本，都是能判红的。
    @{
      Name    = 'preempt-load'
      Minutes = 25
      Seconds = 1500
      Why     = 'subject under test: four kernel-log rows judged under four loads (one solo vkcompute -long -long-wgs 1 -long-ms 900 run that proves a single workgroup runs 900 ms, then three concurrent vkcompute -long -long-wgs 1 processes with RK_VK_SPLIT=0 whose first one dispatches 8x that iteration count so the 2000 ms job timeout fires on a workgroup that cannot reach a stop point, three benchncnn GPU runs, llama-bench -p 512 in the console session with the desktop composing, four processes of the board CTS synchronization group); JobTimeoutMs is cut from the default 5000 to 2000 ms so the job-timeout renewal and diagnostic branches are reached instead of only the 5 s kill, and the runner restores it at the end of the group. Measured parts on the board: one benchncnn GPU run about 60 s with the model loads (three of them), one llama-bench -p 512 -n 32 run about 120 s, the four-process CTS sample about 300 s, the mark step and the scan of the marked window (reading the log from the mark across one or two rotations) about 60 s; budget 1500 s. The vkcompute load is not measured on the board yet: the solo run (calibration plus two 0.9 s dispatches) is about 5 s, and the three concurrent processes about 6..12 s including the 8x dispatch that the job timeout kills, so it stays well below the previous loads. Which suspend origin that dispatch gets is read back from the scan: the PL-PREEMPT line counts the node-0 PreemptCommands VidSch sent (that origin carries the 900 ms answer limit) and PL-SUSP max/ack_* shows which origins were acknowledged, so a run where only the driver probe fired reads back as requests=0 with the escalation at the 1.7 s probe limit.'
      Switches = @(
        @{ Name = 'JobTimeoutMs'; Value = 2000; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps   = @(
        # 起点标记：记下内核日志文件此刻的长度与 NTFS 文件 ID。负载跑完之后的 scan 从这一个标记读起，不再按
        # `loaded (` 行猜窗口：组末还原开关的那次设备重启写最后一行加载行，按它切窗口只留最后一段，负载的挂起确认、
        # 升级与资源续期全在被打掉的那一段里。文件 ID 改名（轮转）之后不变，创建时间不能代替。
        @{ Name = 'mark'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\prmt-load'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath (Join-Path $d 'mark.txt'), (Join-Path $d 'acc.json') -Force -ErrorAction SilentlyContinue
# 增量扫描器写进工作目录：本步之后每一步（spin/ncnn/llama/cts 与末步 scan）立刻扫“上一步游标→当前尾”的增量段并累加到
# acc.json。写穿 4×64 MiB 轮转环之后末步仍汇总全部增量段；每段 incomplete=0 才算窗口完整（PL-SCAN incomplete=0）。
$s = @(
'param('
'  [ValidateSet(''init'', ''incr'', ''final'')][string]$Mode = ''incr'','
'  [string]$Tag = '''','
'  [string]$Dir = ''C:\rock5t\tmp\prmt-load'','
'  [string]$LogPath = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log'''
')'
'Set-StrictMode -Version 3.0'
'$ErrorActionPreference = ''Continue'''
''
'function Get-Fid([string]$p) {'
'  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { return '''' }'
'  try {'
'    $o = @(& fsutil.exe file queryfileid $p 2>$null | ForEach-Object { "$_" })'
'    if ($LASTEXITCODE -ne 0) { return '''' }'
'    foreach ($l in $o) { if ($l -match ''(?i)(0x[0-9a-f]{8,})'') { return $Matches[1].ToLowerInvariant() } }'
'  } catch { }'
'  return '''''
'}'
''
'function Read-Range([string]$p, [long]$off) {'
'  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { return [pscustomobject]@{ Ok = $false; Text = ''''; End = $off; Bytes = 0L } }'
'  $f = [IO.File]::Open($p, ''Open'', ''Read'', [IO.FileShare]''ReadWrite, Delete'')'
'  try {'
'    $len = $f.Length'
'    if ($off -lt 0 -or $off -gt $len) { return [pscustomobject]@{ Ok = $false; Text = ''''; End = $off; Bytes = 0L } }'
'    $n = [int]($len - $off)'
'    if ($n -le 0) { return [pscustomobject]@{ Ok = $true; Text = ''''; End = $off; Bytes = 0L } }'
'    $buf = [byte[]]::new($n)'
'    [void]$f.Seek($off, ''Begin'')'
'    $got = 0'
'    while ($got -lt $n) { $r = $f.Read($buf, $got, $n - $got); if ($r -le 0) { break }; $got += $r }'
'    $nl = -1'
'    for ($i = $got - 1; $i -ge 0; $i--) { if ($buf[$i] -eq 10) { $nl = $i; break } }'
'    if ($nl -lt 0) { return [pscustomobject]@{ Ok = $true; Text = ''''; End = $off; Bytes = 0L } }'
'    $take = $nl + 1'
'    $text = [Text.Encoding]::UTF8.GetString($buf, 0, $take)'
'    return [pscustomobject]@{ Ok = $true; Text = $text; End = ($off + $take); Bytes = [long]$take }'
'  } finally { $f.Dispose() }'
'}'
''
'function New-Acc {'
'  $cid = '''''
'  [long]$coff = 0'
'  $mkf = Join-Path $Dir ''mark.txt'''
'  if (Test-Path -LiteralPath $mkf -PathType Leaf) {'
'    $mk = Get-Content -LiteralPath $mkf -Raw'
'    if ($mk -match ''len=(\d+)'') { $coff = [long]$Matches[1] }'
'    if ($mk -match ''id=(0x[0-9a-f]+)'') { $cid = $Matches[1].ToLowerInvariant() }'
'  }'
'  $counts = @{ total = 0L; band = 0L; min = [long]::MaxValue; max = 0L; esc = 0L; early = 0L; over900 = 0L; limit900 = 0L; kills = 0L; diag = 0L; inflight = 0L; notcounted = 0L; renew = 0L; renewres = 0L; probe = 0L; passed = 0L; reqto = 0L; statna = 0L; preq = 0L; apre = 0L; aprobe = 0L; aroom = 0L; aoth = 0L }'
'  @{ cursorId = $cid; cursorOff = $coff; segments = 0; incomplete = 0; bytes = 0L; counts = $counts; samples = @() }'
'}'
''
'function Load-Acc {'
'  $accPath = Join-Path $Dir ''acc.json'''
'  if (Test-Path -LiteralPath $accPath -PathType Leaf) {'
'    try {'
'      $a = Get-Content -LiteralPath $accPath -Raw | ConvertFrom-Json -AsHashtable'
'      if ($a -is [Collections.IDictionary] -and $a.Contains(''counts'') -and $a.Contains(''cursorOff'')) { return $a }'
'    } catch { }'
'    $bad = New-Acc'
'    $bad[''incomplete''] = 1'
'    return $bad'
'  }'
'  New-Acc'
'}'
''
'function Save-Acc($Acc) {'
'  $accPath = Join-Path $Dir ''acc.json'''
'  $tmp = "$accPath.tmp"'
'  [IO.File]::WriteAllText($tmp, ($Acc | ConvertTo-Json -Depth 6 -Compress), [Text.UTF8Encoding]::new($false))'
'  Move-Item -LiteralPath $tmp -Destination $accPath -Force'
'}'
''
'function Add-Lines($Acc, [string]$Text) {'
'  $c = $Acc[''counts'']'
'  $samples = [Collections.Generic.List[string]]::new()'
'  foreach ($s in @($Acc[''samples''])) { if ($null -ne $s) { $samples.Add("$s") } }'
'  foreach ($line in @($Text -split "`r?`n")) {'
'    if ($line.IndexOf(''sched: '') -lt 0 -and $line.IndexOf(''sched counts '') -lt 0 -and $line.IndexOf(''preempt: request '') -lt 0) { continue }'
'    if ($line -match ''sched: group \d+ suspended: CSG \d+ AS -?\d+, origin ([0-9a-f]+), ack (\d+) us'') {'
'      $a = [long]$Matches[2]'
'      $o = [Convert]::ToInt32($Matches[1], 16)'
'      $c[''total''] = [long]$c[''total''] + 1'
'      if ($a -lt [long]$c[''min'']) { $c[''min''] = $a }'
'      if ($a -gt [long]$c[''max'']) { $c[''max''] = $a }'
'      if ($a -ge 1 -and $a -le 14999) { $c[''band''] = [long]$c[''band''] + 1 }'
'      if (($o -band 8) -ne 0) { $c[''apre''] = [long]$c[''apre''] + 1 } elseif (($o -band 16) -ne 0) { $c[''aprobe''] = [long]$c[''aprobe''] + 1 } elseif (($o -band 39) -ne 0) { $c[''aroom''] = [long]$c[''aroom''] + 1 } else { $c[''aoth''] = [long]$c[''aoth''] + 1 }'
'      if ($samples.Count -lt 3) { $samples.Add(''susp '' + $line.Trim()) }'
'      continue'
'    }'
'    if ($line -match ''suspend request not acked \(group \d+, origin [0-9a-f]+, field Ack [0-9a-f]+ req [0-9a-f]+, (\d+) us, limit (\d+) us\)'') {'
'      $us = [long]$Matches[1]'
'      $lim = [long]$Matches[2]'
'      $c[''esc''] = [long]$c[''esc''] + 1'
'      if ($us -lt $lim) { $c[''early''] = [long]$c[''early''] + 1 }'
'      if ($us -ge 900000) { $c[''over900''] = [long]$c[''over900''] + 1 }'
'      if ($lim -eq 900000) { $c[''limit900''] = [long]$c[''limit900''] + 1 }'
'      if ($samples.Count -lt 9) { $samples.Add(''escalate '' + $line.Trim()) }'
'      continue'
'    }'
'    if ($line -match ''sched: job timeout diag #\d+: group \d+ queue \d+ since its last progress: in slot \d+ ms = runnable \d+ ms \+ suspend request in flight (\d+) ms \((\d+) ms of it not counted against the timeout\)'') {'
'      $infl = [long]$Matches[1]'
'      $cred = [long]$Matches[2]'
'      $c[''diag''] = [long]$c[''diag''] + 1'
'      if ($infl -gt 0) { $c[''inflight''] = [long]$c[''inflight''] + 1 }'
'      if ($cred -gt 0) { $c[''notcounted''] = [long]$c[''notcounted''] + 1 }'
'      if ($samples.Count -lt 12) { $samples.Add(''diag '' + $line.Trim()) }'
'      continue'
'    }'
'    if ($line -match ''sched: job timeout: group \d+ (CSG \d+|off slot) queue \d+ seqno \d+\.\.\d+'') {'
'      $c[''kills''] = [long]$c[''kills''] + 1'
'      if ($samples.Count -lt 15) { $samples.Add(''kill '' + $line.Trim()) }'
'      continue'
'    }'
'    if ($line -match ''deadline renewed by \d+ ms, renewal \d+ of this queue'') {'
'      $c[''renew''] = [long]$c[''renew''] + 1'
'      if ($samples.Count -lt 18) { $samples.Add(''renew '' + $line.Trim()) }'
'      continue'
'    }'
'    if ($line -match ''resource renewal \d+ of \d+ of this queue'') {'
'      $c[''renewres''] = [long]$c[''renewres''] + 1'
'      if ($samples.Count -lt 21) { $samples.Add(''renewres '' + $line.Trim()) }'
'      continue'
'    }'
'    if ($line -match ''sched: job timeout probe: group \d+ CSG \d+ queue \d+ no progress'') {'
'      $c[''probe''] = [long]$c[''probe''] + 1'
'      if ($samples.Count -lt 24) { $samples.Add(''probe '' + $line.Trim()) }'
'      continue'
'    }'
'    if ($line -match ''sched: job timeout probe passed: group \d+ left CSG \d+ \d+ us after the SUSPEND'') { $c[''passed''] = [long]$c[''passed''] + 1; continue }'
'    if ($line -match ''sched: CSG \d+ (start|resume) request timed out|sched: CSG \d+ terminate request timed out'') { $c[''reqto''] = [long]$c[''reqto''] + 1; continue }'
'    if ($line -match ''sched: CSG \d+ \(group \d+\) status update not acked within'') { $c[''statna''] = [long]$c[''statna''] + 1; continue }'
'    if ($line -match ''preempt: request (\d+):'') {'
'      $c[''preq''] = [long]$c[''preq''] + 1'
'      if ($samples.Count -lt 27) { $samples.Add(''preempt '' + $line.Trim()) }'
'      continue'
'    }'
'    if ($line -match ''sched counts '') {'
'      if ($samples.Count -lt 30) { $samples.Add(''counts '' + $line.Trim()) }'
'      continue'
'    }'
'  }'
'  $Acc[''counts''] = $c'
'  $Acc[''samples''] = $samples.ToArray()'
'}'
''
'function Read-Delta($Acc) {'
'  $cid = "$($Acc[''cursorId''])"'
'  $coff = [long]$Acc[''cursorOff'']'
'  $maxGen = 0'
'  for ($g = 1; $g -le 16; $g++) { if ([IO.File]::Exists("$LogPath.$g")) { $maxGen = $g } }'
'  $curId = Get-Fid $LogPath'
'  $inc = 0'
'  $gen = -1'
'  $text = '''''
'  [long]$bytes = 0'
'  $newId = '''''
'  [long]$newOff = 0'
'  $fallback = $false'
'  if (-not $cid -or -not $curId -or $coff -lt 0) {'
'    $inc = 1'
'    $fallback = $true'
'  } elseif ($curId -ieq $cid) {'
'    $gen = 0'
'    $r = Read-Range $LogPath $coff'
'    if ($r.Ok) { $text = $r.Text; $bytes = $r.Bytes; $newId = $cid; $newOff = $r.End }'
'    else { $inc = 1; $fallback = $true }'
'  } else {'
'    for ($g = 1; $g -le $maxGen; $g++) { if ((Get-Fid "$LogPath.$g") -ieq $cid) { $gen = $g; break } }'
'    if ($gen -lt 0) { $inc = 1; $fallback = $true }'
'    else {'
'      $parts = [Collections.Generic.List[string]]::new()'
'      $r = Read-Range "$LogPath.$gen" $coff'
'      if (-not $r.Ok) { $inc = 1; $fallback = $true }'
'      else {'
'        if ($r.Text) { $parts.Add($r.Text) }'
'        $bytes += $r.Bytes'
'        for ($k = ($gen - 1); $k -ge 1; $k--) {'
'          $q = "$LogPath.$k"'
'          if (-not [IO.File]::Exists($q)) { $inc = 1; continue }'
'          $rk = Read-Range $q 0'
'          if (-not $rk.Ok) { $inc = 1; continue }'
'          if ($rk.Text) { $parts.Add($rk.Text) }'
'          $bytes += $rk.Bytes'
'        }'
'        $rc = Read-Range $LogPath 0'
'        if ($rc.Ok) { if ($rc.Text) { $parts.Add($rc.Text) }; $bytes += $rc.Bytes; $newId = $curId; $newOff = $rc.End }'
'        else { $inc = 1 }'
'        $text = $parts -join '''''
'      }'
'    }'
'  }'
'  if ($fallback) {'
'    $parts = [Collections.Generic.List[string]]::new()'
'    $bytes = 0'
'    for ($g = $maxGen; $g -ge 1; $g--) {'
'      $rg = Read-Range "$LogPath.$g" 0'
'      if ($rg.Ok) { if ($rg.Text) { $parts.Add($rg.Text) }; $bytes += $rg.Bytes }'
'    }'
'    $rc = Read-Range $LogPath 0'
'    if ($rc.Ok) { if ($rc.Text) { $parts.Add($rc.Text) }; $bytes += $rc.Bytes; $newId = $curId; $newOff = $rc.End }'
'    $text = $parts -join '''''
'  }'
'  [pscustomobject]@{ Text = $text; Bytes = $bytes; Inc = $inc; Gen = $gen; NewId = $newId; NewOff = $newOff; Fallback = $fallback }'
'}'
''
'function Add-Segment($Acc, $Delta) {'
'  if ($Delta.Fallback) {'
'    $Acc[''counts''] = @{ total = 0L; band = 0L; min = [long]::MaxValue; max = 0L; esc = 0L; early = 0L; over900 = 0L; limit900 = 0L; kills = 0L; diag = 0L; inflight = 0L; notcounted = 0L; renew = 0L; renewres = 0L; probe = 0L; passed = 0L; reqto = 0L; statna = 0L; preq = 0L; apre = 0L; aprobe = 0L; aroom = 0L; aoth = 0L }'
'    $Acc[''samples''] = @()'
'  }'
'  if ($Delta.Text) { Add-Lines $Acc $Delta.Text }'
'  $Acc[''segments''] = [int]$Acc[''segments''] + 1'
'  if ($Delta.Inc -ne 0) { $Acc[''incomplete''] = 1 }'
'  $Acc[''bytes''] = [long]$Acc[''bytes''] + [long]$Delta.Bytes'
'  if ($Delta.NewId) { $Acc[''cursorId''] = $Delta.NewId; $Acc[''cursorOff''] = [long]$Delta.NewOff }'
'}'
''
'if ($Mode -eq ''init'') {'
'  if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { $null = New-Item -ItemType Directory -Force $Dir }'
'  $acc = New-Acc'
'  Save-Acc $acc'
'  ''PL-INCR mode=init cursor='' + $acc[''cursorOff''] + '' id='' + $acc[''cursorId'']'
'  return'
'}'
''
'if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { $null = New-Item -ItemType Directory -Force $Dir }'
'$acc = Load-Acc'
'$d = Read-Delta $acc'
'Add-Segment $acc $d'
'Save-Acc $acc'
''
'if ($Mode -eq ''incr'') {'
'  $c = $acc[''counts'']'
'  ''PL-INCR mode=incr tag='' + $Tag + '' bytes='' + $d.Bytes + '' segs='' + $acc[''segments''] + '' incomplete='' + $acc[''incomplete''] + '' susp='' + $c[''total''] + '' esc='' + $c[''esc''] + '' kills='' + $c[''kills''] + '' preq='' + $c[''preq'']'
'  return'
'}'
''
'$c = $acc[''counts'']'
'$samples = @($acc[''samples''])'
'$inc = [int]$acc[''incomplete'']'
'$win = if ($inc -ne 0) { ''all'' } else { ''mark'' }'
'$maxGen = 0'
'for ($g = 1; $g -le 16; $g++) { if ([IO.File]::Exists("$LogPath.$g")) { $maxGen = $g } }'
'$mb = [int]([long]$acc[''bytes''] / 1MB)'
'$genOut = if ($inc -ne 0) { -1 } else { 0 }'
'$mv = if ([long]$c[''total''] -eq 0) { -1 } else { [long]$c[''min''] }'
'''PL-SCAN gens={0} mb={1} window={2} incomplete={3} gen={4}'' -f ($maxGen + 1), $mb, $win, $inc, $genOut'
'''PL-SUSP total={0} band={1} min={2} max={3}'' -f $c[''total''], $c[''band''], $mv, $c[''max'']'
'''PL-ESC lines={0} early={1} over900={2} limit900={3}'' -f $c[''esc''], $c[''early''], $c[''over900''], $c[''limit900'']'
'''PL-DIAG kills={0} diag={1} inflight={2} notcounted={3}'' -f $c[''kills''], $c[''diag''], $c[''inflight''], $c[''notcounted'']'
'''PL-YIELD yield={0} renew={1} renewres={2} probe={3} passed={4}'' -f ([long]$c[''renew''] + [long]$c[''renewres''] + [long]$c[''probe'']), $c[''renew''], $c[''renewres''], $c[''probe''], $c[''passed'']'
'''PL-REQ timeouts={0} statusnotacked={1}'' -f $c[''reqto''], $c[''statna'']'
'''PL-PREEMPT requests={0} ack_preempt={1} ack_probe={2} ack_room={3} ack_other={4}'' -f $c[''preq''], $c[''apre''], $c[''aprobe''], $c[''aroom''], $c[''aoth'']'
'foreach ($l in $samples) { ''PL-READ '' + $l }'
'if ($samples.Count -eq 0) { ''PL-READ none: no suspend, escalate, diag, kill, renew, probe, preempt request or sched counts line in the window (mb='' + $mb + '', window='' + $win + '', incomplete='' + $inc + '')'' }'
)
[IO.File]::WriteAllLines((Join-Path $d 'pl-scan.ps1'), [string[]]$s, [Text.UTF8Encoding]::new($false))
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
function Get-Fid([string]$p) {
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { return '' }
  try {
    $o = @(& fsutil.exe file queryfileid $p 2>$null | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { return '' }
    foreach ($l in $o) { if ($l -match '(?i)(0x[0-9a-f]{8,})') { return $Matches[1].ToLowerInvariant() } }
  } catch { }
  return ''
}
if (-not (Test-Path -LiteralPath $L -PathType Leaf)) {
  'PL-MARK none: no kernel log file at ' + $L + '; set Parameters\LiveLog = 1 and restart the GPU device'
  exit 0
}
$id = Get-Fid $L
$len = (Get-Item -LiteralPath $L).Length
Set-Content -LiteralPath (Join-Path $d 'mark.txt') -Value ('len=' + $len + ' id=' + $id)
'PL-MARK len=' + $len + ' id=' + $id + ' log=' + $L
& (Join-Path $d 'pl-scan.ps1') -Mode init -Dir $d -LogPath $L
exit 0
'@) }
        # 负载 0：可控的单个工作组时长。原来那三种负载的单个派发都只有几十毫秒（ncnn 的 `dispatch split top`
        # 前十在 30～40 ms），挂起请求的确认也就几十毫秒（板上实测 41～255 ms），900 ms 的回报期限一次都碰不到，
        # `suspend-async` 那条要的"挂起超过 900 ms 才升级"就永远打不出来。
        # 三个进程同时用 `-long-ms 1200 -long-wgs 4` 校准时迭代次数相差可达 8400 倍（8640337/8645656/1030），"时长摊派"
        # 落不到每个工作组上：时间戳量的是整次派发（首尾两个时间戳），别的进程同时压这块 GPU 时它只会被拉长，校准与
        # 正式派发都被别人的时间片放大，算出的迭代次数就少。所以分两段跑：
        #   第一段（单独一轮，`-long-wgs 1 -long-ms 900`）：派发里只有一个工作组，也没有别的 vkcompute 在跑，时间戳
        #     量到的跨度就是那个工作组自己的跨度。判据是这一步的 `PL-SPIN-SOLO long=ok wgs=1 wg_ms=<≥675> iters=<n>`：
        #     "一个工作组跑满 900 ms 的 0.75 倍"由这一段证。900 ms 取在作业超时（2000 ms）之内，这一段不会被杀组。
        #   第二段（三个进程并发，都用第一段量到的迭代次数 `-long-iters <n>`）：第 1 个进程用 8 倍的迭代（约 7 s 才
        #     结束，跨过 2000 ms 的作业超时），另两个延后 1.5 s 起、各自跑 900 ms 的两个派发，让节点一直有进展——
        #     驱动在第 1 个进程的组上到 2000 ms 发抢占探测（`job timeout probe`、往挂起记录上置 RKG_SUSP_PROBE 位），
        #     探测 1.7 s 不确认就升级为终止；这时若 VidSch 也发了 PreemptCommand（同一笔请求并入 RKG_SUSP_PREEMPT 位），
        #     上限就是 900 ms。这一段的 `TEST long` 行只记录：要的是现场，不是它自己判过。
        # `RK_VK_SPLIT=0` 关掉派发切分——开着时这个派发会被切成 500 ms 以下的片（证据里 `dispatch split … target_ms=500`），
        # 等于又把作业缩回毫秒级。三个进程的退出码只记录：被杀的进程丢设备是本片要造的现场。
        @{ Name = 'spin'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
           Upload = '{arch}/vkcompute.exe'
           Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*'; VK_DISABLE_VKON12_DRIVER_SORTING = '1'; RK_VK_SPLIT = '0' }
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$exe = '{stage}\{arch}\vkcompute.exe'
if (-not (Test-Path -LiteralPath $exe)) { 'PL-STAGE missing: no ' + $exe; exit 3 }
'PL-SPIN-BIN ' + $exe
'PL-SPIN-ENV VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT + ' VK_DISABLE_VKON12_DRIVER_SORTING=' + $env:VK_DISABLE_VKON12_DRIVER_SORTING + ' RK_VK_SPLIT=' + $env:RK_VK_SPLIT
$wd = Join-Path $env:TEMP ('preempt-spin-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null

# 第一段：单独一轮，量"一个工作组跑多久"（wgs=1，没有别的进程争 GPU）
$soloOut = Join-Path $wd 'spin-solo.txt'
$soloProc = Start-Process -FilePath $exe -NoNewWindow -PassThru -Wait `
  -ArgumentList @('-long', '-long-ms', '900', '-long-wgs', '1', '-t', '60000') `
  -RedirectStandardOutput $soloOut -RedirectStandardError ($soloOut + '.err')
$soloIters = 0
$soloMs = 0.0
if (Test-Path -LiteralPath $soloOut) {
  foreach ($l in [IO.File]::ReadAllLines($soloOut)) {
    if ($l -match '^TEST long attempt=\d+ run=\d+ iters=(\d+) wgs=1 wg_ms=([0-9.]+) ') { $soloIters = [uint32]$Matches[1]; $soloMs = [double]$Matches[2] }
    if ($l -match '^(TEST long |RESULT |ERROR: )') { 'PL-SPIN-SOLO-RAW ' + $l }
  }
}
$soloOk = 'short'
if ($soloIters -gt 0 -and $soloMs -ge 675) { $soloOk = 'ok' }
'PL-SPIN-SOLO long=' + $soloOk + ' wgs=1 wg_ms=' + $soloMs.ToString('0.000') + ' iters=' + $soloIters + ' exit=' + $soloProc.ExitCode

# 第二段：三个进程并发。第 1 个用 8 倍迭代（约 7 s），另两个用第一段那一份（900 ms 的派发），延后 1.5 s 起
$hangIters = 0
if ($soloIters -gt 0) { $hangIters = [uint32][Math]::Min([double]$soloIters * 8.0, 2000000000.0) }
$ps = [Collections.Generic.List[object]]::new()
$outs = [Collections.Generic.List[string]]::new()
for ($i = 1; $i -le 3; $i++) {
  $va = @('-long', '-long-wgs', '1', '-long-ms', '900', '-t', '60000')
  if ($soloIters -gt 0) { if ($i -eq 1) { $va += @('-long-iters', [string]$hangIters) } else { $va += @('-long-iters', [string]$soloIters) } }
  $o = Join-Path $wd ('spin-' + $i + '.txt')
  $outs.Add($o)
  $ps.Add((Start-Process -FilePath $exe -NoNewWindow -PassThru -ArgumentList $va `
    -RedirectStandardOutput $o -RedirectStandardError ($o + '.err')))
  if ($i -eq 1) { Start-Sleep -Milliseconds 1500 }
}
foreach ($p in $ps) { $null = $p.WaitForExit() }
for ($i = 0; $i -lt 3; $i++) {
  $o = $outs[$i]
  if (Test-Path -LiteralPath $o) {
    foreach ($l in [IO.File]::ReadAllLines($o)) { if ($l -match '^(TEST long |RESULT )') { 'PL-SPIN-RUN ' + ($i + 1) + ' ' + $l } }
    foreach ($l in [IO.File]::ReadAllLines($o)) { if ($l -match '^ERROR: ') { 'PL-SPIN-ERR ' + ($i + 1) + ' ' + $l } }
  }
  'PL-SPIN-EXIT ' + ($i + 1) + ' ' + $ps[$i].ExitCode
}
$sm = 'C:\rock5t\tmp\prmt-load\pl-scan.ps1'
if (Test-Path -LiteralPath $sm) { & $sm -Mode incr -Tag 'spin' }
exit 0
'@) }
        # 负载 1：benchncnn 的 GPU 档（`benchncnn 4 4 2 0 0`，bench/reference.md 的“开发板 Windows”表）。35 个模型、每个 4 轮，
        # 只用大核、不冷却。benchncnn 是 ncnn 的第三方基准程序，由测试者自备并放到 C:\rock5t\ai-bench\<任意目录>\ncnn\ 下；
        # 程序目录取 C:\rock5t\ai-bench 下带 ncnn\benchncnn.exe 的最新一个，工作目录就是它（.param 与 .bin 在
        # 同目录按相对路径读）。应用退出码只记录：缩到 2000 ms 的作业超时下，vision_transformer 这类单个长派发会被判超时或
        # 探测不确认而杀组，进程随之丢设备，这不是本片判的东西。
        # 四个负载都只给本项目的 Vulkan 驱动：兼容包 Microsoft.D3DMappingLayers 的 Dozen（dzn_icd.arm64.json）也在同一块适配器上
        # 列出一台设备，开发板上的 1.3.300 加载器不保证把它排在 PanVK 之后（d3d12/system-layers/gl-vk-on12/platform.md）。
        # VK_LOADER_DRIVERS_DISABLE=*dzn* 拦不住 AppX 包里的 Dozen，ncnn/cts/spin 三步改为与仓库其余 Vulkan 切片一致的
        # 白名单：VK_LOADER_DRIVERS_SELECT='*panfrost*' 只装本驱动的清单，并设 VK_DISABLE_VKON12_DRIVER_SORTING='1' 关掉
        # 兼容包的驱动排序隐式层（docs/d3d12/system-layers/gl-vk-on12/platform.md）。会话 1 的 llama 一步是 High 完整性
        # 进程，加载器变量不生效，改由 GGML_VK_VISIBLE_DEVICES='0' 直接选第 0 个设备（PanVK，见该步说明）。
        # `PL-SPIN-ENV` / `PL-LLAMA-ENV` 行把子进程实际看到的变量打出来，只记录。
        # ncnn 另关协作矩阵（RK_VK_CMAT=0）：原问题的现场（10-31）还没有协作矩阵，开着时 ncnn 走协作矩阵内核，PanVK 的降低
        # 在带断言的包上 NIR 校验失败、进程退出，负载就没了；本片要的是调度器在长负载下的行为。
        @{ Name = 'ncnn'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600; KernelLog = $true
           Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*'; VK_DISABLE_VKON12_DRIVER_SORTING = '1'; RK_VK_CMAT = '0' }
           Repeat = @{ Count = 3; Why = 'three benchncnn runs in a row; the vision_transformer suspend ack of 105-111 ms and the hang confirmation over 100 ms were single-run events on 10-31' }
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$root = 'C:\rock5t\ai-bench'
$dir = Get-ChildItem -LiteralPath $root -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'ncnn\benchncnn.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $dir) { 'PL-STAGE missing: no <dir>\ncnn\benchncnn.exe under ' + $root; exit 3 }
$exe = Join-Path $dir.FullName 'ncnn\benchncnn.exe'
'PL-NCNN-BIN ' + $exe
$code = -1
Push-Location ([IO.Path]::GetDirectoryName($exe))
try { & $exe 4 4 2 0 0 2>&1 | ForEach-Object { "$_" }; $code = $LASTEXITCODE } finally { Pop-Location }
'PL-NCNN-EXIT ' + $code
$sm = 'C:\rock5t\tmp\prmt-load\pl-scan.ps1'
if (Test-Path -LiteralPath $sm) { & $sm -Mode incr -Tag 'ncnn' }
exit 0
'@) }
        # 负载 2：会话 1（控制台会话）里的 llama.cpp 读提示词长包，dwm 同时在合成桌面：原问题的现场是读提示词的单个计算包
        # （三条子队列）在 TdrDelay 内没有完成、系统发抢占复位，或包超过作业超时被杀组。批次 512 是原问题的读数口径，
        # 生成 32 个 token 只为让进程自己收尾。退出码只记录。llama-bench 与模型由测试者自备（见本片开头的说明）。
        # llama 一步用 GGML_VK_VISIBLE_DEVICES='0' 选设备：High 完整性进程忽略加载器变量（VK_LOADER_DRIVERS_SELECT 与
        # VK_DISABLE_VKON12_DRIVER_SORTING 到不了加载器），且 llama.cpp 的 driver_priorities 漏列 ARM（0x13B5）/ PanVK，
        # Dozen（Microsoft.D3D12MappingLayers）会排在 PanVK 前被 ggml 选中；按设备序号只取第 0 个（PanVK）绕开这两处。
        @{ Name = 'llama'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600; KernelLog = $true
          Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*'; GGML_VK_VISIBLE_DEVICES = '0' }
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
# 子进程实际看到的变量：这一行只记录。GGML_VK_VISIBLE_DEVICES=0 让 ggml 只取第 0 个 Vulkan 设备（PanVK）。
'PL-LLAMA-ENV VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT + ' GGML_VK_VISIBLE_DEVICES=' + $env:GGML_VK_VISIBLE_DEVICES
$root = 'C:\rock5t\ai-bench'
$model = Join-Path $root 'models\qwen2.5-1.5b-instruct-q4_0.gguf'
$dir = Get-ChildItem -LiteralPath $root -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'llama\llama-bench.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $dir) { 'PL-STAGE missing: no <dir>\llama\llama-bench.exe under ' + $root; exit 3 }
if (-not (Test-Path -LiteralPath $model)) { 'PL-STAGE missing: no model ' + $model; exit 3 }
$exe = Join-Path $dir.FullName 'llama\llama-bench.exe'
'PL-LLAMA-BIN ' + $exe
$code = -1
Push-Location ([IO.Path]::GetDirectoryName($exe))
try { & $exe -m $model -ngl 99 -p 512 -n 32 -r 1 2>&1 | ForEach-Object { "$_" }; $code = $LASTEXITCODE } finally { Pop-Location }
'PL-LLAMA-EXIT ' + $code
$sm = 'C:\rock5t\tmp\prmt-load\pl-scan.ps1'
if (Test-Path -LiteralPath $sm) { & $sm -Mode incr -Tag 'llama' }
exit 0
'@) }
        # 负载 3：板上 CTS 包的 synchronization 分组，四进程（run-deqp-vk.ps1 -Jobs 4）。抽到至多 400 条：整组太长，本片要的是
        # 多进程同时提交时的中途抢占与资源互等。用例清单必须经 -Caselist 给。判据不判一致性结果，
        # 只记录 CTS-SUMMARY 与退出码。
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1800; KernelLog = $true
          Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*'; VK_DISABLE_VKON12_DRIVER_SORTING = '1' }
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'PL-STAGE missing: no deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$f = Join-Path $pkg.FullName 'vk-default\synchronization.txt'
if (-not (Test-Path -LiteralPath $f)) { 'PL-STAGE missing: no ' + $f; exit 3 }
$re = [regex]'^dEQP-VK\.synchronization\.'
$seen = [Collections.Generic.HashSet[string]]::new()
$all = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($f)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen.Add($t)) { $all.Add($t) }
}
if ($all.Count -lt 1) { 'PL-STAGE missing: no dEQP-VK.synchronization case in ' + $f; exit 4 }
$stride = [Math]::Max(1, [int][Math]::Ceiling($all.Count / 400.0))
$cases = [Collections.Generic.List[string]]::new()
for ($k = 0; $k -lt $all.Count; $k += $stride) { $cases.Add($all[$k]) }
'CTS-PKG ' + $pkg.FullName
'CTS-CASES ' + $cases.Count + ' all=' + $all.Count + ' stride=' + $stride
$wd = Join-Path $env:TEMP ('preempt-load-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 50 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
$code = $LASTEXITCODE
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
$by = @{}
foreach ($r in $rows) { $st = ($r -split ',')[1]; $by[$st] = 1 + [int]$by[$st] }
'CTS-SUMMARY rows=' + $rows.Count + ' ' + (($by.GetEnumerator() | Sort-Object Key | ForEach-Object { $_.Key + '=' + $_.Value }) -join ' ')
$rows | Where-Object { ($_ -split ',')[1] -notin @('Pass', 'NotSupported') } | Select-Object -First 200
'PL-CTS-EXIT ' + $code + ' rows=' + $rows.Count + ' cases=' + $cases.Count
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
$sm = 'C:\rock5t\tmp\prmt-load\pl-scan.ps1'
if (Test-Path -LiteralPath $sm) { & $sm -Mode incr -Tag 'cts' }
exit 0
'@) }

        # 判定步：先从 mark 记下的游标读到尾（末段增量并进 acc.json），再汇总各步增量段的计数打印 PL-* 行。
        # 计数与原文样本在 spin/ncnn/llama/cts 每一步完成时由 pl-scan.ps1 -Mode incr 扫“上一步游标→当前尾”的增量段并落盘
        # （acc.json）；日志写穿 4×64 MiB 轮转环之后早先的段仍在计数里。每段都核验从头读到了尾（incomplete=0），任一段缺了
        # 就记 incomplete=1 并在 PL-SCAN 写 window=all（scan-window 判红）。PL-SCAN 的 mb 是各段读入字节总数折算的 MiB。
        # 增量扫描与 preempt-mid 的 scan 用同一条诊断行正则（共享文本）：if ($line -match 'sched: job timeout diag #\d+: group \d+ queue \d+ since its last progress: in slot \d+ ms = runnable \d+ ms \+ suspend request in flight (\d+) ms \((\d+) ms of it not counted against the timeout\)') {
        # PL-READ 每次至少打一行：读到样本时按族各打几条原文，一条也没有时打 PL-READ none（判据 readings-work 判红）。
        @{ Name = 'scan'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$d = 'C:\rock5t\tmp\prmt-load'
$stage = @()
if (-not (Get-ChildItem -LiteralPath 'C:\rock5t\ai-bench' -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'ncnn\benchncnn.exe') })) { $stage += 'ncnn' }
if (-not (Get-ChildItem -LiteralPath 'C:\rock5t\ai-bench' -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'llama\llama-bench.exe') })) { $stage += 'llama' }
if (-not (Test-Path -LiteralPath 'C:\rock5t\ai-bench\models\qwen2.5-1.5b-instruct-q4_0.gguf')) { $stage += 'model' }
if (-not (Get-ChildItem -LiteralPath 'C:\cts' -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') })) { $stage += 'cts' }
if ($stage.Count -gt 0) { 'PL-STAGE missing: ' + ($stage -join ',') } else { 'PL-STAGE ok' }
$sm = Join-Path $d 'pl-scan.ps1'
if (Test-Path -LiteralPath $sm) { & $sm -Mode final -Dir $d } else { 'PL-SCAN gens=1 mb=0 window=all incomplete=1 gen=-1'; 'PL-READ none: no incremental scanner at ' + $sm + ' (the mark step did not run)' }
exit 0
'@) }
      )
      # 程序或模型没拷到板上、CTS 包不在时记 SKIP，不读成失败：三种负载一个都没跑，判据无从谈起。
      SkipWhen = @(
        @{ Id = 'stage'; From = 'scan'; Present = @('(?m)^PL-STAGE missing ')
          Text = 'the third-party AI benchmark programs (benchncnn, llama-bench), the model or the board CTS package are not staged under C:\rock5t\ai-bench and C:\cts; the tester provides them (see testing.md) before running this slice'
          Quote = '^PL-STAGE missing ' }
      )
      Checks  = @(
        # 行 1：至少一次挂起到上限才升级为终止（等够 900 ms 以上），且没有一次在 limit 之前升级。
        @{ Id = 'suspend-async'; From = 'scan'; Kind = 'match'; Pattern = '^PL-ESC lines=[1-9][0-9]* early=0 over900=[1-9][0-9]* ' }
        # 行 2：PL-DIAG 那一族改由 preempt-mid 判（软件调度下到期直接杀组才写得出诊断行；这一片 HwSch 开着，
        # 到期走让路与抢占探测）。这一片只记录，不再要求 inflight/notcounted 不为 0：四次上板都没有作业超时杀组（PL-DIAG kills=0），
        # 把它当判据只会让这一片永远红，而那一支的现场由 preempt-mid 的 JobTimeoutMs = 2000 造。
        @{ Id = 'suspend-inflight'; From = 'scan'; Kind = 'info'; Pattern = '^PL-DIAG ' }
        # 行 3：让路一支至少出现一次——到期不杀组而是改判的三种都算（同组还有能运行的队列时续期、等资源续期、先发抢占探测）；
        # 杀组时写出的诊断行归 preempt-mid（PL-DIAG）。
        @{ Id = 'jobtimeout-yield'; From = 'scan'; Kind = 'match'; Pattern = '^PL-YIELD yield=[1-9][0-9]* renew=[0-9]+ renewres=[0-9]+ probe=[0-9]+ passed=[0-9]+$' }
        # 行 4：至少一次挂起确认在系统时钟节拍（15.6 ms）之内返回（1～14999 µs；异步挂起由硬件 JOB_IRQ 亚毫秒唤醒，
        # 实测空闲换出多在 150～1800 µs 内完成，快于 2 ms 是正常加速而不是回退），启动、复位与终止的请求没有新的超时行。
        @{ Id = 'ack-timer'; From = 'scan'; Kind = 'match'; Pattern = '^PL-SUSP total=[1-9][0-9]* band=[1-9][0-9]* min=[0-9]+ max=[0-9]+$' }
        @{ Id = 'ack-no-timeout'; From = 'scan'; Kind = 'match'; Pattern = '^PL-REQ timeouts=0 statusnotacked=0$' }
        # 以下只记录：扫描范围、四族的完整读数、扫到的原文与三种负载的应用退出码。
        @{ Id = 'scan'; From = 'scan'; Kind = 'info'; Pattern = '^PL-SCAN ' }
        @{ Id = 'suspend'; From = 'scan'; Kind = 'info'; Pattern = '^PL-SUSP ' }
        @{ Id = 'escalate'; From = 'scan'; Kind = 'info'; Pattern = '^PL-ESC ' }
        @{ Id = 'yield'; From = 'scan'; Kind = 'info'; Pattern = '^PL-YIELD ' }
        @{ Id = 'requests'; From = 'scan'; Kind = 'info'; Pattern = '^PL-REQ ' }
        # 节点 0 的 PreemptCommand 只在软件调度的上下文上来（docs/kmd/hw-scheduling/README.md）：这一片按缺省声明
        # 硬件调度，Vulkan 上下文拿硬件队列，系统不问驱动抢占，所以 requests=0 是这一片的正常读数；那一族的判据在
        # 切片 preempt-mid（HwSch = 0）。
        @{ Id = 'preempt'; From = 'scan'; Kind = 'info'; Pattern = '^PL-PREEMPT ' }
        @{ Id = 'readings'; From = 'scan'; Kind = 'info'; Pattern = '^PL-READ ' }
        # 窗口与"确实干了活"两条能判红的：scan 要从 mark 记的那一段读起（incomplete=0），并且至少打出一条负载的
        # 原文样本。12-15 那一次读到的窗口里一条负载的行都没有（PL-SUSP total=5、四项计数全 0），这两条判红。
        @{ Id = 'scan-window'; From = 'scan'; Kind = 'match'; Pattern = '^PL-SCAN gens=[1-9][0-9]* mb=[1-9][0-9]* window=mark incomplete=0 ' }
        @{ Id = 'readings-work'; From = 'scan'; Kind = 'match'; Pattern = '^PL-READ (susp|escalate|diag|kill|renew|renewres|probe|preempt|counts) ' }
        @{ Id = 'stageinfo'; From = 'scan'; Kind = 'info'; Pattern = '^PL-STAGE ' }
        # 负载 0：`spin-solo` 判这一片唯一要它证的事——单独一轮里一个工作组（wgs=1）真的跑满了 900 ms 的 0.75 倍。
        # 原来那一版用三个并发进程的 gpu_ms 判"够长"，而那个数是整次派发的跨度、会被别人的时间片拉长
        # （12-15 板上：1030 次迭代、真实约 0.13 ms 的派发量到 989.670 ms），拿它当"工作组够长"的证据是错的。
        @{ Id = 'spin-solo'; From = 'spin'; Kind = 'match'; Pattern = '^PL-SPIN-SOLO long=ok wgs=1 wg_ms=[0-9.]+ ' }
        # 其余只记录：这一步子进程看到的两个变量（证明 Env 传到了），与两段负载的派发时长、错误行与退出码。
        @{ Id = 'spin-env'; From = 'spin'; Kind = 'info'; Pattern = '^PL-SPIN-ENV ' }
        @{ Id = 'spin-solo-raw'; From = 'spin'; Kind = 'info'; Pattern = '^PL-SPIN-SOLO-RAW ' }
        @{ Id = 'spin-run'; From = 'spin'; Kind = 'info'; Pattern = '^PL-SPIN-(BIN|RUN|ERR|EXIT) ' }
        @{ Id = 'ncnn-exit'; From = 'ncnn'; Kind = 'info'; Pattern = '^PL-NCNN-EXIT '; Repeat = 'all' }
        @{ Id = 'llama-env'; From = 'llama'; Kind = 'info'; Pattern = '^PL-LLAMA-ENV ' }
        @{ Id = 'llama-exit'; From = 'llama'; Kind = 'info'; Pattern = '^PL-LLAMA-EXIT ' }
        @{ Id = 'cts-summary'; From = 'cts'; Kind = 'info'; Pattern = '^(CTS-SUMMARY|CTS-PKG|CTS-CASES|RUNNER-EXIT|PL-CTS-EXIT|CTS-ELAPSED) ' }
      )
    }
    # preempt-mid：节点 0 的中途抢占（DxgkDdiPreemptCommand）那一族。它只在软件调度的上下文上来
    # （docs/kmd/hw-scheduling/README.md：硬件调度生效时节点 0 上带 HwQueueSupported 的上下文走硬件队列的待发表，其余
    # 上下文经 SubmitCommandVirtual / PreemptCommand / ResetEngine；PanVK 在硬件调度生效时拿到的就是硬件队列，见 mesa
    # 的 pan_wddm_kmod_submit.c 建上下文那一段），所以这一片把 HwSch 写成 0（驱动加载时读，需整板重启一次；组末运行器
    # 还原并再重启一次）。同一块板、同一个负载下 PL-PREEMPT 的 requests 与四个确认分类才有数。
    # 作业超时到期后的让路与续期只在硬件调度下存在（submit.c 的 RkgSchedTimeoutExpiryLocked 在 HwSchActive = 0 时
    # 直接判杀组），所以 PL-YIELD 那一族留在 preempt-load；这一片判到期即杀组那一支的诊断行（PL-DIAG，n 与 m 都不为 0）。
    # 负载分三段跑（只用板上现成的 vkcompute 开关，不给 -long-iters：-long 自带校准；按校准行 `calibration attempt` 同步）：
    #   阶段 0（长度证据）：单独一轮单工作组长包（`vkcompute -long -long-wgs 1 -long-ms 900`，在 2000 ms 作业超时之内）
    #     正常跑完，打出 `TEST long … wg_ms=<n>`，判据 spin-long 判它（至少一次派发跑满 900 ms 的 0.75 倍）。
    #   阶段 A（给出 900 ms 的回报期限）：进程 1 交单工作组长包（`-long-wgs 1 -long-ms 4000`，实际落点约 6 s，单个工作组
    #     的 shader 循环不能在 900 ms 的回报期限内停下）；等它打完校准行（校准完成刷新 Node0ProgressAt，正式长派发紧随
    #     其后）再等 900 ms，只起**一轮**短提交（`kmtsmoke -Contexts 8 -Submits 16`）。SentAt - Node0ProgressAt 约
    #     900 ms >= 800 ms，PreemptCommand 的回报期限落到 900 ms（render.h 的 RKG_PREEMPT_ANSWER_LIMIT_US，suspack.h
    #     的 RkgSuspPreemptAnswerUs 取"按请求算"与"按进展算"的晚者）；这一轮短提交在长包终止前拿不到节点、不会完成，
    #     不再有短包完成刷新 Node0ProgressAt，于是到 900 ms 升级为终止（PL-ESC 的 limit900 与 over900）。若在
    #     950 ms 后连打 6 轮短提交，每轮短包完成都刷新 Node0ProgressAt，把期限抬到 1700 ms，长包自己跑完 → 升级为 0。
    #   阶段 B（可抢占那一侧 + 作业超时）：进程 1 交多工作组长包（`-long-wgs 4096 -long-ms 4000`：4096 个工作组分约 64～128 波、
    #     每波仅数十 ms 远短于 900 ms，固件能在几十 ms 内干净停下 → 确认 → ack_preempt，不会撞上 suspend timeout；长包总时长超过
    #     2000 ms 的作业超时）；等它打完校准行再等 400 ms，只起**一轮**轻量短提交（`kmtsmoke -Contexts 2 -Submits 4`），让一次快速的
    #     中途抢占把数十 ms 的 SUSPEND 确认记进该组的 SuspAckWait / SuspCredited（同时 DMA_PREEMPTED 重置 OS 2 s TDR 倒计时）；
    #     随后不再起新的短提交，长包无阻再跑约 1600 ms（累计 runnable 满 JobTimeoutMs = 2000 ms），早于 OS 2 s TDR 触发软件调度
    #     到期直接杀组，诊断行写出挂起在途与没计入超时的时长（PL-DIAG 的 inflight / notcounted 都不为 0）。改用 `-long-wgs 256`
    #     且连打 4 轮重短提交时单波过长，第 2 次抢占会在 JobTimeoutMs 之前抢先触发 suspend timeout 杀组，不走 job timeout。
    @{
      Name     = 'preempt-mid'
      Minutes  = 9
      Seconds  = 600
      Visible  = 'none'
      Why      = 'scheduling probe, no fault injection: HwSch = 0 and JobTimeoutMs = 2000 are written as Parameters and need one board reboot to take effect (HwSch is read at DriverEntry); the runner restores both and reboots once more at the end of the group. The load uses existing vkcompute switches only (no new parameters) and syncs on the calibration line: stage 0 runs one lone single-workgroup 900 ms packet to completion so its TEST long wg_ms proves a workgroup runs 900 ms; stage A runs a single-workgroup 4000 ms packet, waits 900 ms after calibration so the preempt request lands at least 800 ms after node 0 last reported progress and its answer limit is the 900 ms one (one short submit round only, so no short completion refreshes node 0 progress and the limit cannot rise to 1700 ms), and the packet cannot stop in time so it escalates at 900 ms; stage B runs a 4096-workgroup 4000 ms packet (each wave tens of milliseconds, well under the 900 ms answer limit so firmware acks cleanly as ack_preempt without escalating), waits 400 ms after calibration and fires one light short-submit round (-Contexts 2 -Submits 4) so one mid-preemption records tens of ms of suspend wait on that group and resets the OS 2 s TDR clock, then lets the long packet run uninterrupted ~1600 ms to hit the 2000 ms driver job timeout and emit PL-DIAG. Estimated ~430 s: the two board reboots (about 120 s each with the wait for Windows), the three vkcompute runs with their calibration (~30 s) and the kernel log scan of the marked window (~60 s). No screen content of its own; the two reboots blank the displays once each, which the P0 rule allows for a board reboot.'
      Switches = @(
        @{ Name = 'HwSch';        Value = 0;    Scope = 'Parameters'; Restart = 'reboot' }
        @{ Name = 'JobTimeoutMs'; Value = 2000; Scope = 'Parameters'; Restart = 'reboot' }
      )
      Steps    = @(
        @{ Name = 'mark'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\prmt-load'
$null = New-Item -ItemType Directory -Force $d
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
function Get-Fid([string]$p) {
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { return '' }
  try {
    $o = @(& fsutil.exe file queryfileid $p 2>$null | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { return '' }
    foreach ($l in $o) { if ($l -match '(?i)(0x[0-9a-f]{8,})') { return $Matches[1].ToLowerInvariant() } }
  } catch { }
  return ''
}
if (-not (Test-Path -LiteralPath $L -PathType Leaf)) {
  'PL-MARK none: no kernel log file at ' + $L + '; set Parameters\LiveLog = 1 and restart the GPU device'
  exit 0
}
$id = Get-Fid $L
$len = (Get-Item -LiteralPath $L).Length
Set-Content -LiteralPath (Join-Path $d 'mark.txt') -Value ('len=' + $len + ' id=' + $id)
'PL-MARK len=' + $len + ' id=' + $id + ' log=' + $L
exit 0
'@) }
        # 负载：阶段 0 单工作组 900 ms 长包正常跑完给长度证据（spin-long）；阶段 A 单工作组 4000 ms 长包校准完等 900 ms
        # 只起一轮短提交，触发 900 ms 回报期限并升级终止；阶段 B 4096 工作组 4000 ms 长包校准完等 400 ms 起一轮轻量短提交
        # 记下一次数十 ms 的挂起确认并重置 OS TDR，再无阻跑满 2000 ms 作业超时被杀组。退出码只记录：被杀的进程丢设备是这一片要造的现场。
        @{ Name = 'spin'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
           Upload = '{arch}/vkcompute.exe'
           Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*'; VK_DISABLE_VKON12_DRIVER_SORTING = '1'; RK_VK_SPLIT = '0' }
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$exe = '{stage}\{arch}\vkcompute.exe'
$kmt = '{pkg}\kmtsmoke-arm64.exe'
if (-not (Test-Path -LiteralPath $exe)) { 'PL-STAGE missing: no ' + $exe; exit 3 }
if (-not (Test-Path -LiteralPath $kmt)) { 'PL-STAGE missing: no ' + $kmt; exit 3 }
'PL-SPIN-BIN ' + $exe + ' / ' + $kmt
'PL-SPIN-ENV VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT + ' VK_DISABLE_VKON12_DRIVER_SORTING=' + $env:VK_DISABLE_VKON12_DRIVER_SORTING + ' RK_VK_SPLIT=' + $env:RK_VK_SPLIT
$wd = Join-Path $env:TEMP ('preempt-mid-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $wd | Out-Null
$short = @('-Contexts', '8', '-Submits', '16', '-Timeout', '20000')
$runs = [Collections.Generic.List[object]]::new()
# 等 vkcompute 的校准派发打完（它校准后有 fflush 写出 calibration attempt 行）：校准完成的那一刻节点 0 报过进展
# （Node0ProgressAt），正式长派发紧随其后开始。按这一行同步，不按进程启动后的固定毫秒数猜（建对象与校准的耗时不定）。
function Wait-Calibrated([string]$Path, [int]$TimeoutMs) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
    if (Test-Path -LiteralPath $Path) {
      $fs = $null
      $rd = $null
      try {
        $fs = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
        $rd = [IO.StreamReader]::new($fs)
        if ($rd.ReadToEnd().Contains('calibration attempt')) { return $true }
      } catch { } finally {
        if ($null -ne $rd) { $rd.Dispose() }
        if ($null -ne $fs) { $fs.Dispose() }
      }
    }
    Start-Sleep -Milliseconds 50
  }
  return $false
}
# 阶段 0：单独一轮单工作组长包（-long-ms 900 在 2000 ms 作业超时之内），正常跑完并打出 TEST long 行（spin-long 判据）。
$s0 = Start-Process -FilePath $exe -NoNewWindow -PassThru `
  -ArgumentList @('-long', '-long-wgs', '1', '-long-ms', '900', '-t', '60000') `
  -RedirectStandardOutput (Join-Path $wd 's-solo.txt') -RedirectStandardError (Join-Path $wd 's-solo.txt.err')
$null = $s0.WaitForExit()
$runs.Add([pscustomobject]@{ N = 1; Tag = 'S-solo'; P = $s0; Out = (Join-Path $wd 's-solo.txt') })
# 阶段 A：单工作组长包（-long-ms 4000，实际落点约 6 s；单个工作组的 shader 循环不能在 900 ms 回报期限内停下）。
# 校准完再等 900 ms 才起**一轮**短提交：距 Node0ProgressAt 约 900 ms（>= 800 ms），PreemptCommand 的回报期限落到
# 900 ms；这一轮短提交在长包被终止前拿不到节点、不会完成，之后没有短包完成去刷新 Node0ProgressAt（原版在 950 ms 后
# 连着打 6 轮短包，每轮完成都刷新 Node0ProgressAt，把期限抬到 1700 ms，长包自己跑完 → susp_escalate=0）。
$a1 = Start-Process -FilePath $exe -NoNewWindow -PassThru `
  -ArgumentList @('-long', '-long-wgs', '1', '-long-ms', '4000', '-t', '60000') `
  -RedirectStandardOutput (Join-Path $wd 'a-long.txt') -RedirectStandardError (Join-Path $wd 'a-long.txt.err')
$aCal = Wait-Calibrated (Join-Path $wd 'a-long.txt') 15000
'PL-SPIN-PHASE 1 A-calibrated=' + $aCal
if ($aCal) { Start-Sleep -Milliseconds 900 }
if (-not $a1.HasExited) {
  $o = Join-Path $wd 'a-short-1.txt'
  $p = Start-Process -FilePath $kmt -NoNewWindow -PassThru -ArgumentList $short `
    -RedirectStandardOutput $o -RedirectStandardError ($o + '.err')
  $runs.Add([pscustomobject]@{ N = 2; Tag = 'A-short'; P = $p; Out = $o })
  $null = $a1.WaitForExit()
  $null = $p.WaitForExit()
} else {
  $null = $a1.WaitForExit()
}
$runs.Add([pscustomobject]@{ N = 1; Tag = 'A-long'; P = $a1; Out = (Join-Path $wd 'a-long.txt') })
# 阶段 B：多工作组长包（-long-wgs 4096 -long-ms 4000：4096 个工作组分约 64～128 波，每波仅数十 ms 远短于 900 ms，
# 固件能在几十 ms 内停下 → 挂起确认 → ack_preempt，不会撞上 suspend timeout）。校准完等 400 ms 仅起一轮轻量短提交
# （-Contexts 2 -Submits 4），让一次快速中途抢占把数十 ms 的确认耗时记进该组的 SuspAckWait / SuspCredited（同时
# DMA_PREEMPTED 重置 OS 2 s TDR）；随后不再起新短提交，长包无阻再跑约 1600 ms（累计 runnable 满 JobTimeoutMs = 2000 ms）
# 早于 OS TDR 被软件调度直接杀组，诊断行写出挂起在途与没计入超时的时长（PL-DIAG 的 inflight / notcounted 都不为 0）。
$b1 = Start-Process -FilePath $exe -NoNewWindow -PassThru `
  -ArgumentList @('-long', '-long-wgs', '4096', '-long-ms', '4000', '-t', '60000') `
  -RedirectStandardOutput (Join-Path $wd 'b-long.txt') -RedirectStandardError (Join-Path $wd 'b-long.txt.err')
$bCal = Wait-Calibrated (Join-Path $wd 'b-long.txt') 15000
'PL-SPIN-PHASE 3 B-calibrated=' + $bCal
if ($bCal) { Start-Sleep -Milliseconds 400 }
$bShort = @('-Contexts', '2', '-Submits', '4', '-Timeout', '20000')
if (-not $b1.HasExited) {
  $o = Join-Path $wd 'b-short-1.txt'
  $p = Start-Process -FilePath $kmt -NoNewWindow -PassThru -ArgumentList $bShort `
    -RedirectStandardOutput $o -RedirectStandardError ($o + '.err')
  $runs.Add([pscustomobject]@{ N = 4; Tag = 'B-short'; P = $p; Out = $o })
  $null = $p.WaitForExit()
}
$null = $b1.WaitForExit()
$runs.Add([pscustomobject]@{ N = 3; Tag = 'B-long'; P = $b1; Out = (Join-Path $wd 'b-long.txt') })
foreach ($r in $runs) {
  'PL-SPIN-PHASE ' + $r.N + ' ' + $r.Tag
  if (Test-Path -LiteralPath $r.Out) {
    foreach ($l in [IO.File]::ReadAllLines($r.Out)) {
      if ($l -match '^(TEST long |RESULT |SMOKE-41 )') { 'PL-SPIN-RUN ' + $r.N + ' ' + $l }
    }
    foreach ($l in [IO.File]::ReadAllLines($r.Out)) { if ($l -match '^ERROR: ') { 'PL-SPIN-ERR ' + $r.N + ' ' + $l } }
  }
  'PL-SPIN-EXIT ' + $r.N + ' ' + $r.P.ExitCode
}
exit 0
'@) }
        # 判定步：从 mark 读到现在，只数这一片要的几族（挂起确认、升级、诊断、杀组、抢占请求）。
        @{ Name = 'scan'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$d = 'C:\rock5t\tmp\prmt-load'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
function Get-Fid([string]$p) {
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { return '' }
  try {
    $o = @(& fsutil.exe file queryfileid $p 2>$null | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { return '' }
    foreach ($l in $o) { if ($l -match '(?i)(0x[0-9a-f]{8,})') { return $Matches[1].ToLowerInvariant() } }
  } catch { }
  return ''
}
function Read-Kl([string]$p, [long]$off) {
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) { return '' }
  $f = [IO.File]::Open($p, 'Open', 'Read', [IO.FileShare]'ReadWrite, Delete')
  try {
    if ($off -gt $f.Length) { return '' }
    [void]$f.Seek([Math]::Max([long]0, $off), 'Begin')
    $sr = [IO.StreamReader]::new($f, [Text.Encoding]::UTF8, $true, 65536, $true)
    try { return $sr.ReadToEnd() } finally { $sr.Dispose() }
  } catch { return '' } finally { $f.Dispose() }
}
$mkf = Join-Path $d 'mark.txt'
$mk = if (Test-Path -LiteralPath $mkf -PathType Leaf) { (Get-Content -LiteralPath $mkf -Raw) } else { '' }
$off = -1
$mid = ''
if ($mk -match 'len=(\d+)') { $off = [long]$Matches[1] }
if ($mk -match 'id=(0x[0-9a-f]+)') { $mid = $Matches[1] }
$cur = Get-Fid $L
$maxGen = 0
for ($g = 1; $g -le 16; $g++) { if ([IO.File]::Exists("$L.$g")) { $maxGen = $g } }
$inc = 0
$win = 'mark'
$gen = -1
if ($off -lt 0 -or -not $mid -or -not $cur) { $inc = 1 }
elseif ($cur -ieq $mid) { $gen = 0 }
else {
  for ($g = 1; $g -le $maxGen; $g++) { if ((Get-Fid "$L.$g") -ieq $mid) { $gen = $g; break } }
  if ($gen -lt 0) { $inc = 1 }
}
if ($inc -ne 0) { $win = 'all' }
$txt = ''
if ($gen -eq 0) { $txt = Read-Kl $L $off }
elseif ($gen -gt 0) {
  $txt = Read-Kl "$L.$gen" $off
  for ($g = $gen - 1; $g -ge 1; $g--) { $txt += Read-Kl "$L.$g" 0 }
  $txt += Read-Kl $L 0
} else {
  for ($g = $maxGen; $g -ge 1; $g--) { $txt += Read-Kl "$L.$g" 0 }
  $txt += Read-Kl $L 0
}
$c = [ordered]@{ total = 0; min = [long]::MaxValue; max = 0; band = 0; esc = 0; early = 0; over900 = 0; limit900 = 0; kills = 0; diag = 0; inflight = 0; notcounted = 0; preq = 0; apre = 0; aprobe = 0; aroom = 0; aoth = 0 }
$samples = [Collections.Generic.List[string]]::new()
foreach ($line in @($txt -split "`r?`n")) {
  if ($line.IndexOf('sched: ') -lt 0 -and $line.IndexOf('preempt: request ') -lt 0) { continue }
  if ($line -match 'sched: group \d+ suspended: CSG \d+ AS -?\d+, origin ([0-9a-f]+), ack (\d+) us') {
    $a = [long]$Matches[2]
    $o = [Convert]::ToInt32($Matches[1], 16)
    $c.total++
    if ($a -lt $c.min) { $c.min = $a }
    if ($a -gt $c.max) { $c.max = $a }
    if ($a -ge 1 -and $a -le 14999) { $c.band++ }
    if (($o -band 8) -ne 0) { $c.apre++ } elseif (($o -band 16) -ne 0) { $c.aprobe++ } elseif (($o -band 39) -ne 0) { $c.aroom++ } else { $c.aoth++ }
    if ($samples.Count -lt 3) { $samples.Add('susp ' + $line.Trim()) }
    continue
  }
  if ($line -match 'suspend request not acked \(group \d+, origin [0-9a-f]+, field Ack [0-9a-f]+ req [0-9a-f]+, (\d+) us, limit (\d+) us\)') {
    $us = [long]$Matches[1]
    $c.esc++
    if ($us -lt [long]$Matches[2]) { $c.early++ }
    if ($us -ge 900000) { $c.over900++ }
    if ([long]$Matches[2] -eq 900000) { $c.limit900++ }
    if ($samples.Count -lt 6) { $samples.Add('escalate ' + $line.Trim()) }
    continue
  }
  if ($line -match 'sched: job timeout diag #\d+: group \d+ queue \d+ since its last progress: in slot \d+ ms = runnable \d+ ms \+ suspend request in flight (\d+) ms \((\d+) ms of it not counted against the timeout\)') {
    $c.diag++
    if ([long]$Matches[1] -gt 0) { $c.inflight++ }
    if ([long]$Matches[2] -gt 0) { $c.notcounted++ }
    if ($samples.Count -lt 9) { $samples.Add('diag ' + $line.Trim()) }
    continue
  }
  if ($line -match 'sched: job timeout: group \d+ (CSG \d+|off slot) queue \d+ seqno \d+\.\.\d+') {
    $c.kills++
    if ($samples.Count -lt 12) { $samples.Add('kill ' + $line.Trim()) }
    continue
  }
  if ($line -match 'preempt: request (\d+):') {
    $c.preq++
    if ($samples.Count -lt 15) { $samples.Add('preempt ' + $line.Trim()) }
    continue
  }
}
$mv = if ($c.total -eq 0) { -1 } else { $c.min }
$mb = [int]($txt.Length / 1MB)
'PL-SCAN gens={0} mb={1} window={2} incomplete={3} gen={4}' -f ($maxGen + 1), $mb, $win, $inc, $gen
'PL-SUSP total={0} band={1} min={2} max={3}' -f $c.total, $c.band, $mv, $c.max
'PL-ESC lines={0} early={1} over900={2} limit900={3}' -f $c.esc, $c.early, $c.over900, $c.limit900
'PL-DIAG kills={0} diag={1} inflight={2} notcounted={3}' -f $c.kills, $c.diag, $c.inflight, $c.notcounted
'PL-PREEMPT requests={0} ack_preempt={1} ack_probe={2} ack_room={3} ack_other={4}' -f $c.preq, $c.apre, $c.aprobe, $c.aroom, $c.aoth
foreach ($l in $samples) { 'PL-READ ' + $l }
if ($samples.Count -eq 0) { 'PL-READ none: no suspend, escalate, diag, kill or preempt request line in the window (mb=' + $mb + ', window=' + $win + ', incomplete=' + $inc + ')' }
exit 0
'@) }
      )
      Checks   = @(
        # 窗口与读数：同 preempt-load。窗口读错时这两条判红，不再静默给出一片 0。
        @{ Id = 'scan-window'; From = 'scan'; Kind = 'match'; Pattern = '^PL-SCAN gens=[1-9][0-9]* mb=[1-9][0-9]* window=mark incomplete=0 ' }
        @{ Id = 'readings-work'; From = 'scan'; Kind = 'match'; Pattern = '^PL-READ (susp|escalate|diag|kill|preempt) ' }
        # 这一片的主判据：系统真的问了驱动抢占（requests），并且至少有一次带中途抢占位的挂起被固件确认（ack_preempt）。
        @{ Id = 'preempt-requests'; From = 'scan'; Kind = 'match'; Pattern = '^PL-PREEMPT requests=[1-9][0-9]* ack_preempt=[1-9][0-9]* ack_probe=[0-9]+ ack_room=[0-9]+ ack_other=[0-9]+$' }
        # 900 ms 的回报期限：至少一次等满 900 ms 才升级为终止（limit900 是带中途抢占位那一笔的上限），没有一次在期限之前升级。
        @{ Id = 'preempt-esc'; From = 'scan'; Kind = 'match'; Pattern = '^PL-ESC lines=[1-9][0-9]* early=0 over900=[1-9][0-9]* limit900=[1-9][0-9]*$' }
        # 软件调度下到期即杀组：诊断行的挂起在途与"没计入超时"的时长都不为 0。
        @{ Id = 'preempt-diag'; From = 'scan'; Kind = 'match'; Pattern = '^PL-DIAG kills=[1-9][0-9]* diag=[1-9][0-9]* inflight=[1-9][0-9]* notcounted=[1-9][0-9]*$' }
        # 探针在板上真的跑起来了：至少一次派发跑满 900 ms 的 0.75 倍（`TEST long` 行的 wg_ms）。
        @{ Id = 'spin-long'; From = 'spin'; Kind = 'match'; Pattern = '^PL-SPIN-RUN [1-9] TEST long .*wg_ms=(67[5-9]|6[89][0-9]|[7-9][0-9]{2}|[1-9][0-9]{3,})\.[0-9]+ ' }
        @{ Id = 'readings'; From = 'scan'; Kind = 'info'; Pattern = '^PL-READ ' }
        @{ Id = 'scan'; From = 'scan'; Kind = 'info'; Pattern = '^PL-SCAN ' }
        @{ Id = 'suspend'; From = 'scan'; Kind = 'info'; Pattern = '^PL-SUSP ' }
        @{ Id = 'escalate'; From = 'scan'; Kind = 'info'; Pattern = '^PL-ESC ' }
        @{ Id = 'diag'; From = 'scan'; Kind = 'info'; Pattern = '^PL-DIAG ' }
        @{ Id = 'preempt'; From = 'scan'; Kind = 'info'; Pattern = '^PL-PREEMPT ' }
        @{ Id = 'spin-run'; From = 'spin'; Kind = 'info'; Pattern = '^PL-SPIN-(BIN|ENV|PHASE|RUN|ERR|EXIT) ' }
      )
    }
  )
}
