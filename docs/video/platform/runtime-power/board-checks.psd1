# 视频单元运行时电源的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板验证"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-PLAT-RTPM'
  Title   = 'Video runtime power: default mode 2 idles to F1, wakes to F0 on job arrival, and returns to F1 cleanly'
  Minutes = 2
  # 仅离屏运行 vdecprobe 与 gpudiag state，不出画面。
  Visible = 'none'
  Paths   = @('driver/video_rtpm_calc.h', 'driver/rtpm_common.h', 'driver/video_rtpm.c', 'driver/rtpm_hub.c')
  Slices  = @(
    # default-on：从缺省状态验证（不写开关、不重启 GPU 设备）。
    # 前提（Preflight）：GPU 设备正常，Parameters\VideoRtpm 为缺省（absent 或 2），Parameters\VideoEnable 为缺省（absent 或 1）。
    # 1. 空闲 2 s（远大于 RKG_VID_RTPM_IDLE_MS = 100 ms 加下电链 <100 ms），经子进程读 gpudiag state，
    #    核对 video_rtpm 头为 mode 2、idle_ms 100，动态取节点 1（VDPU381）对应组件为 F1 并记下初始 to_f1 / to_f0 / fail。
    # 2. 运行 vdecprobe.exe -h264（离线解码触发 F1 -> F0 唤醒），核对 RESULT fail=0 exit=0。
    # 3. 再空闲 2 s 后重读 gpudiag state，按本次读数推出期望：组件回到 F1，to_f0 与 to_f1 各自严格增加，fail 未增加，
    #    内核日志记录 F1 -> F0: ok 与 F0 -> F1: ok，且无 E 行、页错误或超时恢复。
    @{
      Name      = 'default-on'
      Seconds   = 120
      Why       = 'Two 2 s fixed idle waits past RKG_VID_RTPM_IDLE_MS (100 ms) plus power-off chain (<100 ms), two gpudiag state reads (~9 s each, measured on 30.26.1210.1245), one vdecprobe -h264 run (~15 s), and step kernel log capture (~10 s); estimated ~50 s, budget 120 s (~2.4x).'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoRtpm='' + (Read-Sw $p ''VideoRtpm''); ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'rtpm.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRtpm=' }
          @{ Id = 'rtpm.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRtpm=(?!(absent|2)$)' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'cycle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
function Read-VidRtpm([string]$tag) {
  $t = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
  $o = [ordered]@{ Mode = -1; Comps = -1; IdleMs = -1; Comp = -1; F = -1; ToF1 = -1; ToF0 = -1; Arrived = -1; Fail = -1; UpUs = -1; MaxUpUs = -1 }
  foreach ($l in $t) {
    if ($l -match '^\s*video_rtpm\s+mode (\d+) comps (\d+) pm \d+ idle_ms (\d+)') {
      $o.Mode = [int]$Matches[1]; $o.Comps = [int]$Matches[2]; $o.IdleMs = [int]$Matches[3]
      'RTPM-HEAD ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
    if ($l -match '^\s*video_rtpm\s+comp (\d+) node 1 F(\d+) to_f1 (\d+) to_f0 (\d+) refused \d+ arrived (\d+) fail (\d+) down_us \d+ up_us (\d+) max_up_us (\d+)') {
      $o.Comp = [int]$Matches[1]; $o.F = [int]$Matches[2]; $o.ToF1 = [int64]$Matches[3]; $o.ToF0 = [int64]$Matches[4]
      $o.Arrived = [int64]$Matches[5]; $o.Fail = [int64]$Matches[6]; $o.UpUs = [int64]$Matches[7]; $o.MaxUpUs = [int64]$Matches[8]
      'RTPM-COMP ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
  }
  $o
}
Start-Sleep -Seconds 2
$a = Read-VidRtpm 'before'
"RTPM-BEFORE mode=$($a.Mode) comps=$($a.Comps) idle_ms=$($a.IdleMs) comp=$($a.Comp) f=$($a.F) to_f1=$($a.ToF1) to_f0=$($a.ToF0) arrived=$($a.Arrived) fail=$($a.Fail)"
$pOut = @(& '{probe}\vdecprobe.exe' -h264 2>&1 | ForEach-Object { "$_" })
$pRc = $LASTEXITCODE
$resLine = ($pOut | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $resLine) { $resLine = 'none' }
"VDEC-EXIT rc=$pRc"
$resLine
Start-Sleep -Seconds 2
$b = Read-VidRtpm 'after'
"RTPM-AFTER mode=$($b.Mode) comps=$($b.Comps) idle_ms=$($b.IdleMs) comp=$($b.Comp) f=$($b.F) to_f1=$($b.ToF1) to_f0=$($b.ToF0) arrived=$($b.Arrived) fail=$($b.Fail) up_us=$($b.UpUs) max_up_us=$($b.MaxUpUs)"
$probeOk = ($pRc -eq 0) -and ($resLine -match '^RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)')
$ok = ($a.Mode -eq 2) -and ($a.IdleMs -eq 100) -and ($a.Comp -ge 1) -and ($a.F -eq 1) -and ($b.F -eq 1) -and ($b.ToF0 -gt $a.ToF0) -and ($b.ToF1 -gt $a.ToF1) -and ($b.Fail -eq $a.Fail) -and $probeOk
"RTPM-DELTA f_before=F$($a.F) f_after=F$($b.F) to_f0=$($a.ToF0)->$($b.ToF0) to_f1=$($a.ToF1)->$($b.ToF1) arrived=$($a.Arrived)->$($b.Arrived) fail=$($a.Fail)->$($b.Fail) probe_ok=$([int]$probeOk) ok=$([int]$ok)"
'@) }
      )
      Checks    = @(
        @{ Id = 'mode'; From = 'cycle'; Kind = 'match'; Pattern = '^RTPM-BEFORE mode=2 comps=([2-9]|[1-9]\d+) idle_ms=100 ' }
        @{ Id = 'before.f1'; From = 'cycle'; Kind = 'match'; Pattern = '^RTPM-BEFORE .* f=1 ' }
        @{ Id = 'probe'; From = 'cycle'; Kind = 'probe-result' }
        @{ Id = 'delta'; From = 'cycle'; Kind = 'match'; Pattern = '^RTPM-DELTA f_before=F1 f_after=F1 .* probe_ok=1 ok=1$' }
        @{ Id = 'klog.clean'; From = 'cycle:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.head'; From = 'cycle'; Kind = 'info'; Pattern = '^RTPM-(HEAD|COMP|DELTA) ' }
        @{ Id = 'info.switch'; From = 'cycle:klog'; Kind = 'info'; Pattern = 'video: rtpm: component [1-9]\d* \(node 1 VDPU381\) F[01] -> F[01]: ' }
      )
    }
    # jpege-idle：VEPU121 四个 JPEG 编码核各是一个节点、一个组件，从缺省状态验证（不写开关、不重启 GPU 设备）。
    # 前提（Preflight）：GPU 设备正常，Parameters\VideoRtpm 为缺省（absent 或 2），Parameters\VideoJpege 为缺省
    # （absent 或 1，驱动按需上电）；VideoJpegeCores 只记读数（缺省 0xF，四个核都选）。
    # cycle 一步只收读数、不在步骤里判：
    #   1. 空闲 2 s（远大于 RKG_VID_RTPM_IDLE_MS = 100 ms 加下电链 <100 ms）后经子进程读 gpudiag state，
    #      每个组件写一行 RTPM-COMP before（组件序、节点序、F 状态、to_f1、to_f0、fail），video_jobs_inflight 一行里
    #      每个 vepu121-<n> 与 vdpu121 写一行 UNIT-NODE before（单元与节点序）。
    #   2. 运行 vencprobe.exe -jpege：它在找到的第一个核上编 98 个用例，INFO jpege 一行写出用的节点序与核号。
    #   3. 再空闲 2 s 后同样读一次，写 RTPM-COMP after 与 UNIT-NODE after。
    # 期望值由读数推出：节点序取自第二次读数的 video_jobs_inflight（核上电过之后一定报出节点），每个选中的核的组件
    # 两次都在 F1、fail 不增加；vencprobe 用的那个核（按它的节点序找组件）to_f0 与 to_f1 都增加：作业到达时从 F1
    # 唤醒回 F0，结束后空闲回到 F1。VDPU121 报出节点时同样两次都在 F1。核数不写死：按 VideoJpegeCores 选中几个核就有
    # 几行 UNIT-NODE。-jpege 有一项按设计让作业因输出容量不够而失败，内核日志只判没有 E 级的 video 行（上下电失败
    # 写这种行），不判 klog-clean。
    @{
      Name      = 'jpege-idle'
      Minutes   = 2
      Seconds   = 90
      Why       = 'Not measured on the board yet. The same cycle in default-on (two 2 s fixed idle waits past RKG_VID_RTPM_IDLE_MS = 100 ms plus the power-off chain, two gpudiag state reads, one vdecprobe -h264 and the kernel log of the step) measured 24.2 s on the board; here vdecprobe -h264 is replaced by vencprobe -jpege, 98 cases plus 3 group items on one VEPU121 core, estimated at up to 60 s, so about 30 to 85 s in total, budget 90 s.'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoRtpm='' + (Read-Sw $p ''VideoRtpm''); ''SWITCH VideoJpege='' + (Read-Sw $p ''VideoJpege''); ''SWITCH VideoJpegeCores='' + (Read-Sw $p ''VideoJpegeCores'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'rtpm.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRtpm=' }
          @{ Id = 'rtpm.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRtpm=(?!(absent|2)$)' }
          @{ Id = 'jpege.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoJpege=' }
          @{ Id = 'jpege.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoJpege=(?!(absent|1)$)' }
          @{ Id = 'jpege.cores'; From = 'switches'; Kind = 'info'; Pattern = '^SWITCH VideoJpegeCores=' }
        )
      }
      Steps     = @(
        @{ Name = 'cycle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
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
$out = @(& '{probe}\vencprobe.exe' -jpege 2>&1 | ForEach-Object { "$_" })
$rc = $LASTEXITCODE
$out
'VENC-EXIT rc=' + $rc
Start-Sleep -Seconds 2
Write-VidState 'after'
'@) }
      )
      Extract   = @(
        # 两次读数按节点序接起来：after 的每个组件带上 before 的读数，单元与 vencprobe 用的核再按节点序接上组件。
        @{ Name = 'cb'; From = 'cycle'; Pattern = '^RTPM-COMP before comp=(?<comp>\d+) node=(?<node>\d+) f=(?<bf>\d+) to_f1=(?<btf1>\d+) to_f0=(?<btf0>\d+) fail=(?<bfail>\d+)$' }
        @{ Name = 'ca'; From = 'cycle'; Join = 'cb'; On = 'node'
          Pattern = '^RTPM-COMP after comp=(?<acomp>\d+) node=(?<node>\d+) f=(?<af>\d+) to_f1=(?<atf1>\d+) to_f0=(?<atf0>\d+) fail=(?<afail>\d+)$' }
        @{ Name = 'jpe'; From = 'cycle'; Join = 'ca'; On = 'node'; Pattern = '^UNIT-NODE after (?<unit>vepu121-[0-3]) node=(?<node>\d+)$' }
        @{ Name = 'leg'; From = 'cycle'; Join = 'ca'; On = 'node'; Min = 0; Pattern = '^UNIT-NODE after (?<unit>vdpu121) node=(?<node>\d+)$' }
        @{ Name = 'used'; From = 'cycle'; Join = 'ca'; On = 'node'
          Pattern = '^INFO +jpege: [0-9]+ core\(s\) found; the cases run on node (?<node>[0-9]+) "[^"]*" \(core (?<core>[0-9])\)$' }
      )
      Checks    = @(
        @{ Id = 'mode'; From = 'cycle'; Kind = 'match'; Pattern = '^RTPM-HEAD before mode=2 comps=[1-9][0-9]* idle_ms=100$' }
        # vencprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>；VENC-EXIT 是它的进程退出码。
        @{ Id = 'probe'; From = 'cycle'; Kind = 'probe-result' }
        @{ Id = 'probe.exit'; From = 'cycle'; Kind = 'match'; Pattern = '^VENC-EXIT rc=0$' }
        @{ Id = 'jpe.{unit}.f1-before'; ForEach = 'jpe'; Kind = 'value'; Value = '{bf}'; Equals = 1 }
        @{ Id = 'jpe.{unit}.f1-after'; ForEach = 'jpe'; Kind = 'value'; Value = '{af}'; Equals = 1 }
        @{ Id = 'jpe.{unit}.fail'; ForEach = 'jpe'; Kind = 'value'; Value = '{afail}-{bfail}'; Equals = 0 }
        @{ Id = 'leg.f1-before'; ForEach = 'leg'; Kind = 'value'; Value = '{bf}'; Equals = 1 }
        @{ Id = 'leg.f1-after'; ForEach = 'leg'; Kind = 'value'; Value = '{af}'; Equals = 1 }
        @{ Id = 'used.core{core}.to_f0'; ForEach = 'used'; Kind = 'value'; Value = '{atf0}-{btf0}'; Min = 1 }
        @{ Id = 'used.core{core}.to_f1'; ForEach = 'used'; Kind = 'value'; Value = '{atf1}-{btf1}'; Min = 1 }
        @{ Id = 'klog.err'; From = 'cycle:klog'; Kind = 'absent'; Pattern = '\] E video' }
        @{ Id = 'info.state'; From = 'cycle'; Kind = 'info'; Pattern = '^(RTPM-HEAD|RTPM-COMP|UNIT-NODE) ' }
        @{ Id = 'info.used'; From = 'cycle'; Kind = 'info'; Pattern = '^INFO +jpege: [0-9]+ core\(s\) found' }
        @{ Id = 'info.switch'; From = 'cycle:klog'; Kind = 'info'; Pattern = 'video: rtpm: component [0-9]+ \(node [0-9]+ \S+\) F[01] -> F[01]: ' }
      )
    }
    # rga3-idle：RGA3 的两个核同在一个节点、一个组件里，从缺省状态验证（不写开关、不重启 GPU 设备）。
    # 前提（Preflight）：GPU 设备正常，Parameters\VideoRtpm 为缺省（absent 或 2），VideoEnable 与 VideoRga 为缺省
    # （absent 或 1，驱动按需上电），VideoRgaCores 为缺省（absent 或 3，两个核都选：下电顺序一条要两个核）。
    # cycle 一步与 jpege-idle 相同，只把探针换成 vdecprobe.exe -rga3（copy 与 dual 两项），INFO rga3 一行写出它用的节点序。
    # 期望值由读数推出：video_jobs_inflight 的 rga3-0、rga3-1 两项是同一个节点，这个组件两次都在 F1、fail 不增加；
    # vdecprobe 用的节点的组件 to_f0 与 to_f1 都增加。节点下电时从第二个引擎起依次关（driver/video_rtpm.c 的节点下电），
    # 内核日志里核 1 的 power-off chain done 一行在核 0 的之前。
    # 探针自己的判据（Rg1Start 与 RgMcPairStart 的增量都非 0）报 FAIL 时，核 1 有没有启动分不清是驱动没把核 1
    # 放进可用集合、还是两笔作业之间主引擎已经空闲（没有可分的排队作业）：driver/vid_mcore.c 的 vidMcDispatchLog 在
    # 每个两引擎节点的前 8 次提交各写一行 `vdec: node <n> dispatch <k>: master engine ... second engine ... ->
    # node engine <0|1> (<原因档>; ...)`，两句话靠它的深度与可用性分（主机单测 VID-ENG-MCORE 的 "pick why"
    # 与 "board rga3 dual" 用例按同一档核对）。这一行是 INFO，不参与判定。
    @{
      Name      = 'rga3-idle'
      Seconds   = 60
      Why       = 'Two 2 s fixed idle waits past RKG_VID_RTPM_IDLE_MS (100 ms) plus the power-off chain of both RGA3 cores are the subject under test. Not measured on the board yet: the same cycle in default-on with vdecprobe -h264 measured 24.2 s on the board, and vdecprobe -rga3 (two copy items) is of the same size, so budget 60 s.'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoRtpm='' + (Read-Sw $p ''VideoRtpm''); ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoRga='' + (Read-Sw $p ''VideoRga''); ''SWITCH VideoRgaCores='' + (Read-Sw $p ''VideoRgaCores'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'rtpm.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRtpm=' }
          @{ Id = 'rtpm.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRtpm=(?!(absent|2)$)' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'rga.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRga=' }
          @{ Id = 'rga.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRga=(?!(absent|1)$)' }
          @{ Id = 'rgacores.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRgaCores=' }
          @{ Id = 'rgacores.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRgaCores=(?!(absent|3)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'cycle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
function Write-VidState([string]$tag) {
  $t = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
  foreach ($l in $t) {
    if ($l -match '^\s*video_rtpm\s+mode (\d+) comps (\d+) pm \d+ idle_ms (\d+)') {
      'RTPM-HEAD ' + $tag + ' mode=' + $Matches[1] + ' comps=' + $Matches[2] + ' idle_ms=' + $Matches[3]
    } elseif ($l -match '^\s*video_rtpm\s+comp (\d+) node (\d+) F(\d+) to_f1 (\d+) to_f0 (\d+) refused \d+ arrived \d+ fail (\d+) ') {
      'RTPM-COMP ' + $tag + ' comp=' + $Matches[1] + ' node=' + $Matches[2] + ' f=' + $Matches[3] + ' to_f1=' + $Matches[4] + ' to_f0=' + $Matches[5] + ' fail=' + $Matches[6]
    } elseif ($l -match '^\s*video_jobs_inflight\s') {
      foreach ($m in [regex]::Matches($l, '\b(rga3-[01]) node (\d+)')) { 'UNIT-NODE ' + $tag + ' ' + $m.Groups[1].Value + ' node=' + $m.Groups[2].Value }
    }
  }
}
Start-Sleep -Seconds 2
Write-VidState 'before'
$out = @(& '{probe}\vdecprobe.exe' -rga3 2>&1 | ForEach-Object { "$_" })
$rc = $LASTEXITCODE
$out
'VDEC-EXIT rc=' + $rc
Start-Sleep -Seconds 2
Write-VidState 'after'
'@) }
      )
      Extract   = @(
        @{ Name = 'cb'; From = 'cycle'; Pattern = '^RTPM-COMP before comp=(?<comp>\d+) node=(?<node>\d+) f=(?<bf>\d+) to_f1=(?<btf1>\d+) to_f0=(?<btf0>\d+) fail=(?<bfail>\d+)$' }
        @{ Name = 'ca'; From = 'cycle'; Join = 'cb'; On = 'node'
          Pattern = '^RTPM-COMP after comp=(?<acomp>\d+) node=(?<node>\d+) f=(?<af>\d+) to_f1=(?<atf1>\d+) to_f0=(?<atf0>\d+) fail=(?<afail>\d+)$' }
        @{ Name = 'rga'; From = 'cycle'; Join = 'ca'; On = 'node'; Pattern = '^UNIT-NODE after (?<unit>rga3-[01]) node=(?<node>\d+)$' }
        @{ Name = 'used'; From = 'cycle'; Join = 'ca'; On = 'node'; Pattern = '^INFO +rga3: node (?<node>[0-9]+), unit [0-9]+ context 0x' }
      )
      Checks    = @(
        @{ Id = 'mode'; From = 'cycle'; Kind = 'match'; Pattern = '^RTPM-HEAD before mode=2 comps=[1-9][0-9]* idle_ms=100$' }
        # vdecprobe -rga3 的 RESULT 行是 RESULT pass=<n> fail=<n> skip=<n> exit=<n>；VDEC-EXIT 是它的进程退出码。
        @{ Id = 'probe'; From = 'cycle'; Kind = 'probe-result' }
        @{ Id = 'probe.exit'; From = 'cycle'; Kind = 'match'; Pattern = '^VDEC-EXIT rc=0$' }
        @{ Id = 'rga.{unit}.f1-before'; ForEach = 'rga'; Kind = 'value'; Value = '{bf}'; Equals = 1 }
        @{ Id = 'rga.{unit}.f1-after'; ForEach = 'rga'; Kind = 'value'; Value = '{af}'; Equals = 1 }
        @{ Id = 'rga.{unit}.fail'; ForEach = 'rga'; Kind = 'value'; Value = '{afail}-{bfail}'; Equals = 0 }
        @{ Id = 'used.node{node}.to_f0'; ForEach = 'used'; Kind = 'value'; Value = '{atf0}-{btf0}'; Min = 1 }
        @{ Id = 'used.node{node}.to_f1'; ForEach = 'used'; Kind = 'value'; Value = '{atf1}-{btf1}'; Min = 1 }
        @{ Id = 'klog.down-order'; From = 'cycle:klog'; Kind = 'order'
          Before = 'video: rga1 power-off chain done'; After = 'video: rga0 power-off chain done' }
        @{ Id = 'klog.err'; From = 'cycle:klog'; Kind = 'absent'; Pattern = '\] E video' }
        @{ Id = 'info.state'; From = 'cycle'; Kind = 'info'; Pattern = '^(RTPM-HEAD|RTPM-COMP|UNIT-NODE) ' }
        @{ Id = 'info.used'; From = 'cycle'; Kind = 'info'; Pattern = '^INFO +rga3: node ' }
        @{ Id = 'info.chain'; From = 'cycle:klog'; Kind = 'info'; Pattern = 'video: rga[01] power-(on|off) chain done' }
        @{ Id = 'info.switch'; From = 'cycle:klog'; Kind = 'info'; Pattern = 'video: rtpm: component [0-9]+ \(node [0-9]+ \S+\) F[01] -> F[01]: ' }
        @{ Id = 'info.dispatch'; From = 'cycle:klog'; Kind = 'info'; Pattern = 'vdec: node [0-9]+ dispatch [0-9]+: master engine ' }
      )
    }
  )
}
