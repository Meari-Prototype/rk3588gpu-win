# 页错误的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明与判读表写在同目录 testing.md 的 2.4 节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-RCV-PF'
  Title   = 'Page faults: the Zink fill workload runs without the fragment job page fault'
  Minutes = 15
  Visible = 'none'
  Slices  = @(
    # Zink 片元作业读多边形列表的页错误。负载是 glbench -s fill（离屏：窗口从不显示，屏幕上不画任何内容），同一次开机里
    # 先在缺省设置下运行 40 次，再在 FlushIdMode = 1（每个作业无条件刷新，此前复现率最高的条件）下运行 40 次。
    # 判据：两段都没有页错误行（与此前上板脚本数"出现页错误行的运行次数"同一组正则：E mmu、E vm、CS_FATAL、
    # DMA_PAGE_FAULTED），也没有 requester 6 (plr) 与 E vm: unhandled page fault，即两段都是 page fault lines in 0 of 40；
    # 每段 40 次都以 0 退出。次数的来由见 testing.md 2.4 节：此前 FlushIdMode = 1 在两个驱动包上合计 60 次出现 17 次，
    # 0/40 对 6/40 的 Fisher 精确检验双侧 p = 0.026。按现行代码的复现率（开发板实测缺省 8/40、FlushIdMode = 1 为 15/40）
    # 取 95% 置信下界 0.09、0.23，没有修好却 40 次都不出错的概率是缺省一段约 2.2%、FlushIdMode = 1 一段不到 0.01%；
    # 缺省一段要把这个概率压到 5% 以下至少 32 次，所以保留 40 次。
    # 每段遇到第一次非 0 退出即停止循环：此后的运行不改变判定（ok 已不可能等于 40），只占开发板时间与内核日志。
    # 步骤：glbench -h 只为让判据文件认出这个程序（判据只从 Exe 认程序，循环写在 pwsh 里）；FlushIdMode 在步骤里改、
    # 改后重启 GPU 设备，切片开头先删掉可能残留的值，末尾删掉并重启，回到缺省。启动行核对开关的生效值。
    # HeapCtxShare 取缺省 0（heap context 不共享，照 kbase）；对照见下一片。
    # 作业序言按缺省掩码执行（KMD 的 JobFlushCleanMask 缺省 0x50002：CS 1 不失效其它缓存，CS 0 与 CS 2 失效前先等 CS 1）：两段都取这个缺省，开头与收尾都删掉
    # JobFlushCleanMask 的残留值，启动行核对生效的掩码。
    @{
      Name    = 'zink-fill'
      Seconds = 660
      Why     = 'subject under test (the Zink fill workload): measured 640.8 s in run 20261206-0815 with 40 + 40 runs: three GPU device restarts of about 50 s each (FlushIdMode is read at device start), glbench -s fill about 3.7 s per run (run count from testing.md 2.4), about 76 s to fetch each 48 MB kernel log; a failing segment now stops at its first nonzero exit'
      Steps  = @(
        @{ Name = 'glbench'; Session = 'service'; Exe = '{probe}\glbench.exe'; Args = @('-h'); TimeoutSec = 60 }
        @{ Name = 'reg-d'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'Remove-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue;',
            'Remove-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-d'; Action = 'restart-gpu' }
        @{ Name = 'fill-d'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$ok = 0; $n = 0; for ($i = 1; $i -le 40; $i++) { & ''{probe}\glbench.exe'' -s fill *> $null; $c = $LASTEXITCODE; $n++; if ($c -eq 0) { $ok++ };',
            '''ZFILL run i='' + $i + '' exit='' + $c; if ($c -ne 0) { break } }; ''ZFILL done runs='' + $n + '' ok='' + $ok') }
        @{ Name = 'reg-p'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'New-ItemProperty -LiteralPath $k -Name FlushIdMode -PropertyType DWord -Value 1 -Force | Out-Null;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-p'; Action = 'restart-gpu' }
        @{ Name = 'fill-p'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$ok = 0; $n = 0; for ($i = 1; $i -le 40; $i++) { & ''{probe}\glbench.exe'' -s fill *> $null; $c = $LASTEXITCODE; $n++; if ($c -eq 0) { $ok++ };',
            '''ZFILL run i='' + $i + '' exit='' + $c; if ($c -ne 0) { break } }; ''ZFILL done runs='' + $n + '' ok='' + $ok') }
        @{ Name = 'reg-end'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'Remove-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue;',
            'Remove-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-end'; Action = 'restart-gpu' }
      )
      Checks = @(
        @{ Id = 'program'; From = 'glbench'; Kind = 'match'; Pattern = '^usage: ' }
        @{ Id = 'd-reg'; From = 'reg-d'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=absent$' }
        @{ Id = 'd-flush'; From = 'restart-d:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 0 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'd-heapctx'; From = 'restart-d:klog'; Kind = 'match'; Pattern = 'start device: HeapCtxShare 0 \(' }
        @{ Id = 'd-mask'; From = 'restart-d:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x50002 \(default;' }
        @{ Id = 'd-runs'; From = 'fill-d'; Kind = 'match'; Pattern = '^ZFILL done runs=40 ok=40$' }
        @{ Id = 'd-pf-lines'; From = 'fill-d:klog'; Kind = 'absent'; Pattern = '\] E mmu:|\] E vm:|\] W sched: CS_FATAL|DMA_PAGE_FAULTED' }
        @{ Id = 'd-plr'; From = 'fill-d:klog'; Kind = 'absent'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 'd-vm-fault'; From = 'fill-d:klog'; Kind = 'absent'; Pattern = 'E vm: unhandled page fault' }
        @{ Id = 'p-reg'; From = 'reg-p'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=1$' }
        @{ Id = 'p-flush'; From = 'restart-p:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 1 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'p-heapctx'; From = 'restart-p:klog'; Kind = 'match'; Pattern = 'start device: HeapCtxShare 0 \(' }
        @{ Id = 'p-mask'; From = 'restart-p:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x50002 \(default;' }
        @{ Id = 'p-runs'; From = 'fill-p'; Kind = 'match'; Pattern = '^ZFILL done runs=40 ok=40$' }
        @{ Id = 'p-pf-lines'; From = 'fill-p:klog'; Kind = 'absent'; Pattern = '\] E mmu:|\] E vm:|\] W sched: CS_FATAL|DMA_PAGE_FAULTED' }
        @{ Id = 'p-plr'; From = 'fill-p:klog'; Kind = 'absent'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 'p-vm-fault'; From = 'fill-p:klog'; Kind = 'absent'; Pattern = 'E vm: unhandled page fault' }
        @{ Id = 'end-reg'; From = 'reg-end'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=absent$' }
        @{ Id = 'end-flush'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 0 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'end-mask'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x50002 \(default;' }
      )
    }
    # 对照：heap context 照 panthor 映射成内部共享（HeapCtxShare = 1），其余与 zink-fill 相同。用途是判别"heap context 的
    # 共享属性"这一种解释，判读表见 testing.md 2.4 节第 9 条；这一片不作为修复的判据，它的读数只与 zink-fill 对照。
    @{
      Name     = 'zink-fill-ctx-is'
      Seconds  = 760
      Why      = 'diagnostic (comparison of the heap-context explanation): not measured; the steps of zink-fill (640.8 s in run 20261206-0815) plus the HeapCtxShare switch, which the runner sets and clears with two more GPU device restarts of about 50 s each; every segment runs all 40 times because the comparison in testing.md 2.4 item 9 needs the fault count'
      Switches = @(
        @{ Name = 'HeapCtxShare'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'glbench'; Session = 'service'; Exe = '{probe}\glbench.exe'; Args = @('-h'); TimeoutSec = 60 }
        @{ Name = 'reg-d'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'Remove-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-d'; Action = 'restart-gpu' }
        @{ Name = 'fill-d'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$ok = 0; for ($i = 1; $i -le 40; $i++) { & ''{probe}\glbench.exe'' -s fill *> $null; $c = $LASTEXITCODE; if ($c -eq 0) { $ok++ };',
            '''ZFILL run i='' + $i + '' exit='' + $c }; ''ZFILL done runs=40 ok='' + $ok') }
        @{ Name = 'reg-p'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'New-ItemProperty -LiteralPath $k -Name FlushIdMode -PropertyType DWord -Value 1 -Force | Out-Null;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-p'; Action = 'restart-gpu' }
        @{ Name = 'fill-p'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$ok = 0; for ($i = 1; $i -le 40; $i++) { & ''{probe}\glbench.exe'' -s fill *> $null; $c = $LASTEXITCODE; if ($c -eq 0) { $ok++ };',
            '''ZFILL run i='' + $i + '' exit='' + $c }; ''ZFILL done runs=40 ok='' + $ok') }
        @{ Name = 'reg-end'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'Remove-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-end'; Action = 'restart-gpu' }
      )
      Checks   = @(
        @{ Id = 'program'; From = 'glbench'; Kind = 'match'; Pattern = '^usage: ' }
        @{ Id = 'd-reg'; From = 'reg-d'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=absent$' }
        @{ Id = 'd-flush'; From = 'restart-d:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 0 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'd-heapctx'; From = 'restart-d:klog'; Kind = 'match'; Pattern = 'start device: HeapCtxShare 1 \(' }
        @{ Id = 'd-runs'; From = 'fill-d'; Kind = 'match'; Pattern = '^ZFILL done runs=40 ok=40$' }
        @{ Id = 'd-pf-lines'; From = 'fill-d:klog'; Kind = 'absent'; Pattern = '\] E mmu:|\] E vm:|\] W sched: CS_FATAL|DMA_PAGE_FAULTED' }
        @{ Id = 'd-plr'; From = 'fill-d:klog'; Kind = 'absent'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 'd-vm-fault'; From = 'fill-d:klog'; Kind = 'absent'; Pattern = 'E vm: unhandled page fault' }
        @{ Id = 'p-reg'; From = 'reg-p'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=1$' }
        @{ Id = 'p-flush'; From = 'restart-p:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 1 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'p-heapctx'; From = 'restart-p:klog'; Kind = 'match'; Pattern = 'start device: HeapCtxShare 1 \(' }
        @{ Id = 'p-runs'; From = 'fill-p'; Kind = 'match'; Pattern = '^ZFILL done runs=40 ok=40$' }
        @{ Id = 'p-pf-lines'; From = 'fill-p:klog'; Kind = 'absent'; Pattern = '\] E mmu:|\] E vm:|\] W sched: CS_FATAL|DMA_PAGE_FAULTED' }
        @{ Id = 'p-plr'; From = 'fill-p:klog'; Kind = 'absent'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 'p-vm-fault'; From = 'fill-p:klog'; Kind = 'absent'; Pattern = 'E vm: unhandled page fault' }
        @{ Id = 'end-reg'; From = 'reg-end'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=absent$' }
        @{ Id = 'end-flush'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 0 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
      )
    }
    # 以下三片（snap、delay、vtsys）都另设 JobFlushCleanMask = 0（各子队列的序言都清理并失效，即片元子队列有缺省掩码
    # 之前的做法），复现条件与此前相同；收尾删掉。
    # 取证：片元作业开始时的分块指针表是什么。只跑 FlushIdMode = 1 一段（复现率最高的条件），glbench
    # 带环境变量 PAN_WDDM_COHERENCY_DIAG=frag_plist_snap：片元流在发出片元作业之前把这一遍的平铺器上下文与分块指针表
    # 开头抄进同步对象数组之后的 8 槽环，出错时内核驱动的 pfdump 按出错的平铺器上下文挑槽，与出错时的内存逐字对照
    # （行格式见 reference.md 2.2 节"片元作业开始时的快照环"，判读见 testing.md 2.4 节第 10 条）。这一片不作为修复的
    # 判据：出现页错误正是要取的现场，判据只核对开关生效、快照没有读成 off；遇到第一次非 0 退出即停止。
    # 第一次运行时把 glbench 输出里 panvk: coherency diag frag_plist_snap: 那一行写成 ZFILL diag，核对开关生效。
    @{
      Name    = 'zink-fill-snap'
      Seconds = 420
      Why     = 'diagnostic (comparison of the coherency-diag variant): not measured; from zink-fill (640.8 s for two segments in run 20261206-0815): two GPU device restarts of about 50 s each, at most 40 glbench -s fill runs of about 3.7 s, about 76 s to fetch the kernel log; the segment stops at its first nonzero exit'
      Steps  = @(
        @{ Name = 'glbench'; Session = 'service'; Exe = '{probe}\glbench.exe'; Args = @('-h'); TimeoutSec = 60 }
        @{ Name = 'reg-s'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'New-ItemProperty -LiteralPath $k -Name FlushIdMode -PropertyType DWord -Value 1 -Force | Out-Null;',
            'New-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -PropertyType DWord -Value 0 -Force | Out-Null;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-s'; Action = 'restart-gpu' }
        @{ Name = 'fill-s'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Env = @{ PAN_WDDM_COHERENCY_DIAG = 'frag_plist_snap' }
          Args = @('-NoProfile', '-Command',
            '$ok = 0; $n = 0; for ($i = 1; $i -le 40; $i++) { $o = @(& ''{probe}\glbench.exe'' -s fill 2>&1); $c = $LASTEXITCODE; $n++; if ($c -eq 0) { $ok++ };',
            'if ($i -eq 1) { $d = @($o | ForEach-Object { $_.ToString() } | Where-Object { $_ -like ''*coherency diag frag_plist_snap:*'' }); ''ZFILL diag lines='' + $d.Count; $d | Select-Object -First 1 | ForEach-Object { ''ZFILL diag '' + $_ } };',
            '''ZFILL run i='' + $i + '' exit='' + $c; if ($c -ne 0) { break } }; ''ZFILL done runs='' + $n + '' ok='' + $ok') }
        @{ Name = 'reg-end'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'Remove-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue;',
            'Remove-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-end'; Action = 'restart-gpu' }
      )
      Checks = @(
        @{ Id = 'program'; From = 'glbench'; Kind = 'match'; Pattern = '^usage: ' }
        @{ Id = 's-reg'; From = 'reg-s'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=1$' }
        @{ Id = 's-flush'; From = 'restart-s:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 1 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 's-mask'; From = 'restart-s:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x0 \(default 0x50002;' }
        @{ Id = 's-diag'; From = 'fill-s'; Kind = 'match'; Pattern = '^ZFILL diag .*panvk: coherency diag frag_plist_snap: .*ring of 8 slots' }
        @{ Id = 's-runs'; From = 'fill-s'; Kind = 'info'; Pattern = '^ZFILL done runs=' }
        @{ Id = 's-plr'; From = 'fill-s:klog'; Kind = 'info'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 's-snap-off'; From = 'fill-s:klog'; Kind = 'absent'; Pattern = 'plist snap [0-9a-f]+: off \(magic ' }
        @{ Id = 's-snap-pick'; From = 'fill-s:klog'; Kind = 'info'; Pattern = 'plist snap for tiler ctx [0-9a-f]+: ' }
        @{ Id = 's-snap-slot'; From = 'fill-s:klog'; Kind = 'info'; Pattern = 'plist snap slot [0-9]+: seq ' }
        @{ Id = 'end-reg'; From = 'reg-end'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=absent$' }
        @{ Id = 'end-flush'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 0 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'end-mask'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x50002 \(default;' }
      )
    }
    # 对照：快照压住页错误靠的是什么。30.0.1207.1657 上 zink-fill-snap（FlushIdMode = 1、frag_plist_snap）40 次都没有
    # 页错误，同一包 zink-fill 的 FlushIdMode = 1 一段第 1 次就出错。这一片同样只跑 FlushIdMode = 1 一段，glbench 带
    # PAN_WDDM_COHERENCY_DIAG=frag_start_delay：片元流在等完分块之后、发出片元作业之前做两倍于快照的读写往返，只读写
    # 同步对象数组那块分配，不读平铺器上下文与分块指针表（mesa csf/panvk_frag_diag.h 的 panvk_frag_diag_start_delay）。
    # 判读（testing.md 2.4 节第 11 条）：40 次都没有页错误，起作用的是片元作业晚开始；第 1 次附近就出错，起作用的是经
    # 命令流读这两段本身。这一片不作为修复的判据，判据只核对开关生效；遇到第一次非 0 退出即停止。
    # 第一次运行时把 glbench 输出里 panvk: coherency diag frag_start_delay: 那一行写成 ZFILL diag，核对开关生效。
    @{
      Name    = 'zink-fill-delay'
      Seconds = 420
      Why     = 'diagnostic (comparison of the coherency-diag variant): not measured; from zink-fill (640.8 s for two segments in run 20261206-0815): two GPU device restarts of about 50 s each, at most 40 glbench -s fill runs of about 3.7 s, about 76 s to fetch the kernel log; the segment stops at its first nonzero exit'
      Steps  = @(
        @{ Name = 'glbench'; Session = 'service'; Exe = '{probe}\glbench.exe'; Args = @('-h'); TimeoutSec = 60 }
        @{ Name = 'reg-s'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'New-ItemProperty -LiteralPath $k -Name FlushIdMode -PropertyType DWord -Value 1 -Force | Out-Null;',
            'New-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -PropertyType DWord -Value 0 -Force | Out-Null;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-s'; Action = 'restart-gpu' }
        @{ Name = 'fill-s'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Env = @{ PAN_WDDM_COHERENCY_DIAG = 'frag_start_delay' }
          Args = @('-NoProfile', '-Command',
            '$ok = 0; $n = 0; for ($i = 1; $i -le 40; $i++) { $o = @(& ''{probe}\glbench.exe'' -s fill 2>&1); $c = $LASTEXITCODE; $n++; if ($c -eq 0) { $ok++ };',
            'if ($i -eq 1) { $d = @($o | ForEach-Object { $_.ToString() } | Where-Object { $_ -like ''*coherency diag frag_start_delay:*'' }); ''ZFILL diag lines='' + $d.Count; $d | Select-Object -First 1 | ForEach-Object { ''ZFILL diag '' + $_ } };',
            '''ZFILL run i='' + $i + '' exit='' + $c; if ($c -ne 0) { break } }; ''ZFILL done runs='' + $n + '' ok='' + $ok') }
        @{ Name = 'reg-end'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'Remove-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue;',
            'Remove-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-end'; Action = 'restart-gpu' }
      )
      Checks = @(
        @{ Id = 'program'; From = 'glbench'; Kind = 'match'; Pattern = '^usage: ' }
        @{ Id = 's-reg'; From = 'reg-s'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=1$' }
        @{ Id = 's-flush'; From = 'restart-s:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 1 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 's-mask'; From = 'restart-s:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x0 \(default 0x50002;' }
        @{ Id = 's-diag'; From = 'fill-s'; Kind = 'match'; Pattern = '^ZFILL diag .*panvk: coherency diag frag_start_delay: .*rounds of the snapshot' }
        @{ Id = 's-runs'; From = 'fill-s'; Kind = 'info'; Pattern = '^ZFILL done runs=' }
        @{ Id = 's-plr'; From = 'fill-s:klog'; Kind = 'info'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 'end-reg'; From = 'reg-end'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=absent$' }
        @{ Id = 'end-flush'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 0 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'end-mask'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x50002 \(default;' }
      )
    }
    # 修法实验：frag_start_delay 证明片元作业晚开始就不出页错误。这一片同样只跑 FlushIdMode = 1 一段，glbench 带
    # PAN_WDDM_COHERENCY_DIAG=vt_sync_system：顶点与分块流结束分块之后给片元流的那次同步加一，作用域由 CSG 改为 SYSTEM
    # （mesa csf/panvk_vX_cmd_draw.c 的 flush_tiling）。判读（testing.md 2.4 节第 12 条）：40 次都没有页错误时作为修法；
    # 前 10 次内出错时作用域不是原因。判据只核对开关生效；遇到第一次非 0 退出即停止。
    @{
      Name    = 'zink-fill-vtsys'
      Seconds = 420
      Why     = 'diagnostic (comparison of the coherency-diag variant): not measured; from zink-fill (640.8 s for two segments in run 20261206-0815): two GPU device restarts of about 50 s each, at most 40 glbench -s fill runs of about 3.7 s, about 76 s to fetch the kernel log; the segment stops at its first nonzero exit'
      Steps  = @(
        @{ Name = 'glbench'; Session = 'service'; Exe = '{probe}\glbench.exe'; Args = @('-h'); TimeoutSec = 60 }
        @{ Name = 'reg-s'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'New-ItemProperty -LiteralPath $k -Name FlushIdMode -PropertyType DWord -Value 1 -Force | Out-Null;',
            'New-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -PropertyType DWord -Value 0 -Force | Out-Null;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-s'; Action = 'restart-gpu' }
        @{ Name = 'fill-s'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Env = @{ PAN_WDDM_COHERENCY_DIAG = 'vt_sync_system' }
          Args = @('-NoProfile', '-Command',
            '$ok = 0; $n = 0; for ($i = 1; $i -le 40; $i++) { $o = @(& ''{probe}\glbench.exe'' -s fill 2>&1); $c = $LASTEXITCODE; $n++; if ($c -eq 0) { $ok++ };',
            'if ($i -eq 1) { $d = @($o | ForEach-Object { $_.ToString() } | Where-Object { $_ -like ''*coherency diag vt_sync_system:*'' }); ''ZFILL diag lines='' + $d.Count; $d | Select-Object -First 1 | ForEach-Object { ''ZFILL diag '' + $_ } };',
            '''ZFILL run i='' + $i + '' exit='' + $c; if ($c -ne 0) { break } }; ''ZFILL done runs='' + $n + '' ok='' + $ok') }
        @{ Name = 'reg-end'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'Remove-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue;',
            'Remove-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue;',
            '$v = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
        @{ Name = 'restart-end'; Action = 'restart-gpu' }
      )
      Checks = @(
        @{ Id = 'program'; From = 'glbench'; Kind = 'match'; Pattern = '^usage: ' }
        @{ Id = 's-reg'; From = 'reg-s'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=1$' }
        @{ Id = 's-flush'; From = 'restart-s:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 1 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 's-mask'; From = 'restart-s:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x0 \(default 0x50002;' }
        @{ Id = 's-diag'; From = 'fill-s'; Kind = 'match'; Pattern = '^ZFILL diag .*panvk: coherency diag vt_sync_system: .*with a system scope sync add' }
        @{ Id = 's-runs'; From = 'fill-s'; Kind = 'info'; Pattern = '^ZFILL done runs=' }
        @{ Id = 's-plr'; From = 'fill-s:klog'; Kind = 'info'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 'end-reg'; From = 'reg-end'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=absent$' }
        @{ Id = 'end-flush'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 0 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'end-mask'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x50002 \(default;' }
      )
    }
    # 对照：作业序言按缺省掩码执行（KMD 的 JobFlushCleanMask 缺省 0x50002：低位第 n 位为 1 时 CS n 不失效其它缓存，位 16+n 为 1 时按 FULL 失效前先等 CS 1）。两段都是 FlushIdMode = 1（每个作业无条件刷新，复现率最高的条件）：
    # O 段另设 JobFlushCleanMask = 0，各子队列的序言都清理并失效（改缺省之前的做法），作同一次开机的阳性对照；P 段删掉
    # JobFlushCleanMask，取缺省。各跑满 40 次，判读要出错次数（testing.md 2.4 节第 13 条）。这一片不作为修复的判据
    # （判据是 zink-fill），判据只核对开关生效与收尾删净。改缺省之前这一片是 P、A（掩码 5）、B（掩码 2）三段，读数见第 13 条。
    @{
      Name    = 'zink-fill-qclean'
      Seconds = 800
      Why     = 'diagnostic (comparison of the job-prologue mask): from the earlier three-segment form (runs 20261207-2206, 20261207-2216 and 20261207-2234): each segment is one GPU device restart of about 50 s, 40 glbench -s fill runs of about 3.7 s and one kernel log fetch of about 76 s, plus the final restart; both segments run all 40 times because testing.md 2.4 item 13 compares the fault counts'
      Steps  = @(
        @{ Name = 'glbench'; Session = 'service'; Exe = '{probe}\glbench.exe'; Args = @('-h'); TimeoutSec = 60 }
        @{ Name = 'reg-o'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'New-ItemProperty -LiteralPath $k -Name FlushIdMode -PropertyType DWord -Value 1 -Force | Out-Null;',
            'New-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -PropertyType DWord -Value 0 -Force | Out-Null;',
            '$f = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode; $m = (Get-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue).JobFlushCleanMask;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $f) { ''absent'' } else { $f }) + '' JobFlushCleanMask='' + $(if ($null -eq $m) { ''absent'' } else { $m })') }
        @{ Name = 'restart-o'; Action = 'restart-gpu' }
        @{ Name = 'fill-o'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$ok = 0; for ($i = 1; $i -le 40; $i++) { & ''{probe}\glbench.exe'' -s fill *> $null; $c = $LASTEXITCODE; if ($c -eq 0) { $ok++ };',
            '''ZFILL run i='' + $i + '' exit='' + $c }; ''ZFILL done runs=40 ok='' + $ok') }
        @{ Name = 'reg-p'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'New-ItemProperty -LiteralPath $k -Name FlushIdMode -PropertyType DWord -Value 1 -Force | Out-Null;',
            'Remove-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue;',
            '$f = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode; $m = (Get-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue).JobFlushCleanMask;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $f) { ''absent'' } else { $f }) + '' JobFlushCleanMask='' + $(if ($null -eq $m) { ''absent'' } else { $m })') }
        @{ Name = 'restart-p'; Action = 'restart-gpu' }
        @{ Name = 'fill-p'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$ok = 0; for ($i = 1; $i -le 40; $i++) { & ''{probe}\glbench.exe'' -s fill *> $null; $c = $LASTEXITCODE; if ($c -eq 0) { $ok++ };',
            '''ZFILL run i='' + $i + '' exit='' + $c }; ''ZFILL done runs=40 ok='' + $ok') }
        @{ Name = 'reg-end'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
            'Remove-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue;',
            'Remove-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue;',
            '$f = (Get-ItemProperty -LiteralPath $k -Name FlushIdMode -ErrorAction SilentlyContinue).FlushIdMode; $m = (Get-ItemProperty -LiteralPath $k -Name JobFlushCleanMask -ErrorAction SilentlyContinue).JobFlushCleanMask;',
            '''ZFILL reg FlushIdMode='' + $(if ($null -eq $f) { ''absent'' } else { $f }) + '' JobFlushCleanMask='' + $(if ($null -eq $m) { ''absent'' } else { $m })') }
        @{ Name = 'restart-end'; Action = 'restart-gpu' }
      )
      Checks = @(
        @{ Id = 'program'; From = 'glbench'; Kind = 'match'; Pattern = '^usage: ' }
        @{ Id = 'o-reg'; From = 'reg-o'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=1 JobFlushCleanMask=0$' }
        @{ Id = 'o-flush'; From = 'restart-o:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 1 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'o-mask'; From = 'restart-o:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x0 \(default 0x50002;' }
        @{ Id = 'o-runs'; From = 'fill-o'; Kind = 'info'; Pattern = '^ZFILL done runs=' }
        @{ Id = 'o-fails'; From = 'fill-o'; Kind = 'info'; Pattern = '^ZFILL run i=[0-9]+ exit=[^0]' }
        @{ Id = 'o-plr'; From = 'fill-o:klog'; Kind = 'info'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 'p-reg'; From = 'reg-p'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=1 JobFlushCleanMask=absent$' }
        @{ Id = 'p-flush'; From = 'restart-p:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 1 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'p-mask'; From = 'restart-p:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x50002 \(default;' }
        @{ Id = 'p-runs'; From = 'fill-p'; Kind = 'info'; Pattern = '^ZFILL done runs=' }
        @{ Id = 'p-fails'; From = 'fill-p'; Kind = 'info'; Pattern = '^ZFILL run i=[0-9]+ exit=[^0]' }
        @{ Id = 'p-plr'; From = 'fill-p:klog'; Kind = 'info'; Pattern = 'requester 6 \(plr\)' }
        @{ Id = 'end-reg'; From = 'reg-end'; Kind = 'match'; Pattern = '^ZFILL reg FlushIdMode=absent JobFlushCleanMask=absent$' }
        @{ Id = 'end-flush'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: FlushIdMode 0 JobFlushOp 0 JobFlushStress 0 PfSceneSeq 0 ' }
        @{ Id = 'end-mask'; From = 'restart-end:klog'; Kind = 'match'; Pattern = 'start device: JobFlushCleanMask 0x50002 \(default;' }
      )
    }
    # 页错误归属行与命令流转储（testing.md 2.3 节），确定性的一种：kmtsmoke -Fault 让 CS 写未映射的地址，用户 AS 页错误、
    # 杀组，报 CS_FATAL 的那条 CS 有一组 pfdump。转储只做每次设备启动的前 4 次 CS_FATAL，同一批里更早的切片可能已经
    # 用掉，所以先重启一次 GPU 设备，本片的转储是这次启动的第 1 组。
    # 判据：页错误行之后有归属行 vm: fault va，出错地址与页错误行相同（两行按地址连接，页错误行的地址补了前导 0）；
    # pfdump #1 一组以 done 结束；之后设备可用，没有超时恢复，页错误本身的 mmu:、vm: 行之外没有 E 级行。
    # kmtsmoke 的流不是 PanVK 录的，没有子队列上下文，转储的 chain 一行写 no subqueue context（只记录）；时间戳链由下一片判。
    @{
      Name    = 'pfdump-kmt'
      Seconds = 90
      Why     = 'diagnostic: the command stream dump is written only for the first 4 CS_FATAL events of each device start, so the slice restarts the GPU device first (about 20 s, up to 50 s with the kernel log read); kmtsmoke -Fault and a plain kmtsmoke take about 10 s each; budget 90 s.'
      Steps   = @(
        @{ Name = 'fresh'; Action = 'restart-gpu' }
        @{ Name = 'fault'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Fault'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'again'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Timeout', '10000'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Extract = @(
        @{ Name = 'pf'; From = 'fault:klog'; Pattern = 'E vm: unhandled page fault in AS\d+ \(vm (?<vm>\d+)\) at va 0*(?<va>[0-9a-f]+): ' }
        @{ Name = 'attr'; From = 'fault:klog'; Join = 'pf'; On = 'va'; Pattern = 'W vm: fault va (?<va>[0-9a-f]+) in vm (?<avm>\d+): ' }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'fault'; Kind = 'match'; Pattern = '^RESULT PASS mode=fault' }
        @{ Id = 'attr'; ForEach = 'attr'; Kind = 'value'; Value = '{avm}'; Equals = '{vm}' }
        @{ Id = 'attr.order'; From = 'fault:klog'; Kind = 'order'; Before = 'E vm: unhandled page fault in AS'; After = 'W vm: fault va ' }
        @{ Id = 'fatal'; From = 'fault:klog'; Kind = 'match'; Pattern = 'W sched: CS_FATAL group \d+ CSG \d+ CS \d+: exception 0x' }
        @{ Id = 'dump'; From = 'fault:klog'; Kind = 'match'; Pattern = 'W pfdump #1: group \d+ CSG \d+ CS \d+ ' }
        @{ Id = 'done'; From = 'fault:klog'; Kind = 'match'; Pattern = 'W pfdump #1 done: \d+ line\(s\)' }
        @{ Id = 'faulted'; From = 'fault:klog'; Kind = 'match'; Pattern = 'FATAL_FAULT' }
        @{ Id = 'notdr'; From = 'fault:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
        @{ Id = 'elog'; From = 'fault:klog'; Kind = 'absent'; Pattern = '\] E (?!mmu: |vm: )' }
        @{ Id = 'usable'; From = 'again'; Kind = 'match'; Pattern = '^RESULT PASS' }
        @{ Id = 'chain'; From = 'fault:klog'; Kind = 'info'; Pattern = 'pfdump #1 chain' }
        @{ Id = 'heap'; From = 'fault:klog'; Kind = 'info'; Pattern = 'pfheap #1 ' }
        @{ Id = 'dumphead'; From = 'fault:klog'; Kind = 'info'; Pattern = 'pfdump #1: ' }
      )
    }
    # 现场扫描（Parameters\PfScan = 1）的处置次序（testing.md 2.3 节末条）：同 pfdump-kmt 用 kmtsmoke -Fault 确定地触发一次
    # 用户 AS 页错误。开关由运行器设置并重启 GPU 设备、切片结束时删掉并重启（中途失败也清）；设置时的那次重启就是本片的
    # 新启动，pfscan #1 是这次启动的第 1 个。
    # 判据：启动行核对开关生效；子队列现场 pfscan #1 cs 在页错误行之前（driver/group.c 的 RkgSchedHandleMmuFaults 在停用
    # 地址空间之前写）；扫描完成行 pfscan #1 done 与页错误行同 vm、同一出错地址，在归属行 vm: fault va 之后、杀组行
    # FATAL_FAULT 之前；第二次 kmtsmoke 设备仍可用，没有超时恢复，页错误本身的 mmu:、vm: 行之外没有 E 级行。
    # 收尾不另核启动行：开关清掉之后 PfScan、PfFirst 都回到 0，GpuReadStartParams 不写那一行。
    @{
      Name     = 'pfscan-kmt'
      Minutes  = 3
      Seconds  = 150
      Why      = 'diagnostic: the PfScan switch is read at device start, so the runner restarts the GPU device when it sets the switch and again when it clears it (about 20 s each, up to 50 s with the kernel log read); kmtsmoke -Fault and a plain kmtsmoke take about 10 s each; budget 150 s.'
      Switches = @(
        @{ Name = 'PfScan'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'fault'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Fault'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'again'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Timeout', '10000'); TimeoutSec = 60; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Extract  = @(
        @{ Name = 'pf'; From = 'fault:klog'; Pattern = 'E vm: unhandled page fault in AS\d+ \(vm (?<vm>\d+)\) at va 0*(?<va>[0-9a-f]+): ' }
        @{ Name = 'scan'; From = 'fault:klog'; Join = 'pf'; On = 'va'; Pattern = 'W pfscan #1 done \(vm (?<svm>\d+) fault va (?<va>[0-9a-f]+)\)' }
      )
      Checks   = @(
        @{ Id = 'switch'; From = 'restart.on:klog'; Kind = 'match'; Pattern = 'start device: PfScan 1, PfFirst 0 ' }
        @{ Id = 'result'; From = 'fault'; Kind = 'match'; Pattern = '^RESULT PASS mode=fault' }
        @{ Id = 'scan.vm'; ForEach = 'scan'; Kind = 'value'; Value = '{svm}'; Equals = '{vm}' }
        @{ Id = 'scene.order'; From = 'fault:klog'; Kind = 'order'; Before = 'W pfscan #1 cs'; After = 'E vm: unhandled page fault in AS' }
        @{ Id = 'scan.order'; From = 'fault:klog'; Kind = 'order'; Before = 'W vm: fault va '; After = 'W pfscan #1 done ' }
        @{ Id = 'scan.kill'; From = 'fault:klog'; Kind = 'order'; Before = 'W pfscan #1 done '; After = 'FATAL_FAULT' }
        @{ Id = 'faulted'; From = 'fault:klog'; Kind = 'match'; Pattern = 'FATAL_FAULT' }
        @{ Id = 'notdr'; From = 'fault:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
        @{ Id = 'elog'; From = 'fault:klog'; Kind = 'absent'; Pattern = '\] E (?!mmu: |vm: )' }
        @{ Id = 'usable'; From = 'again'; Kind = 'match'; Pattern = '^RESULT PASS' }
        @{ Id = 'hits'; From = 'fault:klog'; Kind = 'info'; Pattern = 'pfscan #1 hits ' }
        @{ Id = 'scene'; From = 'fault:klog'; Kind = 'info'; Pattern = 'pfscan #1 cs' }
      )
    }
    # 测 PanVK 录的流里的时间戳链与子队列上下文（user syncobjs、chain ts / ts_done、peer 行）的那一片已删去：
    # 它只能靠 glbench -s fill 的片元页错误自然复现，没有像 pfdump-kmt 那样的确定触发手段（GL 一侧没有注入接口，
    # kmtsmoke -Fault 的流不是 PanVK 录的，没有子队列上下文）。理由与被 pfdump-kmt 覆盖的读数见 testing.md
    # "判据汇总"的 pfdump-kmt 一段。
    # 上面那一片（靠 glbench -s fill 自然复现）之后补一片确定触发的：探针 vkgfx 的 --pf 注入按测试 3 的管线画一次，
    # 顶点取自一块只给这一笔用的缓冲，录完命令、提交之前把它销毁并释放内存，顶点作业取顶点时那段地址在本进程的 VM 里
    # 已没有映射，MMU 在那里报页错误（原来按绑定偏移 0x40000000 注入，带断言编的 Vulkan 运行时在
    # vkCmdBindVertexBuffers 里断言 offset <= buffer->size 退出，包 30.26.1214.613 上一笔也没提交）；命令缓冲由 PanVK 录，所以出错那一笔作业的转储带子队列上下文与时间戳链，
    # 正是上面删去的那一片要的读数。
    # 步骤：先重启一次 GPU 设备（转储只做每次设备启动的前 4 次 CS_FATAL，本片要这次启动的第 1 组），再跑
    # vkgfx --pf（注入排在六项测试与 noattach 各项之后，设备被它弄坏时那几项已经出过结论），最后跑一次不带 --pf
    # 的 vkgfx 核对设备仍可用。
    # 判据：注入行出现；页错误行、同一地址的归属行与两者的先后、CS_FATAL、pfdump #1 的组行与 done 行、FATAL_FAULT；
    # 页错误之外没有 E 级行、没有超时恢复；注入之后设备仍可用（again 一步 RESULT 的 pass 非零、fail 与 exit 为 0）。
    # 时间戳链（子队列上下文里的两条链，reference.md §2.2 的 chain 行）判三条自洽的读数：两条链各一行；非空链的第一个
    # 节点就是 head（driver/submit.c 的 RkgPfdChainLog 只在 head 为 0 时写 empty，否则从 head 起顺链）；有节点就有读到的
    # line 行（§2.2 的 line 行按节点写）。两条链都为空时这三条判 SKIP（这一次没有节点可读）。节点里的 next、reports、
    # avail 与链尾的四种结尾随负载而变，仍只记录。
    @{
      Name    = 'pfdump-vkgfx'
      Seconds = 150
      Why     = 'fault injection: deterministic PanVK page fault: one GPU device restart (about 20 s, up to 50 s with the kernel log read; the dump covers the first 4 CS_FATAL events of a device start) + vkgfx --pf with its kernel log window (about 5 s of work, the read of the log dominates) + a plain vkgfx run to show the device is still usable; budget 150 s'
      Steps   = @(
        @{ Name = 'fresh'; Action = 'restart-gpu' }
        @{ Name = 'pf'; Session = 'service'; Exe = '{probe}\vkgfx.exe'; Args = @('--pf', '-q'); TimeoutSec = 90; KernelLog = $true }
        @{ Name = 'again'; Session = 'service'; Exe = '{probe}\vkgfx.exe'; Args = @('-q'); TimeoutSec = 90; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Extract = @(
        @{ Name = 'pf'; From = 'pf:klog'; Pattern = 'E vm: unhandled page fault in AS\d+ \(vm (?<vm>\d+)\) at va 0*(?<va>[0-9a-f]+): ' }
        @{ Name = 'attr'; From = 'pf:klog'; Join = 'pf'; On = 'va'; Pattern = 'W vm: fault va (?<va>[0-9a-f]+) in vm (?<avm>\d+): ' }
      )
      Checks  = @(
        @{ Id = 'inject'; From = 'pf'; Kind = 'match'; Pattern = '^-- pf inject: draw test 3' }
        @{ Id = 'nofail'; From = 'pf'; Kind = 'absent'; Pattern = '^TEST \S+ +FAIL' }
        @{ Id = 'fault'; From = 'pf:klog'; Kind = 'match'; Pattern = 'E vm: unhandled page fault in AS\d+ \(vm \d+\) at va 0*[0-9a-f]+: ' }
        @{ Id = 'attr'; ForEach = 'attr'; Kind = 'value'; Value = '{avm}'; Equals = '{vm}' }
        @{ Id = 'attr.order'; From = 'pf:klog'; Kind = 'order'; Before = 'E vm: unhandled page fault in AS'; After = 'W vm: fault va ' }
        @{ Id = 'fatal'; From = 'pf:klog'; Kind = 'match'; Pattern = 'W sched: CS_FATAL group \d+ CSG \d+ CS \d+: exception 0x' }
        @{ Id = 'dump'; From = 'pf:klog'; Kind = 'match'; Pattern = 'W pfdump #1: group \d+ CSG \d+ CS \d+ ' }
        @{ Id = 'done'; From = 'pf:klog'; Kind = 'match'; Pattern = 'W pfdump #1 done: \d+ line\(s\)' }
        @{ Id = 'faulted'; From = 'pf:klog'; Kind = 'match'; Pattern = 'FATAL_FAULT' }
        @{ Id = 'notdr'; From = 'pf:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
        @{ Id = 'elog'; From = 'pf:klog'; Kind = 'absent'; Pattern = '\] E (?!mmu: |vm: )' }
        @{ Id = 'usable'; From = 'again'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0' }
        @{ Id = 'chain.ts'; From = 'pf:klog'; Kind = 'match'; Count = 1; Pattern = 'W pfdump #1 chain ts head [0-9a-f]+ tail [0-9a-f]+: ' }
        @{ Id = 'chain.tsd'; From = 'pf:klog'; Kind = 'match'; Count = 1; Pattern = 'W pfdump #1 chain ts_done head [0-9a-f]+ tail [0-9a-f]+: ' }
        @{ Id = 'chain.head.ts'; From = 'pf:klog'; Kind = 'match'
           SkipWhen = @{ From = 'pf:klog'; Present = @('W pfdump #1 chain ts head 0 tail ', 'W pfdump #1 chain ts_done head 0 tail ')
                         Text = 'Both timestamp chains are empty in this dump (head 0), so there is no node row to judge.' }
           Pattern = 'W pfdump #1 chain ts head ([0-9a-f]+) tail [0-9a-f]+: \1\{' }
        @{ Id = 'chain.head.tsd'; From = 'pf:klog'; Kind = 'match'
           SkipWhen = @{ From = 'pf:klog'; Present = @('W pfdump #1 chain ts head 0 tail ', 'W pfdump #1 chain ts_done head 0 tail ')
                         Text = 'Both timestamp chains are empty in this dump (head 0), so there is no node row to judge.' }
           Pattern = 'W pfdump #1 chain ts_done head ([0-9a-f]+) tail [0-9a-f]+: \1\{' }
        @{ Id = 'chain.nodes'; From = 'pf:klog'; Kind = 'match'
           SkipWhen = @{ From = 'pf:klog'; Present = @('W pfdump #1 chain ts head 0 tail ', 'W pfdump #1 chain ts_done head 0 tail ')
                         Text = 'Both timestamp chains are empty in this dump (head 0), so there is no node row to judge.' }
           Pattern = 'W pfdump #1 line [0-9a-f]+: ' }
        @{ Id = 'chain.lines'; From = 'pf:klog'; Kind = 'info'; Pattern = 'pfdump #1 chain ' }
        @{ Id = 'heap'; From = 'pf:klog'; Kind = 'info'; Pattern = 'pfheap #1 ' }
        @{ Id = 'dumphead'; From = 'pf:klog'; Kind = 'info'; Pattern = 'pfdump #1: ' }
      )
    }
    # 文明 6 页错误的一次性探针（定因后删）：五类合成 D3D12 负载复现"UMD 私有 BO 释放早于
    # GPU 完成/提交"。判据只用 info：五类的 phase=end/RESULT/ERR 行与内核日志的页错误/CS_FATAL 行
    # 都只记读数，不阻断同批其它切片。读数判读：
    # 通过 = 每类 errors=0 selftest_fail=0 selftest=pass removed=0x00000000，RESULT fail=0 exit=0，
    # 内核日志没有 unhandled page fault / CS_FATAL / DMA_PAGE_FAULTED / pagefault: 行。
    # 步骤按 arm64 与 x64 各跑一遍（x64 是文明 6 实际经 ARM64X 调用的 x64 用户态驱动）。
    @{
      Name    = 'x-synth'
      Minutes = 2
      Visible = 'static'
      Screen  = 'A 64x64 dark grey window (RGB 64,64,64) at (32,32), static; every presented frame is cleared to the same colour and the swap chain is rebuilt every 256 frames.'
      Needs   = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (x-synth -present opens its 64x64 static window there)' }
      )
      Seconds = 120
      Why     = '一次性探针，定因后删；5 类 × 6 秒约 30 秒一架构，两个架构（arm64、x64）约 60 秒，加上设备建拆、控制台会话转场与内核日志采集估计 90～110 秒，预算 120 秒；未在开发板上实测'
      Steps   = @(
        @{ Name = 'synth'; Session = 'console'; PerArch = $true; Arches = @('arm64', 'x64')
           Upload = '{arch}/x-iss-umc-kmod-t564-synth.exe'
           Exe = '{stage}\{arch}\x-iss-umc-kmod-t564-synth.exe'
           Args = @('-all', '-seconds', '6', '-threads', '4'); Env = @{ RK_D3D12 = '1' }
           TimeoutSec = 150; KernelLog = $true }
      )
      Checks  = @(
        # 判据全部是 info（一次性探针，定因后删）：命中行写进证据目录，不判 PASS/FAIL，也不阻断同批其它切片。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'synth-{arch}'; Kind = 'info'
          Pattern = '^X-ISS-UMC-KMOD-T564 RESULT ' }
        @{ Id = '{arch}.end'; ForEach = 'arch'; From = 'synth-{arch}'; Kind = 'info'
          Pattern = '^X-ISS-UMC-KMOD-T564 class=\S+ phase=end ' }
        @{ Id = '{arch}.mt'; ForEach = 'arch'; From = 'synth-{arch}'; Kind = 'info'
          Pattern = '^X-ISS-UMC-KMOD-T564 class=mt phase=end ' }
        @{ Id = '{arch}.reset'; ForEach = 'arch'; From = 'synth-{arch}'; Kind = 'info'
          Pattern = '^X-ISS-UMC-KMOD-T564 class=reset phase=end ' }
        @{ Id = '{arch}.upload'; ForEach = 'arch'; From = 'synth-{arch}'; Kind = 'info'
          Pattern = '^X-ISS-UMC-KMOD-T564 class=upload phase=end ' }
        @{ Id = '{arch}.xq'; ForEach = 'arch'; From = 'synth-{arch}'; Kind = 'info'
          Pattern = '^X-ISS-UMC-KMOD-T564 class=xq phase=end ' }
        @{ Id = '{arch}.present'; ForEach = 'arch'; From = 'synth-{arch}'; Kind = 'info'
          Pattern = '^X-ISS-UMC-KMOD-T564 class=present phase=end ' }
        @{ Id = '{arch}.probe.err'; ForEach = 'arch'; From = 'synth-{arch}'; Kind = 'info'
          Pattern = '^X-ISS-UMC-KMOD-T564 ERR ' }
        @{ Id = '{arch}.pf'; ForEach = 'arch'; From = 'synth-{arch}:klog'; Kind = 'info'
          Pattern = 'unhandled page fault|CS_FATAL|DMA_PAGE_FAULTED|\bpagefault:' }
      )
    }
  )
}
