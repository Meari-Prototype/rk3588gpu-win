# 虚拟显示器启用策略的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VDP-CFG-POL'
  Title   = 'Virtual monitor presence: the GPU display change notification is registered and the 2 s timer stays as fallback'
  Minutes = 3
  Visible = 'none'
  Paths   = @('idd/')
  Slices  = @(
    # 连接变化通知（GPU 侧 CPU 事件，种类 0x10）代替 2 秒轮询：
    #   idd：取最新的 C:\rock5t\idd\logs\rk3588idd-<pid>.log，打印 VMON 里与连接状态、通知有关的行。注册成功的
    #     那一行要出现（采样线程按 0xE03 适配器建 D3DKMT 设备、带 SignalByKmd 的 CPU 通知同步对象并报用途），
    #     "unavailable" 那一行不应出现；"display change: the GPU signaled" 只记录（要有人插拔才有）。
    #   usage：驱动收下用途的那一行写在 IDD 首次注册时（本切片开始之前），切片窗口里的内核日志取不到。改为读
    #     本次开机已有的驱动日志环：用包里的 gpudiag.ps1 的 log -All（GET_LOG，走 Escape/IOCTL 读驱动的内存环），
    #     从环里挑出 escape: CPUEVENTUSAGE … kinds 0x10 … 这一行，期望值来自当前状态。读不到时写出环的字节数；
    #     步骤预算 60 s、切片预算 3 min（环最多 2 MB，正常在 1 s 内读完）。
    #   klog：一个空步骤，只取它这一段的内核日志，记录 hdmi0/hdmi1 的状态变化行（有插拔时）。
    # 不写开关、不重启：本切片只读 IDD 日志、驱动日志环与这一段内核日志。默认配置下 IDD 起来就会注册，无人值守。
    @{
      Name    = 'notify'
      Minutes = 3
      Steps   = @(
        @{ Name = 'idd'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$f = Get-ChildItem -LiteralPath 'C:\rock5t\idd\logs' -Filter 'rk3588idd-*.log' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
if (-not $f) { 'IDDLOG-MISSING no rk3588idd-*.log in C:\rock5t\idd\logs'; exit 0 }
'IDDLOG ' + $f.FullName
foreach ($l in @(Get-Content -LiteralPath $f.FullName | Where-Object { $_ -match 'VMON (poll started|display change|0xE03 adapter)' })) { 'IDD ' + ($l -replace '^\d\d:\d\d:\d\d\.\d\d\d ', '') }
'@) }
        @{ Name = 'usage'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$d = Join-Path '{pkg}' 'gpudiag.ps1'
if (-not (Test-Path -LiteralPath $d)) { 'GPUDIAG-MISSING ' + $d; exit 0 }
$t = (& (Join-Path $PSHOME 'pwsh.exe') -NoProfile -File $d log -All 2>&1 | Out-String)
$u = @($t -split "`r?`n" | Where-Object { $_ -match 'escape: CPUEVENTUSAGE object .*\(device .*kinds 0x10, group filter 0\)' })
if ($u.Count) { 'CPUEV ' + $u[-1] } else { 'CPUEVENTUSAGE-NONE: the driver log ring (GET_LOG, up to 2 MB) has no usage line with kinds 0x10; read ' + $t.Length + ' byte(s)' }
'@) }
        @{ Name = 'klog'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30; KernelLog = $true
           Args = @('-NoProfile', '-Command', '"KLOG-MARK"') }
      )
      Checks  = @(
        # 默认配置下注册成功：种类 0x10 的用途被驱动收下，事件对象可用
        @{ Id = 'registered'; From = 'idd'; Kind = 'match'; Pattern = '^IDD VMON display change notification: CPU event registered on adapter .*\(kind 0x10\)' }
        @{ Id = 'not-unavailable'; From = 'idd'; Kind = 'absent'; Pattern = 'VMON display change notification unavailable' }
        @{ Id = 'timer-fallback'; From = 'idd'; Kind = 'match'; Pattern = '^IDD VMON poll started: .*the same timer stays as fallback' }
        # 驱动侧：本次开机的日志环里有收下 kinds 0x10 的那一行（新种类位）；显示口变化置位的行只在有插拔时出现，只记录
        @{ Id = 'escape'; From = 'usage'; Kind = 'match'; Pattern = '^CPUEV .*escape: CPUEVENTUSAGE object .*\(device .*kinds 0x10, group filter 0\)' }
        @{ Id = 'usage-read'; From = 'usage'; Kind = 'absent'; Pattern = '^CPUEVENTUSAGE-NONE' }
        @{ Id = 'change'; From = 'klog:klog'; Kind = 'info'; Pattern = 'hdmi[01] status change' }
        @{ Id = 'signaled'; From = 'idd'; Kind = 'info'; Pattern = '^IDD VMON display change: the GPU signaled the CPU event' }
      )
    }

    # Presence 1（缺省）的报台决定：连接掩码连续两次读到 0 才报第 0 台（到达去抖的状态机由 idd_vmon_policy_test.cpp
    #   覆盖，这里核对开发板上 0xE03 读到的掩码与驱动日志）。接着显示器时用 HpdForceMask = 7 模拟两个 HDMI 口与 Type-C 的
    #   DP 输出都没接（testing.md 的"不插拔的模拟"）：驱动每个 2 s 轮询周期重读它，不重启；组末由运行器删掉还原，第 0 台随之离开。
    #   开关在组首写好，第 0 台可能在第一步之前就已到达，所以读当前宿主最后一次 D0_ENTRY 起的经过（vmon-log.ps1 -Mode current），
    #   再用 -From 从最后一行"待确认"截起，等截取的行里第 0 台出首帧；"待确认"、"到达"与建台三种行的先后由 -Order 判。
    #   截起的原因：运行器把没有开关的切片排在有开关的组之前（tools\ci\lib\board-checks.ps1 文件头的"分组"），本片同一批
    #   里排在显示器报告各片之后；开关不重启，IDD 宿主不换，当前宿主里已有前面切片在 Presence 0 下的到达（例如
    #   enable-cycle 最后一次启用时一启动就报台），按整个宿主的第一次出现判先后会取到那一次，误判 FAIL。截起之后汇总、
    #   等待与先后只看这次开关引起的经过；"待确认"之前一行都没有时截取为空，等不到首帧，判 FAIL。
    #   电脑上按批内次序造的回放见 idd\test\test-vmon-log.ps1 的 presence1 各例。
    # Seconds：开发板实测（显示器报告的旧 arrive 切片，同一开关）写开关之后约 4 s 报台、再约 3 s 出首帧；本片一步约 3 s。
    @{
      Name     = 'presence1'
      Seconds  = 15
      Why      = 'fault injection: HpdForceMask = 7 makes the 0xE03 connected mask read 0 on a board with monitors on the HDMI ports or the Type-C DP output; the driver rereads it every 2 s poll, no restart'
      Visible  = 'slow'
      Screen   = 'No test pattern. Windows extends the desktop onto the virtual monitor and takes it back when the switch is removed; the physical monitor may blank once per topology change.'
      Switches = @(
        @{ Name = 'HpdForceMask'; Value = 7; Scope = 'Parameters'; Restart = 'none' }
      )
      Steps    = @(
        @{ Name = 'logs'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '
& "{pkg}\idd\vmon-log.ps1" -Mode current -LogDir "C:\rock5t\idd\logs" -From "VMON arrival pending \(connected mask 0x00000000 seq \d+\): confirm on the next check$" -Match "VMON arrival|VMON config applied|MONITOR_ARRIVE|FIRST_FRAME" -WaitFor "^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes " -WaitSec 30 -Order @("pending=VMON arrival pending \(connected mask 0x00000000 seq \d+\): confirm on the next check", "decision=VMON arrival \(connected mask 0x00000000\)$", "arrive=MONITOR_ARRIVE 0x00000000 slot=0 ")
"VMON-LOG exit=$LASTEXITCODE"
') }
      )
      Checks   = @(
        # 掩码 0 第一次只记"待确认"，下一次仍是 0 才报台（开发板实测两行相隔一个 2 s 轮询周期）。
        @{ Id = 'pending'; From = 'logs'; Kind = 'match'; Pattern = 'VMON arrival pending \(connected mask 0x00000000 seq \d+\): confirm on the next check$' }
        @{ Id = 'decision'; From = 'logs'; Kind = 'match'; Pattern = 'VMON arrival \(connected mask 0x00000000\)$' }
        @{ Id = 'order'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-ORDER ok=yes$' }
        @{ Id = 'first'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes ' }
      )
    }
    # DP 接着时不报告：0xE03 的掩码含 Type-C 的 DP 输出（bit2）。开关组写 HpdForceMask = 3，只盖两个 HDMI 口；DP 上接着
    #   显示器时掩码应是 0x00000004，不是 0，虚拟显示器不到达。一步做完：display-topo.ps1 读目标 2 有没有显示器（DP-SINK）
    #   与活动的虚拟显示器路径数，vmon-config.ps1 -Show 读生效的 Presence，gpudiag.ps1 disp 读掩码；等 8 s（到达要连续两次
    #   读到掩码 0，2 s 一次的轮询至少读三次）再读一次掩码与路径数。DP 上没有显示器或 Presence 不是 1 时判 SKIP：前者掩码
    #   本来就是 0，后者不看掩码。用时估算：两次 display-topo 各约 5 s（会话 1 的计划任务），两次 gpudiag 各约 2 s，加 8 s 等待；开发板实测整片约 55 s（含写开关与复原），预算取 60 s。
    @{
      Name     = 'dp-holds'
      Seconds  = 60
      Why      = 'fault injection: HpdForceMask = 3 reports both HDMI ports as not connected; with a display on the Type-C DP output the 0xE03 mask must stay 0x4 and the virtual monitor must not arrive; no restart'
      Visible  = 'none'
      Switches = @(
        @{ Name = 'HpdForceMask'; Value = 3; Scope = 'Parameters'; Restart = 'none' }
      )
      Steps    = @(
        @{ Name = 'hold'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$pw = Join-Path $PSHOME 'pwsh.exe'
function Read-Topo {
  $t = @(& $pw -NoProfile -File (Join-Path '{pkg}' 'display-topo.ps1') -Mode query 2>&1 | ForEach-Object { "$_" })
  $sink = @($t | Where-Object { $_ -match '^\s*rk target (\d+): available=True ' -and ($Matches[1] -eq '2' -or $_ -match ' child=2$') }).Count
  $vm = 0
  for ($i = 0; $i -lt $t.Count - 1; $i++) {
    if ($t[$i] -match '^\s*path\[\d+\] .*active=True' -and $t[$i + 1] -match 'monitor="RK3588 VMon"') { $vm++ }
  }
  [pscustomobject]@{ Sink = $sink; Vmon = $vm }
}
function Read-Mask([string]$Tag) {
  $c = @(& $pw -NoProfile -File (Join-Path '{pkg}' 'gpudiag.ps1') disp 2>&1 | ForEach-Object { "$_" } | Where-Object { $_ -match '^\s+connected\s' })
  if ($c.Count) { $Tag + ' ' + $c[-1].Trim() } else { $Tag + ' none: gpudiag disp printed no connected line' }
}
$a = Read-Topo
'DP-SINK ' + $(if ($a.Sink -gt 0) { 'yes' } else { 'no' })
'VMON-ACTIVE-PATHS-BEFORE ' + $a.Vmon
$cfg = @(& $pw -NoProfile -File (Join-Path '{pkg}' 'idd\vmon-config.ps1') -Show 2>&1 | ForEach-Object { "$_" } | Where-Object { $_ -match '\bpresence=(\d+)' })
if ($cfg.Count -and $cfg[-1] -match '\bpresence=(\d+)') { 'VMON-PRESENCE ' + $Matches[1] } else { 'VMON-PRESENCE ? (vmon-config.ps1 -Show printed no presence=)' }
Read-Mask 'MASK-BEFORE'
Start-Sleep -Seconds 8
Read-Mask 'MASK-AFTER'
$z = Read-Topo
'VMON-ACTIVE-PATHS-AFTER ' + $z.Vmon
'@) }
      )
      SkipWhen = @(
        @{ Id = 'no-dp'; From = 'hold'; Absent = @('(?m)^DP-SINK yes$')
          Text = 'no display on the Type-C DP output: with both HDMI ports masked the mask is really 0 and the virtual monitor arriving is correct' }
        @{ Id = 'presence'; From = 'hold'; Absent = @('(?m)^VMON-PRESENCE 1$')
          Text = 'the virtual monitor Presence is not 1 (VMON-PRESENCE gives the value): Presence 0 reports regardless of the mask' }
      )
      Checks   = @(
        @{ Id = 'mask-before'; From = 'hold'; Kind = 'match'; Pattern = '^MASK-BEFORE connected\s+dp \(mask 0x00000004\)' }
        @{ Id = 'mask-after'; From = 'hold'; Kind = 'match'; Pattern = '^MASK-AFTER connected\s+dp \(mask 0x00000004\)' }
        @{ Id = 'no-vmon'; From = 'hold'; Kind = 'match'; Pattern = '^VMON-ACTIVE-PATHS-AFTER 0$' }
        @{ Id = 'readings'; From = 'hold'; Kind = 'info'; Pattern = '^(DP-SINK|VMON-PRESENCE|VMON-ACTIVE-PATHS-BEFORE) ' }
      )
    }
  )
}
