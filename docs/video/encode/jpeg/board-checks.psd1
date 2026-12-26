# JPEG 编码（VEPU121 四核）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“上板核对项”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENC-JPEG'
  Title   = 'VEPU121 JPEG encode on all four cores while VDPU121 decodes MPEG-2: every core and the legacy decoder wake from F1, finish and idle back to F1'
  Minutes = 3
  # 只运行离屏的编码与解码探针并读 gpudiag state，不出画面。
  Visible = 'none'
  # 改动到模块的对应：本模块的写表库（mesa 树的 src\rockchip\venc\）、四核与运行时电源的内核文件与探针的 JPEG 各组。
  Paths   = @(
    'src/rockchip/venc/venc_jpeg.c'
    'src/rockchip/venc/venc_jpeg_hdr.c'
    'driver/video_rtpm.c'
    'driver/video_rtpm_calc.h'
    'driver/rtpm_common.h'
    'mesa/tests/vencprobe/vencprobe_jpege_run.h'
  )
  Slices  = @(
    # quad-rtpm：VEPU121 的运行时电源判据里“四个核的组件进 F1 再回 F0”与“JPEG 编码与 VDPU121 解码同时进行，先结束的一方
    # 进 F1 时另一方仍在执行”两条，从缺省状态验证（驱动自管 VideoRtpm = 2，不写开关、不重启 GPU 设备）。
    # 只用单核的进出 F1 是 VID-PLAT-RTPM:jpege-idle；本片用 vencprobe -jpegemc（四核分段同编与每核各编一张同时在途），
    # 每个找到的核都接到作业。VideoRtpm = 1（报 WDDM 电源组件）在本板上系统不下发 F1（没有 PEP），不在这里判。
    # 前提（Preflight）：GPU 设备正常，Parameters\VideoRtpm 为缺省（absent 或 2），VideoJpege 与 VideoLegacy 为缺省
    # （absent 或 1，按需上电）；VideoJpegeCores 只记读数。
    # cycle 一步只收读数，判定在 Checks：
    #   1. 空闲 2 s（远大于 RKG_VID_RTPM_IDLE_MS = 100 ms 加下电链 <100 ms）后读 gpudiag state：每个组件一行 RTPM-COMP before，
    #      video_jobs_inflight 里每个 vepu121-<n> 与 vdpu121 一行 UNIT-NODE before。
    #   2. 同时起 vencprobe -jpegemc 与 vdecprobe -mpeg2，两个都结束后各写退出码、末行 RESULT（加前缀 JPEGEMC、MPEG2）与
    #      两个进程在途时间的重叠毫秒数（OVERLAP 一行，大于 0 说明两者确实同时运行）。
    #   3. 再空闲 2 s 后同样读一次（after）。
    # 期望值由读数推出：节点序取自第二次读数的 video_jobs_inflight（上电过之后一定报出节点），按节点序接上两次的组件
    # 读数；每个 VEPU121 核与 VDPU121 的组件两次都在 F1，to_f0 与 to_f1 都增加（作业到达时从 F1 唤醒、结束后空闲回 F1），
    # fail 不增加。核数不写死：按 VideoJpegeCores 选中几个核就有几行 UNIT-NODE。两个探针都不注入错误，内核日志判 klog-clean。
    @{
      Name      = 'quad-rtpm'
      Seconds   = 120
      Why       = 'Not measured on the board yet. Two 2 s fixed idle waits past RKG_VID_RTPM_IDLE_MS (100 ms) plus the power-off chains, two gpudiag state reads (about 9 s each on the board), vencprobe -jpegemc (three large images split over the cores, one single-core image, four parallel 1280-wide images) running together with vdecprobe -mpeg2 (four runs; -mpeg2 alone is part of the 16 s legacy direct slice), and the step kernel log; about 60 to 90 s, budget 120 s.'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoRtpm='' + (Read-Sw $p ''VideoRtpm''); ''SWITCH VideoJpege='' + (Read-Sw $p ''VideoJpege''); ''SWITCH VideoLegacy='' + (Read-Sw $p ''VideoLegacy''); ''SWITCH VideoJpegeCores='' + (Read-Sw $p ''VideoJpegeCores'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'rtpm.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRtpm=' }
          @{ Id = 'rtpm.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRtpm=(?!(absent|2)$)' }
          @{ Id = 'jpege.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoJpege=' }
          @{ Id = 'jpege.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoJpege=(?!(absent|1)$)' }
          @{ Id = 'legacy.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoLegacy=' }
          @{ Id = 'legacy.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoLegacy=(?!(absent|1)$)' }
          @{ Id = 'jpege.cores'; From = 'switches'; Kind = 'info'; Pattern = '^SWITCH VideoJpegeCores=' }
        )
      }
      Steps     = @(
        @{ Name = 'cycle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
$dir = 'C:\rock5t\tmp\vquad'
$null = New-Item -ItemType Directory -Force $dir
function Write-VidState([string]$tag) {
  $t = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
  foreach ($l in $t) {
    if ($l -match '^\s*video_rtpm\s+mode (\d+) comps (\d+) pm \d+ idle_ms (\d+)') {
      'RTPM-HEAD ' + $tag + ' mode=' + $Matches[1] + ' comps=' + $Matches[2] + ' idle_ms=' + $Matches[3]
    } elseif ($l -match '^\s*video_rtpm\s+comp (\d+) node (\d+) F(\d+) to_f1 (\d+) to_f0 (\d+) refused \d+ arrived \d+ fail (\d+) ') {
      'RTPM-COMP ' + $tag + ' comp=' + $Matches[1] + ' node=' + $Matches[2] + ' f=' + $Matches[3] + ' to_f1=' + $Matches[4] + ' to_f0=' + $Matches[5] + ' fail=' + $Matches[6]
    } elseif ($l -match '^\s*video_jobs_inflight\s') {
      foreach ($m in [regex]::Matches($l, '\b(vepu121-[0-3]|vdpu121) node (\d+)')) { 'UNIT-NODE ' + $tag + ' ' + $m.Groups[1].Value + ' node=' + $m.Groups[2].Value }
    }
  }
}
Start-Sleep -Seconds 2
Write-VidState 'before'
$enc = Join-Path $dir 'jpegemc.txt'
$dec = Join-Path $dir 'mpeg2.txt'
$pe = Start-Process -FilePath '{probe}\vencprobe.exe' -ArgumentList '-jpegemc' -RedirectStandardOutput $enc -RedirectStandardError ($enc + '.err') -NoNewWindow -PassThru
$pd = Start-Process -FilePath '{probe}\vdecprobe.exe' -ArgumentList '-mpeg2' -RedirectStandardOutput $dec -RedirectStandardError ($dec + '.err') -NoNewWindow -PassThru
$null = $pe.Handle; $null = $pd.Handle
$pe, $pd | Wait-Process -Timeout 240 -ErrorAction SilentlyContinue
foreach ($x in $pe, $pd) { if (-not $x.HasExited) { 'PROBE-KILLED pid ' + $x.Id + ' ran past 240 s'; Stop-Process -Id $x.Id -Force -ErrorAction SilentlyContinue; $null = $x.WaitForExit(10000) } }
foreach ($r in @(@{ T = 'JPEGEMC'; P = $pe; F = $enc }, @{ T = 'MPEG2'; P = $pd; F = $dec })) {
  Get-Content -LiteralPath $r.F -ErrorAction SilentlyContinue | ForEach-Object { $r.T + ' ' + $_ }
  $r.T + '-EXIT rc=' + $r.P.ExitCode
}
$ov = [int](([datetime]::Compare($pe.ExitTime, $pd.ExitTime) -lt 0 ? $pe.ExitTime : $pd.ExitTime) - ([datetime]::Compare($pe.StartTime, $pd.StartTime) -gt 0 ? $pe.StartTime : $pd.StartTime)).TotalMilliseconds
'OVERLAP jpegemc_ms=' + [int]($pe.ExitTime - $pe.StartTime).TotalMilliseconds + ' mpeg2_ms=' + [int]($pd.ExitTime - $pd.StartTime).TotalMilliseconds + ' overlap_ms=' + $ov
Start-Sleep -Seconds 2
Write-VidState 'after'
'@) }
      )
      Extract   = @(
        # 两次读数按节点序接起来：after 的每个组件带上 before 的读数，单元再按节点序接上组件。
        @{ Name = 'cb'; From = 'cycle'; Pattern = '^RTPM-COMP before comp=(?<comp>\d+) node=(?<node>\d+) f=(?<bf>\d+) to_f1=(?<btf1>\d+) to_f0=(?<btf0>\d+) fail=(?<bfail>\d+)$' }
        @{ Name = 'ca'; From = 'cycle'; Join = 'cb'; On = 'node'
          Pattern = '^RTPM-COMP after comp=(?<acomp>\d+) node=(?<node>\d+) f=(?<af>\d+) to_f1=(?<atf1>\d+) to_f0=(?<atf0>\d+) fail=(?<afail>\d+)$' }
        @{ Name = 'jpe'; From = 'cycle'; Join = 'ca'; On = 'node'; Pattern = '^UNIT-NODE after (?<unit>vepu121-[0-3]) node=(?<node>\d+)$' }
        @{ Name = 'leg'; From = 'cycle'; Join = 'ca'; On = 'node'; Pattern = '^UNIT-NODE after (?<unit>vdpu121) node=(?<node>\d+)$' }
      )
      Checks    = @(
        @{ Id = 'mode'; From = 'cycle'; Kind = 'match'; Pattern = '^RTPM-HEAD before mode=2 comps=[1-9][0-9]* idle_ms=100$' }
        # 两个探针的末行 RESULT 与进程退出码；两者在途时间有重叠。
        @{ Id = 'jpegemc.result'; From = 'cycle'; Kind = 'match'; Count = 1; Pattern = '^JPEGEMC RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)' }
        @{ Id = 'jpegemc.exit'; From = 'cycle'; Kind = 'match'; Count = 1; Pattern = '^JPEGEMC-EXIT rc=0$' }
        @{ Id = 'jpegemc.state'; From = 'cycle'; Kind = 'match'; Count = 1; Pattern = '^JPEGEMC TEST jpegemc-state PASS' }
        @{ Id = 'mpeg2.result'; From = 'cycle'; Kind = 'match'; Count = 1; Pattern = '^MPEG2 RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)' }
        @{ Id = 'mpeg2.exit'; From = 'cycle'; Kind = 'match'; Count = 1; Pattern = '^MPEG2-EXIT rc=0$' }
        @{ Id = 'killed'; From = 'cycle'; Kind = 'absent'; Pattern = '^PROBE-KILLED' }
        @{ Id = 'overlap'; From = 'cycle'; Kind = 'match'; Count = 1; Pattern = '^OVERLAP jpegemc_ms=\d+ mpeg2_ms=\d+ overlap_ms=[1-9]\d*$' }
        # 每个选中的 VEPU121 核：两次都在 F1，这一轮从 F1 唤醒（to_f0 增加）又回到 F1（to_f1 增加），fail 不增加。
        @{ Id = 'jpe.{unit}.f1-before'; ForEach = 'jpe'; Kind = 'value'; Value = '{bf}'; Equals = 1 }
        @{ Id = 'jpe.{unit}.f1-after'; ForEach = 'jpe'; Kind = 'value'; Value = '{af}'; Equals = 1 }
        @{ Id = 'jpe.{unit}.to_f0'; ForEach = 'jpe'; Kind = 'value'; Value = '{atf0}-{btf0}'; Min = 1 }
        @{ Id = 'jpe.{unit}.to_f1'; ForEach = 'jpe'; Kind = 'value'; Value = '{atf1}-{btf1}'; Min = 1 }
        @{ Id = 'jpe.{unit}.fail'; ForEach = 'jpe'; Kind = 'value'; Value = '{afail}-{bfail}'; Equals = 0 }
        # VDPU121（MPEG-2 解码）同一判法。
        @{ Id = 'leg.f1-before'; ForEach = 'leg'; Kind = 'value'; Value = '{bf}'; Equals = 1 }
        @{ Id = 'leg.f1-after'; ForEach = 'leg'; Kind = 'value'; Value = '{af}'; Equals = 1 }
        @{ Id = 'leg.to_f0'; ForEach = 'leg'; Kind = 'value'; Value = '{atf0}-{btf0}'; Min = 1 }
        @{ Id = 'leg.to_f1'; ForEach = 'leg'; Kind = 'value'; Value = '{atf1}-{btf1}'; Min = 1 }
        @{ Id = 'leg.fail'; ForEach = 'leg'; Kind = 'value'; Value = '{afail}-{bfail}'; Equals = 0 }
        @{ Id = 'klog'; From = 'cycle:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.state'; From = 'cycle'; Kind = 'info'; Pattern = '^(RTPM-HEAD|RTPM-COMP|UNIT-NODE|OVERLAP) ' }
        @{ Id = 'info.jpegemc'; From = 'cycle'; Kind = 'info'; Pattern = '^JPEGEMC (TEST|INFO +jpegemc)' }
        @{ Id = 'info.switch'; From = 'cycle:klog'; Kind = 'info'; Pattern = 'video: rtpm: component [0-9]+ \(node [0-9]+ \S+\) F[01] -> F[01]: ' }
      )
    }
  )
}
