# GPU 重启恢复与失败保护的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“第 4 次移除切片”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VDP-DRV-RECOV'
  Title   = 'The fourth GPU removal in one host process with the instance limit off: is a swapchain handed back to the driver, and does the desktop come back'
  Minutes = 8
  # 桌面会中断（testing.md 第 5 步：约 70 s 后由停滞看门狗换宿主恢复），一次运行里的大面积变化相隔都在数秒以上，
  # 按 docs/testing/display-safety.md 的界限是 slow；不画测试图。
  Visible = 'slow'
  Screen  = 'No test pattern. Outputs read as unplugged (HpdForceMask = 7), the desktop moves to the virtual monitor; it blanks once per GPU restart and up to 70 s after the fourth.'
  Paths   = @('idd/')
  # 判为 FAIL 或 INVALID 时取一份失败转储（gpudiag snapshot 与各驱动日志的增量）：这一项的读数只有日志，失败时要留下当时的状态。
  OnFailDump = $true
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'the virtual monitor shows the desktop (the OS assigns swapchains to it, so a removal has a chain to take away)' }
  )
  Slices  = @(
    # testing.md 第 5 步与“第 4 次移除后不再收到交换链：定案证据”的取数：软件键 GpuInstancesPerHost 写成 0（0 = 不限，
    #   缺省 3 的规避关掉），在同一宿主进程里连续重启 GPU 设备 4 次（ACPI\RKCP3005\0，pnputil /restart-device），读第 4 次之后
    #   交换链有没有交回、dwm 有没有反复崩溃，组末把上限装回去。
    # 为什么不用切片的 Switches 写这个开关：它属于虚拟显示器设备的软件键
    #   （HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-…}\<编号>，按设备的 DEVPKEY_Device_Driver 取），运行器的 Switches Scope = 'ClassKey' 取的是 GPU 适配器 ACPI\RKCP3005\0 的类键
    #   （tools\board\board-agent.ps1 的 Get-ClassKey），写进去驱动读不到。所以本片自己写、自己删：
    #   setup 写 0 并把原值记在 C:\rock5t\tmp\t21-original.txt，restore（Finally）按记录装回去。
    # 为什么写完要重启虚拟显示器设备：驱动只在适配器初始化时读这个值（idd\rk3588idd.cpp 的 IddAdapterInitFinished 里
    #   ReadSoftwareKeyDword("GpuInstancesPerHost")），重启 GPU 设备不会重读。重启虚拟显示器设备同时换一个宿主进程，
    #   账本从 0 起算，本片的 4 次移除才真是同一宿主进程里的第 1～4 次。新宿主写出
    #   'REG_SWITCH GpuInstancesPerHost … value=0 (default 3)' 是开关生效的凭据（setup 等这一行）。
    # 取数为包里的 idd\vmon-log.ps1（-Mode mark/-Mode since/-Mode current，按文件字节位置取行，处理日志轮转与进程号重用；
    #   行数与先后由它的 -Count、-Order 算）。第 4 次移除单独打一个标记（mark4），tail 只看这一段的计数：派链 (enter)、
    #   派链收尾、放弃、等改派到达、换宿主、放弃上限用尽、看门狗、首帧——本驱动“有没有接收”与“系统有没有派”的分界就在这里
    #   （testing.md 的定案证据第 1 步）。
    @{
      Name    = 'fourth-removal'
      Minutes = 8
      # 被测对象要两件事：4 次 GPU 设备重启（每次等设备问题码回 0 与固件启动行，上限 30 s），以及第 4 次之后最长约 70 s 的
      #   桌面中断（testing.md 第 5 步：停滞看门狗 60 s 换宿主）。tail 等首帧或换宿主行最多 150 s；前 3 次移除之后
      #   各等新宿主的首帧最多 60 s（实测约 6 s）。加上 setup 的重启与读回、restore 的还原与重启，预算取 600 s。
      Seconds = 600
      Why     = 'subject under test: four GPU device restarts (the runner polls the device state for up to 30 s each); after each of the first three the settle step waits up to 60 s for the first frame of the new host (about 6 s measured), and after the fourth one the stall watchdog recycles the host after 60 s without a first frame (testing.md step 5: the desktop is out for about 70 s), so the tail step waits up to 150 s for a first frame or a recycle line; setup and restore each restart the virtual display device and read the key back'
      # 虚拟显示器只在物理输出都没接时出现（Presence 1，见 docs/virtual-display/config/policy）：testing.md 第 2 步用
      #   HpdForceMask = 7 模拟两个 HDMI 口与 Type-C 的 DP 输出都没接，本片同样在组首写好（驱动每 2 s 轮询重读，不重启），
      #   组末由运行器删掉还原。不写时接着显示器的开发板上一台虚拟显示器也没有，4 次移除都没有交换链可收
      #   （包 30.26.1214.613：VMON-CREATE-SLOTS none、instance=0，判了 FAIL）。
      Switches = @(
        @{ Name = 'HpdForceMask'; Value = 7; Scope = 'Parameters'; Restart = 'none' }
      )
      Steps   = @(
        # 记下原值、dwm 进程与设备实例号，写 GpuInstancesPerHost = 0，重启虚拟显示器设备，等新宿主读回这个值。
        # 原值写进 C:\rock5t\tmp\t21-original.txt，restore 步据此装回（不做猜测：原来没有这个值就删掉）。
        @{ Name = 'setup'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240
          Args = @('-NoProfile', '-Command', '
$ErrorActionPreference = "Continue"
$dev = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1
if (-not $dev) { "IDD-DEVICE none: no RK3588IDD device is present"; exit 0 }
"IDD-DEVICE " + $dev.InstanceId
$key = (Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data
if (-not $key) { "IDD-DEVICE software key unknown: DEVPKEY_Device_Driver is empty"; exit 0 }
$path = "HKLM:\SYSTEM\CurrentControlSet\Control\Class\" + $key
$before = (Get-ItemProperty -LiteralPath $path -Name GpuInstancesPerHost -ErrorAction SilentlyContinue).GpuInstancesPerHost
$beforeText = if ($null -eq $before) { "absent" } else { "0x{0:x}" -f ([int]$before) }
$dwm = @(Get-Process -Name dwm -ErrorAction SilentlyContinue)
$dwmText = if ($dwm.Count) { ($dwm | ForEach-Object { $_.Id }) -join "," } else { "none" }
$rec = "C:\rock5t\tmp\t21-original.txt"
New-Item -ItemType Directory -Force -Path "C:\rock5t\tmp" | Out-Null
[IO.File]::WriteAllLines($rec, [string[]]@(("key=" + $key), ("value=" + $beforeText), ("dwm=" + $dwmText)), [Text.UTF8Encoding]::new($false))
"IDD-KEY " + $path
"IDD-VALUE before=" + $beforeText + " wanted=0x0 record=" + $rec
"DWM-PID before=" + $dwmText
Set-ItemProperty -LiteralPath $path -Name GpuInstancesPerHost -Value 0 -Type DWord
$read = (Get-ItemProperty -LiteralPath $path -Name GpuInstancesPerHost -ErrorAction SilentlyContinue).GpuInstancesPerHost
"IDD-VALUE wrote=0x0 read=" + $(if ($null -eq $read) { "absent" } else { "0x{0:x}" -f ([int]$read) })
& pnputil.exe /restart-device $dev.InstanceId 2>&1 | ForEach-Object { "IDD-PNP " + "$_".Trim() }
"IDD-PNP exit=" + $LASTEXITCODE
& (Join-Path $PSHOME "pwsh.exe") -NoProfile -File "{pkg}\idd\vmon-log.ps1" -Mode current -LogDir "C:\rock5t\idd\logs" -Match "REG_SWITCH GpuInstancesPerHost" -WaitFor "REG_SWITCH GpuInstancesPerHost .*value=0 \(default 3\)" -WaitSec 90
"VMON-WAIT-EXIT " + $LASTEXITCODE
') }
        # 新宿主里虚拟显示器到达并出首帧之后才开始移除：没有台就没有交换链，后面的计数作不了数（判据 arrive）。
        @{ Name = 'arrive'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'current', '-LogDir', 'C:\rock5t\idd\logs'
            '-Match', 'MONITOR_CREATE|MONITOR_ARRIVE|FIRST_FRAME', '-WaitFor', 'FIRST_FRAME ', '-WaitSec', '90') }
        # 4 次移除之前的日志标记：整段只看这里的 4 条 GPU 实例行。
        @{ Name = 'mark'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'mark', '-LogDir', 'C:\rock5t\idd\logs'
            '-MarkFile', 'C:\rock5t\tmp\t21-all.txt') }
        # 第 1～3 次移除：重启 GPU 设备（新 LUID → GPU 实例行加一）。
        # 每次移除之后都等这一次的首帧（settle）再做下一次：包 30.26.1214.921 上每次重启 GPU 设备都换了一个宿主进程
        #   （新日志文件从 ENTRY、DEVICE_ADD 起），新宿主约 4～6 s 才确认虚拟显示器到达；第 1、2 次移除相隔只有 4 s，
        #   显示器还没出来就被下一次移除拿走，两个宿主都没有实例行，instances 只数到 2。settle 按整段（mark 起）
        #   的首帧行数等：第 k 次移除之后至少 k 条。
        @{ Name = 'removal1'; Action = 'restart-gpu'; TimeoutSec = 90 }
        @{ Name = 'settle1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-Command', '
& "{pkg}\idd\vmon-log.ps1" -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile "C:\rock5t\tmp\t21-all.txt" -NoLines -Count @("frame=^\S+ FIRST_FRAME ") -WaitFor "^VMON-COUNTS frame=(?:[1-9]|\d\d+)$" -WaitSec 60
"VMON-WAIT-EXIT " + $LASTEXITCODE
') }
        @{ Name = 'removal2'; Action = 'restart-gpu'; TimeoutSec = 90 }
        @{ Name = 'settle2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-Command', '
& "{pkg}\idd\vmon-log.ps1" -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile "C:\rock5t\tmp\t21-all.txt" -NoLines -Count @("frame=^\S+ FIRST_FRAME ") -WaitFor "^VMON-COUNTS frame=(?:[2-9]|\d\d+)$" -WaitSec 60
"VMON-WAIT-EXIT " + $LASTEXITCODE
') }
        @{ Name = 'removal3'; Action = 'restart-gpu'; TimeoutSec = 90 }
        @{ Name = 'settle3'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-Command', '
& "{pkg}\idd\vmon-log.ps1" -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile "C:\rock5t\tmp\t21-all.txt" -NoLines -Count @("frame=^\S+ FIRST_FRAME ") -WaitFor "^VMON-COUNTS frame=(?:[3-9]|\d\d+)$" -WaitSec 60
"VMON-WAIT-EXIT " + $LASTEXITCODE
') }
        # 第 4 次移除之前单独打一个标记：tail 的计数只看第 4 次之后的这一段。
        @{ Name = 'mark4'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\idd\vmon-log.ps1', '-Mode', 'mark', '-LogDir', 'C:\rock5t\idd\logs'
            '-MarkFile', 'C:\rock5t\tmp\t21-4th.txt') }
        # 第 4 次移除：testing.md 第 5 步在这里出事（上限关掉之后桌面中断约 70 s），GPU 设备本身照常回来。
        @{ Name = 'removal4'; Action = 'restart-gpu'; TimeoutSec = 90 }
        # 4 次移除各自的实例行数（整段）：四条说明 idd 在这 4 次重启里各记了一个新 GPU 实例，第 4 次移除真的到了。
        @{ Name = 'all'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '
$ErrorActionPreference = "Continue"
& "{pkg}\idd\vmon-log.ps1" -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile "C:\rock5t\tmp\t21-all.txt" -NoLines -Count @("instance=^\S+ (?:GPU_INSTANCE #|RENDER_REBIND gpu instance #)", "assign-enter=^\S+ ASSIGN_SWAPCHAIN RenderAdapterLuid=\S+ tid=\d+ \(enter\)", "abandon=^\S+ (?:ABANDON_SWAPCHAIN|RENDER_FALLBACK_WARP \+ ABANDON_SWAPCHAIN)", "watch=^\S+ WATCHDOG armed", "recycle=^\S+ RECOVER_RECYCLE ", "frame=^\S+ FIRST_FRAME ")
"VMON-COUNTS-EXIT " + $LASTEXITCODE
') }
        # 第 4 次移除之后的读数，三步：
        #   1. dwm 进程号与崩溃事件（Application 日志里提到 dwm.exe 的条目，取 mark4 之后）、宿主的日志文件清单。
        #   2. 等这一段里的首帧、换宿主（RECOVER_RECYCLE）或放弃上限用尽（RECOVER_GIVEUP）之一，最多 150 s；打印事件原文。
        #   3. 这一段的计数与先后：派链 (enter)、派链收尾、放弃、等改派到达、换宿主、放弃用尽、看门狗、首帧。
        # 计数与事件都在包里的 vmon-log.ps1 里算，本步只补 dwm 与日志清单；-Order 与 -Count 的名字不能重名（脚本里同名报错），
        # 所以 instance 与 frame 只写在 -Order 里（VMON-COUNTS 先列 -Order 的名字）。
        @{ Name = 'tail'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Args = @('-NoProfile', '-Command', '
$ErrorActionPreference = "Continue"
$log = "{pkg}\idd\vmon-log.ps1"
$mark = "C:\rock5t\tmp\t21-4th.txt"
$rec = "C:\rock5t\tmp\t21-original.txt"
$before = "unknown"
if (Test-Path -LiteralPath $rec) { foreach ($l in @(Get-Content -LiteralPath $rec)) { if ($l -like "dwm=*") { $before = $l.Substring(4) } } }
$since = (Get-Date).AddMinutes(-10)
if (Test-Path -LiteralPath $mark) { $since = (Get-Item -LiteralPath $mark).LastWriteTime }
$dwm = @(Get-Process -Name dwm -ErrorAction SilentlyContinue)
$after = if ($dwm.Count) { ($dwm | ForEach-Object { $_.Id }) -join "," } else { "none" }
"DWM-PID before=" + $before + " after=" + $after + " restarted=" + $(if ($before -cne $after) { "yes" } else { "no" })
$ev = @(Get-WinEvent -FilterHashtable @{ LogName = "Application"; StartTime = $since } -ErrorAction SilentlyContinue | Where-Object { $_.Message -match "dwm\.exe" })
"DWM-EVENTS since=" + $since.ToString("HH:mm:ss") + " count=" + $ev.Count
foreach ($e in @($ev | Sort-Object TimeCreated | Select-Object -First 8)) { "DWM-EVENT " + $e.TimeCreated.ToString("HH:mm:ss") + " id=" + $e.Id + " " + $e.ProviderName }
foreach ($f in @(Get-ChildItem -LiteralPath "C:\rock5t\idd\logs" -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "^rk3588idd-\d+\.log" } | Sort-Object LastWriteTime | Select-Object -Last 4)) { "IDD-LOG " + $f.Name + " bytes=" + $f.Length + " last=" + $f.LastWriteTime.ToString("HH:mm:ss") }
& (Join-Path $PSHOME "pwsh.exe") -NoProfile -File $log -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile $mark -Match "^\S+ (?:GPU_INSTANCE #|RENDER_REBIND gpu instance #|ASSIGN_SWAPCHAIN|ABANDON_SWAPCHAIN|RENDER_FALLBACK_WARP|SET_RENDER_ADAPTER |RECOVER_|WATCHDOG armed|FIRST_FRAME |D0_ENTRY)" -WaitFor "FIRST_FRAME |RECOVER_RECYCLE |RECOVER_GIVEUP |RECOVER_WARP_ARRIVED " -WaitSec 150
"VMON-WAIT-EXIT " + $LASTEXITCODE
& $log -Mode since -LogDir "C:\rock5t\idd\logs" -MarkFile $mark -NoLines -Order @("instance=^\S+ (?:GPU_INSTANCE #|RENDER_REBIND gpu instance #)", "frame=^\S+ FIRST_FRAME ") -Count @("assign-enter=^\S+ ASSIGN_SWAPCHAIN RenderAdapterLuid=\S+ tid=\d+ \(enter\)", "assign-exit=^\S+ ASSIGN_SWAPCHAIN (?:accepted|slot=\d+ swapchain=\S+ ignored|monitor=\S+ swapchain=\S+ ignored)", "abandon=^\S+ (?:ABANDON_SWAPCHAIN|RENDER_FALLBACK_WARP \+ ABANDON_SWAPCHAIN)", "warp-arrived=^\S+ RECOVER_WARP_ARRIVED ", "recycle=^\S+ RECOVER_RECYCLE ", "giveup=^\S+ RECOVER_GIVEUP ", "watch=^\S+ WATCHDOG armed")
"VMON-TALLY-EXIT " + $LASTEXITCODE
') }
        # 组末恢复“上限 3 就换宿主”的规避：按 setup 记下的原值写完（原来是 absent 就删掉），读回核对，再重启虚拟显示器设备
        # 让它对活着的宿主进程生效（值在适配器初始化时读）。无论前面各步成败都运行。
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; Finally = $true
          Args = @('-NoProfile', '-Command', '
$ErrorActionPreference = "Continue"
$rec = "C:\rock5t\tmp\t21-original.txt"
if (-not (Test-Path -LiteralPath $rec)) { "IDD-RESTORE ok=nothing-to-do: no record of the original value (the setup step wrote none)"; exit 0 }
$key = ""
$want = ""
foreach ($l in @(Get-Content -LiteralPath $rec)) { if ($l -like "key=*") { $key = $l.Substring(4) }; if ($l -like "value=*") { $want = $l.Substring(6) } }
$path = "HKLM:\SYSTEM\CurrentControlSet\Control\Class\" + $key
if (-not $key -or -not (Test-Path -LiteralPath $path)) { "IDD-RESTORE ok=no wanted=" + $want + " read=nokey key=" + $key; exit 0 }
try {
  if ($want -eq "absent") { Remove-ItemProperty -LiteralPath $path -Name GpuInstancesPerHost -ErrorAction SilentlyContinue }
  elseif ($want -match "^0x[0-9a-f]+$") { Set-ItemProperty -LiteralPath $path -Name GpuInstancesPerHost -Value ([int][Convert]::ToUInt32($want.Substring(2), 16)) -Type DWord }
  else { "IDD-RESTORE ok=no wanted=" + $want + " reason=unreadable record=" + $rec; exit 0 }
} catch { "IDD-RESTORE write error: " + $_.Exception.Message }
$now = (Get-ItemProperty -LiteralPath $path -Name GpuInstancesPerHost -ErrorAction SilentlyContinue).GpuInstancesPerHost
$read = if ($null -eq $now) { "absent" } else { "0x{0:x}" -f ([int]$now) }
"IDD-RESTORE ok=" + $(if ($read -ceq $want) { "yes" } else { "no" }) + " wanted=" + $want + " read=" + $read
$dev = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match "^(ROOT|SWD)\\.*RK3588IDD" } | Select-Object -First 1
if ($dev) {
  & pnputil.exe /restart-device $dev.InstanceId 2>&1 | ForEach-Object { "IDD-PNP " + "$_".Trim() }
  "IDD-PNP exit=" + $LASTEXITCODE
  & (Join-Path $PSHOME "pwsh.exe") -NoProfile -File "{pkg}\idd\vmon-log.ps1" -Mode current -LogDir "C:\rock5t\idd\logs" -Match "REG_SWITCH GpuInstancesPerHost" -WaitFor "REG_SWITCH GpuInstancesPerHost .*value=" -WaitSec 90
  "VMON-WAIT-EXIT " + $LASTEXITCODE
} else { "IDD-RESTORE note: no RK3588IDD device to restart; the value applies at the next adapter init" }
') }
      )
      Checks  = @(
        # 开关生效：新宿主在适配器初始化时读到 0（不限），缺省仍是 3（testing.md 第 5 步的前提；读不到这一行时这一片的读数
        #   是在上限 3 的规避下取的，作不了数）。
        @{ Id = 'quota'; From = 'setup'; Kind = 'match'; Pattern = '^VMONLOG \S+ \d\d:\d\d:\d\d\.\d\d\d REG_SWITCH GpuInstancesPerHost .*value=0 \(default 3\)$' }
        # 读到的设置与记录（只记录）：设备实例号、类键、写入前后的值、dwm 进程号、重启设备的退出码。
        @{ Id = 'set'; From = 'setup'; Kind = 'info'; Pattern = '^(?:IDD-|DWM-|VMON-)' }
        # 移除之前虚拟显示器已到达并出首帧（HpdForceMask = 7 生效）。
        @{ Id = 'arrive'; From = 'arrive'; Kind = 'match'; Pattern = '^VMON-WAIT found=yes ' }
        # 前 3 次移除之后虚拟显示器都回来了：新宿主出了首帧（settle 等到）。
        @{ Id = 'settle1'; From = 'settle1'; Kind = 'match'; Pattern = '^VMON-WAIT found=yes ' }
        @{ Id = 'settle2'; From = 'settle2'; Kind = 'match'; Pattern = '^VMON-WAIT found=yes ' }
        @{ Id = 'settle3'; From = 'settle3'; Kind = 'match'; Pattern = '^VMON-WAIT found=yes ' }
        # 4 次移除各记一条 GPU 实例行（idd\rk3588idd.cpp 的 'GPU_INSTANCE #<n> …' 或 'RENDER_REBIND gpu instance #<n> …'）：
        #   每次移除之后都派到了交换链，第 4 次移除真的到了。整段窗口从 mark（setup 的重启之后）起算。
        @{ Id = 'instances'; From = 'all'; Kind = 'match'; Pattern = '^VMON-COUNTS .*?instance=(?:[4-9]|\d\d+)(?: |$)' }
        @{ Id = 'counts-all'; From = 'all'; Kind = 'info'; Pattern = '^VMON-' }
        # 第 4 次移除之后又取到首帧，且首帧晚于这一次的实例行：桌面回来了（走哪条路——系统交回交换链，或看门狗换宿主——
        #   看下面的计数与事件，判据只判“回来了”与先后）。
        @{ Id = 'recovered'; From = 'tail'; Kind = 'match'; Pattern = '^VMON-ORDER ok=yes$' }
        # A/B 的读数（只记录）：派链 (enter) 与它的收尾、放弃、等改派到达、换宿主、放弃用尽、看门狗。
        @{ Id = 'counts-fourth'; From = 'tail'; Kind = 'info'; Pattern = '^VMON-' }
        # 事件原文：每次 GPU 实例、派链、放弃（其中 cause= 说明是哪条分支）、改渲染适配器、恢复行、首帧、D0 进入。
        @{ Id = 'events'; From = 'tail'; Kind = 'info'; Pattern = '^VMONLOG \S+ \S+ (?:GPU_INSTANCE #|RENDER_REBIND gpu instance #|ASSIGN_SWAPCHAIN|ABANDON_SWAPCHAIN|RENDER_FALLBACK_WARP|SET_RENDER_ADAPTER |RECOVER_|WATCHDOG armed|FIRST_FRAME |D0_ENTRY)' }
        # dwm 是否反复崩溃：进程号有没有换、Application 日志里的 dwm.exe 事件；以及这一段的宿主日志文件清单。
        @{ Id = 'dwm'; From = 'tail'; Kind = 'info'; Pattern = '^(?:DWM-|IDD-LOG )' }
        # 组末把规避装回去了：读回值与原值一致。
        @{ Id = 'restore'; From = 'restore'; Kind = 'match'; Pattern = '^IDD-RESTORE ok=yes(?: |$)' }
        @{ Id = 'restore-read'; From = 'restore'; Kind = 'info'; Pattern = '^(?:IDD-|VMON-)' }
      )
    }
  )
}
