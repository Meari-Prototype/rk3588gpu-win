# TDR 复位与重启的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在 testing.md 的第 2 节第 8 步与第 4 节的记录。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-RCV-TDR'
  Title   = 'TDR: the CRU hard reset and the GPU power-domain cycle run after an injected soft-reset timeout, and the firmware comes back'
  Minutes = 7
  # 切片本身不建窗口、不读画面；整卡复位会让当前桌面黑一次（设备重启/超时恢复允许的单次，P0 允许）。
  Visible = 'none'
  Slices  = @(
    # 只能在测试开关下走到的恢复路径：TdrSoftResetFail = 1 让 TDR 的软复位在完成后判超时（开关缺省 0，正式包不生效），
    # EngineReset = 0 让挂死升级整卡复位，HwSch = 0 强制软件调度、挂死走 ResetEngine 这一路（硬件调度的 ResetHwEngine
    # 与它共用复位核心 engreset.c 的 RkgEngineResetRun，同样读 EngineReset、为 0 时回失败升级整卡复位，只是前后的日志行不同）。
    # 组首写三个开关并重启 GPU 设备，组末由运行器恢复原值并重启。
    #   1. 前提：本次驱动加载读到注入开关（启动行 `start device: TDR soft reset failure injection 1`）。它只在
    #      Restart = 'gpu-device' 的重启之后出现；读不到时本片判 INVALID，不跑后面的步骤（装的驱动不对，不是被测功能的错）。
    #   2. 挂死触发整卡复位：kmtsmoke 的挂死提交让队列超过 TdrDelay 没有进展。它自己因设备移除而失败，不判它的结果。
    #      前提是挂死期间节点 0 上没有别的上下文提交（桌面静止）：调度抢占的 DMA_PREEMPTED 推进节点进展，TdrDelay 的
    #      计时从那一刻重开；桌面每秒呈现时挂死包被不断抢占、重提交，系统一直不判超时，最后是驱动 5 s 的作业超时先杀组
    #      （docs\kmd\scheduling\preemption\design.md 第 209、216 行：桌面静止时 2234 ms 判超时，有活动时 10015 ms 不判）。
    #      quiet 一步在电脑上读 tdr 一步的内核日志（tools\host\tdr-quiet.ps1），写一行
    #      TDR-QUIET tdr=<0|1> maxgap_ms=<n> preempts=<n> resubs=<n>：窗口从挂死组首次提交 (group G, #1) 到系统开始复位
    #      （QueryDependentEngineGroup、tdr: ResetFromTimeout，tdr=1）或该组作业超时杀组；maxgap_ms 是首次提交、该组每次
    #      重提交、每行 ddi: preempt fence 与窗口终点相邻两个时刻之差的最大值。tdr=1 或 maxgap_ms ≥ 2000 时前提成立，
    #      照常判；tdr=0 且 maxgap_ms < 2000 时调度抢占每不到 2 s 就推进一次节点进展，TdrDelay 前提不成立（桌面有活动），
    #      本片判 INVALID（Extract quiet 的 Premise），读复位日志的判据不出行。不拿"窗口里有 alloc: describe 行"当条件：
    #      12-25 通过的那次窗口里就有 2 行。上板读数（tools\ci\test\test-tdr-quiet.ps1 回放）：12-25 通过的一次
    #      tdr=1 maxgap_ms=2037；12-26 判 FAIL 的一次 tdr=0 maxgap_ms=968，5 s 里 26 次重提交。
    #   3. 判据是恢复日志的次序：注入行 → 脉冲 CRU SRST_GPU → 以 GPU 总线空闲为闸门断电再上电 → 重载固件并启动 MCU。
    #      没有 `fw: Failed to boot MCU`（12-07 现场失败在 MCU 启动握手），也没有下一次启动的残留状态行。
    #   4. 再跑一次普通 kmtsmoke：末行 RESULT PASS 且出全新的 hDevice，证明整卡回到可用（TDR 之前打开的句柄已失效）。
    # 这一段在开发板上从没走过（10-21 以来的板上日志只有一次脉冲、电源域一段一次也没有），所以 verify_tier 是 L3。
    # 整卡复位期间桌面会黑一次（P0 允许的每次设备重启一次），运行时无人值守，或约好有人在场的时间。
    # 若总线空闲闸门不过而进 BROKEN，这一次开机不能再跑后续切片：先整板重启，再做其他片。
    @{
      Name     = 'softreset-fail-hard-reset'
      Minutes  = 7
      Seconds  = 420
      Why      = 'fault injection: TdrSoftResetFail is a test-only switch (default 0, no INF value) that makes the TDR soft reset report a timeout after it completed, so the CRU hard reset and the GPU power-domain cycle run; EngineReset 0 makes the hang escalate to an adapter reset and HwSch 0 forces software scheduling (ResetHwEngine does not read EngineReset). Estimated ~150 s on the board: one GPU device restart for the three switches (~20 s), one -Hang run with a 25 s wait for the adapter reset (~45 s), one host-side reading of the tdr kernel log for the TdrDelay premise (~2 s), one plain kmtsmoke (~20 s), three kernel log reads (~30 s), and the group restore restart (~20 s); budget 420 s. The adapter reset blanks the desktop once, which the P0 rule allows for a device restart; if the bus-idle gate fails into BROKEN the board needs a full reboot before any further slice.'
      Switches = @(
        @{ Name = 'TdrSoftResetFail'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'EngineReset';      Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'HwSch';            Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # 前提：注入开关进了这一次驱动加载。只读内核日志写穿文件（LiveLog = 1 时存在；文件不在时出一行原因，判 INVALID）。
        # 从最后一次驱动加载行起取，避免把上一次开机的启动行当成这次的。
        @{ Name = 'armed'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Capture = @{ Name = 'armed'; Pattern = 'start device: TDR soft reset failure injection 1'
             Premise = 'TdrSoftResetFail reached this driver load: after the last driver load line the kernel log says "start device: TDR soft reset failure injection 1 (Parameters\TdrSoftResetFail".' }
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
@($t | Where-Object { $_ -match 'TDR soft reset failure injection|start device: OK|leftover hard reset' }) | ForEach-Object { 'ARMED ' + $_ }
'@) }
        # 挂死触发整卡复位（EngineReset = 0）。kmtsmoke 在 TDR 之后读到设备移除，这一步不判它的退出码；
        # 等 25 s 让 ResetFromTimeout 与 RestartFromTimeout 走完，日志行在下一步读。
        @{ Name = 'tdr'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 150; KernelLog = $true
           Args = @('-NoProfile', '-Command',
             '& ''{pkg}\kmtsmoke-arm64.exe'' -Hang -HoldMs 3000 -Timeout 10000 | Out-Null; Start-Sleep -Seconds 25; ''TDR-DONE''; exit 0') }
        # TdrDelay 的前提读数（见上面第 2 条）：电脑侧读 tdr 一步取回的内核日志，写一行 TDR-QUIET。
        @{ Name = 'quiet'; Action = 'host-run'; Program = 'tdr-quiet.ps1'; Args = @('-Path', '{evidence}\tdr-klog.txt'); TimeoutSec = 60 }
        # 整卡回到可用：新开适配器跑一次普通提交，末行 RESULT PASS。
        @{ Name = 'again'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Timeout', '10000'); TimeoutSec = 120; KernelLog = $true }
      )
      # 前提成立（tdr=1，或 maxgap_ms 不小于 2000）时取到一项；取不到时判 INVALID premise.quiet，ForEach 它的复位判据不出行。
      # tdr=0 而 maxgap_ms 不小于 2000 时前提成立，复位判据照常判（读不到注入行照旧 FAIL）。
      Extract  = @(
        @{ Name = 'quiet'; From = 'quiet'
           Pattern = '^TDR-QUIET (?:tdr=1 maxgap_ms=\d+|tdr=0 maxgap_ms=(?:[2-9]\d{3}|[1-9]\d{4,})) preempts=(?<preempts>\d+) resubs=(?<resubs>\d+)'
           Premise = 'TdrDelay premise: TDR-QUIET tdr=1 or maxgap_ms>=2000; otherwise scheduler preemption advanced node progress less than 2 s apart, so the TdrDelay premise does not hold (the desktop is active).' }
      )
      Checks   = @(
        @{ Id = 'inject'; ForEach = 'quiet'; From = 'tdr:klog'; Kind = 'match'; Pattern = 'reset: fault injection TdrSoftResetFail 1 \(Parameters\\TdrSoftResetFail\)' }
        @{ Id = 'hardreset'; ForEach = 'quiet'; From = 'tdr:klog'; Kind = 'match'; Pattern = 'reset: MCU halt \+ soft reset failed 0x[0-9a-f]+ \(HwState [A-Z_]+\): pulsing a CRU SRST_GPU hard reset and retrying once' }
        @{ Id = 'pulse'; ForEach = 'quiet'; From = 'tdr:klog'; Kind = 'match'; Pattern = 'cru: SRST_GPU hard reset pulsed: softrst66 [0-9a-f]+ -> [0-9a-f]+' }
        @{ Id = 'cycle'; ForEach = 'quiet'; From = 'tdr:klog'; Kind = 'match'; Pattern = 'reset: hard reset: GPU power domain cycled \(bus idle granted' }
        @{ Id = 'reload'; ForEach = 'quiet'; From = 'tdr:klog'; Kind = 'match'; Pattern = 'fw: all sections reloaded' }
        @{ Id = 'boot'; ForEach = 'quiet'; From = 'tdr:klog'; Kind = 'match'; Pattern = 'fw: MCU booted after [0-9]+ us' }
        @{ Id = 'resetdone'; ForEach = 'quiet'; From = 'tdr:klog'; Kind = 'match'; Pattern = 'tdr: ResetFromTimeout done in [0-9]+ us \(stage 7, failed 0, hard reset 1\)' }
        @{ Id = 'restartdone'; ForEach = 'quiet'; From = 'tdr:klog'; Kind = 'match'; Pattern = 'tdr: RestartFromTimeout done' }
        @{ Id = 'nobootfail'; From = 'tdr:klog'; Kind = 'absent'; Pattern = 'fw: Failed to boot MCU' }
        @{ Id = 'noleftover'; From = 'tdr:klog'; Kind = 'absent'; Pattern = 'start device: leftover GPU state not cleared' }
        @{ Id = 'usable'; From = 'again'; Kind = 'match'; Pattern = '^RESULT PASS' }
        @{ Id = 'firstrun'; From = 'tdr'; Kind = 'info'; Pattern = 'SMOKE-|RESULT' }
        @{ Id = 'quiet'; From = 'quiet'; Kind = 'info'; Pattern = '^TDR-QUIET ' }
        @{ Id = 'readings'; From = 'tdr:klog'; Kind = 'info'; Pattern = 'reset: fault injection TdrSoftResetFail|hard reset: GPU power domain cycled|fw: MCU booted after|fw: Failed to boot MCU|start device: leftover GPU state' }
      )
    }
  )
}
