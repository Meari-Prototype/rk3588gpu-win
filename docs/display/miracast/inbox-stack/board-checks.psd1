# 系统自带投屏栈的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-MIRA-STACK'
  Title   = 'Miracast: the graphics-side verdict, the cast pipeline replayed offscreen, bounded reuse of the thread stack blocks during a recast, and frames moving through the cast host'
  Minutes = 5
  # 缺省不出画面：verdict 与 bypass 两片只读状态、只画离屏表面。真正投屏的 recast 与 frames 两片各自写 Visible 与 Screen。
  Visible = 'none'
  Slices  = @(
    # 显卡一侧的缺省态判定：本模块暂停开发，开关 PostComp 缺省保持 0（design.md "设计选择"）。不写开关，在开发板原有
    # 的设置下读 kmtprobe miracast 中本驱动的那一行，要求系统判不支持（NOT_SUPPORTED）。系统的判定只取决于驱动在类型 16
    # 应答里报不报 VirtualModeSupport，本驱动只在 PostComp 为 1 时报（platform.md "显卡一侧的判定"）；缺省设置下却给出 MS
    # 时探针写 ERR kmtprobe case=miracast obj=adapter field=VirtualModeSupport want=0 got=1，本片判 FAIL。开关不是缺省
    # （ctx 的 PostComp 既不是 absent 也不是 0，例如测投屏时手动置 1）时读不出缺省态，本片判 SKIP（结果 INVALID）。
    # 没有本驱动的适配器时探针写 ENV 行，本片判 SKIP（结果 INVALID）。wlan 一步读 netsh 的"支持无线显示"一行，只记录：
    # 没有无线网卡时 netsh 不写这一行，读数写 none。不上传文件。
    @{
      Name    = 'verdict'
      Seconds = 10
      Steps   = @(
        @{ Name = 'miracast'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('miracast', '-Want', 'NOT_SUPPORTED'); TimeoutSec = 30 }
        @{ Name = 'wlan'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30
           Args = @('-NoProfile', '-Command', '$o = @(netsh wlan show drivers 2>&1 | ForEach-Object { "$_" }); $w = "$($o -match "^\s*Wireless Display Supported\s*:" | Select-Object -First 1)".Trim(); if ($w) { "MIRA-WLAN $w" } else { "MIRA-WLAN none: netsh wlan show drivers has no Wireless Display Supported line (it prints one only while a WLAN interface is present); first line: $("$($o | Select-Object -First 1)".Trim())" }') }
      )
      SkipWhen = @(
        @{ Id = 'adapter'; From = 'miracast'; Present = @('(?m)^ENV kmtprobe case=miracast ')
           Text = 'kmtprobe miracast lists no adapter of this driver (ENV line), so the graphics-side verdict was not read' }
        @{ Id = 'postcomp'; From = 'miracast'; Present = @('(?m)^ERR kmtprobe case=miracast obj=adapter field=VirtualModeSupport .*ctx="PostComp=(?!absent,|0,)')
           Text = 'the switch PostComp is not at its default (neither absent nor 0) on the board, so the default graphics-side verdict was not read' }
      )
      Checks  = @(
        @{ Id = 'want'; From = 'miracast'; Kind = 'probe-result' }
        @{ Id = 'err'; From = 'miracast'; Kind = 'absent'; Pattern = '^ERR ' }
        @{ Id = 'row'; From = 'miracast'; Kind = 'info'; Pattern = '^MIRACAST adapter=\S+ ours=1 ' }
        @{ Id = 'wlan'; From = 'wlan'; Kind = 'info'; Pattern = '^MIRA-WLAN ' }
      )
    }
    # 投屏管线的离屏重放：castsim 按投屏宿主录到的次序（开发板实测的用户态驱动日志）在开发板上重放取帧、转换、映射与
    # 编码，不经 Wi-Fi 与接收端，不需要人在场，不写开关。源帧与转换结果都在离屏表面上，不开窗口、不上屏。
    # 判据与门槛的出处：
    #   result：探针末行 RESULT 的 fail 为 0、pass 不少于 1。没有硬件 H.264 编码组件时 encode 与 decode 两项记 skip，
    #     用户态驱动日志不在时 barrier 与 umd 两项记 skip，都不算失败。
    #   err：探针的 ERR 行为 0。映射一项按开发板实测的作业时长定截止：宿主上下文提交到完成九成位 264 ms、单个作业最长
    #     266 ms，DONOTWAIT 映射连续忙过 2000 ms 判超时（宿主只出第一帧时 2048 次映射全部超时）。
    #   klog：这一步期间的内核日志没有 E 行，没有页错误与超时恢复事件。
    #   blocks：内核日志里新建 0x4c00000 字节分配的行数不超过 4。上限是用户态驱动的块数上限
    #     PANFROST_BO_CACHE_BOUNDED_MAX_DEFAULT（panfrost 的 pan_bo.h，缺省 4）：每线程栈在 1025～2048 字节之间时取的
    #     线程栈块是 0x4c00000 字节（2048 字节 × 每核 2048 个线程 × 核号范围 19），带上限复用后一个进程最多建 4 块；
    #     开发板实测没有上限时投屏 20 s 新建 27 块。castsim 的几何着色器用 1536 字节的局部数组，与宿主每线程 1584～1600
    #     字节的栈同一档；探针没取到这一档的块时写一行 INFO（tls 一项），这时本项的读数不能说明有上限的复用。
    #   umd、tls、tests：用户态驱动日志的读数（屏障与线程栈块）、没取到大块时的说明与各项结论行，只记录。
    # 不绑定拓扑：尺寸取参数（缺省 1920x1080），不要求接显示器。没有本驱动的适配器时探针写 ENV 行，本片判 SKIP。
    @{
      Name    = 'bypass'
      Seconds = 45
      Steps   = @(
        @{ Name = 'cast'; Session = 'service'; Upload = 'arm64/castsim.exe'; Exe = '{stage}\arm64\castsim.exe'; Args = @('-seconds', '10')
           TimeoutSec = 150; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'big'; From = 'cast:klog'; Pattern = 'created \d+/\d+: size 4c00000 '; Min = 0 }
      )
      SkipWhen = @(
        @{ Id = 'adapter'; From = 'cast'; Present = @('(?m)^ENV castsim case=adapter ')
           Text = 'castsim lists no adapter of this driver (ENV line), so the cast pipeline was not replayed' }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'cast'; Kind = 'probe-result' }
        @{ Id = 'err'; From = 'cast'; Kind = 'absent'; Pattern = '^ERR ' }
        @{ Id = 'klog'; From = 'cast:klog'; Kind = 'klog-clean' }
        @{ Id = 'blocks'; Kind = 'value'; Value = '{#big}'; Max = '4' }
        @{ Id = 'umd'; From = 'cast'; Kind = 'info'; Pattern = '^STAT castsim-umd ' }
        @{ Id = 'tls'; From = 'cast'; Kind = 'info'; Pattern = '^INFO castsim did not take a 0x4c00000 ' }
        @{ Id = 'tests'; From = 'cast'; Kind = 'info'; Pattern = '^TEST ' }
      )
    }
    # 线程栈块有上限的复用：有人在发送端电脑上重新投屏一次，投屏进行时取 20 秒的内核日志（cast 一步），读线程栈块的新建次数与
    # 投屏宿主进程拷帧的读数。提交失败后桌面窗口退回 CLUSTER2 一项不在这里，在模块 DSP-TOP-MODE 的 desk-back 切片。
    # 前提：投屏在进行。host 一步最多等 60 s，找已加载 miradisp.dll 的 WUDFHost.exe（先查已加载的模块，查不到再查命令行，
    # 同 frames 切片）；找不到时写出读到的 WUDFHost.exe 进程号，判 INVALID，不判 FAIL，后面的步骤不运行。
    # 判据与读数的出处：
    #   klog：cast 一步期间的内核日志没有 E 行，没有页错误与超时恢复事件。
    #   create：内核日志里新建 0x4c00000 字节分配的行数，只记读数（info 一行写出行数）。用户态驱动的上限
    #     PANFROST_BO_CACHE_BOUNDED_MAX_DEFAULT（panfrost 的 pan_bo.h，缺省 4）限的是一个进程的 BO 缓存里同时忙着的
    #     同类块数（panfrost_bo_cache_bounded_at_limit 比的是 panfrost_bo_cache_fetch_core 数出的忙块数），推不出
    #     20 秒内的新建次数：(1) 空闲超过 PANFROST_BO_CACHE_STALE_AGE_SECS（2 s）的块在下一次放回时被释放
    #     （pan_bo.c 的 panfrost_bo_cache_evict_stale_bos，不分标志），投屏停顿之后的下一段活动重新新建；(2) 达到上限而
    #     最早的忙块在 PANFROST_BO_CACHE_BOUNDED_WAIT_MS_DEFAULT（2000 ms）内没有空闲、或它的完成点没提交时，
    #     panfrost_bo_cache_plan_busy 之后照样新建一块（计数 bounded_over_limit）；(3) 内核日志的新建行不带进程，
    #     销毁行不带大小，读不出每个进程的块数与被释放的块数。线程栈块带不带上限的标志由 pan_job.c 的
    #     panfrost_batch_get_scratchpad 按块的大小定（pan_batch_stack_block_is_large）。改动前的开发板实测是 20 s 内
    #     新建 27 次（投屏卡顿那一次），只作读数的对照，不作门槛。
    #   paging：同一段内核日志里 D ddi: paging 的行数，只记读数（开发板实测卡顿时 20 s 内 3137 次，投屏前 58 次）。
    #   frames：投屏宿主进程的用户态驱动日志 C:\rock5t\tmp\d3d10umd-<pid>.log 在 20 s 前后最大的 CopyEntry 序号
    #     （同 frames 切片的读法），只记读数：改动前的帧率（约 3 帧/秒）取自接收端电脑的帧统计，切片读不到；CopyEntry
    #     行限频（前 8 次各一行，之后每 256 次一行），序号的分辨率是 256 次拷贝，20 s 内分不出 3 帧/秒，"帧率不低于
    #     改动前"写不成门槛。日志不在时写 unknown。
    # 只运行 pwsh.exe，不上传文件，不写开关。
    @{
      Name     = 'recast'
      Attended = 'The operator re-casts the screen from the sending PC while the slice runs.'
      # 投屏期间屏幕显示桌面，本切片不绘制测试画面。
      Visible  = 'static'
      Screen   = 'The desktop while the cast is underway; no test picture is drawn.'
      Seconds  = 110
      Why      = 'waits up to 60 s for the cast host after the screen is re-cast, then the 20 s kernel log window of the board criterion (20 s of kernel log while casting, as in the stalled cast it is compared with), plus fetching the kernel log'
      Preflight = @{
        Checks = @(
          @{ Id = 'paths'; Kind = 'value'; Value = '{fact:display.paths}'; Min = 1 }
        )
      }
      Steps    = @(
        @{ Name = 'host'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
           Capture = @{ Name = 'host'; Pattern = '^MIRA-HOST pid=(?<value>[0-9]+) '
                        Premise = 'A cast is in progress on the board: a WUDFHost.exe with miradisp.dll loaded (the Miracast host process).' }
           Args = @('-NoProfile', '-Command', '$sw = [Diagnostics.Stopwatch]::StartNew(); $p = $null; $how = $null; do { $c = @(Get-Process -Name WUDFHost -ErrorAction SilentlyContinue | Where-Object { try { @($_.Modules | Where-Object { $_.ModuleName -ieq "miradisp.dll" }).Count -gt 0 } catch { $false } }); $how = "modules"; if ($c.Count -eq 0) { $c = @(Get-CimInstance Win32_Process -Filter "Name = ''WUDFHost.exe''" | Where-Object { $_.CommandLine -match "miradisp" } | ForEach-Object { Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue }); $how = "command line" }; if ($c.Count -gt 0) { $p = $c[0] } else { Start-Sleep -Seconds 2 } } while (-not $p -and $sw.Elapsed.TotalSeconds -lt 60); if ($p) { $f = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; "MIRA-HOST pid=$($p.Id) found-by=$how log=$(if (Test-Path -LiteralPath $f) { $f } else { "none ($f does not exist)" })" } else { $all = @(Get-Process -Name WUDFHost -ErrorAction SilentlyContinue | ForEach-Object { $_.Id }); "MIRA-HOST none: no WUDFHost.exe with miradisp.dll loaded (modules or command line) within 60 s, so no cast is in progress; WUDFHost.exe pids: $(if ($all.Count) { $all -join "," } else { "none" })" }') }
        @{ Name = 'cast'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60; KernelLog = $true
           Args = @('-NoProfile', '-Command', '$f = "C:\rock5t\tmp\d3d10umd-{host}.log"; $read = { if (-not (Test-Path -LiteralPath $f)) { return -1 }; $n = 0; foreach ($m in @(Select-String -LiteralPath $f -Pattern "^CopyEntry #(\d+):")) { $v = [int]$m.Matches[0].Groups[1].Value; if ($v -gt $n) { $n = $v } }; $n }; $a = & $read; Start-Sleep -Seconds 20; $b = & $read; "CAST-WINDOW 20 s"; "MIRA-FRAMES pid={host} copy_before=$a copy_after=$b grew=$(if ($a -ge 0 -and $b -ge 0) { $b - $a } else { "unknown (no log $f)" })"') }
      )
      Checks   = @(
        @{ Id = 'klog'; From = 'cast:klog'; Kind = 'klog-clean' }
        @{ Id = 'create'; From = 'cast:klog'; Kind = 'info'; Pattern = 'created \d+/\d+: size 4c00000 ' }
        @{ Id = 'paging'; From = 'cast:klog'; Kind = 'info'; Pattern = ' D ddi: paging' }
        @{ Id = 'host'; From = 'host'; Kind = 'info'; Pattern = '^MIRA-HOST ' }
        @{ Id = 'frames'; From = 'cast'; Kind = 'info'; Pattern = '^MIRA-FRAMES ' }
      )
    }
    # 投屏的帧在走：投屏宿主进程映射暂存资源时不在共享同步屏障上超时，帧持续拷进暂存资源。
    # 前提：开关 PostComp = 1（显卡一侧才报支持投屏）。运行器在组首写入并重启 GPU 设备，组末写回组首读到的值（组首没有这个值时删除）
    # 并再重启一次，板上的设置在切片结束后恢复原状。
    # GPU 设备重启之后在开发板上按 Win+K，以"复制"模式投到 Windows 电脑的"无线显示器"应用，投屏保持到切片结束。
    # cast 一步最多等 180 s，找到已加载 miradisp.dll 的 WUDFHost.exe（先查已加载的模块，查不到再查命令行），且它的
    # 用户态驱动日志 C:\rock5t\tmp\d3d10umd-<pid>.log 已有 CopyEntry 行；读一次，等 60 s 再读一次。
    # 判据与门槛的出处：
    #   timeouts：日志里 SharedSync 行的 timeouts 取最大值，须为 0；没有 SharedSync 行时记 0。开发板实测只出第一帧时，
    #     暂存资源的每次 DONOTWAIT 映射都在屏障上超时（2048 次里 timeouts=2048）。
    #   frames：60 s 前后日志里最大的 CopyEntry 序号须变大。开发板实测只出第一帧时 CopyEntry 停在 #3，90 s 不再增加。
    #     CopyEntry 行限频（前 8 次各一行，之后每 256 次一行），每秒拷不到约 4.3 帧（256 / 60）时 60 s 内可能没有新行；
    #     序号的增幅只记录，不设门槛。
    #   日志到达大小上限（=== log capped 行）之后不再有新行，capped 一项只记录，供判读 frames 为何没变。
    # 不上传文件，只运行 pwsh.exe。
    @{
      Name     = 'frames'
      Seconds  = 200
      Why      = 'platform constraint: the GPU driver reads Parameters\PostComp at load and reports VirtualModeSupport in the type 16 reply only with PostComp = 1, so the switch and the GPU device restart are the precondition for the Win+K cast (docs/display/miracast/inbox-stack/platform.md); up to 180 s for the cast host, then the fixed 60 s between the two user-mode log reads that testing.md asks for, plus fetching the kernel log; no recorded run yet'
      Minutes  = 8
      Attended = 'After the GPU device restarts, press Win+K on the board and cast in Duplicate mode to the Wireless Display app on the Windows PC; keep the cast running until the slice ends.'
      # 投屏期间屏幕显示桌面，本切片不绘制测试画面。
      Visible  = 'static'
      Screen   = 'The desktop while the cast is underway; no test picture is drawn.'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (Win+K opens the projection panel in the console session)' }
      )
      # 有人到场前先确认板上有一条活动显示路径：Win+K 的“复制”模式把这条路径的桌面投到接收端。
      Preflight = @{
        Checks = @(
          @{ Id = 'paths'; Kind = 'value'; Value = '{fact:display.paths}'; Min = 1 }
        )
      }
      Switches = @(@{ Name = 'PostComp'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' })
      Steps    = @(
        @{ Name = 'cast'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
           Args = @('-NoProfile', '-Command', '$sw = [Diagnostics.Stopwatch]::StartNew(); $hostPid = $null; $log = $null; $how = $null; do { $c = @(Get-Process -Name WUDFHost -ErrorAction SilentlyContinue | Where-Object { try { @($_.Modules | Where-Object { $_.ModuleName -ieq "miradisp.dll" }).Count -gt 0 } catch { $false } }); $by = "modules"; if ($c.Count -eq 0) { $c = @(Get-CimInstance Win32_Process -Filter "Name = ''WUDFHost.exe''" | Where-Object { $_.CommandLine -match "miradisp" } | ForEach-Object { Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue }); $by = "command line" }; foreach ($p in $c) { $f = "C:\rock5t\tmp\d3d10umd-$($p.Id).log"; if ((Test-Path -LiteralPath $f) -and (Select-String -LiteralPath $f -Pattern "^CopyEntry #" -Quiet)) { $hostPid = $p.Id; $log = $f; $how = $by; break } }; if (-not $log) { Start-Sleep -Seconds 2 } } while (-not $log -and $sw.Elapsed.TotalSeconds -lt 180); if (-not $log) { throw "no WUDFHost.exe with miradisp.dll loaded and a d3d10umd log with a CopyEntry line within 180 s (is the cast running?)" }; $read = { param($f) $t = @(Get-Content -LiteralPath $f -ErrorAction Stop); $copy = 0; foreach ($m in @($t | Select-String -Pattern "^CopyEntry #(\d+):")) { $v = [int]$m.Matches[0].Groups[1].Value; if ($v -gt $copy) { $copy = $v } }; $ss = @($t | Select-String -Pattern "^SharedSync #\d+ .* timeouts=(\d+) "); $to = 0; foreach ($m in $ss) { $v = [int]$m.Matches[0].Groups[1].Value; if ($v -gt $to) { $to = $v } }; [pscustomobject]@{ Copy = $copy; Lines = $ss.Count; Timeouts = $to; Skip = @($t | Select-String -Pattern "^SharedSync skip #").Count; Busy = @($t | Select-String -Pattern "^ResourceMap #\d+: DONOTWAIT and the resource is still in use").Count; Capped = @($t | Select-String -Pattern "^=== log capped").Count } }; $a = & $read $log; Start-Sleep -Seconds 60; $b = & $read $log; "MIRA-UMD pid=$hostPid found-by=$how log=$log"; foreach ($r in @(@("BEFORE", $a), @("AFTER", $b))) { $x = $r[1]; "MIRA-UMD-$($r[0]) copy=$($x.Copy) sharedsync=$($x.Lines) timeouts=$($x.Timeouts) skip=$($x.Skip) busy=$($x.Busy) capped=$($x.Capped)" }; "MIRA-UMD-FRAMES grew=$([int]($b.Copy -gt $a.Copy)) copy_before=$($a.Copy) copy_after=$($b.Copy)"; "MIRA-UMD-SHAREDSYNC timeouts=$($b.Timeouts) lines=$($b.Lines)"; "MIRA-UMD-LOG capped=$($b.Capped)"') }
      )
      Checks   = @(
        @{ Id = 'host'; From = 'cast'; Kind = 'info'; Pattern = '^MIRA-UMD pid=' }
        @{ Id = 'before'; From = 'cast'; Kind = 'info'; Pattern = '^MIRA-UMD-BEFORE ' }
        @{ Id = 'after'; From = 'cast'; Kind = 'info'; Pattern = '^MIRA-UMD-AFTER ' }
        @{ Id = 'timeouts'; From = 'cast'; Kind = 'match'; Pattern = '^MIRA-UMD-SHAREDSYNC timeouts=0 ' }
        @{ Id = 'frames'; From = 'cast'; Kind = 'match'; Pattern = '^MIRA-UMD-FRAMES grew=1 ' }
        @{ Id = 'capped'; From = 'cast'; Kind = 'info'; Pattern = '^MIRA-UMD-LOG ' }
        @{ Id = 'klog'; From = 'cast:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
