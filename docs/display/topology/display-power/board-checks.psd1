# 显示控制器电源组件的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板判据"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-TOP-PWR'
  Title   = 'Display controller runtime power component: reporting, monitor off/on Cluster power domain cycle, and active/idle pairing'
  Minutes = 5
  Visible = 'static'
  Screen  = 'The desktops on the connected display(s); the GPU device restart blanks them once, monitor-power turns them off for 60 s and wakes them back to the desktop; no test pattern is drawn.'
  Paths   = @('driver/dispout_pwr.c', 'driver/dispout_calc.c', 'driver/video_rtpm_calc.h', 'driver/rtpm_common.h', 'driver/rtpm_hub.c')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'at least one connected display showing the desktop' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (monitor-power and display-topo run there)' }
  )
  Slices  = @(
    # default-on：DisplayRtpm 暂不翻转缺省（仍为 0），原因两项：
    #   1. 实测仅有一笔单口记录（2026-11-29 仅接第二个口），缺少双口与适配器 D3/D0 交错读数；
    #   2. VideoRtpm 缺省为 2（驱动自管）时 RkgRtpmCompBuildAll 保住视频按需表、不挂显示组件。
    # 因此本切片通过 Switches 同设 DisplayRtpm = 1 与 VideoRtpm = 1 并重启 GPU 设备，先在开发板上采集单/双口读数：
    #   1. boot：从当前开机内核日志核对显示组件已报告并收到 STARTED。
    #   2. cycle：记下关屏前全部活动路径数与目标号 → monitor-power -Off → 等 60 s → monitor-power -On → 等 3 s →
    #      重查拓扑确认全部口恢复，并核对 Cluster 电源域随最后关停口下电、idle 与 active 配对、唤醒上电与零轮询/等 F0 超时、
    #      无内核 E 行/页错误/超时恢复（系统是否下发 F1/F0 记进 info，本板无 PEP 时不下发亦不误判）。
    #   3. snap：唤醒后 Linkr 截图留存。
    @{
      Name     = 'default-on'
      Seconds  = 240
      Why      = 'subject under test: DisplayRtpm stays default 0 until multi-port board readings exist and RkgRtpmCompBuildAll attaches the display component only when VideoRtpm = 1 (driver-managed VideoRtpm = 2 keeps video components internal), so this slice sets DisplayRtpm = 1 and VideoRtpm = 1 with a GPU device restart to collect board readings; monitor-power.ps1 -Off and -On take ~14 s each (measured on DSP-HDMI-P0SW:standby-wake), plus a fixed 60 s display-off idle wait per testing.md step 2, a 3 s post-wake settle wait, boot log read (~10 s), Linkr snap, and step kernel log capture (~10 s); estimated ~115 s, budget 240 s.'
      Switches = @(
        @{ Name = 'DisplayRtpm'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
        @{ Name = 'VideoRtpm'; Value = 1; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps    = @(
        @{ Name = 'boot'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$tail = { param($f) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { [void]$s.Seek([Math]::Max([long]0, $s.Length - 16MB), 'Begin'); (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
$k = (& $tail "$L.1") + "`n" + (& $tail $L)
$ld = [regex]::Matches($k, 'rk3588gpu [0-9.]+ loaded \(')
$seg = if ($ld.Count) { $k.Substring($ld[$ld.Count - 1].Index) } else { $k }
$lines = @($seg -split "`r?`n")
$rep = @($lines | Where-Object { $_ -match 'disp\.pwr: display power component reported as component ' } | Select-Object -Last 1)
$ctl = @($lines | Where-Object { $_ -match 'disp\.pwr: control started \(' } | Select-Object -Last 1)
$vid = @($lines | Where-Object { $_ -match 'video: rtpm: mode ' } | Select-Object -Last 1)
foreach ($x in $vid) { 'BOOT-VIDEO ' + $x.Trim() }
foreach ($x in $rep) { 'BOOT-REPORT ' + $x.Trim() }
foreach ($x in $ctl) { 'BOOT-CTL ' + $x.Trim() }
"BOOT-CHECK reported=$($rep.Count) started=$($ctl.Count) ok=$([int]($rep.Count -ge 1 -and $ctl.Count -ge 1))"
'@) }
        @{ Name = 'cycle'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
function Read-ActiveTargets {
  $q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
  $t = @()
  foreach ($l in $q) {
    if ($l -match 'path\[[0-9]+\] rk=yes .* target=(?<tgt>[0-9]+) active=True ') {
      $t += [int]$Matches['tgt']
    }
  }
  $t = @($t | Sort-Object -Unique)
  [pscustomobject]@{ Count = $t.Count; List = ($t -join ',') }
}
$before = Read-ActiveTargets
"TOPO-BEFORE count=$($before.Count) targets=$($before.List)"
& '{pkg}\monitor-power.ps1' -Off *>&1 | Out-String -Stream | Select-String -Pattern '^(RESULT|ERROR)|^ *-- session' | ForEach-Object { 'OFF ' + $_.Line.Trim() }
Start-Sleep -Seconds 60
& '{pkg}\monitor-power.ps1' -On *>&1 | Out-String -Stream | Select-String -Pattern '^(RESULT|ERROR)|^ *-- session' | ForEach-Object { 'ON ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
$after = Read-ActiveTargets
"TOPO-AFTER count=$($after.Count) targets=$($after.List)"
$ok = ($before.Count -ge 1) -and ($after.Count -eq $before.Count) -and ($after.List -ceq $before.List)
"TOPO-CHECK before=$($before.Count) after=$($after.Count) targets_before=$($before.List) targets_after=$($after.List) ok=$([int]$ok)"
'@) }
        @{ Name = 'snap'; Action = 'linkr-snap' }
      )
      Checks   = @(
        @{ Id = 'boot.reported'; From = 'boot'; Kind = 'match'; Pattern = 'disp\.pwr: display power component reported as component [1-9]\d* \(DisplayRtpm 1, VideoRtpm 1, components ([2-9]|[1-9]\d+)\)' }
        @{ Id = 'boot.started'; From = 'boot'; Kind = 'match'; Pattern = 'disp\.pwr: control started \(DisplayRtpm 1, display component index 0x[0-9a-f]+,' }
        @{ Id = 'off.ok'; From = 'cycle'; Kind = 'match'; Pattern = '^OFF RESULT action=off .* failed=no$' }
        @{ Id = 'on.ok'; From = 'cycle'; Kind = 'match'; Pattern = '^ON RESULT action=on .* failed=no$' }
        @{ Id = 'topo.restored'; From = 'cycle'; Kind = 'match'; Pattern = '^TOPO-CHECK before=[1-9]\d* after=[1-9]\d* .* ok=1$' }
        @{ Id = 'klog.pd.off'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'disp\.pwr: port [0-9]+ power off: cluster power domains 0x[0-9a-f]+ off before the standby in [0-9]+ us' }
        @{ Id = 'klog.idle'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'disp\.pwr: display controller idle \(.*; .*, component 0x[0-9a-f]+\): the active reference is released' }
        @{ Id = 'klog.active'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'disp\.pwr: active \([^)]+\) waited [0-9]+ ms' }
        @{ Id = 'klog.pd.on'; From = 'cycle:klog'; Kind = 'match'; Pattern = 'disp\.pwr: (F[01] -> F0 done in [0-9]+ us|[^:]+: window power domains on in [0-9]+ us)' }
        @{ Id = 'klog.no.poll'; From = 'cycle:klog'; Kind = 'absent'; Pattern = 'SYS_STATUS0 bit 0x' }
        @{ Id = 'klog.no.wait'; From = 'cycle:klog'; Kind = 'absent'; Pattern = 'the display component is not in F0 after' }
        @{ Id = 'klog.clean'; From = 'cycle:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.boot'; From = 'boot'; Kind = 'info'; Pattern = '^BOOT-(VIDEO|REPORT|CTL|CHECK) ' }
        @{ Id = 'info.topo'; From = 'cycle'; Kind = 'info'; Pattern = '^TOPO-CHECK ' }
        @{ Id = 'info.fstate'; From = 'cycle:klog'; Kind = 'info'; Pattern = 'disp\.pwr: F[01] -> F[01] done' }
        @{ Id = 'info.domains'; From = 'cycle:klog'; Kind = 'info'; Pattern = 'disp\.pwr: (port [0-9]+ power off:|[^:]+: window power domains on|active \()' }
      )
    }
  )
}
