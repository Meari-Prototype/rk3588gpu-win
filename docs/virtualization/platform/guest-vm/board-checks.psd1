# 来宾虚拟机搭建与重开的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板切片"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 本文件的切片要开虚拟机监控程序的那次启动（hv-boot.ps1 arm 之后的一次性启动项，前提与恢复见
# docs\virtualization\platform\testing.md）。切片自己不改启动项、不重启整板：普通启动下第一步的前提判 INVALID，
# 同一批里写同一句前提的切片只记 SKIP。来宾密码不写进判据：由脚本读运行账户用户目录里 new-guest-vm.ps1 生成的
# guest-password.txt，判据只核对这个文件在不在。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VRT-PLAT-VM'
  Title   = 'Guest VM: the Recover stage runs end to end on the board and the guest comes back with the GPU partition'
  Minutes = 10
  # 来宾的画面只在虚拟机的虚拟显示器上，开发板的显示器上没有画面（不开虚拟机连接窗口）。
  Visible = 'none'
  Paths   = @('tools/virt/new-guest-vm.ps1', 'tools/virt/run-in-guest.ps1')
  Slices  = @(
    # recover：-Stage Recover 整段运行一次（reference.md 的"Recover"一节七步），之后在来宾里清点一次。
    # 1. hv 步只读：这次开机有没有监控程序与 vmms、虚拟机 rk-guest 在不在（状态、心跳、GUID、GPU 分区适配器个数）、
    #    密码文件在不在，宿主驱动库目录名（服务键 ImagePath）。前三项是切片的前提。
    # 2. stage 步把电脑上打好的 virt-tools.zip（new-guest-vm.ps1、run-in-guest.ps1 与 aarch64 的 dxgprobe）展开到
    #    C:\rock5t\tmp\virt-tools\，打印各文件的 SHA-256：板上运行的脚本就是这一份。
    # 3. recover 步运行 new-guest-vm.ps1 -Stage Recover，取这一步的内核日志。判据由脚本自己的核对行推出：关成 Off、
    #    GPU 分区适配器删到 0、不带 GPU 开机到心跳、加回之后个数不为 0、带 GPU 再开机到心跳（末行 DONE Recover），
    #    没有 FAIL 行；带 GPU 开机时系统交来新的虚拟机工作者进程，内核日志有一行 SetVirtualMachineData，GUID 等于
    #    hv 步读到的 (Get-VM rk-guest).Id、非安全 Windows 虚拟机（secure 0 linux 0）；内核日志没有 E 级行与故障。
    # 4. inventory 步运行 run-in-guest.ps1 -Inventory：来宾里有显示适配器、显示类设备与宿主驱动库目录，驱动库目录名
    #    等于宿主的（由 hv 步的读数推出）；来宾 RK3588 GPU 在 Windows 11 24H2 GPU-P 下绑定系统虚拟渲染驱动 vrd.inf，
    #    判据只看它 status=OK 且报合法的四段版本号，宿主驱动的精确同步版本以 guest.driverstore 的目录名为准。
    # 5. device 步核对宿主 GPU 设备仍是问题码 0。
    @{
      Name     = 'recover'
      Seconds  = 600
      Why      = 'The Recover stage waits by design: step 4 waits up to 210 s for the heartbeat without the GPU, step 5 up to 120 s for the shutdown, step 7 up to 180 s for the heartbeat with the GPU (18 to 32 s measured on the board for a boot with the GPU; docs/virtualization/platform/guest-vm/reference.md); the inventory over PowerShell Direct is under 60 s. Typical run about 3 to 4 min, budget 600 s.'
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
$img = "$((Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu' -ErrorAction SilentlyContinue).ImagePath)"
$store = if ($img -match '\\(rk3588gpu\.inf_[^\\]+)\\') { $Matches[1] } else { 'none' }
"HV-HOST driverstore=$store"
'@)
          Capture = @(
            @{ Name = 'hv'; Pattern = '^HV-STATE hypervisor=(?<value>1) vmms=Running$'; Carry = $true
               Premise = 'The board booted with the hypervisor running and vmms up (the one-shot rk-hv-probe boot, docs/virtualization/platform/testing.md)' }
            @{ Name = 'vmid'; Pattern = '^HV-VM name=rk-guest state=(Running|Off) heartbeat=\S* id=(?<value>[0-9a-f-]{36}) gpup=\d+$'; Carry = $true
               Premise = 'The guest VM rk-guest exists, running or off (new-guest-vm.ps1 -Stage Disk and -Stage Vm)' }
            @{ Name = 'pwfile'; Pattern = '^HV-PASSWORD file=(?<value>1)$'; Carry = $true
               Premise = 'The guest password file written by new-guest-vm.ps1 is in the profile of the runner account' }
            @{ Name = 'store'; Pattern = '^HV-HOST driverstore=(?<value>rk3588gpu\.inf_\S+)$' }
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
        @{ Name = 'recover'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 720; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\virt-tools\new-guest-vm.ps1', '-Stage', 'Recover') }
        @{ Name = 'inventory'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\virt-tools\run-in-guest.ps1', '-Inventory') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [1-9][0-9]* file\(s\) in ' }
        # Recover 七步各自的核对行（tools\virt\new-guest-vm.ps1 的 Invoke-RecoverStage），次序同 reference.md 的表。
        @{ Id = 'recover.off'; From = 'recover'; Kind = 'match'; Pattern = '^CHECK vm-state=Off ok$' }
        @{ Id = 'recover.gpup-removed'; From = 'recover'; Kind = 'match'; Pattern = '^CHECK gpup-count=0 ok$' }
        @{ Id = 'recover.heartbeat-nogpu'; From = 'recover'; Kind = 'match'; Pattern = '^CHECK heartbeat=Ok\S* ok$' }
        @{ Id = 'recover.gpup-added'; From = 'recover'; Kind = 'match'; Pattern = '^CHECK gpup-count=[1-9][0-9]* ok$' }
        @{ Id = 'recover.done'; From = 'recover'; Kind = 'match'; Pattern = '^DONE Recover name=rk-guest heartbeat=Ok\S*$' }
        @{ Id = 'recover.nofail'; From = 'recover'; Kind = 'absent'; Pattern = '^FAIL ' }
        @{ Id = 'recover.vmdata'; From = 'recover:klog'; Kind = 'match'; Pattern = 'ddi: SetVirtualMachineData worker \S+: vm {vmid} secure 0 linux 0 \(flags 0x' }
        @{ Id = 'recover.klog'; From = 'recover:klog'; Kind = 'klog-clean' }
        @{ Id = 'guest.result'; From = 'inventory'; Kind = 'match'; Pattern = '^RESULT inventory adapters=[1-9][0-9]* pnp=[1-9][0-9]* driverstore=[1-9][0-9]*$' }
        @{ Id = 'guest.driverstore'; From = 'inventory'; Kind = 'match'; Pattern = '^GUEST DRIVERSTORE dir={store}$' }
        @{ Id = 'guest.adapter'; From = 'inventory'; Kind = 'match'; Pattern = '^GUEST ADAPTER name=RK3588 GPU status=OK driverversion=[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$' }
        @{ Id = 'info.vm'; From = 'hv'; Kind = 'info'; Pattern = '^HV-(STATE|VM|HOST) ' }
        @{ Id = 'info.staged'; From = 'stage'; Kind = 'info'; Pattern = '^STAGED ' }
        @{ Id = 'info.recover'; From = 'recover'; Kind = 'info'; Pattern = '^(CHECK|INFO|DONE) ' }
        @{ Id = 'info.guest'; From = 'inventory'; Kind = 'info'; Pattern = '^GUEST (ADAPTER|PNP|LOADER) ' }
      )
    }
  )
}
