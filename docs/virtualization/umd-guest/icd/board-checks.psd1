# 来宾里的 Vulkan、OpenGL 与 OpenCL 注册值的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板切片"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 本文件的切片要开虚拟机监控程序的那次启动（这次启动可能停止响应或蓝屏，前提与恢复见 docs\virtualization\platform\testing.md）与一台
# 正在运行的来宾 rk-guest。切片自己不改启动项、不重启整板，普通启动下第一步的前提判 INVALID。来宾密码不写进判据：
# run-in-guest.ps1 读运行账户用户目录里 new-guest-vm.ps1 生成的 guest-password.txt，判据只核对这个文件在不在。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VRT-GST-ICD'
  Title   = 'Guest ICD: wgltri creates a WGL context and draws through the system opengl32 in the interactive session of the guest'
  Minutes = 5
  # wgltri 只建隐藏窗口（不 ShowWindow），而且是在来宾的控制台会话里：开发板的显示器上没有画面。
  Visible = 'none'
  Paths   = @('mesa/tests/wgltri/wgltri.c', 'tools/virt/run-in-guest.ps1')
  Slices  = @(
    # wgltri-console：README 的表里 wgltri 在 PowerShell Direct 的会话 0 里停在 pixel format + wglCreateContext，
    # 本切片把它换到来宾的交互会话里运行（rkguest 开机自动登录的那个会话）。
    # 1. hv 步只读：监控程序与 vmms 在、rk-guest 正在运行且心跳正常、密码文件在。三项是切片的前提。
    # 2. stage 步展开 virt-tools.zip（同 VRT-PLAT-VM:recover，含 run-in-guest.ps1），打印各文件的 SHA-256。
    # 3. wgl 步在板上写两个小文件：wgl-console.cmd 用来宾的 Windows PowerShell 运行 wgl-console.ps1；后者在来宾里以
    #    当前账户（rkguest）注册一个 LogonType Interactive 的计划任务，任务用 cmd 运行 C:\rktest\wgltri.exe -t 60000 并把
    #    输出写进文件，启动任务、等它结束（至多 120 秒），打印任务状态、退出码与 wgltri 的输出，最后删去任务。
    #    run-in-guest.ps1 把 .cmd、.ps1 与包里 vulkan\ 下的 ARM64 wgltri.exe 拷进来宾 C:\rktest\ 运行；wgltri 不带
    #    app-local 的 opengl32.dll，走来宾的系统 opengl32 与本驱动注册的 OpenGL 驱动（被测的就是这条路）。
    # 判据：来宾控制台有 rkguest 的桌面（explorer 进程，前提）；任务退出码 0；wgltri 末行
    # RESULT pass=5 fail=0 exit=0、renderer 含 Panfrost（testing.md"判据"一节）；run-in-guest 末行 RESULT exit=0；
    # 宿主内核日志没有 E 级行与故障。x64 的 wgltri 不在包的固定位置（只随探针名单进 probe-x64\），本切片只跑 ARM64。
    @{
      Name     = 'wgltri-console'
      Seconds  = 240
      Why      = 'run-in-guest.ps1 opens a PowerShell Direct session and copies three files (about 10 to 20 s measured for the earlier guest runs), the scheduled task is polled every 2 s for at most 120 s and wgltri has its own 60 s guard; typical run under 60 s, budget 240 s for the two waits.'
      Steps    = @(
        @{ Name = 'hv'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$hv = $false; try { $hv = [bool](Get-CimInstance Win32_ComputerSystem -ErrorAction Stop).HypervisorPresent } catch { $hv = $false }
$vmms = "$((Get-Service -Name vmms -ErrorAction SilentlyContinue).Status)"; if (-not $vmms) { $vmms = 'none' }
"HV-STATE hypervisor=$([int]$hv) vmms=$vmms"
$vm = $null; try { $vm = Get-VM -Name rk-guest -ErrorAction Stop } catch { $vm = $null }
if ($vm) { $n = @(Get-VMGpuPartitionAdapter -VMName rk-guest -ErrorAction SilentlyContinue).Count; "HV-VM name=rk-guest state=$($vm.State) heartbeat=$($vm.Heartbeat) id=$("$($vm.Id)".ToLower()) gpup=$n" } else { 'HV-VM name=rk-guest state=none' }
$pw = if ($env:LOCALAPPDATA) { Join-Path $env:LOCALAPPDATA 'gpu-win\guest-password.txt' } else { Join-Path $HOME '.gpu-win\guest-password.txt' }
"HV-PASSWORD file=$([int](Test-Path -LiteralPath $pw -PathType Leaf))"
'@)
          Capture = @(
            @{ Name = 'hv'; Pattern = '^HV-STATE hypervisor=(?<value>1) vmms=Running$'; Carry = $true
               Premise = 'The board booted with the hypervisor running and vmms up (the one-shot rk-hv-probe boot, docs/virtualization/platform/testing.md)' }
            @{ Name = 'vmrun'; Pattern = '^HV-VM name=rk-guest state=Running heartbeat=Ok\S* id=(?<value>[0-9a-f-]{36}) gpup=[1-9]\d*$'
               Premise = 'The guest VM rk-guest is running with a heartbeat and a GPU partition adapter (new-guest-vm.ps1 -Stage Vm, or VRT-PLAT-VM:recover first)' }
            @{ Name = 'pwfile'; Pattern = '^HV-PASSWORD file=(?<value>1)$'; Carry = $true
               Premise = 'The guest password file written by new-guest-vm.ps1 is in the profile of the runner account' }
          ) }
        @{ Name = 'stage'; Session = 'service'; Upload = 'virt/virt-tools.zip'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Make = 'pwsh -NoProfile -File tools/wsl/build-dxgprobe.ps1 -OutDir mesa/tests/out/virt/dxgprobe, then Compress-Archive -Force -DestinationPath mesa/tests/out/virt/virt-tools.zip -Path tools/virt/new-guest-vm.ps1,tools/virt/run-in-guest.ps1,mesa/tests/out/virt/dxgprobe/aarch64/dxgprobe (docs/virtualization/platform/guest-vm/testing.md)'
          Args = @('-NoProfile', '-Command', @'
$z = '{stage}\virt\virt-tools.zip'; $d = 'C:\rock5t\tmp\virt-tools'
if (-not (Test-Path -LiteralPath $z)) { 'STAGE FAIL no ' + $z; exit 2 }
if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force $d | Out-Null
Expand-Archive -LiteralPath $z -DestinationPath $d -Force
foreach ($f in @(Get-ChildItem -LiteralPath $d -File)) { 'STAGED ' + $f.Name + ' ' + $f.Length + ' sha256=' + (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash.ToLower() }
'STAGE DONE ' + @(Get-ChildItem -LiteralPath $d -File).Count + ' file(s) in ' + $d
'@) }
        @{ Name = 'wgl'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 420; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\virt-tools'
$cmdFile = Join-Path $d 'wgl-console.cmd'
$ps1File = Join-Path $d 'wgl-console.ps1'
$exe = '{pkg}\vulkan\wgltri.exe'
if (-not (Test-Path -LiteralPath $exe)) { 'WGL-PREP FAIL no ' + $exe; exit 2 }
Set-Content -LiteralPath $cmdFile -Encoding ascii -Value '@powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\rktest\wgl-console.ps1'
$g = @(
  '$ErrorActionPreference = "Stop"',
  '$task = "rk-wgltri-console"',
  '$out = "C:\rktest\wgltri-console.txt"',
  'Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue',
  '$user = "$env:USERDOMAIN\$env:USERNAME"',
  '$desk = @(Get-CimInstance Win32_Process -Filter "Name=''explorer.exe''" | Where-Object { (Invoke-CimMethod -InputObject $_ -MethodName GetOwner).User -eq $env:USERNAME })',
  '"CONSOLE user=$user desktop=$($desk.Count) session=$((@($desk | ForEach-Object { $_.SessionId }) -join ","))"',
  '$a = New-ScheduledTaskAction -Execute "cmd.exe" -Argument "/c C:\rktest\wgltri.exe -t 60000 > C:\rktest\wgltri-console.txt 2>&1"',
  '$p = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest',
  'Register-ScheduledTask -TaskName $task -Action $a -Principal $p -Force | Out-Null',
  '$t0 = (Get-Date).AddSeconds(-2)',
  'Start-ScheduledTask -TaskName $task',
  'do { Start-Sleep -Seconds 2; $i = Get-ScheduledTaskInfo -TaskName $task; $s = (Get-ScheduledTask -TaskName $task).State } while ((($s -eq "Running") -or ($i.LastRunTime -lt $t0)) -and ((Get-Date) -lt $t0.AddSeconds(122)))',
  '"CONSOLE task state=$s lastresult=$($i.LastTaskResult) seconds=$([int]((Get-Date) - $t0).TotalSeconds)"',
  'if (Test-Path -LiteralPath $out) { Get-Content -LiteralPath $out | ForEach-Object { "WGL $_" } } else { "CONSOLE no-output" }',
  'Unregister-ScheduledTask -TaskName $task -Confirm:$false'
)
Set-Content -LiteralPath $ps1File -Encoding ascii -Value $g
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File (Join-Path $d 'run-in-guest.ps1') -Name wgltri-console -Probe $cmdFile -Files "$exe,$ps1File" -TimeoutSec 240
'RUNINGUEST rc=' + $LASTEXITCODE
$o = 'C:\rock5t\virt\out\wgltri-console\stdout.txt'
if (Test-Path -LiteralPath $o) { Get-Content -LiteralPath $o | ForEach-Object { 'OUT ' + $_ } } else { 'OUT none' }
'@)
          Capture = @(
            @{ Name = 'desktop'; Pattern = '^OUT CONSOLE user=\S+ desktop=(?<value>[1-9][0-9]*) '
               Premise = 'The guest account rkguest is logged on at the guest console (auto-logon after the guest boots), so a task with LogonType Interactive can run' }
          ) }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [1-9][0-9]* file\(s\) in ' }
        @{ Id = 'task'; From = 'wgl'; Kind = 'match'; Pattern = '^OUT CONSOLE task state=Ready lastresult=0 ' }
        # wgltri 的结果行：5 项全对，renderer 是 GL_RENDERER（mesa\tests\wgltri\wgltri.c 文件头），经 zink 到 PanVK 时含 Panfrost。
        @{ Id = 'wgltri'; From = 'wgl'; Kind = 'match'; Pattern = '^OUT WGL RESULT pass=5 fail=0 exit=0 renderer=".*Panfrost' }
        @{ Id = 'run'; From = 'wgl'; Kind = 'match'; Pattern = '^RESULT exit=0$' }
        @{ Id = 'klog'; From = 'wgl:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.vm'; From = 'hv'; Kind = 'info'; Pattern = '^HV-(STATE|VM) ' }
        @{ Id = 'info.staged'; From = 'stage'; Kind = 'info'; Pattern = '^STAGED ' }
        @{ Id = 'info.wgl'; From = 'wgl'; Kind = 'info'; Pattern = '^OUT (CONSOLE|WGL) ' }
      )
    }
  )
}
