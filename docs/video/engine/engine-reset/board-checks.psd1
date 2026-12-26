# 视频引擎复位的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”一节；本文件写三片：由系统复位视频节点（enginetdr，解码探针的
# -enginetdr）、别的 GPU 进程退出时不误复位（proc-exit）与解码进行中的手动整卡慢复位（slow-reset-decode）。
# 前提与其他视频切片相同：VideoEnable = 1、HwSch 为 0、以管理员运行，这些是开发板上的常设设置，本切片不改。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENG-RST'
  Title   = 'Video engine reset requested by the system: the aborted fence reported by ResetEngine and decoding after the reset'
  Minutes = 3
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  # 探针的源文件在本仓库的 mesa\tests\vdecprobe\；复位的判定在 video_rst_calc.h（经 video_calc.h 包含），执行在 vid_reset.c，ResetEngine 的分流在 ddi_tdr.c（ddi.c 分发）。
  Paths   = @('mesa/tests/vdecprobe/', 'driver/video_calc.h', 'driver/video_rst_calc.h', 'driver/video_seq_calc.h', 'driver/rk_iommu_v2.h', 'driver/vdec.c', 'driver/vid_reset.c', 'driver/ddi.c', 'driver/ddi_tdr.c')
  Slices  = @(
    # enginetdr：探针在节点 1 上不等完成连续提交 32 帧 1920x1080 I_PCM，经标准转义 D3DKMT_TDRDBGCTRLTYPE_ENGINETDR
    # 请系统模拟一次节点 1 的引擎超时；系统走与真实超时相同的 DxgkDdiResetEngine 路径。探针读驱动的结论行，核对回给
    # 系统的中止栅栏号不小于复位之前最后完成的栅栏号，再重建设备解一帧。每次运行只发一次转义：系统在 60 秒内只允许
    # 5 次超时恢复（TdrLimitCount 缺省）。这一步的内核日志里本来就有复位与超时恢复的行，不按 klog-clean 判。
    # pcm：复位之后另起一个进程解 -pcm 一组（两种尺寸各一个关键帧与一个 P 帧），证明节点复位之后视频照常可用。
    @{
      Name     = 'enginetdr'
      # 开发板实测：包 30.0.1205.146（20261205-0158，那一次有一项 FAIL）27.7 s，唯一一次 PASS 的
      # 30.0.1207.238（20261207-0248）12.6 s。时间在 vdecprobe -enginetdr（先连提 32 帧再发一次引擎
      # TDR 转义）与随后的 -pcm 两步及 device 一步；转义之后要等系统走完复位路径，预算取 45 s。
      Seconds  = 45
      Why      = 'measured 27.7 s on the board (package 30.0.1205.146, run 20261205-0158, a run that failed a check) and 12.6 s in the one passing run (30.0.1207.238, run 20261207-0248): vdecprobe -enginetdr submits 32 frames before one engine TDR escape and reads the driver conclusion line, then -pcm decodes after the reset, and the device check follows; budget 45 s so the wait for the system reset path has room'
      Minutes  = 1
      Steps    = @(
        @{ Name = 'enginetdr'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-enginetdr'); TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'pcm'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-pcm'); TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        # 转义被受理、结论行读得出中止栅栏号、中止栅栏号不小于复位之前的最后完成值、重建之后那一帧通过，四件都成立才 PASS。
        # 转义被系统拒绝时探针记 SKIP，这里同样不算通过。
        @{ Id = 'enginetdr'; From = 'enginetdr'; Kind = 'match'; Pattern = '^TEST enginetdr PASS' }
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip= 一项，probe-result 读不了，按原文匹配。
        @{ Id = 'result'; From = 'enginetdr'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'reset-line'; From = 'enginetdr'; Kind = 'info'; Pattern = '^INFO +enginetdr: log ' }
        @{ Id = 'fences'; From = 'enginetdr'; Kind = 'info'; Pattern = '^INFO +enginetdr: last aborted fence ' }
        @{ Id = 'pcm'; From = 'pcm'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'pcm.klog'; From = 'pcm:klog'; Kind = 'klog-clean' }
      )
    }

    # proc-exit：testing.md“开发板测试”一节的第 7 条——另一个 GPU 进程退出不引起视频复位。从缺省状态验证：不写开关、
    # 不重启 GPU 设备。按片前提（Requires）：vdec0（VDPU381）在这块板上有节点，H.264 的帧才会成为视频作业；节点号取
    # 开批事实 video.node.vdec，本文件不写死。
    # 步骤：
    #   before：读一次 gpudiag state 与 gpudiag engine info，把 video_jobs 一行的完成、失败、超时、拒绝启动四项与
    #     engine info 的整卡复位、单引擎复位两个计数各打成一行（读数行原文见 testing.md 第 7 条）。
    #   decode（后台、取内核日志）：写“已开始”标记，然后一轮接一轮运行 vdecprobe -h264（内置四段 H.264 向量共 13 帧），
    #     每轮写一行 DECODE（退出码与 RESULT 行），直到看到 churn 写的“已结束”标记或满 60 轮。
    #   churn（前台）：等到“已开始”标记，再启动并退出 kmtsmoke-arm64.exe 共 20 次（第 7 条写的是 20 次），每次写一行
    #     CHURN（退出码与 RESULT 行），末行 CHURN-WINDOW 写次数与有没有等到标记。
    #   join：回收 decode。after：再读一次同样两项。
    # 判据：
    #   复位事件为 0：后台整段内核日志没有复位开始行（vdec: engine reset）、没有系统的单引擎复位行
    #     （tdr: ResetEngine node）、没有超时恢复的取证请求（ddi: CollectDbgInfo reason），也没有拒绝启动的“等复位”
    #     原因行（not started: waiting for the engine reset）。
    #   复位计数增量为 0：engine info 的整卡复位与单引擎复位两个计数前后两次读数相同，按 Kind = value 求差。
    #   vdec0 的失败、超时与拒绝启动计数增量为 0，完成数增加（作业确实在跑，这一片才有判别力）。
    #   两个程序每轮都通过；后台整段内核日志没有 E 行。
    @{
      Name     = 'proc-exit'
      # 没有本切片的实测：两次 gpudiag state 与两次 gpudiag engine info（同批的页错误切片实测 state 一次约 9 s）、
      # 20 次 kmtsmoke 的启动与退出，以及一直跑到第 20 次退出为止的解码循环。
      Seconds  = 120
      Why      = 'not measured on the board yet: four gpudiag reads (state and engine info before and after; one state read takes about 9 s on the board per the video page fault slice), 20 kmtsmoke process starts and exits as board test item 7 of this module writes, and a decoding loop that keeps submitting H.264 frames until the last of those exits; estimated 60 to 100 s, budget 120 s'
      Minutes  = 2
      Requires = @(
        @{ Fact = 'video.node.vdec'; Min = 1; Text = 'the VDPU381 decoding unit (vdec0) has a node, so the H.264 frames run as video jobs' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' }; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'h264.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!(absent|1)$)' }
        )
      }
      Steps    = @(
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Capture = @(
            @{ Name = 'done_b'; Pattern = '^JOBS before key=j done=(?<value>[0-9]+) '; Premise = 'gpudiag state prints the video_jobs line of vdec0 on this board.' }
            @{ Name = 'fail_b'; Pattern = '^JOBS before key=j done=[0-9]+ fail=(?<value>[0-9]+) ' }
            @{ Name = 'timeout_b'; Pattern = '^JOBS before key=j done=[0-9]+ fail=[0-9]+ timeout=(?<value>[0-9]+) ' }
            @{ Name = 'nostart_b'; Pattern = '^JOBS before key=j done=[0-9]+ fail=[0-9]+ timeout=[0-9]+ nostart=(?<value>[0-9]+)$' }
            @{ Name = 'adapter_b'; Pattern = '^RESETS before key=r adapter=(?<value>[0-9]+) '; Premise = 'gpudiag engine info prints the reset counters of this board (DEVICE_INFO).' }
            @{ Name = 'single_b'; Pattern = '^RESETS before key=r adapter=[0-9]+ single=(?<value>[0-9]+)$' }
          )
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$s = @(& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
$done = -1; $fail = -1; $to = -1; $ns = -1
foreach ($l in $s) {
  if ($l -match '^\s*video_jobs\s+nodes [0-9]+, submit [0-9]+, ok [0-9]+, start [0-9]+, done ([0-9]+), fail ([0-9]+), timeout ([0-9]+), reject [0-9]+, nostart ([0-9]+),') {
    $done = [int]$Matches[1]; $fail = [int]$Matches[2]; $to = [int]$Matches[3]; $ns = [int]$Matches[4]
    $l.Trim()
  }
}
"JOBS before key=j done=$done fail=$fail timeout=$to nostart=$ns"
$g = @(& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$pkg\gpudiag.ps1" engine info 2>&1 | ForEach-Object { "$_" })
$ra = -1; $rs = -1
foreach ($l in $g) {
  if ($l -match '^\s*resets\s+([0-9]+), last reason') { $ra = [int]$Matches[1]; $l.Trim() }
  elseif ($l -match '^\s*engine resets\s+([0-9]+)\s') { $rs = [int]$Matches[1]; $l.Trim() }
}
"RESETS before key=r adapter=$ra single=$rs"
exit 0
'@) }
        @{ Name = 'decode'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Background = $true; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$dir = 'C:\rock5t\tmp\vid-rst-procexit'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Remove-Item -LiteralPath (Join-Path $dir 'churn-done.txt') -ErrorAction SilentlyContinue
Set-Content -LiteralPath (Join-Path $dir 'decode-started.txt') -Value '1'
$k = 0
$stopped = 0
while ($true) {
  $k++
  $o = @(& '{probe}\vdecprobe.exe' -h264 2>&1 | ForEach-Object { "$_" })
  $rc = $LASTEXITCODE
  $r = @($o | Where-Object { $_ -match '^RESULT ' }) | Select-Object -Last 1
  if (-not $r) { $r = 'none' }
  "DECODE k=$k rc=$rc result=$r"
  @($o | Where-Object { $_ -match '^TEST \S+ FAIL' }) | Select-Object -First 3
  if (Test-Path -LiteralPath (Join-Path $dir 'churn-done.txt')) { $stopped = 1; break }
  if ($k -ge 60) { break }
}
"DECODE-WINDOW runs=$k stopped=$stopped"
exit 0
'@) }
        @{ Name = 'churn'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$dir = 'C:\rock5t\tmp\vid-rst-procexit'
$w0 = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
$started = 0
while (([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() - $w0) -lt 30000) {
  if (Test-Path -LiteralPath (Join-Path $dir 'decode-started.txt')) { $started = 1; break }
  Start-Sleep -Milliseconds 200
}
$k = 0
while ($k -lt 20) {
  $k++
  $o = @(& "$pkg\kmtsmoke-arm64.exe" 2>&1 | ForEach-Object { "$_" })
  $rc = $LASTEXITCODE
  $r = @($o | Where-Object { $_ -match '^RESULT ' }) | Select-Object -Last 1
  if (-not $r) { $r = 'none' }
  "CHURN k=$k rc=$rc result=$r"
}
Set-Content -LiteralPath (Join-Path $dir 'churn-done.txt') -Value '1'
"CHURN-WINDOW runs=$k started=$started"
exit 0
'@) }
        @{ Name = 'join'; Action = 'join'; Target = 'decode'; TimeoutSec = 120 }
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Capture = @(
            @{ Name = 'done_a'; Pattern = '^JOBS after key=j done=(?<value>[0-9]+) '; Premise = 'gpudiag state prints the video_jobs line of vdec0 on this board.' }
            @{ Name = 'fail_a'; Pattern = '^JOBS after key=j done=[0-9]+ fail=(?<value>[0-9]+) ' }
            @{ Name = 'timeout_a'; Pattern = '^JOBS after key=j done=[0-9]+ fail=[0-9]+ timeout=(?<value>[0-9]+) ' }
            @{ Name = 'nostart_a'; Pattern = '^JOBS after key=j done=[0-9]+ fail=[0-9]+ timeout=[0-9]+ nostart=(?<value>[0-9]+)$' }
            @{ Name = 'adapter_a'; Pattern = '^RESETS after key=r adapter=(?<value>[0-9]+) '; Premise = 'gpudiag engine info prints the reset counters of this board (DEVICE_INFO).' }
            @{ Name = 'single_a'; Pattern = '^RESETS after key=r adapter=[0-9]+ single=(?<value>[0-9]+)$' }
          )
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$s = @(& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
$done = -1; $fail = -1; $to = -1; $ns = -1
foreach ($l in $s) {
  if ($l -match '^\s*video_jobs\s+nodes [0-9]+, submit [0-9]+, ok [0-9]+, start [0-9]+, done ([0-9]+), fail ([0-9]+), timeout ([0-9]+), reject [0-9]+, nostart ([0-9]+),') {
    $done = [int]$Matches[1]; $fail = [int]$Matches[2]; $to = [int]$Matches[3]; $ns = [int]$Matches[4]
    $l.Trim()
  }
}
"JOBS after key=j done=$done fail=$fail timeout=$to nostart=$ns"
$g = @(& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$pkg\gpudiag.ps1" engine info 2>&1 | ForEach-Object { "$_" })
$ra = -1; $rs = -1
foreach ($l in $g) {
  if ($l -match '^\s*resets\s+([0-9]+), last reason') { $ra = [int]$Matches[1]; $l.Trim() }
  elseif ($l -match '^\s*engine resets\s+([0-9]+)\s') { $rs = [int]$Matches[1]; $l.Trim() }
}
"RESETS after key=r adapter=$ra single=$rs"
exit 0
'@) }
      )
      Checks   = @(
        # 复位事件为 0（退出的是别的进程，本引擎不该被复位）。四条行文分别是 reference.md 第 6 节的复位开始行与复位完成行、
        # ddi.c 的 ResetEngine 行与 CollectDbgInfo 行、vdec.c 的拒绝启动行（原因 RKG_VID_JOB_GO_BLOCKED）。
        @{ Id = 'reset.event'; From = 'decode:klog'; Kind = 'absent'; Pattern = 'vdec: engine reset' }
        @{ Id = 'reset.system'; From = 'decode:klog'; Kind = 'absent'; Pattern = 'tdr: ResetEngine node' }
        @{ Id = 'reset.dbg'; From = 'decode:klog'; Kind = 'absent'; Pattern = 'ddi: CollectDbgInfo reason' }
        @{ Id = 'job.blocked'; From = 'decode:klog'; Kind = 'absent'; Pattern = 'not started: waiting for the engine reset' }
        # 复位计数增量为 0：整卡复位与单引擎复位两个计数。出处是 reference.md 第 4 节（VidRecover 为“本引擎开始过的复位次数”）
        # 与 engine.c 的 DEVICE_INFO（reset_count 是整卡复位、engine_reset_count 是单引擎复位成功的次数）。
        @{ Id = 'reset.single'; Kind = 'value'; Value = '{single_a}-{single_b}'; Equals = 0
          Source = 'testing.md board test item 7: another GPU process exiting must not reset the video engine, so the single-engine reset count EngineResetCount (engreset.c RkgEngineResetRun, engine.c DEVICE_INFO) stays put' }
        @{ Id = 'reset.adapter'; Kind = 'value'; Value = '{adapter_a}-{adapter_b}'; Equals = 0
          Source = 'testing.md board test item 7: no adapter reset either, so reset_count (driver/reset.c, engine.c DEVICE_INFO) stays put over the window' }
        # vdec0 的作业计数：拒绝启动、失败与超时都不增，完成数增加。VidRefused 的“等复位”一档是留在队里等复位的作业，
        # 计数见 jobs/reference.md 第 4 节与第 7 节，行文见 vdec.c 的 vidJobGoRefused。
        @{ Id = 'vdec0.nostart'; Kind = 'value'; Value = '{nostart_a}-{nostart_b}'; Equals = 0
          Source = 'jobs/reference.md section 4 (VidRefused counts refused job starts) and vdec.c vidJobGoRefused: the event that a reset is waited for is counted here, so a false reset raises it' }
        @{ Id = 'vdec0.fail'; Kind = 'value'; Value = '{fail_a}-{fail_b}'; Equals = 0
          Source = 'testing.md board test item 7: the decoded frames all pass, so the failed job counter (reference.md section 4) does not move' }
        @{ Id = 'vdec0.timeout'; Kind = 'value'; Value = '{timeout_a}-{timeout_b}'; Equals = 0
          Source = 'reference.md section 4: VidTimeout counts the jobs of this engine that timed out; no frame of the decoding loop waits longer than the 1.2 s per-job software budget (strictly shorter than the 2 s TDR assumption)' }
        @{ Id = 'vdec0.done'; Kind = 'value'; Value = '{done_a}-{done_b}'; Min = 1
          Source = 'the background loop submits H.264 frames during the whole window (vdecprobe -h264 decodes 13 frames per run), so at least one job completes' }
        # 别的进程确实建过 GPU 进程后退出：每次销毁一行 pg destroy_process。这一段的计数里也有解码自己每轮退出的一行。
        @{ Id = 'exits'; From = 'decode:klog'; Kind = 'match'; Pattern = 'pg destroy_process '; Min = 20
          Source = 'jobs/testing.md board test item 11: every GPU process exit writes an I pg destroy_process line, and item 7 of this module starts and exits 20 processes' }
        @{ Id = 'klog.clean'; From = 'decode:klog'; Kind = 'klog-clean' }
        # 两个程序每轮都通过：退出码 0，且 RESULT 行自报 fail=0、exit=0（vdecprobe 的 RESULT 行不带 skip= 一项）。
        @{ Id = 'decode.rc'; From = 'decode'; Kind = 'absent'; Pattern = '^DECODE k=[0-9]+ rc=(?!0 )' }
        @{ Id = 'decode.result'; From = 'decode'; Kind = 'absent'; Pattern = '^DECODE k=[0-9]+ rc=0 result=(?!RESULT pass=[1-9][0-9]* fail=0 exit=0( |$))' }
        @{ Id = 'decode.window'; From = 'decode'; Kind = 'match'; Pattern = '^DECODE-WINDOW runs=[1-9][0-9]* stopped=1$'; Count = 1 }
        @{ Id = 'churn.rc'; From = 'churn'; Kind = 'absent'; Pattern = '^CHURN k=[0-9]+ rc=(?!0 )' }
        @{ Id = 'churn.result'; From = 'churn'; Kind = 'absent'; Pattern = '^CHURN k=[0-9]+ rc=0 result=(?!RESULT PASS )' }
        @{ Id = 'churn.window'; From = 'churn'; Kind = 'match'; Pattern = '^CHURN-WINDOW runs=20 started=1$'; Count = 1 }
        @{ Id = 'info.jobs'; From = 'after'; Kind = 'info'; Pattern = '^(JOBS|RESETS) ' }
        @{ Id = 'info.decode'; From = 'decode'; Kind = 'info'; Pattern = '^DECODE ' }
        @{ Id = 'info.churn'; From = 'churn'; Kind = 'info'; Pattern = '^CHURN ' }
      )
    }

    # slow-reset-decode：解码进行中的慢复位（原因 7，manual）。整卡复位的第 ⑧ 步之后，reset.c 的 RkgResetRun 经
    # RKG_CORE_HOOKS.VidSlowReset 调 vid_reset.c 的 RkgVidSlowReset：运行中的单元走它的复位体，不在运行的只清队列；复位
    # 之后视频照常可用。按片前提同 proc-exit：vdec0（VDPU381）有节点，H.264 的帧才会成为视频作业。从缺省状态验证，
    # 不写开关；判据步骤之间不重启；收尾重启一次 GPU 设备，让 dwm 等会话进程的死组随设备重建，不把死组留给下一片。
    # 收尾重启的缘由：手动整卡慢复位把在槽与离槽的组都置 DEAD、等用户 GROUP_DESTROY
    # （group.c 的 RkgSchedTerminateAllLocked），死组的新提交当场作废而进度栅栏照推，系统与 dwm 收不到设备丢失，桌面合成
    # 停到下次 GPU 设备重启。2026-12-26 的开发板实测里本片之后 111 s 作废 6648 笔提交，紧接着的
    # D12-LAYR-ON12:d9on12-groups 屏上取点全黑，直到 DSP-HDMI-P0SW:takeover 的 restart0 才销毁这些死组。
    # 步骤：
    #   decode（后台、取内核日志）：写"已开始"标记，然后一轮接一轮运行 vdecprobe -h264，每轮写一行 DECODE，直到看到
    #     reset 写的"已结束"标记或满 60 轮。复位落在某一轮中间时那一轮可能失败，这一步的结果只记录、不判。
    #   reset（取内核日志）：等到"已开始"标记再等 2 s（解码确实在跑），gpudiag engine reset（ENGINE_CTL RESET，调度线程的
    #     慢复位，见 docs/kmd/firmware/reload/reference.md），再等 3 s 让复位完成行落进日志，然后写"已结束"标记。
    #   join：回收 decode。after：复位之后再解一轮 vdecprobe -h264。device：设备状态。
    #   restore（Finally，前序成败都做）：重启 GPU 设备，结果行 restore.restart（固件重新启动、设备 0 OK）。屏幕黑约 2 秒
    #     后恢复，一次变黑一次恢复，不闪烁（docs/testing/display-safety.md“运行规则”：重启 GPU 设备直接运行）。
    # 判据：复位开始与完成行（原因名照 reset.c 的 RkgResetReasonName 写 manual）；这次复位之后有视频慢复位的行——运行中的
    #   单元写复位体的行（<单元行首> (slow reset): <n> step(s) …），不在运行、队里有作业的单元写清队列行（vdec: slow reset
    #   (the unit was not running): <n> job(s) dropped …），至少一种出现；没有系统的超时恢复；复位之后那一轮解码通过、
    #   内核日志干净；设备 OK。
    @{
      Name     = 'slow-reset-decode'
      # 重启的分类（criteria.md 第 3 节）：诊断注入。gpudiag engine reset 经诊断路径注入一次手动整卡慢复位，收尾重启销毁
      # 它留下的死组（见切片前的注释）。
      # 开发板实测：包 30.26.1226.941（2026-12-26）PASS 27.8 s，那时还没有收尾重启。
      # 时间在后台 vdecprobe -h264 一轮 13 帧（proc-exit 同一写法）、gpudiag engine reset 一次（慢复位在调度线程里做完，
      # gpudiag 等它的结果）、前后各等几秒、复位之后再解一轮与一次设备检查；收尾重启 GPU 设备另加约 30 s，预算取原来的
      # 180 s 加 30 s。
      Seconds  = 210
      Why      = 'diagnostic injection: gpudiag engine reset forces a manual adapter slow reset, which leaves every GPU group (dwm included) dead until the next GPU device restart, so the closing restart-gpu step destroys them instead of leaving a stopped desktop compositor to the next slice; budget: measured 27.8 s on the board before the closing restart was added (package 30.26.1226.941, 2026-12-26) for a background vdecprobe -h264 loop, one gpudiag engine reset that waits for the slow reset on the scheduler thread, 2 s before and 3 s after it, one more vdecprobe -h264 run and a device check; the closing GPU device restart adds about 30 s, so the earlier 180 s plus 30 s'
      Minutes  = 3
      Requires = @(
        @{ Fact = 'video.node.vdec'; Min = 1; Text = 'the VDPU381 decoding unit (vdec0) has a node, so the H.264 frames run as video jobs' }
      )
      Steps    = @(
        @{ Name = 'decode'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Background = $true; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$dir = 'C:\rock5t\tmp\vid-rst-slowreset'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Remove-Item -LiteralPath (Join-Path $dir 'reset-done.txt') -ErrorAction SilentlyContinue
Set-Content -LiteralPath (Join-Path $dir 'decode-started.txt') -Value '1'
$k = 0
$stopped = 0
while ($true) {
  $k++
  $o = @(& '{probe}\vdecprobe.exe' -h264 2>&1 | ForEach-Object { "$_" })
  $rc = $LASTEXITCODE
  $r = @($o | Where-Object { $_ -match '^RESULT ' }) | Select-Object -Last 1
  if (-not $r) { $r = 'none' }
  "DECODE k=$k rc=$rc result=$r"
  if (Test-Path -LiteralPath (Join-Path $dir 'reset-done.txt')) { $stopped = 1; break }
  if ($k -ge 60) { break }
}
"DECODE-WINDOW runs=$k stopped=$stopped"
exit 0
'@) }
        @{ Name = 'reset'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$dir = 'C:\rock5t\tmp\vid-rst-slowreset'
$w0 = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
$started = 0
while (([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() - $w0) -lt 30000) {
  if (Test-Path -LiteralPath (Join-Path $dir 'decode-started.txt')) { $started = 1; break }
  Start-Sleep -Milliseconds 200
}
Start-Sleep -Seconds 2
@(& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$pkg\gpudiag.ps1" engine reset 2>&1 | ForEach-Object { "$_" }) | ForEach-Object { 'RESET ' + $_.Trim() }
Start-Sleep -Seconds 3
Set-Content -LiteralPath (Join-Path $dir 'reset-done.txt') -Value '1'
"RESET-WINDOW started=$started"
exit 0
'@) }
        @{ Name = 'join'; Action = 'join'; Target = 'decode'; TimeoutSec = 120 }
        @{ Name = 'after'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-h264'); TimeoutSec = 180; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
        # 收尾：重启 GPU 设备，销毁慢复位留下的死组（见切片前的注释）。写 Finally：前面哪一步失败或超时都照做。
        @{ Name = 'restore'; Action = 'restart-gpu'; Finally = $true }
      )
      Checks   = @(
        @{ Id = 'started'; From = 'reset'; Kind = 'match'; Pattern = '^RESET-WINDOW started=1$' }
        @{ Id = 'reset.ok'; From = 'reset'; Kind = 'match'; Pattern = '^RESET engine reset: OK ' }
        # 复位开始与完成行（reset.c 的 RkgResetRun，原因 7 的名字是 manual）。
        @{ Id = 'reset.begin'; From = 'reset:klog'; Kind = 'match'; Pattern = 'reset: begin \(manual\)' }
        @{ Id = 'reset.done'; From = 'reset:klog'; Kind = 'match'; Pattern = 'reset: done in [0-9]+ us \(manual\), engine READY' }
        # 这次复位之后的视频慢复位（vid_reset.c 的 RkgVidSlowReset）：复位体的行或清队列行，至少一种出现。
        @{ Id = 'vid.slow'; From = 'reset:klog'; Kind = 'match'; Pattern = '(engine reset \(slow reset\): |slow reset \(the unit was not running\): [0-9]+ job\(s\) dropped)' }
        # 没有系统的超时恢复（TDR）：整卡与单引擎两种入口、超时恢复的取证请求都不出现。
        @{ Id = 'tdr.adapter'; From = 'reset:klog'; Kind = 'absent'; Pattern = 'tdr: ResetFromTimeout' }
        @{ Id = 'tdr.engine'; From = 'reset:klog'; Kind = 'absent'; Pattern = 'tdr: ResetEngine node' }
        @{ Id = 'tdr.dbg'; From = 'reset:klog'; Kind = 'absent'; Pattern = 'ddi: CollectDbgInfo reason' }
        # 复位之后那一轮解码通过（vdecprobe 的 RESULT 行不带 skip= 一项，按原文匹配），内核日志干净。
        @{ Id = 'after.result'; From = 'after'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'after.klog'; From = 'after:klog'; Kind = 'klog-clean' }
        @{ Id = 'device'; From = 'device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
        @{ Id = 'decode.window'; From = 'decode'; Kind = 'match'; Pattern = '^DECODE-WINDOW runs=[1-9][0-9]* stopped=1$'; Count = 1 }
        @{ Id = 'info.decode'; From = 'decode'; Kind = 'info'; Pattern = '^DECODE ' }
        @{ Id = 'info.reset'; From = 'reset'; Kind = 'info'; Pattern = '^RESET ' }
      )
    }
  )
}
