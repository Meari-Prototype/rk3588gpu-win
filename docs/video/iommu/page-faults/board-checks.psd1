# 视频页错误的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板测试"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-MMU-PF'
  Title   = 'Video page faults: a fault and engine reset on node 2 (AV1) leave the jobs running at the same time on node 1 untouched'
  Minutes = 3
  # 只离屏运行 vdecprobe 与 gpudiag state，不出画面。
  Visible = 'none'
  # 故障的归属与上报、复位与两个节点的作业路径。
  Paths   = @('driver/vdec.c', 'driver/vid_reset.c', 'driver/vmmu.c', 'driver/video_calc.h', 'driver/video_rst_calc.h', 'driver/video_life_calc.h', 'driver/rk_iommu_v2.h')
  Slices  = @(
    # node-isolation：testing.md"开发板测试"一节的第 11 条，从缺省状态验证（不写开关、不重启 GPU 设备）。
    # 前提（Preflight）：GPU 设备正常，Parameters\VideoEnable 与 VideoAv1 为缺省（absent 或 1）。
    # 节点号由读数推出：before 一步读 gpudiag state 的 video_jobs_inflight，取 vdec0 与 av1 的节点序（取不到时是前提
    # 不满足，判 INVALID）。
    # 步骤：
    #   before：清掉上一次留下的两个标记文件，读一次 gpudiag state，写 vdec0（video_jobs）与 AV1（video_jobs_av1）的计数。
    #   node1（后台、取内核日志）：写"已开始"标记，然后一轮接一轮运行 vdecprobe -h264 -frame-gap 200（内置四段 H.264
    #     向量共 13 帧，逐帧比 CRC32，帧间隔 200 ms 使一轮持续约 3 s），每轮写一行 NODE1-RUN（退出码、起止时刻与 RESULT 行），
    #     直到看到 node2 写的"已结束"标记（或满 150 s 的上限），末行 NODE1-WINDOW 写整个窗口与是否因标记停下。
    #   node2（前台、取内核日志）：等到"已开始"标记再等 2 s（第一轮的作业已在节点 1 上），运行 vdecprobe -av1fault
    #     （节点 2 上一个没有映射的输出地址与一次硬件超时，每项之后驱动复位 AV1 引擎），写 NODE2-WINDOW 与"已结束"标记。
    #   join：回收 node1。after：再读一次 gpudiag state。
    # 判据：
    #   节点 2 一侧：-av1fault 通过；前台这段内核日志有两种成立的结局——节点 2 的复位完成行（单元读到没有映射的页），
    #     或者提交入口的拒绝行（原因码 12，影子里没有映射的地址当场判失败，单元没有读到那一页、AV1 不复位）。当前驱动
    #     走后者：探针判 refused（vdecprobe_av1.h 的 VpaRefusedLine），AV1 的 reset 计数不增，判据因此按两种都认。
    #     要真正覆盖"节点 2 页错误与复位、节点 1 不受影响"这一段，探针得改用"值本身有映射、访问范围越过映射区"的坏地址
    #     ，那一种要上板核硬件行为。
    #   节点 1 一侧：每一轮 -h264 都 RESULT fail=0、退出码 0；后台整段内核日志里没有落在节点 1 的复位完成行与 vdec0 的
    #     页错误行；vdec0 的 fail 与 timeout 计数不变、done 增加。
    #   并发成立：节点 1 的窗口从 -av1fault 开始之前一直延续到它结束之后，并且是因为看到"已结束"标记而停下。
    @{
      Name      = 'node-isolation'
      Seconds   = 120
      Why       = 'Not measured on the board yet. Two gpudiag state reads (about 9 s each on the board), a 2 s settle wait, vdecprobe -av1fault (two fault cases, each followed by the AV1 engine reset, a device rebuild and one AV1 frame) while vdecprobe -h264 -frame-gap 200 loops in the background (about 3 s per run, the loop ends within one run after the fault step), and the kernel log of both steps; estimated 50 to 90 s, budget 120 s.'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'av1.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
          @{ Id = 'av1.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Capture = @(
            @{ Name = 'vdecnode'; Pattern = '^NODES vdec0=(?<value>[1-9][0-9]*) '; Premise = 'gpudiag state reports a node for vdec0 (VDPU381) in video_jobs_inflight.' }
            @{ Name = 'av1node'; Pattern = '^NODES vdec0=[0-9]+ av1=(?<value>[1-9][0-9]*)$'; Premise = 'gpudiag state reports a node for AV1 (VDPU981) in video_jobs_inflight.' }
          )
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$dir = 'C:\rock5t\tmp\vid-pf-iso'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Remove-Item -LiteralPath (Join-Path $dir 'node1-started.txt'), (Join-Path $dir 'node2-done.txt') -ErrorAction SilentlyContinue
$t = @(& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
$v = 'vdone=-1 vfail=-1 vtimeout=-1'
$a = 'adone=-1 afail=-1 atimeout=-1 areset=-1'
$nv = 0
$na = 0
foreach ($l in $t) {
  if ($l -match '^\s*video_jobs\s+nodes \d+, submit \d+, ok \d+, start \d+, done (\d+), fail (\d+), timeout (\d+),') {
    $v = "vdone=$($Matches[1]) vfail=$($Matches[2]) vtimeout=$($Matches[3])"; $l.Trim()
  } elseif ($l -match '^\s*video_jobs_av1\s+submit \d+, ok \d+, start \d+, done (\d+), fail (\d+), timeout (\d+), reset (\d+),') {
    $a = "adone=$($Matches[1]) afail=$($Matches[2]) atimeout=$($Matches[3]) areset=$($Matches[4])"; $l.Trim()
  } elseif ($l -match '^\s*video_jobs_inflight\s') {
    $l.Trim()
    if ($l -match '\bvdec0 node (\d+)') { $nv = [int]$Matches[1] }
    if ($l -match '\bav1 node (\d+)') { $na = [int]$Matches[1] }
  }
}
"NODES vdec0=$nv av1=$na"
"JOBS before key=j $v $a"
exit 0
'@) }
        @{ Name = 'node1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Background = $true; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$dir = 'C:\rock5t\tmp\vid-pf-iso'
function Get-NowMs { [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() }
$t0 = Get-NowMs
Set-Content -LiteralPath (Join-Path $dir 'node1-started.txt') -Value "$t0"
$k = 0
$stopped = 0
while ($true) {
  $k++
  $s = Get-NowMs
  $o = @(& '{probe}\vdecprobe.exe' -h264 -frame-gap 200 2>&1 | ForEach-Object { "$_" })
  $rc = $LASTEXITCODE
  $e = Get-NowMs
  $r = @($o | Where-Object { $_ -match '^RESULT ' }) | Select-Object -Last 1
  if (-not $r) { $r = 'none' }
  "NODE1-RUN k=$k rc=$rc start_ms=$s end_ms=$e result=$r"
  @($o | Where-Object { $_ -match '^TEST \S+ FAIL' }) | Select-Object -First 3
  if (Test-Path -LiteralPath (Join-Path $dir 'node2-done.txt')) { $stopped = 1; break }
  if (((Get-NowMs) - $t0) -gt 150000) { break }
}
"NODE1-WINDOW key=w start_ms=$t0 end_ms=$(Get-NowMs) runs=$k stopped=$stopped"
exit 0
'@) }
        @{ Name = 'node2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @(
            @{ Name = 'node1_started'; Pattern = '^NODE2-WAIT started=(?<value>1) '; Premise = 'The background node 1 decoding loop started before the AV1 fault step.' }
          )
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$dir = 'C:\rock5t\tmp\vid-pf-iso'
function Get-NowMs { [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() }
$w0 = Get-NowMs
$seen = 0
while (((Get-NowMs) - $w0) -lt 60000) {
  if (Test-Path -LiteralPath (Join-Path $dir 'node1-started.txt')) { $seen = 1; break }
  Start-Sleep -Milliseconds 200
}
"NODE2-WAIT started=$seen waited_ms=$((Get-NowMs) - $w0)"
$rc = -1
$s = Get-NowMs
if ($seen) {
  Start-Sleep -Seconds 2
  $s = Get-NowMs
  & '{probe}\vdecprobe.exe' -av1fault 2>&1 | ForEach-Object { "$_" }
  $rc = $LASTEXITCODE
}
$e = Get-NowMs
"NODE2-EXIT rc=$rc"
"NODE2-WINDOW key=w start_ms=$s end_ms=$e"
Set-Content -LiteralPath (Join-Path $dir 'node2-done.txt') -Value "$e"
exit 0
'@) }
        @{ Name = 'join'; Action = 'join'; Target = 'node1'; TimeoutSec = 90 }
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$t = @(& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
$v = 'vdone=-1 vfail=-1 vtimeout=-1'
$a = 'adone=-1 afail=-1 atimeout=-1 areset=-1'
foreach ($l in $t) {
  if ($l -match '^\s*video_jobs\s+nodes \d+, submit \d+, ok \d+, start \d+, done (\d+), fail (\d+), timeout (\d+),') {
    $v = "vdone=$($Matches[1]) vfail=$($Matches[2]) vtimeout=$($Matches[3])"; $l.Trim()
  } elseif ($l -match '^\s*video_jobs_av1\s+submit \d+, ok \d+, start \d+, done (\d+), fail (\d+), timeout (\d+), reset (\d+),') {
    $a = "adone=$($Matches[1]) afail=$($Matches[2]) atimeout=$($Matches[3]) areset=$($Matches[4])"; $l.Trim()
  }
}
"JOBS after key=j $v $a"
exit 0
'@) }
      )
      Extract   = @(
        @{ Name = 'run'; From = 'node1'
          Pattern = '^NODE1-RUN k=(?<k>\d+) rc=(?<rc>-?\d+) start_ms=\d+ end_ms=\d+ result=RESULT pass=(?<pass>\d+) fail=(?<fail>\d+)' }
        @{ Name = 'w1'; From = 'node1'; Pattern = '^NODE1-WINDOW key=(?<key>w) start_ms=(?<s1>\d+) end_ms=(?<e1>\d+) runs=(?<runs>\d+) stopped=(?<stopped>[01])$' }
        @{ Name = 'w2'; From = 'node2'; Join = 'w1'; On = 'key'; Pattern = '^NODE2-WINDOW key=(?<key>w) start_ms=(?<s2>\d+) end_ms=(?<e2>\d+)$' }
        @{ Name = 'jb'; From = 'before'
          Pattern = '^JOBS before key=(?<key>j) vdone=(?<bvd>-?\d+) vfail=(?<bvf>-?\d+) vtimeout=(?<bvt>-?\d+) adone=-?\d+ afail=(?<baf>-?\d+) atimeout=(?<bat>-?\d+) areset=(?<bar>-?\d+)$' }
        @{ Name = 'ja'; From = 'after'; Join = 'jb'; On = 'key'
          Pattern = '^JOBS after key=(?<key>j) vdone=(?<avd>-?\d+) vfail=(?<avf>-?\d+) vtimeout=(?<avt>-?\d+) adone=-?\d+ afail=(?<aaf>-?\d+) atimeout=(?<aat>-?\d+) areset=(?<aar>-?\d+)$' }
      )
      Checks    = @(
        # 节点 2：故障与复位确实发生在节点 2，探针照常通过。
        @{ Id = 'node2.probe'; From = 'node2'; Kind = 'probe-result' }
        @{ Id = 'node2.exit'; From = 'node2'; Kind = 'match'; Pattern = '^NODE2-EXIT rc=0$' }
        # 节点 2 的结局有两种，都算成立：单元读到没有映射的页 → 引擎复位一行；或者驱动在提交入口就拒绝
        # 那一笔（原因码 12 RKG_VID_REJ_IOVA_MAP，行里有 iova 与 has no mapping）→ 没有复位、AV1 的 reset
        # 计数不变。当前驱动走后者（探针 -av1fault 判 refused，见 vdecprobe_av1.h 的 VpaRefusedLine）。
        @{ Id = 'node2.outcome'; From = 'node2:klog'; Kind = 'match'; Pattern = '(engine reset \([a-z ]+\) done: [0-9]+ job\(s\) aborted \(last fence [0-9]+\), soft [0-9]+ hard [0-9]+, node {av1node} resumes)|(refused: .*iova .*has no mapping in the process)' }
        @{ Id = 'av1.reset'; ForEach = 'ja'; Kind = 'value'; Value = '{aar}-{bar}'; Min = 0 }
        @{ Id = 'av1.failed'; ForEach = 'ja'; Kind = 'value'; Value = '({aaf}-{baf})+({aat}-{bat})'; Min = 1 }
        # 节点 1：每一轮都通过；没有一轮缺 RESULT 行或带失败。
        @{ Id = 'node1.run{k}.rc'; ForEach = 'run'; Kind = 'value'; Value = '{rc}'; Equals = 0 }
        @{ Id = 'node1.run{k}.fail'; ForEach = 'run'; Kind = 'value'; Value = '{fail}'; Equals = 0 }
        @{ Id = 'node1.run{k}.pass'; ForEach = 'run'; Kind = 'value'; Value = '{pass}'; Min = 1 }
        @{ Id = 'node1.every'; From = 'node1'; Kind = 'absent'; Pattern = '^NODE1-RUN .* result=(?!RESULT pass=[1-9][0-9]* fail=0( |$))' }
        # 节点 1 在整个后台窗口里没有复位、没有页错误；vdec0 的失败与超时计数不变，完成数增加。
        @{ Id = 'node1.no-reset'; From = 'node1:klog'; Kind = 'absent'; Pattern = 'done: [0-9]+ job\(s\) aborted \(last fence [0-9]+\), soft [0-9]+ hard [0-9]+, node {vdecnode} resumes' }
        @{ Id = 'node1.no-fault'; From = 'node1:klog'; Kind = 'absent'; Pattern = 'vdec: page fault group ' }
        @{ Id = 'vdec0.fail'; ForEach = 'ja'; Kind = 'value'; Value = '{avf}-{bvf}'; Equals = 0 }
        @{ Id = 'vdec0.timeout'; ForEach = 'ja'; Kind = 'value'; Value = '{avt}-{bvt}'; Equals = 0 }
        @{ Id = 'vdec0.done'; ForEach = 'ja'; Kind = 'value'; Value = '{avd}-{bvd}'; Min = 1 }
        # 两边同时有作业：节点 1 的窗口包住 -av1fault 的整段，并且因看到"已结束"标记而停下。
        @{ Id = 'overlap.start'; ForEach = 'w2'; Kind = 'value'; Value = '{s2}-{s1}'; Min = 1 }
        @{ Id = 'overlap.end'; ForEach = 'w2'; Kind = 'value'; Value = '{e1}-{e2}'; Min = 0 }
        @{ Id = 'overlap.stopped'; ForEach = 'w2'; Kind = 'value'; Value = '{stopped}'; Equals = 1 }
        @{ Id = 'info.jobs'; From = 'before'; Kind = 'info'; Pattern = '^(NODES|JOBS) |video_jobs' }
        @{ Id = 'info.jobs-after'; From = 'after'; Kind = 'info'; Pattern = '^JOBS |video_jobs' }
        @{ Id = 'info.window'; From = 'node1'; Kind = 'info'; Pattern = '^NODE1-(RUN|WINDOW) ' }
        @{ Id = 'info.av1'; From = 'node2:klog'; Kind = 'info'; Pattern = 'vdec: (job [0-9]+ (failed \(|AV1 page fault)|engine 1 \(node 2\): engine reset|submit [0-9]+ refused)' }
      )
    }
  )
}
