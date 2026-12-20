# 翻页的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-SCAN-FLIP'
  Title   = 'Flip: every pending commit is latched when the TDR reset stops the scanout; one injected per-frame write point refusal in clone mode'
  Minutes = 4
  Visible = 'none'
  # tdr-latch 判的是超时恢复停扫描时的锁存，代码在 dispout_core.c；reject-clone 判的是每帧路径写点拒绝的注入与拒绝路径，
  # 代码在 dispout_flip.c。两处都列上，不取同目录 README.md“代码位置”表的全部翻页文件。
  Paths   = @('driver/dispout_core.c', 'driver/dispout_flip.c')
  Slices  = @(
    # 超时恢复停扫描时的锁存：先用驱动自己的引擎判死注入（gpudiag engine fault 1，原因 1）让引擎停止上报完成，
    # 再提交一轮离屏计算（d3d12probe -compute）。这一轮等不到完成，系统超时后先调 ResetEngine，驱动对已判死的
    # 引擎返回失败，系统升级为整卡复位（ResetFromTimeout），停扫描一步就在其中。不用 d3d12probe -hang：那个死循环
    # 作业只引出单引擎复位（引擎本身没有判死，ResetEngine 成功），不升级整卡复位，停扫描一步不运行。注入要提升的管理员，console 步骤由运行器以
    # RunLevel Highest 的计划任务运行。前提是软件调度：硬件调度下原因 1 在 ResetHwEngine 里自行复位，不升级整卡，
    # 停扫描一步不运行。INF 缺省写 HwSch = 1，所以本片按开关写 HwSch = 0 并重启 GPU 设备，组末恢复。
    # 内核日志的停扫描汇总行末尾写 latched，
    # 或者没有要等的提交时写 no wait needed；没有 "cfg_done pending … NOT latched" 一行。第一个口没有像素时钟时
    # （同次开机有 "port 0 takeover scan state: vp2 is NOT scanning out"）停扫描不再等 VP2 那一笔（判定含
    # Port0VpStandby），这一项不再偶发，汇总行末尾因此可能是 no wait needed，两种都算通过；两个口都接显示器时
    # 同一次开机同样不该出现 NOT latched。
    @{
      Name     = 'tdr-latch'
      Seconds  = 150
      Why      = 'fault injection: the step injects the engine fault of testing.md (whole-adapter reset, step 3: gpudiag engine fault 1) and polls the kernel log once a second for up to 90 s until the driver writes the (tdr restart) line, because the reset follows the injection asynchronously and the wait belongs to the same console step that starts d3d12probe -compute; the 1 s is the poll interval, not a fixed latency. 150 s: the last PASS run took 143.0 s (package 30.0.1204.1601) against the 90 s deadline and the 60 s Wait-Process cap; the step TimeoutSec is 180.'
      Switches = @(
        @{ Name = 'HwSch'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'hang'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Env = @{ RK_D3D12 = '1' }; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$null = & ''{pkg}\gpudiag.ps1'' log; & ''{pkg}\gpudiag.ps1'' engine fault 1; $p = Start-Process -PassThru -NoNewWindow -FilePath ''{pkg}\d3d12probe.exe'' -ArgumentList ''-compute''; $deadline = (Get-Date).AddSeconds(90); $seen = $false; while (-not $seen -and (Get-Date) -lt $deadline) { $t = (& ''{pkg}\gpudiag.ps1'' log | Out-String); if ($t -match ''\(tdr restart\)'') { $seen = $true } else { Start-Sleep -Seconds 1 } }; if (-not $seen) { ''no (tdr restart) line within 90 s after the fault injection'' }; $p | Wait-Process -Timeout 60 -ErrorAction SilentlyContinue') }
      )
      Checks = @(
        @{ Id = 'fault'; From = 'hang'; Kind = 'match'; Pattern = 'engine fault: OK' }
        @{ Id = 'tdr'; From = 'hang:klog'; Kind = 'match'; Pattern = 'tdr: ResetFromTimeout' }
        @{ Id = 'reset'; From = 'hang:klog'; Kind = 'match'; Pattern = 'disp\.tdr: scanout stop \(tdr reset\): .*(latched|no wait needed)' }
        @{ Id = 'not-latched'; From = 'hang:klog'; Kind = 'absent'; Pattern = 'disp\.tdr: scanout stop \(tdr reset\): .*NOT latched' }
        @{ Id = 'no-self-clear'; From = 'hang:klog'; Kind = 'absent'; Pattern = 'disp\.tdr: scanout stop \(tdr reset\): cfg_done did not self clear' }
        @{ Id = 'pending'; From = 'hang:klog'; Kind = 'info'; Pattern = 'cfg_done pending on vp mask' }
      )
    }
    # testing.md 开发板判据第 9 步的 2（每帧路径的写点拒绝，开关值 2）。扩展时每帧路径只走一个口、系统也不用叠加平面，
    # 走不到这一支；复制时源 0 输出到两个口，第二个口写点之前第一个口已写（RkgDispCalcFlipInject：值 2 只在每帧路径、
    # 影子里已有叠加窗口笔或前一个口已写时命中）。
    # 做法：先重启一次 GPU 设备，翻页与多平面拒绝的计数、拒绝行的限频（每源前 16 条写出，RkgDispCalcMpoFlipLogDue）都从这一次
    # 加载算起；两个 HDMI 目标都可用时存下当前拓扑、切复制（-KeepTargetModes），等 5 秒，读 gpudiag disp 的 scan 一行
    # （flip / reject 两个计数），经写入 Escape 0xE0F 设值 2（gpudiag flipreject 2，下一笔翻页立即按新值，注册表不动，
    # 热插拔线程每 1 s 的重读只在注册表的值变了时才换，所以不会把它改回去），再在主显示器跑 d3d11probe -mpo 6 + 5 秒，
    # 读一次计数，等 100 秒再读一次（testing.md：2 分钟内没有 tdr: 行）。收尾（无论成败）设回 0、按存下的文件恢复拓扑。
    # 拒绝行：复制时桌面走第 3 版设扫描地址（多平面那一路），拒绝行是 'disp.mpo: flip3 source 0 rejected #<n> … ; base write
    # rejected (FlipRejectOnce 2); <已写入的笔>, recorded as scanned, …'；不走多平面那一路时是 'disp.flip: source <N> flip
    # rejected (base write rejected (FlipRejectOnce 2)): …'。已写入的一句按支不同，前一个口已写与影子里有叠加窗口笔两种都算。
    # 期望值由读数推出：reject 按设值前后两次读数之差判恰好 1 次（只拒一次），之后不再增；flip 按设值前与探针之后的差判仍在增长。
    @{
      Name     = 'reject-clone'
      Minutes  = 6
      Seconds  = 360
      Visible  = 'slow'
      Screen   = 'Both displays clone the desktop; a dark grey window with one 48x48 teal square pans for a few seconds and rests; the GPU device restart and the two topology switches blank the displays once each.'
      Why      = 'fault injection (FlipRejectOnce value 2 through escape 0xE0F, testing.md step 9.2); one GPU device restart (measured 47 s), one console step with the kernel log that saves and clones the topology, runs d3d11probe -mpo 6 + 5 s and waits 100 s for the two-minute tdr watch of testing.md, and one console restore step (25 to 45 s per console step, DSP-HDMI-P0SW board-checks header)'
      Needs    = @(
        @{ Fact = 'display.paths'; Min = 2; Text = 'both HDMI ports show the desktop (clone mode needs two displays)' }
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-topo and d3d11probe run there)' }
      )
      Steps    = @(
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'clone'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 420; KernelLog = $true
          Capture = @(
            @{ Name = 'avail'; Pattern = '^AVAIL (?<value>2)$'
               Premise = 'Both HDMI targets of this driver are available (display-topo -Mode query lists rk target 0 and 1 available=True), so source 0 can be cloned to both ports.' }
            @{ Name = 'flip0'; Pattern = '^BEFORE\s+scan\s+.*, flip (?<value>[0-9]+) / reject [0-9]+$' }
            @{ Name = 'rej0'; Pattern = '^BEFORE\s+scan\s+.*, flip [0-9]+ / reject (?<value>[0-9]+)$' }
            @{ Name = 'flip1'; Pattern = '^AFTER1\s+scan\s+.*, flip (?<value>[0-9]+) / reject [0-9]+$' }
            @{ Name = 'rej1'; Pattern = '^AFTER1\s+scan\s+.*, flip [0-9]+ / reject (?<value>[0-9]+)$' }
            @{ Name = 'rej2'; Pattern = '^AFTER2\s+scan\s+.*, flip [0-9]+ / reject (?<value>[0-9]+)$' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-scan-flip'
$null = New-Item -ItemType Directory -Force $d
Remove-Item -LiteralPath "$d\topo-base.json" -ErrorAction SilentlyContinue
$x = Join-Path $PSHOME 'pwsh.exe'
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$n = @($q | Select-String -Pattern 'rk target [01]: available=True ').Count
if ($n -lt 2) {
  'AVAIL ' + $n + ': fewer than two HDMI targets of this driver are available; the topology is not changed and nothing is armed'
  $q | Select-String -Pattern 'rk target ' | ForEach-Object { 'TOPO read: ' + $_.Line.Trim() }
  return
}
'AVAIL 2'
& '{pkg}\display-topo.ps1' -Mode save -File "$d\topo-base.json" *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'SAVE ' + $_.Line.Trim() }
& '{pkg}\display-topo.ps1' -Mode clone -KeepTargetModes *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
Start-Sleep -Seconds 5
$o = @(& $x -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | ForEach-Object { "$_" })
$s = "$($o | Where-Object { $_ -match '^\s*scan\s+addr form ' } | Select-Object -First 1)".Trim()
if ($s) { 'BEFORE ' + $s } else { 'BEFORE none: gpudiag disp printed no scan line (first line: ' + "$($o | Select-Object -First 1)".Trim() + ')' }
& $x -NoProfile -File '{pkg}\gpudiag.ps1' flipreject 2 2>&1 | ForEach-Object { 'ARM ' + "$_".Trim() }
& '{probe}\d3d11probe.exe' -mpo -seconds 6 -hold 5 2>&1 | ForEach-Object { 'PROBE ' + "$_" }
$o = @(& $x -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | ForEach-Object { "$_" })
$s = "$($o | Where-Object { $_ -match '^\s*scan\s+addr form ' } | Select-Object -First 1)".Trim()
if ($s) { 'AFTER1 ' + $s } else { 'AFTER1 none: gpudiag disp printed no scan line (first line: ' + "$($o | Select-Object -First 1)".Trim() + ')' }
Start-Sleep -Seconds 100
$o = @(& $x -NoProfile -File '{pkg}\gpudiag.ps1' disp 2>&1 | ForEach-Object { "$_" })
$s = "$($o | Where-Object { $_ -match '^\s*scan\s+addr form ' } | Select-Object -First 1)".Trim()
if ($s) { 'AFTER2 ' + $s } else { 'AFTER2 none: gpudiag disp printed no scan line (first line: ' + "$($o | Select-Object -First 1)".Trim() + ')' }
'@) }
        # 收尾（无论成败）：设回 0（没有注入），按存下的文件恢复拓扑；没存下文件（拓扑没改）时只写一行。
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; Finally = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\dsp-scan-flip'
$x = Join-Path $PSHOME 'pwsh.exe'
& $x -NoProfile -File '{pkg}\gpudiag.ps1' flipreject 0 2>&1 | ForEach-Object { 'DISARM ' + "$_".Trim() }
if (Test-Path -LiteralPath "$d\topo-base.json") {
  & '{pkg}\display-topo.ps1' -Mode restore -File "$d\topo-base.json" *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'RESTORE ' + $_.Line.Trim() }
} else { 'RESTORE skipped: no saved topology (the clone step did not change it)' }
'@) }
      )
      Checks   = @(
        @{ Id = 'save'; From = 'clone'; Kind = 'match'; Pattern = '^SAVE RESULT mode=save ' }
        @{ Id = 'clone'; From = 'clone'; Kind = 'match'; Pattern = '^TOPO RESULT mode=clone .*verify=ok' }
        # 设值生效：gpudiag 回 armed，内核日志有 0xE0F 设定的那一行。
        @{ Id = 'arm'; From = 'clone'; Kind = 'match'; Pattern = '^ARM flipreject: set 2, applied 2; armed, the next flip is injected$' }
        @{ Id = 'arm.log'; From = 'clone:klog'; Kind = 'match'; Pattern = 'disp: FlipRejectOnce [0-9]+ -> 2 \(set by escape 0xE0F' }
        # 拒绝行：原因 base write rejected (FlipRejectOnce 2)，已写入的一句是“桌面地址没写”的两种之一。
        @{ Id = 'reject'; From = 'clone:klog'; Kind = 'match'; Pattern = 'disp\.(?:mpo: flip[0-9] source [0-9]+ rejected #[0-9]+|flip: source [0-9]+ flip rejected) .*base write rejected \(FlipRejectOnce 2\)' }
        @{ Id = 'wrote'; From = 'clone:klog'; Kind = 'match'; Pattern = 'base write rejected \(FlipRejectOnce 2\).*no desktop address written; the (?:earlier port of this call was written|overlay windows of this call are in the shadow set)' }
        # 只拒一次：设值前后 reject 恰好加 1，之后 100 秒不再加；flip 继续增长（探针 6 秒的平移段每帧都翻页）。
        @{ Id = 'reject.once'; Kind = 'value'; Value = '{rej1}-{rej0}'; Equals = 1
           Source = 'design: one setting injects exactly one refusal (RkgDispFlipInjectHit marks it done with one compare exchange, driver/dispout_flip.c); testing.md step 9.2 wants reject 1' }
        @{ Id = 'reject.after'; Kind = 'value'; Value = '{rej2}-{rej1}'; Equals = 0
           Source = 'testing.md step 9.2: after the one injected refusal the desktop keeps flipping and no flip is refused again' }
        @{ Id = 'flip.grow'; Kind = 'value'; Value = '{flip1}-{flip0}'; Min = 2
           Source = 'testing.md step 9.2: flip keeps growing after the refusal; two counts are the refused flip plus at least one accepted flip during the 6 s pan of the probe' }
        @{ Id = 'probe'; From = 'clone'; Kind = 'match'; Pattern = '^PROBE TEST mpo +PASS$' }
        # 设值之后约 2 分钟没有超时恢复。
        @{ Id = 'notdr'; From = 'clone:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
        # 收尾：设回 0，拓扑按文件恢复且核对通过。
        @{ Id = 'disarm'; From = 'restore'; Kind = 'match'; Pattern = '^DISARM flipreject: set 0, applied 0; no injection$' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'match'; Pattern = '^RESTORE RESULT mode=restore .*verify=ok' }
      )
    }
  )
}
