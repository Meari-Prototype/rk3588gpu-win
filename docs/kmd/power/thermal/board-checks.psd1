# 温控降频的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-PWR-THERM'
  Title   = 'Thermal throttling: after the forced level ends the clock returns to the level set by the diagnostic tool'
  Minutes = 2
  Visible = 'none'
  Slices  = @(
    # 温控恢复的终点：先经诊断接口 0xE06 设定一个工具档，再让温度上限档降过它、驱动强制降档，温度上限档升回之后
    # 固定档应停在那个工具档，不升到上限档。诊断类切片：开关在运行中改（选档线程每 1 s 重读），不重启 GPU 设备，
    # 不加负载：温度上限档由降频温度 GpuThermalTripC 推动，空闲温度高于 50 °C（开关的下限）就能走完一趟。
    # 组首写 GpuDvfs = 0（固定档，组末运行器还原）；GpuThermalTripC 由步骤在日志标记之后写、删。
    #   tiers：kmtprobe clock 0 清掉残留的工具档；删去 GpuThermalTripC（缺省 85 °C），等温度上限档停稳（连续 3 s
    #      没有新的温度上限档行）；写 50，等内核日志的前两行降档行 thermal: GPU <t> C, trip 50 C: thermal cap <a> -> <b> MHz
    #      (step down)。档位不写死：第一行的 a 是上限档，b 是它下面一档（本切片的工具档），第二行的 b 再下一档。
    #      写出 TIERS walk=<a>,<b>,<c> 供下一步取用（Capture walk）与 TIERS upper= tool= below=（判据的 Extract）。
    #      再删去 GpuThermalTripC，等温度上限档升回上限档。
    #   restore：kmtprobe clock <工具档>；写 50，等温度上限档降到工具档以下、固定档跟着降一档；删去门限，等温度
    #      上限档升回上限档；kmtprobe clock 0 清除工具档，驱动在这一行写出当时的档（now <档> MHz）。
    #   cleanup：无条件运行：kmtprobe clock 0，删去 GpuThermalTripC 与 GpuDvfs 并读回核对。
    #   state：读 GPU 设备的问题码、状态与驱动版本。
    # 等待都按条件：每 0.5 s 读一次标记之后的内核日志，条件成立即往下走；次数上限只用于判超时，超时写一行
    # <原因>-TIMEOUT（等待的对象与模式）并结束这一步，失败的那一步在 finally 里删去门限。
    # 判据看两步各自的内核日志：tiers 的两行降档与升回上限档；restore 的工具档换档、降档与跟着降的换档、两行升档、
    # 升到工具档的换档，以及整个 restore 窗口里没有换到上限档的行（恢复终点取上限档的旧规则在最后一次升档时换到上限档，
    # 清除工具档那一行的 now 也会是上限档）。
    # 运行器被杀时各步的 finally 不执行，GpuThermalTripC 可能留在板上（50），下一次运行的 tiers 第一件事就是删去它。
    @{
      Name    = 'restore-level'
      Minutes = 2
      Seconds = 90
      Why     = 'diagnostic injection: GpuThermalTripC is written and deleted at runtime (re-read every 1 s, no GPU device restart) to walk the thermal cap one tier per 1 s; two walks down and back up of at most five tiers, a 3 s settle and four kmtprobe calls take about 30 s, plus four steps and their kernel logs; not yet measured on the board'
      Switches = @(@{ Name = 'GpuDvfs'; Value = 0; Scope = 'Parameters'; Restart = 'none' })
      Steps   = @(
        @{ Name = 'tiers'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60; KernelLog = $true
           Capture = @{ Name = 'walk'; Pattern = '^TIERS walk=(?<value>[0-9]+(?:,[0-9]+){2})$' }
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$P = 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$K = 'C:\rock5t\gpu\tools\kmtprobe.exe'
$mark = { (Get-Item -LiteralPath $L).Length }
$since = { param($o) $f = [IO.File]::Open($L, 'Open', 'Read', 'ReadWrite'); try { [void]$f.Seek([long]$o, 'Begin'); (New-Object IO.StreamReader($f)).ReadToEnd() } finally { $f.Dispose() } }
# 按条件等：每 0.5 s 读一次标记之后的内核日志，条件成立即返回那一段；读满 n 次仍不成立返回 $null
$upto = { param($o, $ok, $n) for ($i = 0; $i -lt $n; $i++) { $x = & $since $o; if (& $ok $x) { return $x }; Start-Sleep -Milliseconds 500 }; return $null }
$done = $false
try {
  # 清掉上一次运行可能留下的工具档（0xE06 的入参 0 清除设定，不换档）
  & $K clock 0 2>&1 | ForEach-Object { 'KMT-CLEAR ' + $_ }
  'TIER clock 0 exit=' + $LASTEXITCODE
  # 门限回到缺省（删去这个值）；温度上限档连续 3 s 没有新行才算停稳，走一趟降档时第一行从上限档开始
  $o = & $mark
  $null = & reg delete $P /v GpuThermalTripC /f 2>&1
  $seen = -1; $quiet = 0
  for ($i = 0; $i -lt 30 -and $quiet -lt 6; $i++) { Start-Sleep -Milliseconds 500; $c = ([regex]::Matches((& $since $o), 'thermal cap ')).Count; if ($c -eq $seen) { $quiet++ } else { $seen = $c; $quiet = 0 } }
  if ($quiet -lt 6) {
    $m = 'SETTLE-TIMEOUT: the kernel log ' + $L + ' still showed new thermal cap lines 15 s after GpuThermalTripC was deleted at runtime (default trip), so a walk down would not start at the upper tier'
    $m; throw $m
  }
  # 门限压到 50 C（开关的下限，运行中写、不重启）：温度上限档每 1 s 降一档，前两行给出上限档与下面两档
  $o = & $mark
  $null = & reg add $P /v GpuThermalTripC /t REG_DWORD /d 50 /f 2>&1
  $pat = 'thermal: GPU ([0-9]+\.[0-9]) C, trip 50 C: thermal cap ([0-9]+) -> ([0-9]+) MHz \(step down\)'
  $x = & $upto $o { param($t) ([regex]::Matches($t, $pat)).Count -ge 2 } 20
  if ($null -eq $x) {
    $m = 'IDLE-TIMEOUT: within 10 s after GpuThermalTripC 50 was written at runtime (no restart) the kernel log ' + $L + ' showed fewer than two lines matching /' + $pat + '/: either the GPU channel idles below 50 C, the lowest trip, or the thermal cap did not step down'
    $m; throw $m
  }
  $d = [regex]::Matches($x, $pat)
  $upper = $d[0].Groups[2].Value; $tool = $d[0].Groups[3].Value; $below = $d[1].Groups[3].Value
  'THERMAL idle=' + $d[0].Groups[1].Value + ' trip=50'
  'TIERS walk=' + $upper + ',' + $tool + ',' + $below
  'TIERS upper=' + $upper + ' tool=' + $tool + ' below=' + $below
  # 门限回到缺省：温度上限档逐档升回上限档，下一步从上限档开始
  $o = & $mark
  $null = & reg delete $P /v GpuThermalTripC /f 2>&1
  $back = 'thermal cap [0-9]+ -> ' + $upper + ' MHz \(step up\)'
  if ($null -eq (& $upto $o { param($t) $t -match $back } 20)) {
    $m = 'STEP-UP-TIMEOUT: within 10 s after GpuThermalTripC was deleted at runtime the kernel log showed no line matching /' + $back + '/; the next step needs the thermal cap back at the upper tier'
    $m; throw $m
  }
  'TIERS back at ' + $upper + ' MHz'
  $done = $true
} finally {
  # 本步失败时删去门限（缺省 85 C 在下一个 1 s 重读时生效）
  if (-not $done) { $null = & reg delete $P /v GpuThermalTripC /f 2>&1; 'CLEANUP (step failed) GpuThermalTripC deleted' }
}
'@) }
        # 档位取上一步 Capture 的 {walk}；上一步没有写出时 {walk} 不被替换，本步写一行 NO-TIERS 后结束。
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60; KernelLog = $true
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$P = 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$K = 'C:\rock5t\gpu\tools\kmtprobe.exe'
$mark = { (Get-Item -LiteralPath $L).Length }
$since = { param($o) $f = [IO.File]::Open($L, 'Open', 'Read', 'ReadWrite'); try { [void]$f.Seek([long]$o, 'Begin'); (New-Object IO.StreamReader($f)).ReadToEnd() } finally { $f.Dispose() } }
$upto = { param($o, $ok, $n) for ($i = 0; $i -lt $n; $i++) { $x = & $since $o; if (& $ok $x) { return $x }; Start-Sleep -Milliseconds 500 }; return $null }
$walk = '{walk}'
$done = $false
try {
  if ($walk -notmatch '^[0-9]+(,[0-9]+){2}$') {
    $m = 'NO-TIERS: the tiers step gave no walk of three tiers (got ' + $walk + '), so the tool tier is not known'
    $m; throw $m
  }
  $w = $walk -split ','
  $upper = $w[0]; $tool = $w[1]; $below = $w[2]
  $o = & $mark
  # 工具档取上限档下面一档（0xE06 运行中换档）：温控降档之后恢复的终点应是这一档
  & $K clock $tool 2>&1 | ForEach-Object { 'KMT ' + $_ }
  'TIER clock ' + $tool + ' exit=' + $LASTEXITCODE
  $sw = 'clock switch: [0-9]+ -> ' + $tool + ' MHz'
  if ($null -eq (& $upto $o { param($t) $t -match $sw } 10)) {
    $m = 'TOOL-TIMEOUT: within 5 s after kmtprobe clock ' + $tool + ' the kernel log ' + $L + ' showed no line matching /' + $sw + '/'
    $m; throw $m
  }
  # 门限压到 50 C：温度上限档降到工具档时不换档，再降一档时固定档跟着降（温控优先）
  $null = & reg add $P /v GpuThermalTripC /t REG_DWORD /d 50 /f 2>&1
  $dc = 'thermal cap ' + $tool + ' -> ' + $below + ' MHz \(step down\)'
  $ds = 'clock switch: ' + $tool + ' -> ' + $below + ' MHz'
  if ($null -eq (& $upto $o { param($t) ($t -match $dc) -and ($t -match $ds) } 20)) {
    $m = 'DOWN-TIMEOUT: within 10 s after GpuThermalTripC 50 was written at runtime the kernel log showed no pair of lines matching /' + $dc + '/ and /' + $ds + '/'
    $m; throw $m
  }
  # 门限回到缺省：温度上限档逐档升回上限档；固定档升到工具档后停住，不随温度上限档升到上限档
  $null = & reg delete $P /v GpuThermalTripC /f 2>&1
  $uc = 'thermal cap ' + $tool + ' -> ' + $upper + ' MHz \(step up\)'
  $x = & $upto $o { param($t) $t -match $uc } 20
  if ($null -eq $x) {
    $m = 'UP-TIMEOUT: within 10 s after GpuThermalTripC was deleted at runtime the kernel log showed no line matching /' + $uc + '/'
    $m; throw $m
  }
  $first = $x -match ('thermal cap ' + $below + ' -> ' + $tool + ' MHz \(step up\)')
  # 清除工具档（不换档）：驱动在这一行写出当时的档，恢复终点应仍是工具档
  & $K clock 0 2>&1 | ForEach-Object { 'KMT-CLEAR ' + $_ }
  'TIER clock 0 exit=' + $LASTEXITCODE
  $cl = 'escape gpu_clock: tool setting cleared, .* \(now ([0-9]+) MHz\)'
  $x = & $upto $o { param($t) $t -match $cl } 10
  if ($null -eq $x) {
    $m = 'CLEAR-TIMEOUT: within 5 s after kmtprobe clock 0 the kernel log showed no line matching /' + $cl + '/'
    $m; throw $m
  }
  $null = $x -match $cl
  'RECOVER step-up lines: first=' + $first + ' upper=True now=' + $Matches[1]
  $done = $true
} finally {
  if (-not $done) { $null = & reg delete $P /v GpuThermalTripC /f 2>&1; 'CLEANUP (step failed) GpuThermalTripC deleted' }
}
'@) }
        # 无条件运行的收尾：前两步失败时各自已删门限；这一步再清工具档、删去两个开关并读回确认。
        # GpuDvfs 组末运行器还会还原一次，这里删掉不影响它。
        @{ Name = 'cleanup'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$P = 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'
$K = 'C:\rock5t\gpu\tools\kmtprobe.exe'
# 清除工具档：0xE06 的入参 0 清除设定（kmtprobe 的 clock 接受 0），不换档、不重启 GPU 设备
& $K clock 0 2>&1 | ForEach-Object { 'KMT-CLEAR ' + $_ }
'CLEANUP clock 0 exit=' + $LASTEXITCODE
# 删去两个开关：缺省 85 C 与按负载选档在选档线程的下一个 1 s 重读时生效
$null = & reg delete $P /v GpuThermalTripC /f 2>&1
$null = & reg delete $P /v GpuDvfs /f 2>&1
$null = & reg query $P /v GpuThermalTripC 2>&1
'CLEANUP GpuThermalTripC ' + $(if ($LASTEXITCODE -eq 0) { 'still present' } else { 'deleted' })
$null = & reg query $P /v GpuDvfs 2>&1
'CLEANUP GpuDvfs ' + $(if ($LASTEXITCODE -eq 0) { 'still present' } else { 'deleted' })
'@) }
        @{ Name = 'state'; Action = 'pnp-check' }
      )
      # 三档由 tiers 的降档行读出：判据里的档位都取这一项，不写死。
      Extract = @(@{ Name = 'tier'; From = 'tiers'; Pattern = '^TIERS upper=(?<upper>[0-9]+) tool=(?<tool>[0-9]+) below=(?<below>[0-9]+)$' })
      Checks  = @(
        @{ Id = 'tiers.clear'; From = 'tiers'; Kind = 'match'; Pattern = '^TIER clock 0 exit=0$' }
        @{ Id = 'settle.timeout'; From = 'tiers'; Kind = 'absent'; Pattern = '^SETTLE-TIMEOUT' }
        @{ Id = 'idle'; From = 'tiers'; Kind = 'match'; Pattern = '^THERMAL idle=[0-9]+\.[0-9] trip=50$' }
        @{ Id = 'idle.timeout'; From = 'tiers'; Kind = 'absent'; Pattern = '^IDLE-TIMEOUT' }
        @{ Id = 'trip.change'; From = 'tiers:klog'; Kind = 'match'; Pattern = 'thermal: GpuThermalTripC [0-9]+ -> 50 C' }
        @{ Id = 'walk.down'; ForEach = 'tier'; From = 'tiers:klog'; Kind = 'match'; Pattern = 'trip 50 C: thermal cap {upper} -> {tool} MHz \(step down\)' }
        @{ Id = 'walk.below'; ForEach = 'tier'; From = 'tiers:klog'; Kind = 'match'; Pattern = 'trip 50 C: thermal cap {tool} -> {below} MHz \(step down\)' }
        @{ Id = 'trip.back'; From = 'tiers:klog'; Kind = 'match'; Pattern = 'thermal: GpuThermalTripC 50 -> [0-9]+ C' }
        @{ Id = 'walk.back'; ForEach = 'tier'; From = 'tiers:klog'; Kind = 'match'; Pattern = 'thermal cap [0-9]+ -> {upper} MHz \(step up\)' }
        @{ Id = 'stepup.timeout'; From = 'tiers'; Kind = 'absent'; Pattern = '^STEP-UP-TIMEOUT' }
        @{ Id = 'tool'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'match'; Pattern = 'clock switch: [0-9]+ -> {tool} MHz' }
        @{ Id = 'tool.exit'; ForEach = 'tier'; From = 'restore'; Kind = 'match'; Pattern = '^TIER clock {tool} exit=0$' }
        @{ Id = 'down.hold'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'match'; Pattern = 'trip 50 C: thermal cap {upper} -> {tool} MHz \(step down\)' }
        @{ Id = 'down.cap'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'match'; Pattern = 'thermal cap {tool} -> {below} MHz \(step down\)' }
        @{ Id = 'down.clock'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'match'; Pattern = 'clock switch: {tool} -> {below} MHz' }
        @{ Id = 'up.first'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'match'; Pattern = 'thermal cap {below} -> {tool} MHz \(step up\)' }
        @{ Id = 'up.firstclock'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'match'; Pattern = 'clock switch: {below} -> {tool} MHz' }
        @{ Id = 'up.upper'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'match'; Pattern = 'thermal cap {tool} -> {upper} MHz \(step up\)' }
        @{ Id = 'up.noclock'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'absent'; Pattern = 'clock switch: [0-9]+ -> {upper} MHz' }
        @{ Id = 'restore.timeout'; From = 'restore'; Kind = 'absent'; Pattern = '^(NO-TIERS|TOOL-TIMEOUT|DOWN-TIMEOUT|UP-TIMEOUT|CLEAR-TIMEOUT)' }
        @{ Id = 'restore.clear'; From = 'restore'; Kind = 'match'; Pattern = '^TIER clock 0 exit=0$' }
        @{ Id = 'restore.end'; ForEach = 'tier'; From = 'restore:klog'; Kind = 'match'; Pattern = 'escape gpu_clock: tool setting cleared, .* \(now {tool} MHz\)' }
        @{ Id = 'cleanup.trip'; From = 'cleanup'; Kind = 'match'; Pattern = '^CLEANUP GpuThermalTripC deleted$' }
        @{ Id = 'cleanup.dvfs'; From = 'cleanup'; Kind = 'match'; Pattern = '^CLEANUP GpuDvfs deleted$' }
        @{ Id = 'cleanup.tool'; From = 'cleanup'; Kind = 'match'; Pattern = '^CLEANUP clock 0 exit=0$' }
        @{ Id = 'walk'; From = 'tiers'; Kind = 'info'; Pattern = '^(THERMAL|TIERS) ' }
        @{ Id = 'verdict'; ForEach = 'tier'; From = 'restore'; Kind = 'match'; Pattern = '^RECOVER step-up lines: first=True upper=True now={tool}$' }
      )
    }
  )
}
