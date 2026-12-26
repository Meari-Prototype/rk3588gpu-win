# 单引擎复位的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的第 2 节，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 硬件调度下同一次挂起的驱动侧结论（ResetHwEngine 的汇总行与逐组的硬件上下文作废行）由本文件的 hwctx-reset 判；
# 同一次挂起在应用侧的结果（设备移除、栅栏饱和）由 KMD-RCV-DET:hang-removed-hws 判，两边不重复。
@{
  Schema  = 2
  Module  = 'KMD-RCV-ENG'
  Title   = 'Single-engine reset: the last aborted fence handed to the OS equals the last submitted fence and the device stays usable'
  Minutes = 3
  # kmtsmoke 只在离屏分配上提交，不建窗口；挂死与单引擎复位期间桌面短暂停顿，不闪烁。
  Visible = 'none'
  Slices  = @(
    # 驱动的"最后提交"与系统快照的对账（testing.md 第 4 节未覆盖项的最后一条）。系统在 ResetEngine 返回之后拿
    # LastAbortedFenceId 与自己快照里的最后提交对账，不等时判 0x119 蓝屏；驱动侧没有系统快照可读，判据取间接的两样：
    #   1. 每一次真的终止了组的复位（不是 OK_NOTHING），驱动的快照行里 last aborted 等于 last submitted（design.md
    #      "判定与快照"第 6 条：有未完成包时 LastAbortedFenceId 取驱动的最后提交值）。
    #   2. 系统收下了这个值：复位之后没有升级为整卡复位（tdr: ResetFromTimeout），也没有蓝屏重启，开发板接着跑完
    #      一次普通 kmtsmoke、GPU 设备问题码 0。
    # 软件调度的前提：HwSch = 0（诊断用，组首写入并重启 GPU 设备，组末恢复）。硬件调度下系统调 ResetHwEngine，
    # 不调 ResetEngine，等不到快照行。
    # TdrDelay 的前提：挂死要等系统在节点 TdrDelay（2 s）内没有进展时判超时、调 QueryDependentEngineGroup 与 ResetEngine，
    # 这要求挂死期间节点 0 上没有别的上下文提交（桌面静止）：调度抢占的 DMA_PREEMPTED 推进节点进展，计时从那一刻重开，
    # 桌面每秒呈现时系统一直不判超时，最后是驱动 5 s 的作业超时先杀组，等不到 ResetEngine
    # （docs\kmd\scheduling\preemption\design.md 第 209、216 行：桌面静止时 2234 ms 判超时，有活动时 10015 ms 不判）。
    # quiet 一步在电脑上读 hang 一步的内核日志（tools\host\tdr-quiet.ps1，读法同 KMD-RCV-TDR:softreset-fail-hard-reset），
    # 写一行 TDR-QUIET tdr=<0|1> maxgap_ms=<n> preempts=<n> resubs=<n>。tdr=1 或 maxgap_ms 不小于 2000 时前提成立，照常判；
    # tdr=0 且 maxgap_ms 小于 2000 时调度抢占每不到 2 s 就推进一次节点进展，TdrDelay 前提不成立（桌面有活动），本片判
    # INVALID（Extract quiet 的 Premise）：done 不出行，reset 不取（aborted 出 SKIP）。上板读数（tools\ci\test\
    # test-tdr-quiet.ps1 回放）：12-26 10:53 整板重启之后通过的一次 tdr=1 maxgap_ms=2052（最后一次重提交到
    # QueryDependentEngineGroup）。
    @{
      Name     = 'last-aborted'
      Minutes  = 3
      Seconds  = 150
      Why      = 'diagnostic: HwSch 0 forces software scheduling so the hang is reset through ResetEngine (HwSch is read at driver load: one GPU device restart to set it and one to restore it, about 20 s each); the hang step runs kmtsmoke -Hang (3 s hold, 10 s fence wait) and waits 15 s for the reset, a host-side reading of its kernel log for the TdrDelay premise takes about 2 s, then one plain kmtsmoke; about 90 s in all, budget 150 s.'
      Switches = @(
        @{ Name = 'HwSch'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        # kmtsmoke -Hang 自己因组被终止而失败，不判它的退出码；等 15 s 让 ResetEngine 走完，日志行在本步的内核日志里。
        @{ Name = 'hang'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
           Args = @('-NoProfile', '-Command',
             '& ''{pkg}\kmtsmoke-arm64.exe'' -Hang -HoldMs 3000 -Timeout 10000 | Out-Null; Start-Sleep -Seconds 15; ''HANG-DONE''; exit 0') }
        # TdrDelay 的前提读数（见上）：电脑侧读 hang 一步取回的内核日志，写一行 TDR-QUIET。
        @{ Name = 'quiet'; Action = 'host-run'; Program = 'tdr-quiet.ps1'; Args = @('-Path', '{evidence}\hang-klog.txt'); TimeoutSec = 60 }
        @{ Name = 'again'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Timeout', '10000'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Extract  = @(
        # 前提成立（tdr=1，或 maxgap_ms 不小于 2000）时取到一项；取不到时判 INVALID premise.quiet。
        @{ Name = 'quiet'; From = 'quiet'
           Pattern = '^TDR-QUIET (?:tdr=1 maxgap_ms=\d+|tdr=0 maxgap_ms=(?:[2-9]\d{3}|[1-9]\d{4,})) preempts=(?<preempts>\d+) resubs=(?<resubs>\d+)'
           Premise = 'TdrDelay premise: TDR-QUIET tdr=1 or maxgap_ms>=2000; otherwise scheduler preemption advanced node progress less than 2 s apart, so the TdrDelay premise does not hold (the desktop is active).' }
        # 只取真的终止了组的复位：行尾没有 "(unchanged, …)" 的说明。TdrDelay 前提不成立时系统不调 ResetEngine，不取
        # （aborted 出 SKIP，不判 extract.reset 的 FAIL）。
        @{ Name = 'reset'; From = 'hang:klog'
           Pattern = 'I tdr: ResetEngine node (?<node>\d+): fences last completed (?<done>\d+), last submitted (?<sub>\d+), last aborted (?<ab>\d+), engine reset count \d+$'
           SkipWhen = @{ From = 'quiet'; Absent = @('(?m)^TDR-QUIET (?:tdr=1 maxgap_ms=\d+|tdr=0 maxgap_ms=(?:[2-9]\d{3}|[1-9]\d{4,})) ')
                         Text = 'the TdrDelay premise does not hold (see premise.quiet), so the OS did not reset the engine: no ResetEngine snapshot line to compare' } }
      )
      Checks   = @(
        @{ Id = 'done'; ForEach = 'quiet'; From = 'hang:klog'; Kind = 'match'; Pattern = 'W tdr: ResetEngine node \d+: done in \d+ us: [1-9]\d* group\(s\) terminated, last aborted fence \d+ \(completed \d+\), firmware kept running' }
        @{ Id = 'aborted'; ForEach = 'reset'; Kind = 'value'; Value = '{ab}'; Equals = '{sub}' }
        @{ Id = 'noescalate'; From = 'hang:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
        @{ Id = 'nofail'; From = 'hang:klog'; Kind = 'absent'; Pattern = 'tdr: ResetEngine node \d+ engine \d+ -> STATUS_UNSUCCESSFUL' }
        @{ Id = 'usable'; From = 'again'; Kind = 'match'; Pattern = '^RESULT PASS' }
        @{ Id = 'quiet'; From = 'quiet'; Kind = 'info'; Pattern = '^TDR-QUIET ' }
        @{ Id = 'readings'; From = 'hang:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node \d+: fences last completed ' }
        @{ Id = 'groups'; From = 'hang:klog'; Kind = 'info'; Pattern = 'sched: engine-reset group ' }
      )
    }
    # 硬件调度下同一次挂起的驱动侧结论：系统先判挂起超时、调 ResetHwEngine，复位核心（engreset.c 的 RkgEngineResetRun）终止
    # 挂住的组，再逐个作废受害组的硬件上下文（hwq.c 的 RkgDxgkResetHwEngine 与 DxgkCbInvalidateHwContext），系统随即
    # 把被作废上下文所在的设备标成出错。判三样：汇总行说这一次终止了组、作废了上下文、没有失败；逐组的作废行都报
    # STATUS_SUCCESS（作废数等于受害数）；GPU 设备仍回到问题码 0。复位核心写给 0x119 对账的两行、杀组与暂扣的行只记录：
    # 挂住的组由系统挂起超时终止，还是先被驱动的作业超时（5000 ms）杀掉、系统约 150 ms 之后补作废，两条路都不固定
    # （见 fault-detection/testing.md 第 8 步），所以作废行的来源两样都收。
    # 前提：硬件调度在这一次驱动加载里生效。本片不写开关，取驱动的缺省 Parameters\HwSch = 1（driver\rk3588gpu.inf 写
    # 1；driver\feature.c 的 RkgHwSchReadSwitch 在没有这个值或读不出来时也按 1），Needs 核对参数键为 1；是否真的生效另由
    # 第一步探针自报的 step=chain_path path=hwqueue 判（kmtsmoke 按系统报的 HwSchEnabled 选路），不是时不跑后面的步骤、
    # 判 INVALID（前提不满足），不判 FAIL。
    # 不用一次性开关 2：驱动写回持久状态键的 0 只在参数键仍是 2 时作数，参数键不是 2 时用户态删不掉那个值，再写 2 会
    # 一直被压成 0（同 KMD-HWS-SUSP:cleanup 的注释与 driver\feature.c 的 RkgHwSchWriteBackZero）。
    @{
      Name     = 'hwctx-reset'
      Minutes  = 2
      Seconds  = 60
      Why      = 'fault injection: kmtsmoke -Hang holds a compute job for 3 s so that the suspend timeout (measured about 2.1 s on the board) makes the OS call ResetHwEngine; 15 s are then waited out for the reset and the context invalidations and the GPU device is read back; budget 60 s.'
      Needs    = @( @{ Fact = 'reg:Parameters\HwSch'; Equals = 1; Unmet = 'INVALID'
                      Text = 'Parameters\HwSch is 1 on the board, the driver default, so the loaded device instance runs with hardware scheduling on' } )
      Steps    = @(
        # kmtsmoke -Hang 自己因组被终止而结束，不判它的退出码与 RESULT：本片判的是内核日志。只留 chain_path、观察链结论
        # 与 RESULT 三类行作证据（其余输出不进证据文件）。等 15 s 让复位与作废走完。
        @{ Name = 'hang'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
           Capture = @( @{ Name = 'path'; Pattern = 'SMOKE-10 INFO step=chain_path path=(?<value>hwqueue)'
                           Premise = 'hardware scheduling is on for this driver load: kmtsmoke reports step=chain_path path=hwqueue, so this hang reaches ResetHwEngine and not ResetEngine.' } )
           Args = @('-NoProfile', '-Command',
             '& ''{pkg}\kmtsmoke-arm64.exe'' -Hang -HoldMs 3000 -Timeout 10000 *>&1 | Where-Object { $_ -match ''SMOKE-(10|18)|^RESULT'' }; Start-Sleep -Seconds 15; ''HANG-DONE''; exit 0') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Extract  = @(
        # 汇总行：这一次终止几个组、作废几个硬件上下文、几个失败（driver\hwq.c 的 RkgDxgkResetHwEngine）。
        @{ Name = 'sum'; From = 'hang:klog'
           Pattern = 'hwq: reset hw engine node 0: (?<vic>\d+) group\(s\) terminated, (?<inv>\d+) hw context\(s\) invalidated, (?<bad>\d+) failed' }
      )
      Checks   = @(
        @{ Id = 'reset'; From = 'hang:klog'; Kind = 'match'
           Pattern = 'hwq: reset hw engine node 0: [1-9]\d* group\(s\) terminated, [1-9]\d* hw context\(s\) invalidated, 0 failed;' }
        # 逐组的作废行（作废成功那一条）：被作废的上下文、组号、复位来源与作废原因都在这一行。
        @{ Id = 'context'; From = 'hang:klog'; Kind = 'match'
           Pattern = 'hwq: reset hw engine node 0: hw context (?:0x)?[0-9A-F]+ \(group \d+, .+\) invalidated as (the cause of the hang \(collateral 0\)|collateral damage \(collateral 1\)) -> STATUS_SUCCESS' }
        # 每个受害组都作废了它的硬件上下文：作废数等于受害数。作废不成功时另写“not invalidated”与“invalidate failed”行。
        @{ Id = 'count'; ForEach = 'sum'; Kind = 'value'; Value = '{inv}'; Equals = '{vic}' }
        @{ Id = 'nofail'; From = 'hang:klog'; Kind = 'absent'; Pattern = 'invalidate failed' }
        @{ Id = 'noescalate'; From = 'hang:klog'; Kind = 'absent'; Pattern = 'escalate to adapter reset' }
        @{ Id = 'nofull'; From = 'hang:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
        # 复位核心写给 0x119 对账的两行：软件调度下由上一片 last-aborted 判内容，这里只记录（驱动先杀组时是
        # “(unchanged, no group terminated)”）。
        @{ Id = 'core'; From = 'hang:klog'; Kind = 'info'; Pattern = 'tdr: ResetEngine node \d+: ' }
        @{ Id = 'lines'; From = 'hang:klog'; Kind = 'info'; Pattern = 'hwq: reset hw engine node 0: ' }
        @{ Id = 'victims'; From = 'hang:klog'; Kind = 'info'; Pattern = 'sched: engine-reset group ' }
        @{ Id = 'killed'; From = 'hang:klog'; Kind = 'info'; Pattern = 'sched: group \d+ killed \(' }
        @{ Id = 'held'; From = 'hang:klog'; Kind = 'info'; Pattern = 'progress fence at [0-9A-Fa-f]+: value \d+ held, not written' }
        @{ Id = 'readings'; From = 'hang'; Kind = 'info'; Pattern = '^(SMOKE-10 INFO step=chain_path|SMOKE-18 |RESULT )' }
      )
    }
    # 复位②③ 只跳过真的没应答的那个槽。开发板实测（包 30.26.1214.1709，
    # VID-VKV-ENC:cts-encode）：CSG 5 的 TERMINATE 等满 100 ms、重发 20 ms 都不应答 → 判死（原因 2）；复位前的
    # RkgSchedPreReset 把原因 2 与 ping 超时、MCU 页错误并成"固件无响应"，八个槽一个都没发 TERMINATE，桌面那几组
    # （4097～4104）一起丢。修好之后只有记了账的槽留给复位，其余槽照常发 TERMINATE、按固件确认收尾。
    # 现场由 Parameters\TermAckDrop 造（注入一个槽的 TERMINATE 确认当没到，见 driver\device.c 的
    # GpuReadTermAckDropSwitch）：开关写 1、重启 GPU 设备加载，本设备启动里第一次有槽要发 TERMINATE 时那个槽的确认就
    # 当没到，杀组路径等满 100 ms、重发 20 ms 之后排复位——复位②③ 只跳过这一个槽。复位用过一次注入即作废，之后照常确认，
    # 因此"复位之后提交照常完成"这一步是有意义的。开关缺省 0，正式包里不生效；切片结束由运行器按 Switches 还原并重启一次。
    # 判四样：pre-reset 那行的后缀点名一个槽（掩码只有一位：0x01/0x02/…/0x80）、同一行没有"固件无响应"那句、
    # 复位之后一次普通 kmtsmoke 通过、GPU 设备问题码 0。另起的那一个 kmtsmoke（复位时在引擎上有组）只记录它的 RESULT 行，
    # 不判通过：整卡/单引擎复位会终止引擎上的每一个组，它的在途包本来就随复位带错收尾（这正是"另一进程不被连坐丢两次"的对照）。
    @{
      Name     = 'term-ack-drop'
      Minutes  = 2
      Seconds  = 90
      Why      = 'fault injection: Parameters\TermAckDrop = 1 makes one TERMINATE ack never arrive, so the kill path times out into reason 2 (about 120 ms) and the TDR resets the engine (about 2 s); one background kmtsmoke runs across it with 8 submissions, 3 s of settling, 25 s for the reset, then one plain kmtsmoke; budget 90 s.'
      Switches = @(
        @{ Name = 'TermAckDrop'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device'; Default = 0 }
      )
      Steps    = @(
        # 另起一个 kmtsmoke（复位时它的组还在引擎上），3 s 之后前台跑一次普通 kmtsmoke：它退出时销毁上下文，
        # 那个槽的 TERMINATE 确认被注入丢掉 → 判死 → TDR。等 25 s 让复位走完，再把后台那次的 RESULT 行带出来。
        @{ Name = 'drop'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
           Args = @('-NoProfile', '-Command',
             '$bm = ''{pkg}\kmtsmoke-arm64.exe''; $o = Join-Path $env:TEMP ''termack-bg.txt''; $p = Start-Process -FilePath $bm -ArgumentList ''-Submits'',''8'',''-Timeout'',''20000'' -PassThru -RedirectStandardOutput $o -NoNewWindow; Start-Sleep -Seconds 3; & $bm -Timeout 10000 *>&1 | Where-Object { $_ -match ''^(SMOKE-18 |RESULT )'' }; Start-Sleep -Seconds 25; $p.WaitForExit(20000) | Out-Null; ''BG '' + ((Get-Content $o | Where-Object { $_ -match ''^RESULT '' } | Select-Object -Last 1)); ''DROP-DONE''; exit 0') }
        @{ Name = 'again'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Timeout', '10000'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        # 只跳过没应答的那个槽：掩码是单个位的十六进制（0x01、0x02、0x04、0x08、0x10、0x20、0x40、0x80，八个槽都在内）。
        # 板上实测的故障槽是 CSG 5，掩码就是 0x20。
        @{ Id = 'one'; From = 'drop:klog'; Kind = 'match'
           Pattern = 'W sched: pre-reset \(reason 2\): \d+ groups lost.*\(no terminate on CSG mask 0x(?:0[1248]|[48]0|10|20): CSG ack timeout, left to the reset\)$' }
        # 固件无响应那一句只给原因 1、6 与没有按槽账的原因 2：原因 2 只要有按槽的账，后缀就是上一条点名掩码的
        # 那句（账覆盖全部在槽槽、以及固件不在跑时也如此）。所以本片把它当作“原因 2 被当成整个固件不在”的判据。
        @{ Id = 'noone'; From = 'drop:klog'; Kind = 'absent'
           Pattern = 'pre-reset \(reason 2\): \d+ groups lost.*no terminate: FW unresponsive' }
        # 另起的那一个进程跑到了末尾（不挂死）：它的 RESULT 行原样带出来只记录，判据只看有没有这一行。
        @{ Id = 'other'; From = 'drop'; Kind = 'match'; Pattern = '^BG RESULT ' }
        # 旁路负载真的跑在适配器上：RESULT INFO … note=adapter=none 那一行说明它根本没提交，判据不能算过。
        @{ Id = 'bgreal'; From = 'drop'; Kind = 'absent'; Pattern = 'BG RESULT INFO ' }
        # 复位之后提交照常完成。
        @{ Id = 'usable'; From = 'again'; Kind = 'match'; Pattern = '^RESULT PASS mode=full fails=0$' }
        @{ Id = 'inject'; From = 'drop:klog'; Kind = 'info'; Pattern = 'fault injection TermAckDrop' }
        @{ Id = 'groups'; From = 'drop:klog'; Kind = 'info'; Pattern = 'sched: pre-reset group ' }
        @{ Id = 'reset'; From = 'drop:klog'; Kind = 'info'; Pattern = 'sched: post-reset \(' }
        @{ Id = 'readings'; From = 'drop'; Kind = 'info'; Pattern = '^(SMOKE-18 |RESULT |BG RESULT )' }
      )
    }
  )
}
