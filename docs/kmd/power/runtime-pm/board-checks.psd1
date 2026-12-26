# 整个 GPU（组件 0）运行时电源的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板判据"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-PWR-RTPM'
  Title   = 'GPU runtime power (mode 2): idle F1 warm power-off, job arrival F0 warm resume, idlegap cycles, and compute regression'
  Minutes = 12
  # 全部离屏：只运行 gpudiag state、d3d12probe -compute 与 kmtsmoke -idlegap，不开窗口。
  Visible = 'none'
  Paths   = @('driver/gpu_rtpm_calc.h', 'driver/rtpm_common.h', 'driver/gpu_rtpm.c', 'driver/rtpm_hub.c')
  Slices  = @(
    # default-on：GpuRtpm 暂不翻转缺省（仍为 0，此前没有通过的开发板读数）。
    # 本切片通过 Switches 设 GpuRtpm = 2 并重启 GPU 设备，先在开发板上采集读数：
    #   1. boot：核对当前开机内核日志的 gpu rtpm: start: mode 2 行与 gpudiag state 的 gpu_rtpm 2 头及 comp 0 行。
    #   2. cycle：先跑一次 d3d12probe -compute 记基线 → 空闲 3 s（大于 200 ms 空闲时长加 64.1 ms 温断电）读 gpudiag state
    #      确认组件 0 进 F1 → 跑 kmtsmoke-arm64 -idlegap 600 -rounds 10（10 轮空闲断电与提交唤醒）→ 再跑 d3d12probe -compute
    #      核对末行与基线相同 → 再空闲 3 s 重读 gpudiag state 确认组件 0 回到 F1、to_f1 与 to_f0 各增加不少于 9、fail 不变、
    #      max_up_us <= 311000（组件 0 声明的 F1 TransitionLatency），且内核日志有 F0->F1 (idle)、F1->F0 (submit/ref) 与
    #      resumed for the runtime power on，无 E 行、页错误与超时恢复。
    @{
      Name     = 'default-on'
      Seconds  = 180
      Why      = 'subject under test: GpuRtpm stays default 0 because no passing board readings exist yet, so this slice sets GpuRtpm = 2 with a GPU device restart to collect board readings for idle F1 warm power-off and job-arrival F0 warm resume; two d3d12probe -compute runs (~15 s each), one kmtsmoke-arm64 -idlegap 600 -rounds 10 run (~15 s: 10 rounds x 600 ms idle > 200 ms idle timeout + 64.1 ms warm off), two fixed 3 s idle waits, three gpudiag state reads (~9 s each), boot log read (~10 s), and kernel log capture (~10 s); estimated ~95 s, budget 180 s.'
      Switches = @(
        @{ Name = 'GpuRtpm'; Value = 2; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'boot'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
$t = @(Read-FromLoad $L)
if ($t.Count -eq 0) { 'BOOT-LOG none: no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)' }
foreach ($x in @($t | Where-Object { $_ -match 'gpu rtpm: start: mode ' } | Select-Object -Last 1)) { 'BOOT-START ' + $x.Trim() }
$st = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
foreach ($l in $st) {
  if ($l -match '^\s*video_rtpm\s+(mode |comp 0 )') {
    'BOOT-STATE ' + ($l.Trim() -replace '\s+', ' ')
  }
}
'@) }
        @{ Name = 'cycle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
function Read-GpuRtpm([string]$tag) {
  $t = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
  $o = [ordered]@{ GpuMode = -1; F = -1; ToF1 = -1; ToF0 = -1; Refused = -1; Arrived = -1; Fail = -1; DownUs = -1; UpUs = -1; MaxUpUs = -1 }
  foreach ($l in $t) {
    if ($l -match '^\s*video_rtpm\s+mode \d+ comps \d+ pm \d+ idle_ms \d+ gpu_rtpm (\d+)') {
      $o.GpuMode = [int]$Matches[1]
      'GPU-HEAD ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
    if ($l -match '^\s*video_rtpm\s+comp 0 node 0 F(\d+) to_f1 (\d+) to_f0 (\d+) refused (\d+) arrived (\d+) fail (\d+) down_us (\d+) up_us (\d+) max_up_us (\d+)') {
      $o.F = [int]$Matches[1]; $o.ToF1 = [int64]$Matches[2]; $o.ToF0 = [int64]$Matches[3]
      $o.Refused = [int64]$Matches[4]; $o.Arrived = [int64]$Matches[5]; $o.Fail = [int64]$Matches[6]
      $o.DownUs = [int64]$Matches[7]; $o.UpUs = [int64]$Matches[8]; $o.MaxUpUs = [int64]$Matches[9]
      'GPU-COMP0 ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
  }
  $o
}
$c1Out = @(& '{probe}\d3d12probe.exe' -compute 2>&1 | ForEach-Object { "$_" })
$c1Rc = $LASTEXITCODE
$c1Res = ($c1Out | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $c1Res) { $c1Res = 'none' }
"COMPUTE1 rc=$c1Rc $c1Res"
Start-Sleep -Seconds 3
$a = Read-GpuRtpm 'before'
"GPU-BEFORE mode=$($a.GpuMode) f=$($a.F) to_f1=$($a.ToF1) to_f0=$($a.ToF0) arrived=$($a.Arrived) fail=$($a.Fail) max_up_us=$($a.MaxUpUs)"
$igOut = @(& "$pkg\kmtsmoke-arm64.exe" -idlegap 600 -rounds 10 2>&1 | ForEach-Object { "$_" })
$igRc = $LASTEXITCODE
foreach ($l in $igOut) {
  if ($l -match '^TEST idlegap ') { $l }
}
$igRes = ($igOut | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $igRes) { $igRes = 'none' }
"IDLEGAP-EXIT rc=$igRc"
$c2Out = @(& '{probe}\d3d12probe.exe' -compute 2>&1 | ForEach-Object { "$_" })
$c2Rc = $LASTEXITCODE
$c2Res = ($c2Out | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $c2Res) { $c2Res = 'none' }
"COMPUTE2 rc=$c2Rc $c2Res"
Start-Sleep -Seconds 3
$b = Read-GpuRtpm 'after'
"GPU-AFTER mode=$($b.GpuMode) f=$($b.F) to_f1=$($b.ToF1) to_f0=$($b.ToF0) arrived=$($b.Arrived) fail=$($b.Fail) down_us=$($b.DownUs) up_us=$($b.UpUs) max_up_us=$($b.MaxUpUs)"
$c1Ok = ($c1Rc -eq 0) -and ($c1Res -match '^RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)')
$c2Ok = ($c2Rc -eq 0) -and ($c2Res -match '^RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)')
$cSame = ($c2Res -ceq $c1Res)
$igOk = ($igRc -eq 0) -and ($igRes -match '^RESULT pass=10 fail=0( skip=\d+)? exit=0( |$)')
$latOk = ($b.MaxUpUs -ge 0) -and ($b.MaxUpUs -le 311000)
$deltaOk = ($a.GpuMode -eq 2) -and ($a.F -eq 1) -and ($b.F -eq 1) -and ($b.ToF1 -ge ($a.ToF1 + 9)) -and ($b.ToF0 -ge ($a.ToF0 + 9)) -and ($b.Fail -eq $a.Fail)
$ok = $c1Ok -and $c2Ok -and $cSame -and $igOk -and $latOk -and $deltaOk
"GPU-DELTA f_before=F$($a.F) f_after=F$($b.F) to_f1=$($a.ToF1)->$($b.ToF1) to_f0=$($a.ToF0)->$($b.ToF0) fail=$($a.Fail)->$($b.Fail) max_up_us=$($b.MaxUpUs) lat_ok=$([int]$latOk) compute_ok=$([int]($c1Ok -and $c2Ok -and $cSame)) idlegap_ok=$([int]$igOk) ok=$([int]$ok)"
$igRes
'@) }
      )
      Checks   = @(
        @{ Id = 'boot.start'; From = 'boot'; Kind = 'match'; Pattern = 'gpu rtpm: start: mode 2 \(GpuRtpm 2\), component 0 reports F0 only, idle 200 ms' }
        @{ Id = 'boot.state'; From = 'boot'; Kind = 'match'; Pattern = '^BOOT-STATE video_rtpm mode \d+ comps \d+ pm \d+ idle_ms \d+ gpu_rtpm 2$' }
        @{ Id = 'boot.comp0'; From = 'boot'; Kind = 'match'; Pattern = '^BOOT-STATE video_rtpm comp 0 node 0 F[01] ' }
        @{ Id = 'probe'; From = 'cycle'; Kind = 'probe-result' }
        @{ Id = 'delta'; From = 'cycle'; Kind = 'match'; Pattern = '^GPU-DELTA f_before=F1 f_after=F1 .* lat_ok=1 compute_ok=1 idlegap_ok=1 ok=1$' }
        @{ Id = 'klog.f1'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'gpu rtpm: component 0 F0 -> F1: ok in [0-9]+ us \(idle\), [0-9]+ group\(s\) kept' }
        @{ Id = 'klog.f0'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'gpu rtpm: component 0 F1 -> F0: ok in [0-9]+ us \((submit|ref [^)]+)\), [0-9]+ group\(s\) kept' }
        @{ Id = 'klog.resume'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'engine: resumed for the runtime power on \(SUSPENDED -> READY,' }
        @{ Id = 'klog.clean'; From = 'cycle:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.head'; From = 'cycle'; Kind = 'info'; Pattern = '^GPU-(HEAD|COMP0|DELTA) ' }
        @{ Id = 'info.compute'; From = 'cycle'; Kind = 'info'; Pattern = '^COMPUTE[12] ' }
        @{ Id = 'info.idlegap'; From = 'cycle'; Kind = 'info'; Pattern = '^TEST idlegap ' }
      )
    }
    # 硬件调度下的一组（`HwSch` 取注册表总表的发布缺省 1）：不写这个开关——1 就是缺省，写了只会多一次重启，
    # 所以用 Needs 要求板上已读到 `HwSch` = 1，不是时整片 SKIP（这一组不适用，不算失败）。与 default-on 同一组
    # 步骤、判据与预算，差别只在硬件调度打开——`kmtsmoke -idlegap` 的每轮提交改经 `SubmitCommandToHwQueue` 走硬件
    # 队列、等该队列的进度栅栏（`idlegap_begin` 行写 `path=hwqueue`）。多判三条：设备启动读到开关 1 且系统允许
    # （`hwsch: switch 1, os allows 1 (query ok 1)`）、在节点 0 声明了硬件调度（`hwsch: hardware scheduling
    # declared on node 0 …`）、每轮确实走硬件队列；开关为 1 但系统不允许时后两条判 FAIL（开发板上的环境事实，不按驱动缺陷记）。
    @{
      Name     = 'hwsch-on'
      Seconds  = 180
      Why      = 'subject under test: hardware scheduling on (HwSch is 1, the registered default; the driver declares it when the OS allows it) with GpuRtpm = 2, so the idle F1 warm power-off and submit F0 warm resume are checked while every job is submitted on a hardware queue; no HwSch switch is written because 1 is the registered default (writing it would only cost a restart), so the slice needs the board already reporting HwSch = 1 and skips otherwise; two d3d12probe -compute runs (~15 s each), one kmtsmoke-arm64 -idlegap 600 -rounds 10 run (~15 s: 10 rounds x 600 ms idle > 200 ms idle timeout + 64.1 ms warm off), two fixed 3 s idle waits, three gpudiag state reads (~9 s each), boot log read (~10 s), and kernel log capture (~10 s); estimated ~95 s, budget 180 s.'
      Needs    = @(@{ Fact = 'reg:Parameters\HwSch'; Equals = 1; Text = 'the board reports HwSch = 1, so hardware scheduling is on and every job goes through a hardware queue' })
      Switches = @(
        @{ Name = 'GpuRtpm'; Value = 2; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'boot'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
$t = @(Read-FromLoad $L)
if ($t.Count -eq 0) { 'BOOT-LOG none: no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)' }
foreach ($x in @($t | Where-Object { $_ -match 'gpu rtpm: start: mode ' } | Select-Object -Last 1)) { 'BOOT-START ' + $x.Trim() }
foreach ($x in @($t | Where-Object { $_ -match 'hwsch: (switch |hardware scheduling )' })) { 'BOOT-HWSCH ' + $x.Trim() }
$st = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
foreach ($l in $st) {
  if ($l -match '^\s*video_rtpm\s+(mode |comp 0 )') {
    'BOOT-STATE ' + ($l.Trim() -replace '\s+', ' ')
  }
}
'@) }
        @{ Name = 'cycle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
function Read-GpuRtpm([string]$tag) {
  $t = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
  $o = [ordered]@{ GpuMode = -1; F = -1; ToF1 = -1; ToF0 = -1; Refused = -1; Arrived = -1; Fail = -1; DownUs = -1; UpUs = -1; MaxUpUs = -1 }
  foreach ($l in $t) {
    if ($l -match '^\s*video_rtpm\s+mode \d+ comps \d+ pm \d+ idle_ms \d+ gpu_rtpm (\d+)') {
      $o.GpuMode = [int]$Matches[1]
      'GPU-HEAD ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
    if ($l -match '^\s*video_rtpm\s+comp 0 node 0 F(\d+) to_f1 (\d+) to_f0 (\d+) refused (\d+) arrived (\d+) fail (\d+) down_us (\d+) up_us (\d+) max_up_us (\d+)') {
      $o.F = [int]$Matches[1]; $o.ToF1 = [int64]$Matches[2]; $o.ToF0 = [int64]$Matches[3]
      $o.Refused = [int64]$Matches[4]; $o.Arrived = [int64]$Matches[5]; $o.Fail = [int64]$Matches[6]
      $o.DownUs = [int64]$Matches[7]; $o.UpUs = [int64]$Matches[8]; $o.MaxUpUs = [int64]$Matches[9]
      'GPU-COMP0 ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
  }
  $o
}
$c1Out = @(& '{probe}\d3d12probe.exe' -compute 2>&1 | ForEach-Object { "$_" })
$c1Rc = $LASTEXITCODE
$c1Res = ($c1Out | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $c1Res) { $c1Res = 'none' }
"COMPUTE1 rc=$c1Rc $c1Res"
# 退出码非 0 时把子测试失败详情透传到这一次的输出（截断上限 20 行）；成功时输出格式不变。
if ($c1Rc -ne 0) { $c1Out | Where-Object { $_ -match '^(TEST .* FAIL|D12P-CMP |ERROR|FAIL)' } | Select-Object -First 20 }
# 采 GPU-BEFORE 之前先等这一次算完之后落回 F1：idle 是 200 ms，组件在最后一笔算完之后才回 F1，COMPUTE1 进程退出
# 那一刻它还在 F0；不等的话 before 那一份读到 F0，下面的 $deltaOk 要求 before 的 F=1，这一片就永远判红。轮询用现成的
# Read-GpuRtpm（每次 poll 打一对 GPU-HEAD/GPU-COMP0 wait 行），上限 3 s；超时也照样往下采，另打一行 GPU-WAIT-F1 timeout。
for ($i = 1; $i -le 6; $i++) {
  $w = Read-GpuRtpm ('wait' + $i)
  if ([int]($w.F | Select-Object -Last 1) -eq 1) { break }
  Start-Sleep -Milliseconds 500
}
if ([int]($w.F | Select-Object -Last 1) -ne 1) {
  'GPU-WAIT-F1 timeout f=' + [int]($w.F | Select-Object -Last 1) + ' after 3 s: sampling on'
}
Start-Sleep -Seconds 3
$a = Read-GpuRtpm 'before'
"GPU-BEFORE mode=$($a.GpuMode) f=$($a.F) to_f1=$($a.ToF1) to_f0=$($a.ToF0) arrived=$($a.Arrived) fail=$($a.Fail) max_up_us=$($a.MaxUpUs)"
$igOut = @(& "$pkg\kmtsmoke-arm64.exe" -idlegap 600 -rounds 10 2>&1 | ForEach-Object { "$_" })
$igRc = $LASTEXITCODE
foreach ($l in $igOut) {
  if ($l -match '^TEST idlegap ') { $l }
  if ($l -match '^SMOKE-49 INFO step=idlegap_begin ') { 'IDLEGAP-BEGIN ' + $l.Trim() }
}
$igRes = ($igOut | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $igRes) { $igRes = 'none' }
"IDLEGAP-EXIT rc=$igRc"
$c2Out = @(& '{probe}\d3d12probe.exe' -compute 2>&1 | ForEach-Object { "$_" })
$c2Rc = $LASTEXITCODE
$c2Res = ($c2Out | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $c2Res) { $c2Res = 'none' }
"COMPUTE2 rc=$c2Rc $c2Res"
if ($c2Rc -ne 0) { $c2Out | Where-Object { $_ -match '^(TEST .* FAIL|D12P-CMP |ERROR|FAIL)' } | Select-Object -First 20 }
Start-Sleep -Seconds 3
$b = Read-GpuRtpm 'after'
"GPU-AFTER mode=$($b.GpuMode) f=$($b.F) to_f1=$($b.ToF1) to_f0=$($b.ToF0) arrived=$($b.Arrived) fail=$($b.Fail) down_us=$($b.DownUs) up_us=$($b.UpUs) max_up_us=$($b.MaxUpUs)"
$c1Ok = ($c1Rc -eq 0) -and ($c1Res -match '^RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)')
$c2Ok = ($c2Rc -eq 0) -and ($c2Res -match '^RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)')
$cSame = ($c2Res -ceq $c1Res)
$igOk = ($igRc -eq 0) -and ($igRes -match '^RESULT pass=10 fail=0( skip=\d+)? exit=0( |$)')
$latOk = ($b.MaxUpUs -ge 0) -and ($b.MaxUpUs -le 311000)
$deltaOk = ($a.GpuMode -eq 2) -and ($a.F -eq 1) -and ($b.F -eq 1) -and ($b.ToF1 -ge ($a.ToF1 + 9)) -and ($b.ToF0 -ge ($a.ToF0 + 9)) -and ($b.Fail -eq $a.Fail)
$ok = $c1Ok -and $c2Ok -and $cSame -and $igOk -and $latOk -and $deltaOk
"GPU-DELTA f_before=F$($a.F) f_after=F$($b.F) to_f1=$($a.ToF1)->$($b.ToF1) to_f0=$($a.ToF0)->$($b.ToF0) fail=$($a.Fail)->$($b.Fail) max_up_us=$($b.MaxUpUs) lat_ok=$([int]$latOk) compute_ok=$([int]($c1Ok -and $c2Ok -and $cSame)) idlegap_ok=$([int]$igOk) ok=$([int]$ok)"
$igRes
'@) }
      )
      Checks   = @(
        @{ Id = 'boot.start'; From = 'boot'; Kind = 'match'; Pattern = 'gpu rtpm: start: mode 2 \(GpuRtpm 2\), component 0 reports F0 only, idle 200 ms' }
        @{ Id = 'boot.state'; From = 'boot'; Kind = 'match'; Pattern = '^BOOT-STATE video_rtpm mode \d+ comps \d+ pm \d+ idle_ms \d+ gpu_rtpm 2$' }
        @{ Id = 'boot.comp0'; From = 'boot'; Kind = 'match'; Pattern = '^BOOT-STATE video_rtpm comp 0 node 0 F[01] ' }
        # BOOT-HWSCH 行是内核日志原行（带 [时刻] 与级别字母），判据从 hwsch: 起匹配。
        @{ Id = 'hwsch.switch'; From = 'boot'; Kind = 'match'; Pattern = '^BOOT-HWSCH .*hwsch: switch 1, os allows 1 \(query ok 1\)' }
        @{ Id = 'hwsch.declared'; From = 'boot'; Kind = 'match'; Pattern = '^BOOT-HWSCH .*hwsch: hardware scheduling declared on node 0 ' }
        @{ Id = 'probe'; From = 'cycle'; Kind = 'probe-result' }
        @{ Id = 'hwsch.path'; From = 'cycle'; Kind = 'match'; Pattern = '^IDLEGAP-BEGIN SMOKE-49 INFO step=idlegap_begin .* path=hwqueue ' }
        @{ Id = 'delta'; From = 'cycle'; Kind = 'match'; Pattern = '^GPU-DELTA f_before=F1 f_after=F1 .* lat_ok=1 compute_ok=1 idlegap_ok=1 ok=1$' }
        @{ Id = 'klog.f1'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'gpu rtpm: component 0 F0 -> F1: ok in [0-9]+ us \(idle\), [0-9]+ group\(s\) kept' }
        @{ Id = 'klog.f0'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'gpu rtpm: component 0 F1 -> F0: ok in [0-9]+ us \((submit|ref [^)]+)\), [0-9]+ group\(s\) kept' }
        @{ Id = 'klog.resume'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'engine: resumed for the runtime power on \(SUSPENDED -> READY,' }
        @{ Id = 'klog.clean'; From = 'cycle:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.head'; From = 'cycle'; Kind = 'info'; Pattern = '^GPU-(HEAD|COMP0|DELTA) ' }
        @{ Id = 'info.compute'; From = 'cycle'; Kind = 'info'; Pattern = '^COMPUTE[12] ' }
        @{ Id = 'info.idlegap'; From = 'cycle'; Kind = 'info'; Pattern = '^TEST idlegap ' }
      )
    }
    # 100 轮以上的一组：`kmtsmoke -idlegap` 的 `-Rounds` 上限是 32（`KS_VR_MAX_ROUNDS`，与 `-VaReuse` 同一上限），
    # 一次跑不到 100 轮，所以这一片连跑四次 `-idlegap 600 -rounds 32`（128 轮）：四次都 `RESULT pass=32 fail=0`，
    # `to_f1` 与 `to_f0` 各至少加 127（每轮一次温断电、一次温重启），`fail` 不变，`max_up_us` 仍不超过 311000。
    # 600 ms 的出处与 default-on 相同（空闲 200 ms 加实测最长温断电 64.1 ms 的 2 倍）；预算按实测单轮 1.5 秒推
    # （10 轮约 15 秒），128 轮约 192 秒，加上两次 `d3d12probe -compute`、两次 `gpudiag state` 与日志采集约 260 秒。
    @{
      Name     = 'idlegap-long'
      Seconds  = 360
      Why      = 'subject under test: 128 idle gaps in a row instead of the 10 rounds of default-on, to show the warm power-off and warm resume cycle keeps working over a long run (kmtsmoke takes at most 32 rounds per run, so the slice runs -idlegap 600 -rounds 32 four times); counters to_f1 and to_f0 must each grow by at least 127 and fail must not change; two d3d12probe -compute runs (~15 s each), four kmtsmoke runs (~48 s each at the measured 1.5 s per round), two fixed 3 s idle waits, two gpudiag state reads (~9 s each), boot log read (~10 s), and kernel log capture (~10 s); estimated ~260 s, budget 360 s.'
      Switches = @(
        @{ Name = 'GpuRtpm'; Value = 2; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'boot'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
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
$t = @(Read-FromLoad $L)
if ($t.Count -eq 0) { 'BOOT-LOG none: no driver load line in the newest 256 MiB of ' + $L + ' and .log.1..16 (the log rotated past the load; set Parameters\LiveLog = 1 and restart the GPU device)' }
foreach ($x in @($t | Where-Object { $_ -match 'gpu rtpm: start: mode ' } | Select-Object -Last 1)) { 'BOOT-START ' + $x.Trim() }
$st = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
foreach ($l in $st) {
  if ($l -match '^\s*video_rtpm\s+(mode |comp 0 )') {
    'BOOT-STATE ' + ($l.Trim() -replace '\s+', ' ')
  }
}
'@) }
        @{ Name = 'cycle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
function Read-GpuRtpm([string]$tag) {
  $t = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
  $o = [ordered]@{ GpuMode = -1; F = -1; ToF1 = -1; ToF0 = -1; Refused = -1; Arrived = -1; Fail = -1; DownUs = -1; UpUs = -1; MaxUpUs = -1 }
  foreach ($l in $t) {
    if ($l -match '^\s*video_rtpm\s+mode \d+ comps \d+ pm \d+ idle_ms \d+ gpu_rtpm (\d+)') {
      $o.GpuMode = [int]$Matches[1]
      'GPU-HEAD ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
    if ($l -match '^\s*video_rtpm\s+comp 0 node 0 F(\d+) to_f1 (\d+) to_f0 (\d+) refused (\d+) arrived (\d+) fail (\d+) down_us (\d+) up_us (\d+) max_up_us (\d+)') {
      $o.F = [int]$Matches[1]; $o.ToF1 = [int64]$Matches[2]; $o.ToF0 = [int64]$Matches[3]
      $o.Refused = [int64]$Matches[4]; $o.Arrived = [int64]$Matches[5]; $o.Fail = [int64]$Matches[6]
      $o.DownUs = [int64]$Matches[7]; $o.UpUs = [int64]$Matches[8]; $o.MaxUpUs = [int64]$Matches[9]
      'GPU-COMP0 ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
  }
  $o
}
$c1Out = @(& '{probe}\d3d12probe.exe' -compute 2>&1 | ForEach-Object { "$_" })
$c1Rc = $LASTEXITCODE
$c1Res = ($c1Out | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $c1Res) { $c1Res = 'none' }
"COMPUTE1 rc=$c1Rc $c1Res"
Start-Sleep -Seconds 3
$a = Read-GpuRtpm 'before'
"LONG-BEFORE mode=$($a.GpuMode) f=$($a.F) to_f1=$($a.ToF1) to_f0=$($a.ToF0) arrived=$($a.Arrived) fail=$($a.Fail) max_up_us=$($a.MaxUpUs)"
$runs = 4; $rounds = 32; $igOk = $true
for ($r = 1; $r -le $runs; $r++) {
  $igOut = @(& "$pkg\kmtsmoke-arm64.exe" -idlegap 600 -rounds $rounds 2>&1 | ForEach-Object { "$_" })
  $igRc = $LASTEXITCODE
  $igRes1 = ($igOut | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
  if (-not $igRes1) { $igRes1 = 'none' }
  "LONG-RUN $r rc=$igRc $igRes1"
  if (($igRc -ne 0) -or ($igRes1 -notmatch '^RESULT pass=32 fail=0( skip=\d+)? exit=0( |$)')) { $igOk = $false }
}
$c2Out = @(& '{probe}\d3d12probe.exe' -compute 2>&1 | ForEach-Object { "$_" })
$c2Rc = $LASTEXITCODE
$c2Res = ($c2Out | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $c2Res) { $c2Res = 'none' }
"COMPUTE2 rc=$c2Rc $c2Res"
Start-Sleep -Seconds 3
$b = Read-GpuRtpm 'after'
"LONG-AFTER mode=$($b.GpuMode) f=$($b.F) to_f1=$($b.ToF1) to_f0=$($b.ToF0) arrived=$($b.Arrived) fail=$($b.Fail) down_us=$($b.DownUs) up_us=$($b.UpUs) max_up_us=$($b.MaxUpUs)"
$c1Ok = ($c1Rc -eq 0) -and ($c1Res -match '^RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)')
$c2Ok = ($c2Rc -eq 0) -and ($c2Res -match '^RESULT pass=[1-9]\d* fail=0( skip=\d+)? exit=0( |$)')
$cSame = ($c2Res -ceq $c1Res)
$latOk = ($b.MaxUpUs -ge 0) -and ($b.MaxUpUs -le 311000)
$deltaOk = ($a.GpuMode -eq 2) -and ($a.F -eq 1) -and ($b.F -eq 1) -and ($b.ToF1 -ge ($a.ToF1 + 127)) -and ($b.ToF0 -ge ($a.ToF0 + 127)) -and ($b.Fail -eq $a.Fail)
$ok = $c1Ok -and $c2Ok -and $cSame -and $igOk -and $latOk -and $deltaOk
"GPU-LONG f_before=F$($a.F) f_after=F$($b.F) to_f1=$($a.ToF1)->$($b.ToF1) to_f0=$($a.ToF0)->$($b.ToF0) fail=$($a.Fail)->$($b.Fail) max_up_us=$($b.MaxUpUs) lat_ok=$([int]$latOk) compute_ok=$([int]($c1Ok -and $c2Ok -and $cSame)) idlegap_ok=$([int]$igOk) ok=$([int]$ok)"
'@) }
      )
      Checks   = @(
        @{ Id = 'boot.start'; From = 'boot'; Kind = 'match'; Pattern = 'gpu rtpm: start: mode 2 \(GpuRtpm 2\), component 0 reports F0 only, idle 200 ms' }
        @{ Id = 'boot.state'; From = 'boot'; Kind = 'match'; Pattern = '^BOOT-STATE video_rtpm mode \d+ comps \d+ pm \d+ idle_ms \d+ gpu_rtpm 2$' }
        @{ Id = 'boot.comp0'; From = 'boot'; Kind = 'match'; Pattern = '^BOOT-STATE video_rtpm comp 0 node 0 F[01] ' }
        # 判据跟上长跑步的实际输出：cycle 一步只打四行 LONG-RUN <n> rc=0 RESULT pass=32 … 与末尾一行 GPU-LONG …，
        # 没有以 RESULT 开头的行，所以这一片不写 probe-result（开发板实测因此判 FAIL “no RESULT line in cycle”）；
        # 四次运行由 runs 逐次核对（rc、pass、fail、exit），长跑的汇总与计数增量由 long 判。
        @{ Id = 'long'; From = 'cycle'; Kind = 'match'; Pattern = '^GPU-LONG f_before=F1 f_after=F1 .* lat_ok=1 compute_ok=1 idlegap_ok=1 ok=1$' }
        @{ Id = 'runs'; From = 'cycle'; Kind = 'match'; Count = 4; Pattern = '^LONG-RUN [1-4] rc=0 RESULT pass=32 fail=0( skip=\d+)? exit=0( |$)' }
        @{ Id = 'klog.f1'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'gpu rtpm: component 0 F0 -> F1: ok in [0-9]+ us \(idle\), [0-9]+ group\(s\) kept' }
        @{ Id = 'klog.f0'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'gpu rtpm: component 0 F1 -> F0: ok in [0-9]+ us \((submit|ref [^)]+)\), [0-9]+ group\(s\) kept' }
        @{ Id = 'klog.resume'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'engine: resumed for the runtime power on \(SUSPENDED -> READY,' }
        @{ Id = 'klog.clean'; From = 'cycle:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.head'; From = 'cycle'; Kind = 'info'; Pattern = '^GPU-(HEAD|COMP0|LONG) ' }
        @{ Id = 'info.compute'; From = 'cycle'; Kind = 'info'; Pattern = '^COMPUTE[12] ' }
        @{ Id = 'info.idlegap'; From = 'cycle'; Kind = 'info'; Pattern = '^LONG-(RUN|BEFORE|AFTER) ' }
      )
    }
    # SD 卡写负载下的一组：运行时上电偶发约 2 秒这一问题的回归片。不加负载时慢上电很稀（20 次里 1 次、64 次里 1 次），上面三片
    # 修没修好都可能通过；SD 卡有写负载时温重启、温断电路径上的同步写穿把 8 次上电里的 7 次拖过 311 ms、最长 4.92 s，
    # 过 2 s 的那次触发了真实的整卡复位（2026-12-24 开发板实测）。本片在后台起一个 16 MiB 一块、写穿加刷盘的写负载
    # （文件不超过 64 MiB，C: 剩余不足 1 GiB 时不起负载、判 INVALID，结束时删干净），同时每 100 ms 量一次 4 KiB 写加刷盘
    # 的用时，跑一次 kmtsmoke -idlegap 600 -rounds 32，前后各读一次 gpudiag state：32 轮都通过、max_up_us 不超过 311000、
    # to_f1 与 to_f0 各加不少于 31、fail 不变。开关与上面三片相同，分进同一组共用一次重启；预算大于 idlegap-long 的
    # 360 s，运行器把它排在同组最后：它若失败（含整卡复位），不拖累同组别的片读 max_up_us。
    @{
      Name     = 'idlegap-sdload'
      Seconds  = 400
      Why      = 'subject under test (regression slice for the occasional ~2 s runtime power-up): 32 idle gaps under a background SD card write-through load, the condition in which 7 of 8 warm resumes took longer than 311 ms (longest 4.92 s, one of them over 2 s led to an adapter reset) before the switch path stopped writing the log through synchronously; one 3 s idle wait and a gpudiag state read (~12 s), the load writer start (~2 s), one kmtsmoke-arm64 -idlegap 600 -rounds 32 run (~48 s at the measured 1.5 s per round, up to ~190 s with the multi-second power-ups of an unfixed driver), the load stop (<= 10 s), a 3 s wait and a gpudiag state read (~12 s), and kernel log capture (~10 s); estimated ~95 s fixed and ~240 s unfixed; the budget of 400 s is above the 360 s of idlegap-long so the runner orders this slice last in the GpuRtpm group.'
      Switches = @(
        @{ Name = 'GpuRtpm'; Value = 2; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'cycle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 330; KernelLog = $true
          Capture = @{ Name = 'sdload_bytes'; Pattern = '^SDLOAD-STRESS bytes=(?<value>[1-9]\d*) '
                       Premise = 'The background SD write load ran during the idlegap run: at least 1 GiB free on C: and the writer process finished at least one 16 MiB write-through block.' }
          Args = @('-NoProfile', '-Command', @'
$pkg = '{pkg}'
$pwsh = 'C:\Program Files\PowerShell\7\pwsh.exe'
$D = 'C:\rock5t\tmp\idlegap-sdload'
# 每 100 ms 写 4 KiB 加 Flush(true) 的用时（毫秒），与写负载同时跑
Add-Type -TypeDefinition @"
using System; using System.IO; using System.Threading; using System.Diagnostics; using System.Collections.Generic;
public static class SdLoadLat {
  static Thread Th; static volatile bool Stop; static List<double> R = new List<double>(); static string P, E = "";
  public static void Start(string p) { P = p; Stop = false; R.Clear(); Th = new Thread(Loop); Th.IsBackground = true; Th.Start(); }
  public static double[] End() { Stop = true; if (Th != null) Th.Join(); lock (R) return R.ToArray(); }
  public static string Error() { return E; }
  static void Loop() {
    try {
      var b = new byte[4096]; new Random(537).NextBytes(b); var sw = new Stopwatch();
      using (var f = new FileStream(P, FileMode.Create, FileAccess.Write, FileShare.Read, 4096)) {
        while (!Stop) {
          if (f.Position >= (1 << 20)) f.Position = 0;
          sw.Restart(); f.Write(b, 0, b.Length); f.Flush(true); double ms = sw.Elapsed.TotalMilliseconds;
          lock (R) R.Add(ms);
          int w = 100 - (int)ms; if (w > 0) Thread.Sleep(w);
        }
      }
    } catch (Exception e) { E = e.Message; }
  }
}
"@
function Read-GpuRtpm([string]$tag) {
  $t = @(& $pwsh -NoProfile -File "$pkg\gpudiag.ps1" state 2>&1 | ForEach-Object { "$_" })
  # 只返回一个对象，读到的原行放进 Line 由调用处打出：函数里直接输出的行会和对象一起赋给调用处的变量，进不了证据
  $o = [ordered]@{ GpuMode = -1; F = -1; ToF1 = -1; ToF0 = -1; Fail = -1; DownUs = -1; UpUs = -1; MaxUpUs = -1; Line = "GPU-COMP0 $tag none" }
  foreach ($l in $t) {
    if ($l -match '^\s*video_rtpm\s+mode \d+ comps \d+ pm \d+ idle_ms \d+ gpu_rtpm (\d+)') { $o.GpuMode = [int]$Matches[1] }
    if ($l -match '^\s*video_rtpm\s+comp 0 node 0 F(\d+) to_f1 (\d+) to_f0 (\d+) refused \d+ arrived \d+ fail (\d+) down_us (\d+) up_us (\d+) max_up_us (\d+)') {
      $o.F = [int]$Matches[1]; $o.ToF1 = [int64]$Matches[2]; $o.ToF0 = [int64]$Matches[3]; $o.Fail = [int64]$Matches[4]
      $o.DownUs = [int64]$Matches[5]; $o.UpUs = [int64]$Matches[6]; $o.MaxUpUs = [int64]$Matches[7]
      $o.Line = 'GPU-COMP0 ' + $tag + ' ' + ($l.Trim() -replace '\s+', ' ')
    }
  }
  $o
}
$inv = [Globalization.CultureInfo]::InvariantCulture
if (Test-Path -LiteralPath $D) { Remove-Item -LiteralPath $D -Recurse -Force -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force -Path $D | Out-Null
Start-Sleep -Seconds 3
$a = Read-GpuRtpm 'before'
$a.Line
"SDLOAD-BEFORE mode=$($a.GpuMode) f=$($a.F) to_f1=$($a.ToF1) to_f0=$($a.ToF0) fail=$($a.Fail) max_up_us=$($a.MaxUpUs)"
# 后台写负载（另一个 pwsh 进程）：16 MiB 一块、WriteThrough、每块后 Flush(true)，文件到 64 MiB 从头覆盖，停止文件出现就收手
$ss = @(
  '$D = "' + $D + '"; $b = [byte[]]::new(16MB); [Random]::new(537).NextBytes($b); $n = 0L'
  '$fl = [Collections.Generic.List[double]]::new(); $wr = [Collections.Generic.List[double]]::new(); $sw = [Diagnostics.Stopwatch]::new()'
  '$f = [IO.FileStream]::new("$D\stress.bin", [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::Read, 65536, [IO.FileOptions]::WriteThrough)'
  'try { while (-not (Test-Path "$D\stress.stop")) { if ($f.Position -ge 64MB) { $f.Position = 0 }; $sw.Restart(); $f.Write($b, 0, $b.Length); $wr.Add($sw.Elapsed.TotalMilliseconds); $sw.Restart(); $f.Flush($true); $fl.Add($sw.Elapsed.TotalMilliseconds); $n += $b.Length } } finally { $f.Dispose() }'
  '$s = @($fl | Sort-Object); $w = @($wr | Sort-Object); $q = { param($a, $p) if ($a.Count) { $a[[int][Math]::Floor(($a.Count - 1) * $p)] } else { 0 } }'
  '[ordered]@{ bytes = $n; flush_n = $s.Count; flush_max_ms = (& $q $s 1); flush_p99_ms = (& $q $s 0.99); write_max_ms = (& $q $w 1); write_p99_ms = (& $q $w 0.99) } | ConvertTo-Json | Set-Content -LiteralPath "$D\stress.json"'
) -join "`n"
$free = [IO.DriveInfo]::new('C').AvailableFreeSpace
$sp = $null
if ($free -lt 1GB) { "SDLOAD-STRESS skipped free_mb=$([long][Math]::Floor($free / 1MB)) (want at least 1024)" } else {
  $sp = Start-Process -FilePath $pwsh -ArgumentList @('-NoProfile', '-NonInteractive', '-EncodedCommand', [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($ss))) -PassThru -NoNewWindow
  $null = $sp.Handle
  "SDLOAD-LOAD started pid=$($sp.Id) free_mb=$([long][Math]::Floor($free / 1MB))"
  Start-Sleep -Seconds 2
}
[SdLoadLat]::Start((Join-Path $D 'sdlat.bin'))
$igOut = @(); $igRc = -1
try {
  $igOut = @(& "$pkg\kmtsmoke-arm64.exe" -idlegap 600 -rounds 32 2>&1 | ForEach-Object { "$_" })
  $igRc = $LASTEXITCODE
} finally {
  $lat = @([SdLoadLat]::End() | Sort-Object)
  if ($sp) {
    New-Item -ItemType File -Force -Path (Join-Path $D 'stress.stop') | Out-Null
    $killed = 0
    if (-not $sp.WaitForExit(10000)) { Stop-Process -Id $sp.Id -Force -ErrorAction SilentlyContinue; $killed = 1 }
    $j = $null; try { $j = Get-Content -LiteralPath (Join-Path $D 'stress.json') -Raw | ConvertFrom-Json } catch { }
    if ($j) { "SDLOAD-STRESS bytes=$([long]$j.bytes) flush_n=$($j.flush_n) flush_max_ms=$(([double]$j.flush_max_ms).ToString('0.00', $inv)) flush_p99_ms=$(([double]$j.flush_p99_ms).ToString('0.00', $inv)) write_max_ms=$(([double]$j.write_max_ms).ToString('0.00', $inv)) write_p99_ms=$(([double]$j.write_p99_ms).ToString('0.00', $inv)) killed=$killed" }
    else { "SDLOAD-STRESS none killed=$killed (the writer left no summary)" }
  }
  if ($lat.Count -eq 0) { "SDLOAD-SDLAT n=0 error=$([SdLoadLat]::Error() -replace '\s', '_')" } else {
    "SDLOAD-SDLAT n=$($lat.Count) p50_ms=$($lat[[int][Math]::Floor(($lat.Count - 1) * 0.5)].ToString('0.00', $inv)) p99_ms=$($lat[[int][Math]::Floor(($lat.Count - 1) * 0.99)].ToString('0.00', $inv)) max_ms=$($lat[-1].ToString('0.00', $inv)) over100=$(@($lat | Where-Object { $_ -ge 100 }).Count) over500=$(@($lat | Where-Object { $_ -ge 500 }).Count)"
  }
  Remove-Item -LiteralPath $D -Recurse -Force -ErrorAction SilentlyContinue
}
foreach ($l in $igOut) {
  if ($l -match '^TEST idlegap ') { $l }
}
$igRes = ($igOut | Where-Object { $_ -match '^RESULT ' } | Select-Object -Last 1)
if (-not $igRes) { $igRes = 'none' }
"IDLEGAP-EXIT rc=$igRc"
Start-Sleep -Seconds 3
$b = Read-GpuRtpm 'after'
$b.Line
"SDLOAD-AFTER mode=$($b.GpuMode) f=$($b.F) to_f1=$($b.ToF1) to_f0=$($b.ToF0) fail=$($b.Fail) down_us=$($b.DownUs) up_us=$($b.UpUs) max_up_us=$($b.MaxUpUs)"
$igOk = ($igRc -eq 0) -and ($igRes -match '^RESULT pass=32 fail=0( skip=\d+)? exit=0( |$)')
$latOk = ($b.MaxUpUs -ge 0) -and ($b.MaxUpUs -le 311000)
$deltaOk = ($a.GpuMode -eq 2) -and ($a.F -eq 1) -and ($b.F -eq 1) -and ($b.ToF1 -ge ($a.ToF1 + 31)) -and ($b.ToF0 -ge ($a.ToF0 + 31)) -and ($b.Fail -eq $a.Fail)
$ok = $igOk -and $latOk -and $deltaOk
"GPU-SDLOAD f_before=F$($a.F) f_after=F$($b.F) to_f1=$($a.ToF1)->$($b.ToF1) to_f0=$($a.ToF0)->$($b.ToF0) fail=$($a.Fail)->$($b.Fail) max_up_us=$($b.MaxUpUs) lat_ok=$([int]$latOk) idlegap_ok=$([int]$igOk) ok=$([int]$ok)"
$igRes
'@) }
      )
      Checks   = @(
        @{ Id = 'smoke'; From = 'cycle'; Kind = 'match'; Pattern = '^RESULT pass=32 fail=0( skip=\d+)? exit=0( |$)' }
        @{ Id = 'sdload'; From = 'cycle'; Kind = 'match'; Pattern = '^GPU-SDLOAD f_before=F1 f_after=F1 .* lat_ok=1 idlegap_ok=1 ok=1$' }
        @{ Id = 'load'; From = 'cycle'; Kind = 'match'; Pattern = '^SDLOAD-STRESS bytes=[1-9]' }
        @{ Id = 'klog.clean'; From = 'cycle:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.state'; From = 'cycle'; Kind = 'info'; Pattern = '^(GPU-COMP0|SDLOAD-(BEFORE|AFTER)) ' }
        @{ Id = 'info.load'; From = 'cycle'; Kind = 'info'; Pattern = '^SDLOAD-(LOAD|STRESS|SDLAT) ' }
        @{ Id = 'info.idlegap'; From = 'cycle'; Kind = 'info'; Pattern = '^(TEST idlegap |IDLEGAP-EXIT )' }
      )
    }
  )
}
