# 显示器报告的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”与“开发板切片”两节。
# 切片不写开关：arrive、count、device-restart、enable-cycle 第一步用 vmon-config.ps1 设产品设置 Presence 0、Count 1
#   （two-paths 设 Presence 0、Count 2；设备启用就报，不看 HDMI 口接了什么，任意接法都能跑）并读回 applied 行，末步
#   restore 用 -Reset 回到缺省并读回。
#   运行器没有 finally：执行层"一步失败或超时只记这一步，后面的步骤照常运行"（tools\ci\lib\board-exec.ps1 文件头），
#   这几片不写 Premise，前面任何一步失败都不会跳过 restore。Presence、Count 在设备硬件键里，停用、启用与重启设备都不丢。
# 驱动日志由包里的 idd\vmon-log.ps1 取，不按行首时刻截取：行首只有时刻、没有日期，进程号会被之后的宿主重用，新宿主
#   接着旧文件追加。-Mode current 取当前宿主最后一次 D0_ENTRY 起的行；-Mode mark 记下各份日志的字节数，之后 -Mode since
#   只取标记之后写入的行。判“到达”读 current（第 0 台可能在本片之前就已在场），判“某一步引起的变化”在那一步之前打标记。
#   行数与先后由 vmon-log.ps1 的 -Count、-Order 算（汇总行 VMON-COUNTS、VMON-ORDER），步骤里不另写计数循环。
#   汇总行（VMON-SLOT、VMON-ARRIVE-SLOTS 等）的含义见 testing.md。
# 等首帧最多 30 s：开发板实测从 D0_ENTRY 到 FIRST_FRAME 约 7 s，30 s 留四倍余量，短于驱动自己的 60 s 首帧看门狗。
# 虚拟显示器的标识（ContainerId）从全部在场的显示器设备读（Get-PnpDeviceProperty，与显示路径是否活动无关，会话 0 可读）；
#   ContainerId 与连接器号取自驱动的常量表，由 idd\test\test-vmon-identity.ps1 在电脑上核对。
# ccd-topo.ps1 的每行带 "[yyyy-MM-dd HH:mm:ss.fff] " 前缀，拓扑判据的正则写上这段前缀。
# 台数、离开次序、停用启用都按 testing.md 的“开发板测试”第 1～8 项；日志行原文与台号只在这里判。
# restore 的 reset 判据只判 applied 行的模式形状 \d+x\d+@\d+，不写死分辨率与刷新：缺省 Mode 1920x1080@60 是驱动常量
#   （docs/virtual-display/config/modes/README.md），写进判据会被 board-topology 当成写死拓扑常数；presence=1、
#   count=1 是缺省值本身、不属该规则的范围，照旧写死。
# 切片不画测试画面；虚拟显示器到达与离开时系统扩展或收回桌面，实体显示器可能黑一下，见各片的 Screen。
# two-paths 另用 ccd-topo.ps1 -Mode extend 让两台都进活动路径；末步复原之后 Windows 按数据库里这组显示器的记录恢复
#   原拓扑 [推断]，首次上板后用 display-topo.ps1 -Mode query 核一次。
# 取日志与取拓扑的步骤在电脑上按开发板证据回放：idd\test\test-vmon-log.ps1。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VDP-DRV-MON'
  Title   = 'Virtual monitor report: arrival identity, count changes, identity across a device restart, and enable cycles'
  Minutes = 10
  Visible = 'none'
  # 按改动选这份判据时只看本模块自己的代码：槽位与标识、到达与离开、认台号、取日志。
  Paths   = @('idd/rk3588idd.cpp', 'idd/idd_vmon_policy.h', 'idd/ccd-topo.ps1', 'idd/vmon-log.ps1', 'idd/vmon-config.ps1')

  Slices  = @(
    # 第 1 条：产品设置 Presence 0、Count 1 下一台按固定标识到达；拓扑查询在会话 1 里读（显示配置按会话各一份）。
    # Presence 1 时"连读两次掩码 0 才报台"的判断属于启用策略，在 VDP-CFG-POL 的 presence1 切片判；本片判 Presence 0 的
    #   报台决定：运行中由 1 设为 0 时是 "VMON config gen=… presence=0 … (changed: …presence…)"，启动时已是 0 时是
    #   "VMON arrival (presence=0: …)"（rk3588idd.cpp 的 VmonConfigTick 与 FinishInit）。
    # Seconds：开发板实测改前 53.0 s，其中组首写 HpdForceMask 后驱动连读两次掩码约 4 s。本片 4 步：before 设值读回
    #   （至多一个 2 s 轮询）并等显示器出现，约 5 s；logs 等首帧（开发板实测到达之后约 3 s）并读标识，约 5 s；会话 1 的
    #   topo，开发板实测 BG-START 到 BG-END 7 s，加上转会话约 10 s；restore 约 3 s。
    @{
      Name     = 'arrive'
      # 12-07 开发板实测（30.0.1207.24，PSRP 长连）整片 42.2 s，按它留余量。
      Seconds  = 55
      # 步骤里的固定等待：before 每 0.5 s 查一次显示器设备、上限 15 s（系统不为"显示器设备出现"给事件），logs 的日志行由
      #   vmon-log.ps1 -WaitFor 等（上限 30 s）。有界的轮询加固定间隔是这里唯一的等法，40 秒量级的预算做法同 -WaitFor。
      Why      = 'the before step polls the PnP monitor list every 0.5 s for up to 15 s, and the logs step waits up to 30 s for the first frame with vmon-log.ps1 -WaitFor: Windows has no event for a monitor device appearing or a frame being presented, so a bounded poll with a fixed interval is the only wait (platform constraint), the same basis as -WaitFor; 42.2 s measured on the board (30.0.1207.24)'
      Visible  = 'slow'
      Screen   = 'No test pattern. Windows extends the desktop onto the virtual monitor and takes it back at the end; the physical monitor may blank once per topology change, seconds apart.'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (ccd-topo reads the display configuration of session 1)' }
      )
      Steps    = @(
        # 设备状态，再设 Presence 0、Count 1 并读回 applied 行；之后等一台虚拟显示器在场。
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1)
if ($d) { $p = if ($null -ne $d.ConfigManagerErrorCode) { [int]$d.ConfigManagerErrorCode } else { -1 }; "VMON-DEVICE $($d.InstanceId) status=$($d.Status) problem=$p" }
else { "VMON-DEVICE none status=none problem=none" }
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Presence 0 -Count 1 -WaitSec 10
"VMON-APPLY exit=$LASTEXITCODE"
$deadline = (Get-Date).AddSeconds(15)
while ($true) {
  $ms = @(Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "RK3588 VMon" })
  if ($ms.Count -ge 1 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
"VMON-MONITORS $($ms.Count)"
foreach ($x in $ms) { "VMON-MONITOR $($x.Status) $($x.FriendlyName)" }
') }
        # 当前宿主最后一次 D0_ENTRY 起的驱动日志，等到第 0 台有首帧；再读每台在场虚拟显示器的 ContainerId。
        @{ Name = 'logs'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$o = @(& "{pkg}\idd\vmon-log.ps1" -Mode current -LogDir "C:\rock5t\idd\logs" -Match "VMON arrival|VMON config gen=|MONITOR_CREATE|MONITOR_ARRIVE|FIRST_FRAME" -WaitFor "^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes " -WaitSec 30)
$rc = $LASTEXITCODE
$o
"VMON-LOG exit=$rc"
foreach ($x in @(Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "RK3588 VMon" })) {
  $c = "unavailable"
  try {
    $g = [guid]::Empty
    $v = [string](Get-PnpDeviceProperty -InstanceId $x.InstanceId -KeyName "DEVPKEY_Device_ContainerId" -ErrorAction Stop).Data
    if ([guid]::TryParse($v.Trim([char[]]@("{", "}")), [ref]$g)) { $c = $g.ToString("D") }
  } catch { }
  "VMON-IDENT container=$c instance=$($x.InstanceId) name=$($x.FriendlyName)"
}
') }
        # 会话 1 的活动路径：第 0 台出过首帧，系统已把它接进桌面。
        @{ Name = 'topo'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$o = @(& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\ccd-topo.ps1" -Mode query)
$o | ForEach-Object { "VMON-TOPO $_" }
') }
        # 回到缺省并读回；无论前面各步成败都运行（见文件头）。
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Reset -WaitSec 10
"VMON-RESET exit=$LASTEXITCODE"
') }
      )
      Checks   = @(
        @{ Id = 'device'; From = 'before'; Kind = 'match'; Pattern = '^VMON-DEVICE .* status=OK problem=0$' }
        # 写进驱动读的硬件键（readback）并由驱动确认报一台（取值原本就相同时是 unchanged 一行）。
        @{ Id = 'config'; From = 'before'; Kind = 'match'; Pattern = '^readback presence=0 count=1 mode=\S+$' }
        @{ Id = 'apply0'; From = 'before'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=0 count=1 mode=\d+x\d+@\d+ reported=1( \(unchanged\))?$' }
        @{ Id = 'monitors'; From = 'before'; Kind = 'match'; Pattern = '^VMON-MONITORS 1$' }
        @{ Id = 'name'; From = 'before'; Kind = 'match'; Pattern = '^VMON-MONITOR OK .*RK3588 VMon\)?$' }
        @{ Id = 'decision'; From = 'logs'; Kind = 'match'
          Pattern = 'VMON (arrival \(presence=0: reported without reading the connected mask\)$|config gen=\d+ presence=0 count=1 mode=\S+ \(changed: \S*presence)' }
        @{ Id = 'create'; From = 'logs'; Kind = 'match'; Pattern = 'MONITOR_CREATE 0x00000000 slot=0 ' }
        @{ Id = 'arrive'; From = 'logs'; Kind = 'match'; Pattern = 'MONITOR_ARRIVE 0x00000000 slot=0 ' }
        @{ Id = 'first'; From = 'logs'; Kind = 'match'; Pattern = 'FIRST_FRAME mode=\S+ tid=\d+ slot=0$' }
        # Count 为 1：这次 D0 里只到达第 0 台。
        @{ Id = 'slots'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-ARRIVE-SLOTS 0$' }
        @{ Id = 'slot0'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes ' }
        # 第 0 台（名字不带台号）的 ContainerId 末字节 0x50；完整 GUID 是 kMonitorContainerIds[0]。
        @{ Id = 'identity'; From = 'logs'; Kind = 'match'
          Pattern = '^VMON-IDENT container=[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{10}50 instance=\S+ name=.*RK3588 VMon\)?$' }
        @{ Id = 'idd'; From = 'topo'; Kind = 'match'
          Pattern = '^VMON-TOPO \[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}\] path\[\d+\] active=True .* idd=True' }
        # 显示器名在部分会话里报成 Generic PnP Monitor（见 testing.md 的验证记录），因此只记录拓扑里的名字。
        @{ Id = 'topo-name'; From = 'topo'; Kind = 'info'; Pattern = '^VMON-TOPO \[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}\] path\[\d+\]   monitor=' }
        # 还原之后：Presence 回 1，HDMI 口接着显示器时第 0 台离开，所以 reported 不定。
        @{ Id = 'reset'; From = 'restore'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=1 count=1 mode=\d+x\d+@\d+ reported=\d+( \(unchanged\))?$' }
        @{ Id = 'reset-exit'; From = 'restore'; Kind = 'match'; Pattern = '^VMON-RESET exit=0$' }
        @{ Id = 'restored'; From = 'restore'; Kind = 'match'; Pattern = '^readback presence=- count=- mode=-$' }
      )
    }
    # 第 2 条：不停用设备改台数。先用 vmon-config.ps1 设 Presence 0、Count 1（产品设置：设备启用就报，不看 HDMI 口
    # 接了什么）并读回 applied 行，第 0 台到达并出首帧之后 Count 4 → 第 1～3 台到达；Count 1 → 3 台按 3、2、1 离开，
    # 第 0 台不停。两次改动都在同一个标记之后，宿主不换（只有一份日志有新行、没有 D0_ENTRY）。
    # 还原放在末步 restore：运行器没有 finally，靠的是执行层"一步失败或超时只记这一步，后面的步骤照常运行"
    # （tools\ci\lib\board-exec.ps1 文件头）；本片不写 Premise，前面任何一步失败都不会跳过 restore。
    # 写值都经 vmon-config.ps1：它用 CM_Open_DevNode_Key 打开驱动读的同一个设备硬件键，写完读回一行 readback。
    # Seconds：开发板实测改前的本片 171.1 s，其中 2 次 20 s 的 applied 超时与 3 次 30 s 的等待共 130 s 是失败时才有的
    # 等待，其余 10 步约 41 s；本片 9 步，加上三次生效（每次至多一个 2 s 轮询周期）与第 1～3 台的首帧，预计 45 s 以内。
    @{
      Name     = 'count'
      # 12-07 开发板实测（30.0.1207.24，PSRP 长连）整片 49.2 s，按它留余量。
      Seconds  = 60
      # 步骤里的固定等待：count4 与 count1 每 0.5 s 查一次显示器设备、上限 15 s（等四台、等剩一台），ready/logs4/logs1/now1
      #   的日志行由 vmon-log.ps1 -WaitFor 等（上限 30 s）。系统既不为"显示器设备出现/离开"给事件，台数变化也只写在驱动
      #   日志里，有界轮询加固定间隔是这里唯一的等法；台数改动本身仍是 vmon-config.ps1 读回 applied 行确认。
      Why      = 'count4 and count1 poll the PnP monitor list every 0.5 s with a 15 s cap, and ready, logs4, logs1 and now1 wait on the driver log with vmon-log.ps1 -WaitFor (30 s cap): Windows has no event for a monitor device appearing or departing, so a bounded poll with a fixed interval is the only wait (platform constraint), the same basis as -WaitFor; the count change itself is still confirmed by the read-back applied line; 49.2 s measured on the board (30.0.1207.24)'
      Visible  = 'slow'
      Screen   = 'No test pattern. Windows extends the desktop onto 3 more virtual monitors and back; the physical monitor may blank once per topology change, seconds apart.'
      Steps    = @(
        # 设备状态，再设 Presence 0、Count 1 并读回 applied 行；之后等系统里只剩一台虚拟显示器。
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1)
if ($d) { $p = if ($null -ne $d.ConfigManagerErrorCode) { [int]$d.ConfigManagerErrorCode } else { -1 }; "VMON-DEVICE $($d.InstanceId) status=$($d.Status) problem=$p" }
else { "VMON-DEVICE none status=none problem=none" }
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Presence 0 -Count 1 -WaitSec 10
"VMON-APPLY exit=$LASTEXITCODE"
') }
        # 改台数之前第 0 台要已到达并出首帧（上一步把 Presence 由 1 设为 0 时，它在上一步末尾才开始到达）。
        @{ Name = 'ready'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'current', '-LogDir', 'C:\rock5t\idd\logs', '-NoLines'
            '-WaitFor', '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes ', '-WaitSec', '30') }
        @{ Name = 'logmark'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'mark', '-LogDir', 'C:\rock5t\idd\logs'
            '-MarkFile', 'C:\rock5t\tmp\vmon-logmark.txt') }
        # Count = 4：读回 applied 行，再等四台在场（显示器设备在驱动报到达后一两秒内出现，15 s 是失败时的上限）。
        @{ Name = 'count4'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Count 4 -WaitSec 10
"VMON-APPLY exit=$LASTEXITCODE"
$deadline = (Get-Date).AddSeconds(15)
while ($true) {
  $ms = @(Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "RK3588 VMon" })
  if ($ms.Count -ge 4 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
"VMON-MONITORS $($ms.Count)"
foreach ($x in $ms) { "VMON-MONITOR $($x.Status) $($x.FriendlyName)" }
') }
        # 标记之后的到达与首帧台号：第 0 台已在场，不再到达；它的取帧线程被系统重派时会再写一次首帧，所以首帧台号可以带 0。
        @{ Name = 'logs4'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'since', '-LogDir', 'C:\rock5t\idd\logs'
            '-MarkFile', 'C:\rock5t\tmp\vmon-logmark.txt', '-Match', 'D0_ENTRY|MONITOR_CREATE|MONITOR_ARRIVE|FIRST_FRAME|MONITOR_STOP'
            '-WaitFor', '^VMON-FIRST-SLOTS (0,)?1,2,3$', '-WaitSec', '30') }
        # Count = 1：读回 applied 行，再等只剩一台。
        @{ Name = 'count1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Count 1 -WaitSec 10
"VMON-APPLY exit=$LASTEXITCODE"
$deadline = (Get-Date).AddSeconds(15)
while ($true) {
  $ms = @(Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "RK3588 VMon" })
  if ($ms.Count -le 1 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
"VMON-MONITORS $($ms.Count)"
') }
        # 标记之后的离开次序；整段只有一份日志有新行、没有 D0_ENTRY：宿主进程没有换。
        @{ Name = 'logs1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'since', '-LogDir', 'C:\rock5t\idd\logs'
            '-MarkFile', 'C:\rock5t\tmp\vmon-logmark.txt', '-Match', 'D0_ENTRY|MONITOR_STOP|MONITOR_DEPART'
            '-WaitFor', '^VMON-DEPART-ORDER 3,2,1$', '-WaitSec', '30') }
        # 留下的第 0 台：仍是到达状态，取帧线程在运行。线程被系统重派的那一刻（旧线程已退出、新线程未起）读到 running=no，
        # 所以等它回到 yes。
        @{ Name = 'now1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'current', '-LogDir', 'C:\rock5t\idd\logs', '-NoLines'
            '-WaitFor', '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=\d+ running=yes$', '-WaitSec', '30') }
        # 回到缺省：删掉三个值并读回 applied 行（Presence 1、Count 1，Mode 回驱动缺省 1920x1080@60，见
        # docs/virtual-display/config/modes/README.md；判据只判模式形状，不写死这个常数）。readback 一行是删后从设备
        # 硬件键读回的三个值。无论前面各步成败都运行（见本片开头的说明）。
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Reset -WaitSec 10
"VMON-RESET exit=$LASTEXITCODE"
') }
      )
      Checks   = @(
        @{ Id = 'device'; From = 'before'; Kind = 'match'; Pattern = '^VMON-DEVICE .* status=OK problem=0$' }
        # 设之前的配置：驱动读到写进硬件键的 Presence 0、Count 1，报一台（取值原本就相同时是 unchanged 一行）。
        @{ Id = 'config'; From = 'before'; Kind = 'match'; Pattern = '^readback presence=0 count=1 mode=\S+$' }
        @{ Id = 'apply0'; From = 'before'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=0 count=1 mode=\d+x\d+@\d+ reported=1( \(unchanged\))?$' }
        @{ Id = 'apply4'; From = 'count4'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=0 count=4 mode=\d+x\d+@\d+ reported=4$' }
        @{ Id = 'key4'; From = 'count4'; Kind = 'match'; Pattern = '^readback presence=0 count=4 mode=\S+$' }
        @{ Id = 'monitors4'; From = 'count4'; Kind = 'match'; Pattern = '^VMON-MONITORS 4$' }
        @{ Id = 'name0'; From = 'count4'; Kind = 'match'; Pattern = '^VMON-MONITOR OK .*RK3588 VMon\)?$' }
        @{ Id = 'name1'; From = 'count4'; Kind = 'match'; Pattern = '^VMON-MONITOR OK .*RK3588 VMon 2\)?$' }
        @{ Id = 'name2'; From = 'count4'; Kind = 'match'; Pattern = '^VMON-MONITOR OK .*RK3588 VMon 3\)?$' }
        @{ Id = 'name3'; From = 'count4'; Kind = 'match'; Pattern = '^VMON-MONITOR OK .*RK3588 VMon 4\)?$' }
        # 四槽齐全 = 改动前在场的第 0 台（ready）+ 标记之后建立、到达并出首帧的第 1～3 台；第 0 台没有被停下重报。
        @{ Id = 'ready'; From = 'ready'; Kind = 'match'; Pattern = '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes ' }
        @{ Id = 'create-slots'; From = 'logs4'; Kind = 'match'; Pattern = '^VMON-CREATE-SLOTS 1,2,3$' }
        @{ Id = 'arrive-slots'; From = 'logs4'; Kind = 'match'; Pattern = '^VMON-ARRIVE-SLOTS 1,2,3$' }
        @{ Id = 'first-slots'; From = 'logs4'; Kind = 'match'; Pattern = '^VMON-FIRST-SLOTS (0,)?1,2,3$' }
        @{ Id = 'no-stop'; From = 'logs4'; Kind = 'match'; Pattern = '^VMON-STOP-ORDER none$' }
        @{ Id = 'apply1'; From = 'count1'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=0 count=1 mode=\d+x\d+@\d+ reported=1$' }
        @{ Id = 'monitors1'; From = 'count1'; Kind = 'match'; Pattern = '^VMON-MONITORS 1$' }
        @{ Id = 'stop'; From = 'logs1'; Kind = 'match'; Pattern = '^VMON-STOP-ORDER 3,2,1$' }
        @{ Id = 'depart'; From = 'logs1'; Kind = 'match'; Pattern = '^VMON-DEPART-ORDER 3,2,1$' }
        @{ Id = 'logname'; From = 'logs1'; Kind = 'match'; Pattern = '^VMON-LOGSEL mode=since files=rk3588idd-\d+\.log lines=\d+$' }
        @{ Id = 'no-d0'; From = 'logs1'; Kind = 'match'; Pattern = '^VMON-D0-ENTRY 0$' }
        @{ Id = 'slot0'; From = 'now1'; Kind = 'match'
          Pattern = '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes thread=\d+ running=yes$' }
        # 还原之后的配置：Presence 回 1，HDMI 口接着显示器时第 0 台离开，所以 reported 不定。
        @{ Id = 'reset'; From = 'restore'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=1 count=1 mode=\d+x\d+@\d+ reported=\d+( \(unchanged\))?$' }
        @{ Id = 'reset-exit'; From = 'restore'; Kind = 'match'; Pattern = '^VMON-RESET exit=0$' }
        @{ Id = 'restored'; From = 'restore'; Kind = 'match'; Pattern = '^readback presence=- count=- mode=-$' }
      )
    }

    # 第 4 条：重启虚拟显示器设备一次。旧宿主 D0 退出的四行依次出现，新宿主重新初始化、建台并出首帧，先后由
    #   vmon-log.ps1 -Order 判；重启前后第 0 台的 ContainerId 相同。重启换了宿主进程并重新初始化适配器（第二次
    #   ADAPTER_INIT_FINISHED；驱动报的 LUID 前后各记一次，变不变只记录），本片由此核对标识不随宿主与适配器重建而变。
    #   不写整板重启的切片（开发板实测一次整板重启连等开机约 240 s）；重启前后要看的各项由哪一片覆盖见 testing.md 的
    #   "开发板切片"。
    # Seconds：开发板实测改前 37.5 s（4 步；Presence 1 时新宿主连读两次掩码约 4 s 才报台）。本片 6 步：before 设值读回约
    #   4 s；ident 等首帧并读标识约 3 s；logmark 约 1 s；restart 约 3 s；logs 等新宿主首帧（Presence 0 启动即报台，开发板
    #   实测到达之后约 3 s 出首帧）并读标识约 5 s；restore 约 3 s；另每步约 1 s 的远程调用。
    @{
      Name     = 'device-restart'
      # 12-07 开发板实测（30.0.1207.24，PSRP 长连）整片 35.2 s，按它留余量。
      Seconds  = 50
      # 步骤里的固定等待：ident 与 logs 每 0.5 s 查一次显示器设备、上限 15 s；restart 每 0.5 s 读一次刚重启设备的问题码、
      #   上限 60 s；日志行由 vmon-log.ps1 -WaitFor 等（上限 30 s）。重启设备本身是本片被测对象，系统也不为设备出现给事件，
      #   有界轮询加固定间隔是这里唯一的等法。
      Why      = 'ident and logs poll the PnP monitor list every 0.5 s for up to 15 s, restart polls the restarted device for problem code 0 every 0.5 s for up to 60 s, and the log lines are awaited with vmon-log.ps1 -WaitFor: the device restart is the subject under test, and Windows has no event for a monitor device appearing, so a bounded poll with a fixed interval is the only wait; 35.2 s measured on the board (30.0.1207.24)'
      Visible  = 'slow'
      Screen   = 'No test pattern. The virtual monitor goes and comes back once and goes at the end; Windows moves the desktop off it and back; the physical monitor may blank once per topology change, seconds apart.'
      Steps    = @(
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1)
if ($d) { $p = if ($null -ne $d.ConfigManagerErrorCode) { [int]$d.ConfigManagerErrorCode } else { -1 }; "VMON-DEVICE $($d.InstanceId) status=$($d.Status) problem=$p" }
else { "VMON-DEVICE none status=none problem=none" }
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Presence 0 -Count 1 -WaitSec 10
"VMON-APPLY exit=$LASTEXITCODE"
') }
        # 重启之前：第 0 台在取帧；记下它的 ContainerId 与驱动报的适配器 LUID（标识文件在 C:\rock5t\tmp）。
        @{ Name = 'ident'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$o = @(& "{pkg}\idd\vmon-log.ps1" -Mode current -LogDir "C:\rock5t\idd\logs" -Match "MONITOR_ARRIVE 0x" -WaitFor "^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes " -WaitSec 30)
$rc = $LASTEXITCODE
$o
"VMON-LOG exit=$rc"
$luid = "-"
foreach ($l in $o) { if ("$l" -match "MONITOR_ARRIVE 0x00000000 slot=0 OsAdapterLuid=(\S+)") { $luid = $Matches[1] } }
$deadline = (Get-Date).AddSeconds(15)
while ($true) {
  $ms = @(Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "RK3588 VMon" })
  if ($ms.Count -ge 1 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
"VMON-MONITORS $($ms.Count)"
$c0 = "none"
foreach ($x in $ms) {
  $c = "unavailable"
  try {
    $g = [guid]::Empty
    $v = [string](Get-PnpDeviceProperty -InstanceId $x.InstanceId -KeyName "DEVPKEY_Device_ContainerId" -ErrorAction Stop).Data
    if ([guid]::TryParse($v.Trim([char[]]@("{", "}")), [ref]$g)) { $c = $g.ToString("D") }
  } catch { }
  "VMON-IDENT container=$c instance=$($x.InstanceId) name=$($x.FriendlyName)"
  if ($x.FriendlyName -match "RK3588 VMon\)?$") { $c0 = $c }
}
New-Item -ItemType Directory -Force -Path "C:\rock5t\tmp" | Out-Null
Set-Content -LiteralPath "C:\rock5t\tmp\vmon-ident.txt" -Value @($c0, $luid) -Encoding ascii
') }
        @{ Name = 'logmark'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'mark', '-LogDir', 'C:\rock5t\idd\logs'
            '-MarkFile', 'C:\rock5t\tmp\vmon-logmark.txt') }
        @{ Name = 'restart'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '
$d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1)
if (-not $d) { "VMON-RESTART no-device"; exit 4 }
$id = $d.InstanceId
& pnputil.exe /restart-device $id
"VMON-RESTART exit=$LASTEXITCODE"
$deadline = (Get-Date).AddSeconds(60)
$x = $null; $p = -1
while ($true) {
  $x = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue
  $p = if ($x -and $null -ne $x.ConfigManagerErrorCode) { [int]$x.ConfigManagerErrorCode } else { -1 }
  if (($x -and $x.Status -eq "OK" -and $p -eq 0) -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
"VMON-RESTART status=$(if ($x) { $x.Status } else { "absent" }) problem=$p"
') }
        # 标记之后的全部行（旧宿主的 D0 退出、新宿主的初始化与建台），等到第 0 台出首帧；先后由 -Order 判。
        # 再读重启之后第 0 台的 ContainerId，与 ident 记下的比较；LUID 前后各一个，只记录。
        @{ Name = 'logs'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$o = @(& "{pkg}\idd\vmon-log.ps1" -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile "C:\rock5t\tmp\vmon-logmark.txt" -WaitFor "^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes " -WaitSec 30 -Order @("exit=D0_EXIT target=\d+:", "stopped=D0_EXIT poll timer, work items and watchdog stopped after \d+ ms", "reset=D0_EXIT recovery reset for the next adapter:", "done=D0_EXIT done: \d+ monitor slots cleared", "init=ADAPTER_INIT_FINISHED status=0x00000000", "create=MONITOR_CREATE 0x00000000 slot=0", "first=FIRST_FRAME mode=\S+ tid=\d+ slot=0"))
$rc = $LASTEXITCODE
$o
"VMON-LOG exit=$rc"
$luid = "-"
foreach ($l in $o) { if ("$l" -match "MONITOR_ARRIVE 0x00000000 slot=0 OsAdapterLuid=(\S+)") { $luid = $Matches[1] } }
$deadline = (Get-Date).AddSeconds(15)
while ($true) {
  $ms = @(Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "RK3588 VMon" })
  if ($ms.Count -ge 1 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
"VMON-MONITORS $($ms.Count)"
$c0 = "none"
foreach ($x in $ms) {
  $c = "unavailable"
  try {
    $g = [guid]::Empty
    $v = [string](Get-PnpDeviceProperty -InstanceId $x.InstanceId -KeyName "DEVPKEY_Device_ContainerId" -ErrorAction Stop).Data
    if ([guid]::TryParse($v.Trim([char[]]@("{", "}")), [ref]$g)) { $c = $g.ToString("D") }
  } catch { }
  "VMON-IDENT container=$c instance=$($x.InstanceId) name=$($x.FriendlyName)"
  if ($x.FriendlyName -match "RK3588 VMon\)?$") { $c0 = $c }
}
$before = @("none", "-")
if (Test-Path -LiteralPath "C:\rock5t\tmp\vmon-ident.txt") { $before = @([IO.File]::ReadAllLines("C:\rock5t\tmp\vmon-ident.txt")) + @("-") }
"VMON-IDENT same=$(if ($before[0] -ceq $c0 -and $c0 -match "^[0-9a-f]{8}-") { "yes" } else { "no" }) before=$($before[0]) after=$c0"
"VMON-LUID before=$($before[1]) after=$luid changed=$(if ($before[1] -cne $luid) { "yes" } else { "no" })"
') }
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Reset -WaitSec 10
"VMON-RESET exit=$LASTEXITCODE"
') }
      )
      Checks   = @(
        @{ Id = 'device'; From = 'before'; Kind = 'match'; Pattern = '^VMON-DEVICE .* status=OK problem=0$' }
        @{ Id = 'config'; From = 'before'; Kind = 'match'; Pattern = '^readback presence=0 count=1 mode=\S+$' }
        @{ Id = 'apply0'; From = 'before'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=0 count=1 mode=\d+x\d+@\d+ reported=1( \(unchanged\))?$' }
        # 重启之前：第 0 台在取帧，在场一台，ContainerId 末字节 0x50。
        @{ Id = 'ready'; From = 'ident'; Kind = 'match'; Pattern = '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes ' }
        @{ Id = 'monitors'; From = 'ident'; Kind = 'match'; Pattern = '^VMON-MONITORS 1$' }
        @{ Id = 'ident-before'; From = 'ident'; Kind = 'match'
          Pattern = '^VMON-IDENT container=[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{10}50 instance=\S+ name=.*RK3588 VMon\)?$' }
        @{ Id = 'restart-exit'; From = 'restart'; Kind = 'match'; Pattern = '^VMON-RESTART exit=0$' }
        @{ Id = 'restart-status'; From = 'restart'; Kind = 'match'; Pattern = '^VMON-RESTART status=OK problem=0$' }
        @{ Id = 'd0-exit'; From = 'logs'; Kind = 'match'; Pattern = 'D0_EXIT target=\d+:' }
        @{ Id = 'd0-stopped'; From = 'logs'; Kind = 'match'; Pattern = 'D0_EXIT poll timer, work items and watchdog stopped after \d+ ms' }
        @{ Id = 'd0-reset'; From = 'logs'; Kind = 'match'; Pattern = 'D0_EXIT recovery reset for the next adapter:' }
        @{ Id = 'd0-done'; From = 'logs'; Kind = 'match'; Pattern = 'D0_EXIT done: \d+ monitor slots cleared' }
        @{ Id = 'init'; From = 'logs'; Kind = 'match'; Pattern = 'ADAPTER_INIT_FINISHED status=0x00000000' }
        @{ Id = 'create'; From = 'logs'; Kind = 'match'; Pattern = 'MONITOR_CREATE 0x00000000 slot=0' }
        @{ Id = 'first'; From = 'logs'; Kind = 'match'; Pattern = 'FIRST_FRAME mode=\S+ tid=\d+ slot=0' }
        @{ Id = 'order'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-ORDER ok=yes$' }
        @{ Id = 'counts'; From = 'logs'; Kind = 'match'
          Pattern = '^VMON-COUNTS exit=[1-9]\d* stopped=[1-9]\d* reset=[1-9]\d* done=\d+ init=[1-9]\d* create=[1-9]\d* first=[1-9]\d*$' }
        @{ Id = 'no-create-fail'; From = 'logs'; Kind = 'absent'; Pattern = 'MONITOR_CREATE slot=\d+ failed' }
        @{ Id = 'no-arrive-fail'; From = 'logs'; Kind = 'absent'; Pattern = 'MONITOR_ARRIVE slot=\d+ failed' }
        @{ Id = 'slot0'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes ' }
        # 换了宿主（标记之后有 D0_ENTRY），第 0 台在新适配器上到达；系统把它接回活动路径（COMMIT_MODES 里有活动路径）。
        @{ Id = 'd0'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-D0-ENTRY [1-9]\d*$' }
        @{ Id = 'arrive'; From = 'logs'; Kind = 'match'; Pattern = 'MONITOR_ARRIVE 0x00000000 slot=0 ' }
        @{ Id = 'commit'; From = 'logs'; Kind = 'match'; Pattern = 'COMMIT_MODES paths=\d+ active=[1-9]\d*$' }
        @{ Id = 'monitors2'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-MONITORS 1$' }
        # 重启前后第 0 台的 ContainerId 逐字相同，末字节 0x50。
        @{ Id = 'same'; From = 'logs'; Kind = 'match'
          Pattern = '^VMON-IDENT same=yes before=[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{10}50 after=[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{10}50$' }
        @{ Id = 'luid'; From = 'logs'; Kind = 'info'; Pattern = '^VMON-LUID ' }
        @{ Id = 'reset'; From = 'restore'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=1 count=1 mode=\d+x\d+@\d+ reported=\d+( \(unchanged\))?$' }
        @{ Id = 'reset-exit'; From = 'restore'; Kind = 'match'; Pattern = '^VMON-RESET exit=0$' }
        @{ Id = 'restored'; From = 'restore'; Kind = 'match'; Pattern = '^readback presence=- count=- mode=-$' }
      )
    }

    # 第 5 条：停用、启用 3 次。每次启用后第 0 台到达并出首帧（等到为止，再停用下一次）；清理回调写出台号、线程与
    #   D0 阶段；没有 by=cleanup 的交接；交接之后没有 stopped_by=none 的删除；watchdog 停下之后同一宿主不再武装。
    #   线程自己出错退出时以 stopped_by=none 删交换链是设计行为（docs/virtual-display/driver/swapchain/README.md 的停止方表），只记录。
    # 次数：要防的几种拆除问题在开发板上没有复现率可依，推不出更多次数的出处，取 3 次（每次都停用一台在取帧的显示器，
    #   且第 2、3 次停用的是上一次启用起的新宿主）。D0_ENTRY、MONITOR_CLEANUP、MONITOR_ARRIVE、FIRST_FRAME 的行数下限取
    #   cycles 一步读出的实际次数（VMON-CYCLES 的第一个数），不写死。
    # Seconds：开发板实测改前 135.1 s（20 次，每次启用后只等 3 s）。本片每次约 7 s（停用并等问题码 22 约 1.5 s、打标记、
    #   启用并等 OK 约 1.5 s、Presence 0 启动即报台，开发板实测到达之后约 3 s 出首帧），3 次约 21 s；before 约 4 s，
    #   ready、logmark、logs 各约 1.5 s，restore 约 3 s。
    @{
      Name     = 'enable-cycle'
      Seconds  = 75
      Why      = 'device restart: three disable and enable cycles of the virtual display device, each waiting for problem code 22, then OK and the first frame of the new host, plus the before, ready, logmark, logs and restore steps and one remote call per step; 58.9 s measured on the board (30.0.1207.24)'
      Visible  = 'slow'
      Screen   = 'No test pattern. The virtual monitor disappears and comes back 3 times, seconds apart, and goes at the end; the physical monitor may blank once per topology change.'
      Steps    = @(
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1)
if ($d) { $p = if ($null -ne $d.ConfigManagerErrorCode) { [int]$d.ConfigManagerErrorCode } else { -1 }; "VMON-DEVICE $($d.InstanceId) status=$($d.Status) problem=$p" }
else { "VMON-DEVICE none status=none problem=none" }
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Presence 0 -Count 1 -WaitSec 10
"VMON-APPLY exit=$LASTEXITCODE"
') }
        # 第一次停用之前第 0 台已出首帧：每次停用都拆一台在取帧的显示器。
        @{ Name = 'ready'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'current', '-LogDir', 'C:\rock5t\idd\logs', '-NoLines'
            '-WaitFor', '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes ', '-WaitSec', '30') }
        @{ Name = 'logmark'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'mark', '-LogDir', 'C:\rock5t\idd\logs'
            '-MarkFile', 'C:\rock5t\tmp\vmon-logmark.txt') }
        # 每次：停用并等到问题码 22（已停用）；打一个本次的标记；启用并等到 OK；再等标记之后第 0 台出首帧（最多 30 s）。
        # 某次不成功即停，把这次标记之后的汇总行写成 VMON-CYCLE-LOG，不再接着拆。
        @{ Name = 'cycles'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Capture = @{ Name = 'runs'; Pattern = '^VMON-CYCLES (?<value>\d+) ok=\d+$' }
          Args = @('-NoProfile', '-Command', '
$d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1)
if (-not $d) { "VMON-CYCLES 0 ok=0"; exit 4 }
$id = $d.InstanceId
$log = "{pkg}\idd\vmon-log.ps1"
$mark = "C:\rock5t\tmp\vmon-cyclemark.txt"
$want = 3
$ok = 0; $n = 0
foreach ($i in 1..$want) {
  $n = $i
  & pnputil.exe /disable-device $id 2>&1 | Out-Null
  $dc = $LASTEXITCODE
  $deadline = (Get-Date).AddSeconds(20)
  $x = $null; $p = -1
  while ($true) {
    $x = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue
    $p = if ($x -and $null -ne $x.ConfigManagerErrorCode) { [int]$x.ConfigManagerErrorCode } else { -1 }
    if ($p -eq 22 -or (Get-Date) -ge $deadline) { break }
    Start-Sleep -Milliseconds 250
  }
  & $log -Mode mark -LogDir "C:\rock5t\idd\logs" -MarkFile $mark | Out-Null
  $en = "error"
  try { Enable-PnpDevice -InstanceId $id -Confirm:$false -ErrorAction Stop; $en = "ok" } catch { $en = "error" }
  $deadline = (Get-Date).AddSeconds(60)
  $x = $null; $p = -1
  while ($true) {
    $x = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue
    $p = if ($x -and $null -ne $x.ConfigManagerErrorCode) { [int]$x.ConfigManagerErrorCode } else { -1 }
    if (($x -and $x.Status -eq "OK" -and $p -eq 0) -or (Get-Date) -ge $deadline) { break }
    Start-Sleep -Milliseconds 250
  }
  $w = @(& $log -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile $mark -NoLines -WaitFor "^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes " -WaitSec 30)
  $fr = if ($LASTEXITCODE -eq 0) { "yes" } else { "no" }
  $st = if ($x) { $x.Status } else { "absent" }
  "VMON-CYCLE $i disable=$dc enable=$en status=$st problem=$p first=$fr"
  if ($en -eq "ok" -and $x -and $x.Status -eq "OK" -and $p -eq 0 -and $fr -eq "yes") { $ok++ }
  else { $w | ForEach-Object { "VMON-CYCLE-LOG $_" }; break }
}
"VMON-CYCLES $n ok=$ok"
if ($ok -ne $want) { exit 4 }
') }
        # 总标记之后的行；-Count 数四种行（不受 -Match 影响），判据的下限取 cycles 读出的次数。
        @{ Name = 'logs'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Capture = @(
            @{ Name = 'd0'; Pattern = '^VMON-COUNTS .*\bd0=(?<value>\d+)' }
            @{ Name = 'cleanup'; Pattern = '^VMON-COUNTS .*\bcleanup=(?<value>\d+)' }
            @{ Name = 'first'; Pattern = '^VMON-COUNTS .*\bfirst=(?<value>\d+)' }
            @{ Name = 'arrive'; Pattern = '^VMON-COUNTS .*\barrive=(?<value>\d+)' }
          )
          Args = @('-NoProfile', '-Command', '
& "{pkg}\idd\vmon-log.ps1" -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile "C:\rock5t\tmp\vmon-logmark.txt" -Match "D0_ENTRY|D0_EXIT|MONITOR_CREATE|MONITOR_ARRIVE|FIRST_FRAME|MONITOR_CLEANUP|THREAD_HANDOFF|WDF_DELETE before|WATCHDOG armed" -Count @("d0=^\S+ D0_ENTRY$", "cleanup=MONITOR_CLEANUP slot=\d+ processing_thread=[01] d0=(in-d0|exiting|exited)", "first=FIRST_FRAME mode=\S+ tid=\d+ slot=0$", "arrive=MONITOR_ARRIVE 0x00000000 slot=0")
"VMON-LOG exit=$LASTEXITCODE"
') }
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Reset -WaitSec 10
"VMON-RESET exit=$LASTEXITCODE"
') }
      )
      Checks   = @(
        @{ Id = 'device'; From = 'before'; Kind = 'match'; Pattern = '^VMON-DEVICE .* status=OK problem=0$' }
        @{ Id = 'config'; From = 'before'; Kind = 'match'; Pattern = '^readback presence=0 count=1 mode=\S+$' }
        @{ Id = 'apply0'; From = 'before'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=0 count=1 mode=\d+x\d+@\d+ reported=1( \(unchanged\))?$' }
        @{ Id = 'ready'; From = 'ready'; Kind = 'match'; Pattern = '^VMON-SLOT 0 state=arrived create=0x00000000 arrive=0x00000000 first=yes ' }
        @{ Id = 'cycles'; From = 'cycles'; Kind = 'match'; Pattern = '^VMON-CYCLES 3 ok=3$' }
        # 每次启用一次 D0_ENTRY、一次到达与首帧，每次停用一行清理回调：都不少于实际做的次数。
        @{ Id = 'd0'; Kind = 'value'; Value = '{d0}'; Min = '{runs}' }
        @{ Id = 'cleanup'; Kind = 'value'; Value = '{cleanup}'; Min = '{runs}' }
        @{ Id = 'first'; Kind = 'value'; Value = '{first}'; Min = '{runs}' }
        @{ Id = 'arrive'; Kind = 'value'; Value = '{arrive}'; Min = '{runs}' }
        @{ Id = 'no-handoff'; From = 'logs'; Kind = 'absent'; Pattern = 'THREAD_HANDOFF .* by=cleanup' }
        @{ Id = 'teardown'; From = 'logs'; Kind = 'match'; Pattern = '^VMON-TEARDOWN cleanup=\d+ handoff=0 wdf=0 watch=0$' }
        @{ Id = 'wdf-none'; From = 'logs'; Kind = 'info'; Pattern = 'WDF_DELETE before .* stopped_by=none$' }
        @{ Id = 'reset'; From = 'restore'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=1 count=1 mode=\d+x\d+@\d+ reported=\d+( \(unchanged\))?$' }
        @{ Id = 'reset-exit'; From = 'restore'; Kind = 'match'; Pattern = '^VMON-RESET exit=0$' }
        @{ Id = 'restored'; From = 'restore'; Kind = 'match'; Pattern = '^readback presence=- count=- mode=-$' }
      )
    }
    # 第 6 条：有两条活动虚拟显示器路径时，-Mode idd 要求点名一条。切片自己设台数与拓扑，末步复原并核对，不要人到场：
    #   before 用 vmon-config.ps1 设产品设置 Presence 0、Count 2（设备启用就报，不看 HDMI 口接了什么，任意接法都能跑）
    #   并读回 readback 与 applied 行，再等两台在场；extend 用 ccd-topo.ps1 -Mode extend（SDC_TOPOLOGY_EXTEND）让两台都进
    #   活动路径，query 重查活动路径；此时 idd 一步的 -Mode idd -DryRun 只 VALIDATE，一次 APPLY 都不调。
    # 还原放在末步 restore，同 arrive 用 -Reset 回到缺省并读回；运行器没有 finally，靠执行层"一步失败或超时只记这一步，
    #   后面的步骤照常运行"（见文件头），本片不写 Premise，前面任何一步失败都不会跳过 restore。复原之后 Count 为 1，第 1 台
    #   离开；Presence 回 1 之后第 0 台留不留看 HDMI 口的连接，所以在场台数与活动 IDD 路径都判"至多一条"。
    # 复原之后 Windows 按数据库里这组显示器的记录恢复原拓扑 [推断]；首次上板后用 display-topo.ps1 -Mode query 核一次。
    @{
      Name     = 'two-paths'
      Minutes  = 5
      Seconds  = 100
      Why      = 'six steps, four of them in the console session (extend, query, idd, after; the query and after loops wait at most 10 s), and two service steps that set Presence 0 / Count 2 and reset, each waiting at most 15 s for the monitors; estimated from the arrive slice measured on the board (65 s for four steps with one console step, 9 s from BG-START to BG-END), not yet measured as a whole'
      Visible  = 'slow'
      Screen   = 'No test pattern. Windows extends the desktop onto two virtual monitors and takes the second one back at the end; the physical monitor may blank once per topology change, seconds apart.'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the display configuration and ccd-topo are per session)' }
      )
      Steps    = @(
        # 设备状态，再设 Presence 0、Count 2 并读回 applied 行；之后等两台在场（15 s 是失败时的上限，同 count 一片）。
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1)
if ($d) { $p = if ($null -ne $d.ConfigManagerErrorCode) { [int]$d.ConfigManagerErrorCode } else { -1 }; "VMON-DEVICE $($d.InstanceId) status=$($d.Status) problem=$p" }
else { "VMON-DEVICE none status=none problem=none" }
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Presence 0 -Count 2 -WaitSec 10
"VMON-APPLY exit=$LASTEXITCODE"
$deadline = (Get-Date).AddSeconds(15)
while ($true) {
  $ms = @(Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "RK3588 VMon" })
  if ($ms.Count -ge 2 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
"VMON-MONITORS $($ms.Count)"
foreach ($x in $ms) { "VMON-MONITOR $($x.Status) $($x.FriendlyName)" }
') }
        # SDC_TOPOLOGY_EXTEND 让两台都进活动路径（HDMI 口上的显示器照旧在扩展桌面里）。ccd-topo.ps1 的 Apply-Topology
        # 只打 before / after 两段与 SetDisplayConfig 的返回码，不打 idd identity 行；活动路径由下一步单独查。
        @{ Name = 'extend'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '
$o = @(& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\ccd-topo.ps1" -Mode extend)
$o | ForEach-Object { "VMON-EXTEND-LOG $_" }
"VMON-EXTEND exit=$LASTEXITCODE"
') }
        # ccd-topo.ps1 的 -WaitSec 只给 -Mode idd 等"恰好一条活动路径"用，-Mode extend 不看它；所以切换之后在这里
        # 每 0.5 s 查一次，10 s 内等到两条 idd identity 行或到时限。
        @{ Name = 'query'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '
$deadline = (Get-Date).AddSeconds(10)
$n = 0
$q = @()
while ($true) {
  $q = @(& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\ccd-topo.ps1" -Mode query)
  $n = @($q | Where-Object { $_ -match "idd identity\[\d+\]" }).Count
  if ($n -eq 2 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
$q | ForEach-Object { "VMON-TOPO $_" }
"VMON-IDD-PATHS $n"
') }
        @{ Name = 'idd'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$o = @(& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\ccd-topo.ps1" -Mode idd -DryRun)
$o | ForEach-Object { "VMON-TOPO $_" }
"VMON-IDDMODE exit=$LASTEXITCODE"
') }
        # 回到缺省并读回；之后等第 1 台离开（在场至多一台，15 s 是失败时的上限）。无论前面各步成败都运行（见本片开头）。
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\vmon-config.ps1" -Reset -WaitSec 10
"VMON-RESET exit=$LASTEXITCODE"
$deadline = (Get-Date).AddSeconds(15)
while ($true) {
  $ms = @(Get-PnpDevice -Class Monitor -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "RK3588 VMon" })
  if ($ms.Count -le 1 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
"VMON-MONITORS-AFTER $($ms.Count)"
') }
        # 复原之后的活动 IDD 路径：10 s 内等到至多一条 idd identity 行或到时限。
        @{ Name = 'after'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$deadline = (Get-Date).AddSeconds(10)
$n = 0
$o = @()
while ($true) {
  $o = @(& "C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\idd\ccd-topo.ps1" -Mode query)
  $n = @($o | Where-Object { $_ -match "idd identity\[\d+\]" }).Count
  if ($n -le 1 -or (Get-Date) -ge $deadline) { break }
  Start-Sleep -Milliseconds 500
}
$o | ForEach-Object { "VMON-TOPO-AFTER $_" }
"VMON-IDD-PATHS-AFTER $n"
') }
      )
      Checks   = @(
        @{ Id = 'device'; From = 'before'; Kind = 'match'; Pattern = '^VMON-DEVICE .* status=OK problem=0$' }
        # 写进驱动读的硬件键（readback）并由驱动确认报两台（取值原本就相同时是 unchanged 一行）。
        @{ Id = 'config'; From = 'before'; Kind = 'match'; Pattern = '^readback presence=0 count=2 mode=\S+$' }
        @{ Id = 'apply2'; From = 'before'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=0 count=2 mode=\d+x\d+@\d+ reported=2( \(unchanged\))?$' }
        @{ Id = 'monitors'; From = 'before'; Kind = 'match'; Pattern = '^VMON-MONITORS 2$' }
        @{ Id = 'extend'; From = 'extend'; Kind = 'match'; Pattern = '^VMON-EXTEND exit=0$' }
        @{ Id = 'paths'; From = 'query'; Kind = 'match'; Pattern = '^VMON-IDD-PATHS 2$' }
        # -Mode idd -DryRun 要求点名一条：两条活动路径时报错、给出提示、以 2 退出，且一次 APPLY 都没有调。
        @{ Id = 'selection'; From = 'idd'; Kind = 'match'
          Pattern = '^VMON-TOPO \[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}\] IDD path selection .*expected exactly one active path, got 2$' }
        @{ Id = 'hint'; From = 'idd'; Kind = 'match'
          Pattern = '^VMON-TOPO \[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}\] hint: several IDD monitors are active \(Count > 1\); -Mode query prints each one as connector-<n>, pick one with -IddLuid \+ -IddTargetId$' }
        @{ Id = 'exit'; From = 'idd'; Kind = 'match'; Pattern = '^VMON-IDDMODE exit=2$' }
        @{ Id = 'noapply'; From = 'idd'; Kind = 'absent'; Pattern = 'SetDisplayConfig\(.*APPLY' }
        # 还原之后：同 arrive，Presence 回 1、Count 回 1，readback 三个值都不在；HDMI 口接着显示器时第 0 台离开，
        # 所以 reported、在场台数与活动 IDD 路径都只判至多一台。
        @{ Id = 'reset'; From = 'restore'; Kind = 'match'; Pattern = '^RESULT: applied gen=\d+ presence=1 count=1 mode=\d+x\d+@\d+ reported=[01]( \(unchanged\))?$' }
        @{ Id = 'reset-exit'; From = 'restore'; Kind = 'match'; Pattern = '^VMON-RESET exit=0$' }
        @{ Id = 'restored'; From = 'restore'; Kind = 'match'; Pattern = '^readback presence=- count=- mode=-$' }
        @{ Id = 'monitors-after'; From = 'restore'; Kind = 'match'; Pattern = '^VMON-MONITORS-AFTER [01]$' }
        @{ Id = 'paths-after'; From = 'after'; Kind = 'match'; Pattern = '^VMON-IDD-PATHS-AFTER [01]$' }
      )
    }
  )
}
