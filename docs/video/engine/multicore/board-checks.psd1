# 多核调度的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板判据"一节；本文件写第 3 条在驱动自管的运行时电源下的一组。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENG-MCORE'
  Title   = 'Video multicore: the second decode core takes jobs after the decode node wakes from the driver-managed idle power-down'
  Minutes = 6
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  Paths   = @('driver/video_mcore_calc.h', 'driver/vdec.c', 'driver/vid_mcore.c', 'driver/video_rtpm.c', 'driver/video_calc.h', 'driver/video_node_calc.h', 'driver/video_rst_calc.h', 'driver/vid_ids.h', 'mesa/tests/vdecprobe/')
  Slices  = @(
    # rtpm-pair：VideoEnable、VideoDec1（缺省 1）与 VideoRtpm（缺省 2，驱动自管按需上下电）均已随驱动缺省开启
    # （INF 写入缺省值，缺项同样按缺省生效），本切片不再写任何 Switches 也不重启 GPU 设备，改由 Preflight 核对
    # VideoEnable/VideoDec1 为 absent 或 1、VideoRtpm 为 absent 或 2。
    # 修复之前的现场：两核解码 6 轮里有 4 轮第二个解码核没有接到作业，VideoRtpm 关着时全部通过。原因是分派把
    # 运行时电源关着或正在上电的引擎也计入可接作业；修法是节点上电先保留全部引擎、全部上电并回到 F0 后一起放开。
    # 一步做三轮：每轮先空闲 3 s，让解码节点在空闲计时器到期后关闭；读一次 gpudiag state；同时起 vdecprobe -vp9 -load 20
    # 与 -h264、-hevc 三个进程（持续负载加两个核对进程，第 3 条的做法），三个都结束后再读一次。每轮一行 MCROUND：
    # 前后两次读数的 pair_start（两核同时开始的次数）、节点 1 组件的 to_f0（回到 F0 的次数）与三个进程的 RESULT 行；
    # 三项都成立该轮记 ok=1：pair_start 增加（第二个核接到了与主核同时运行的作业）、to_f0 增加（这一轮确实从关闭的节点
    # 唤醒）、三个 RESULT 都是 fail=0 exit=0。末行 MCROUNDS ok=<n> of 3。
    # gpudiag state 的键值行前有两格缩进（"  video_rtpm        comp 1 node 1 F1 …"），取读数的正则都允许行首空白。
    # 硬件调度（Parameters\HwSch，INF 缺省 1）下视频节点照报、走驱动的软件调度并按需上电，不列为前提。
    @{
      Name      = 'rtpm-pair'
      Seconds   = 300
      Why       = 'Three rounds each wait 3 s idle past RKG_VID_RTPM_IDLE_MS (100 ms), run a 20 s -vp9 -load with -h264 and -hevc probes, and take two gpudiag state reads plus the step kernel log; measured 240.4 s on 30.0.1208.135, 249.0 s on 30.26.1210.1154 and 251.7 s on 30.26.1210.1245; budget 300 s. VideoRtpm (default 2), VideoDec1 and VideoEnable (default 1) are checked by Preflight with no Switches or GPU restart.'
      # 前提（Preflight）：VideoEnable、VideoDec1 按驱动缺省为 1，VideoRtpm 按驱动缺省为 2，先读这三项与 GPU 设备状态，不符判 INVALID。
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoDec1='' + (Read-Sw $p ''VideoDec1''); ''SWITCH VideoRtpm='' + (Read-Sw $p ''VideoRtpm'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'vdec1.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDec1=' }
          @{ Id = 'vdec1.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDec1=(?!(absent|1)$)' }
          @{ Id = 'rtpm.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRtpm=' }
          @{ Id = 'rtpm.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRtpm=(?!(absent|2)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'rounds'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
# 包目录按当次安装取（{pkg} 换成事实 package.dir）。包里没有这一片要用的两个程序时写一行 MCERR 就结束，不静默读成 -1：
# 这一片曾按上一批包的脚本跑过三轮，gpudiag 与 vdecprobe 都不在，三轮读数全是 -1。
foreach ($need in 'gpudiag.ps1', 'vdecprobe.exe') {
  if (-not (Test-Path -LiteralPath (Join-Path $pkg $need))) { 'MCERR ' + (Join-Path $pkg $need) + ' is not in the package'; exit 3 }
}
$dir = 'C:\rock5t\tmp\vmcore'
$null = New-Item -ItemType Directory -Force $dir
Stop-Process -Name vdecprobe -Force -ErrorAction SilentlyContinue
function Read-Mc([string]$tag) {
  $t = @(& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
  $o = [ordered]@{ Pair = -1; ToF0 = -1 }
  foreach ($l in $t) {
    if ($l -match 'dec node \d+: node_inflight_max \d+, pair_start (\d+)') { $o.Pair = [int64]$Matches[1] }
    if ($l -match '^\s*video_rtpm\s+comp \d+ node 1 F\d+ to_f1 \d+ to_f0 (\d+)') { $o.ToF0 = [int64]$Matches[1] }
    if ($l -match '^\s*(video_rtpm|video_mcore|video_jobs_inflight)\b') { 'MCINFO ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ') }
  }
  $script:Mc = $o
}
$good = 0
for ($r = 1; $r -le 3; $r++) {
  Start-Sleep -Seconds 3
  Read-Mc "r$r-before"; $a = $script:Mc
  $runs = @(
    @{ N = 'vp9'; A = @('-vp9', '-load', '20') }
    @{ N = 'h264'; A = @('-h264') }
    @{ N = 'hevc'; A = @('-hevc') }
  )
  $ps = @()
  foreach ($x in $runs) {
    $out = Join-Path $dir ($x.N + '-' + $r + '.txt')
    $ps += Start-Process -FilePath '{probe}\vdecprobe.exe' -ArgumentList $x.A -RedirectStandardOutput $out -RedirectStandardError ($out + '.err') -NoNewWindow -PassThru
    Start-Sleep -Milliseconds 300
  }
  $ps | Wait-Process -Timeout 240 -ErrorAction SilentlyContinue
  $ps | Where-Object { -not $_.HasExited } | ForEach-Object { 'MCINFO r' + $r + ' killed a probe that ran past 240 s: pid ' + $_.Id; Stop-Process -Id $_.Id -Force }
  Read-Mc "r$r-after"; $b = $script:Mc
  $res = @(); $allok = $true
  foreach ($x in $runs) {
    $out = Join-Path $dir ($x.N + '-' + $r + '.txt')
    $l = Select-String -LiteralPath $out -Pattern '^RESULT ' -ErrorAction SilentlyContinue | Select-Object -Last 1
    $line = if ($l) { $l.Line.Trim() } else { 'none' }
    if ($line -notmatch '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)') { $allok = $false }
    $res += ($x.N + '=[' + $line + ']')
  }
  $ok = ($b.Pair -gt $a.Pair) -and ($b.ToF0 -gt $a.ToF0) -and $allok
  if ($ok) { $good++ }
  'MCROUND ' + $r + ' pair_start ' + $a.Pair + '->' + $b.Pair + ' to_f0 ' + $a.ToF0 + '->' + $b.ToF0 + ' ' + ($res -join ' ') + ' ok=' + [int]$ok
}
'MCROUNDS ok=' + $good + ' of 3'
'@) }
      )
      Checks   = @(
        # 三轮都成立才 PASS：任一轮第二个核没有与主核同时开始作业、节点没有从关闭中唤醒或探针有失败，都判不通过。
        @{ Id = 'rounds'; From = 'rounds'; Kind = 'match'; Pattern = '^MCROUNDS ok=3 of 3$' }
        # 驱动自管一档进了这一次加载：state 的 video_rtpm 头写 mode 2。
        @{ Id = 'rtpm-mode'; From = 'rounds'; Kind = 'match'; Pattern = '^MCINFO r1-before video_rtpm mode 2 ' }
        @{ Id = 'round-lines'; From = 'rounds'; Kind = 'info'; Pattern = '^MCROUND ' }
        # 包目录里没有 gpudiag.ps1 或 vdecprobe.exe 时步骤以这一行结束（读到 -1 的那种情况改成明确报错）。
        @{ Id = 'pkg-programs'; From = 'rounds'; Kind = 'absent'; Pattern = '^MCERR ' }
        @{ Id = 'state-lines'; From = 'rounds'; Kind = 'info'; Pattern = '^MCINFO ' }
        @{ Id = 'klog'; From = 'rounds:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
