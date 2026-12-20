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
  Paths   = @('driver/gpu_rtpm_calc.h', 'driver/gpu_rtpm.c')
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
    # declared on node 0 …`）、每轮确实走硬件队列；开关为 1 但系统不允许时后两条判 FAIL（开发板上的环境事实，写进交回）。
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
  )
}
