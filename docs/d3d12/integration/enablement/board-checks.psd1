# 缺省开放与等级上限的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“上板判据”一节。两个切片都不设 RK_D3D12，也不设 RK_D3D12_LEVEL（fallback 的
# env0 与 lvl 两步除外）：判的是缺省包的缺省行为与三种回退。
# 离屏运行：探针只建设备、不开窗口；default-on 的整板重启只出开机画面，linkr-snap 截一张开机 5 分钟后的桌面留作记录。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的硬件适配器，
# 逐个适配器核对建设备的结果。
# d3d12probe 的末行是 RESULT pass=<n> fail=<n> exit=<n>，没有 skip= 一项，probe-result 读不了，按原文匹配。
# 驱动日志 C:\rock5t\tmp\d3d12umd-<进程号>.log 以追加方式打开：进程号被重用时，同名的旧文件里留着上一个进程的行。两个切片
# 开头都先删掉不在使用中的旧日志，避免旧行混进本次的判据。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-INTG-ENBL'
  Title   = 'D3D12 on by default at level 11_0, and the three fallback switches'
  Minutes = 12
  # none 表示探针不出画面。
  Visible = 'none'
  Paths   = @('mesa/tests/d3d12probe/', 'driver/rk3588gpu.inf')
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # default-on：删掉两个关闭文件与旧日志、核对没有机器级的 RK_D3D12 与 RK_D3D12_LEVEL，整板重启；开机满 5 分钟后列出装载了
    # D3D12 用户态驱动的进程，读开机以来写过的驱动日志：没有一行因关闭开关被拒，等级一律是 11_0 且来源 default。然后不设
    # 任何开关，各架构的 d3d12probe 建设备：本驱动的每个适配器 11_0 可以创建、12_0 无法创建，驱动日志放行一行写 d3d12 on: default；
    # ARM64 另运行一次 -draw。
    @{
      Name    = 'default-on'
      Seconds = 450
      Why     = 'subject under test: testing.md default-on, the slice judges D3D12 on by default at boot with no off files, so it reboots the board to start the driver with no off files, and the loaded step waits until 300 s after boot before it reads the start-up logs (the deferred services and the first D3D12 processes of the session come up in that window); then caps per probe architecture and a draw; 390.6 s measured on the board (30.0.1207.147)'
      Steps   = @(
        @{ Name = 'prep'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'foreach ($f in ''C:\rock5t\rk_d3d12_off.txt'', ''C:\rock5t\rk_d3d12_fl11_off.txt'') { Remove-Item -LiteralPath $f -Force -ErrorAction SilentlyContinue; "ENBL-FILE $f present=$(Test-Path -LiteralPath $f)" }; Get-ChildItem -Path ''C:\Windows\System32\DriverStore\FileRepository'' -Directory -Filter ''rk3588gpu.inf_*'' | ForEach-Object { Get-ChildItem -LiteralPath $_.FullName -File -Filter ''rk_d3d12*off.txt'' } | ForEach-Object { "ENBL-DLLFILE $($_.FullName)" }; foreach ($n in ''RK_D3D12'', ''RK_D3D12_LEVEL'') { $v = [Environment]::GetEnvironmentVariable($n, ''Machine''); if ($null -eq $v) { $v = ''-'' }; "ENBL-ENV $n=$v" }; $old = @(Get-ChildItem -Path ''C:\rock5t\tmp'' -Filter ''d3d12umd-*.log'' -ErrorAction SilentlyContinue); $old | Remove-Item -Force -ErrorAction SilentlyContinue; "ENBL-OLDLOGS $($old.Count)"') }
        @{ Name = 'reboot'; Action = 'reboot' }
        # 开机满 300 秒（testing.md 的“开机 5 分钟”）再列装载的进程；tasklist 对四个 DLL 名各查一次，没有进程时输出一行 INFO。
        @{ Name = 'loaded'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 420; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime; $wait = 300 - [int]((Get-Date) - $boot).TotalSeconds; if ($wait -gt 0) { Start-Sleep -Seconds $wait }; "ENBL-UPTIME $([int]((Get-Date) - $boot).TotalSeconds)"; foreach ($m in ''rk3588gpu_umd12.dll'', ''rk3588gpu_umd12_arm64.dll'', ''rk3588gpu_umd12_x64.dll'', ''rk3588gpu_umd12_x86.dll'') { tasklist.exe /m $m /fo csv /nh | ForEach-Object { "ENBL-LOADED $m $_" } }') }
        # 开机以来写过的驱动日志里的打开、放行与等级行，每行前面写日志文件名（文件名里是进程号）。
        @{ Name = 'bootlogs'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime; $logs = @(Get-ChildItem -Path ''C:\rock5t\tmp'' -Filter ''d3d12umd-*.log'' -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $boot }); foreach ($l in $logs) { Select-String -LiteralPath $l.FullName -Pattern ''log open pid=|OpenAdapter12: (ACCEPT|REFUSE)|caps level=|caps switch:'' | ForEach-Object { "ENBL-BOOTLOG $($l.Name) $($_.Line)" } }; "ENBL-BOOTLOGS $($logs.Count)"') }
        @{ Name = 'desk'; Action = 'linkr-snap' }
        @{ Name = 'caps'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-caps')
          TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'draw'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-draw'); TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'caps-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
      )
      Checks  = @(
        @{ Id = 'prep.off'; From = 'prep'; Kind = 'match'; Pattern = '^ENBL-FILE C:\\rock5t\\rk_d3d12_off\.txt present=False$' }
        @{ Id = 'prep.fl11'; From = 'prep'; Kind = 'match'; Pattern = '^ENBL-FILE C:\\rock5t\\rk_d3d12_fl11_off\.txt present=False$' }
        @{ Id = 'prep.dllfile'; From = 'prep'; Kind = 'absent'; Pattern = '^ENBL-DLLFILE ' }
        @{ Id = 'prep.env'; From = 'prep'; Kind = 'match'; Pattern = '^ENBL-ENV RK_D3D12=-$' }
        @{ Id = 'prep.envlevel'; From = 'prep'; Kind = 'match'; Pattern = '^ENBL-ENV RK_D3D12_LEVEL=-$' }
        @{ Id = 'loaded.uptime'; From = 'loaded'; Kind = 'match'; Pattern = '^ENBL-UPTIME \d+$' }
        # 装载了哪些进程只记录：哪些系统进程开机时建 D3D12 设备由系统决定，没有可依据的期望。
        @{ Id = 'loaded.list'; From = 'loaded'; Kind = 'info'; Pattern = '^ENBL-LOADED \S+ "' }
        @{ Id = 'loaded.klog'; From = 'loaded:klog'; Kind = 'klog-clean' }
        @{ Id = 'bootlogs.count'; From = 'bootlogs'; Kind = 'match'; Pattern = '^ENBL-BOOTLOGS \d+$' }
        @{ Id = 'bootlogs.nooff'; From = 'bootlogs'; Kind = 'absent'; Pattern = '\(d3d12 off: ' }
        @{ Id = 'bootlogs.level'; From = 'bootlogs'; Kind = 'absent'; Pattern = 'caps level=(?!11_0 source=default )' }
        @{ Id = 'bootlogs.accept'; From = 'bootlogs'; Kind = 'info'; Pattern = 'OpenAdapter12: ACCEPT process ' }
        # 拒绝名单命中的进程（REFUSE … denylist）是设计内的拒绝，只记录。
        @{ Id = 'bootlogs.refuse'; From = 'bootlogs'; Kind = 'info'; Pattern = 'OpenAdapter12: REFUSE process ' }
        @{ Id = '{arch}.caps.result'; ForEach = 'arch'; From = 'caps-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = '{arch}.{adapter}.caps.create11'; ForEach = 'adapter'; From = 'caps-{arch}'; Kind = 'match'
          Pattern = '^D12P-CREATE {adapter} via=dxgi fl=11_0 hr=0x00000000 ' }
        @{ Id = '{arch}.{adapter}.caps.device11'; ForEach = 'adapter'; From = 'caps-{arch}'; Kind = 'match'
          Pattern = '^D12P-DEVICE {adapter} fl=11_0 max_fl=0xb000 ' }
        @{ Id = '{arch}.{adapter}.caps.no12'; ForEach = 'adapter'; From = 'caps-{arch}'; Kind = 'match'
          Pattern = '^D12P-CREATE {adapter} via=dxgi fl=12_0 hr=0x(?!00000000)' }
        @{ Id = '{arch}.caps.accept'; ForEach = 'arch'; From = 'caps-{arch}-umd12'; Kind = 'match'
          Pattern = '(?i)OpenAdapter12: ACCEPT process d3d12probe\.exe \(d3d12 on: default\)' }
        @{ Id = '{arch}.caps.level'; ForEach = 'arch'; From = 'caps-{arch}-umd12'; Kind = 'match'; Pattern = 'caps level=11_0 source=default ' }
        @{ Id = '{arch}.caps.onlylevel'; ForEach = 'arch'; From = 'caps-{arch}-umd12'; Kind = 'absent'; Pattern = 'caps level=(?!11_0 source=default )' }
        @{ Id = '{arch}.caps.klog'; ForEach = 'arch'; From = 'caps-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = 'draw.result'; From = 'draw'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'draw.nofail'; From = 'draw'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'draw.klog'; From = 'draw:klog'; Kind = 'klog-clean' }
      )
    }
    # fallback：不重装、不重启，三种回退各试一次。建 rk_d3d12_fl11_off.txt 后等级压到 1_0_CORE（11_0 无法创建、1_0_CORE 可以创建）；
    # 换成 rk_d3d12_off.txt 后放行门拒绝，本驱动的适配器上一个设备也无法创建；删掉文件、设 RK_D3D12=0 同样拒绝；
    # RK_D3D12_LEVEL=11_1 不被接受，日志写一行原因，等级仍是 11_0；最后不设开关再运行一次，回到 11_0。
    @{
      Name    = 'fallback'
      Minutes = 5
      Seconds = 150
      Why     = 'ten read/set steps and six d3d12probe -caps runs with their kernel log reads, no reinstall and no reboot; PASS runs on the board measured 133.2 s (2026-12-05) and 47.6 s (2026-12-07), median 90.4 s, budget 150 s'
      Steps   = @(
        @{ Name = 'clean'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'Remove-Item -LiteralPath ''C:\rock5t\rk_d3d12_off.txt'', ''C:\rock5t\rk_d3d12_fl11_off.txt'' -Force -ErrorAction SilentlyContinue; $old = @(Get-ChildItem -Path ''C:\rock5t\tmp'' -Filter ''d3d12umd-*.log'' -ErrorAction SilentlyContinue); $old | Remove-Item -Force -ErrorAction SilentlyContinue; "ENBL-FILE off present=$(Test-Path -LiteralPath ''C:\rock5t\rk_d3d12_off.txt'') fl11_off present=$(Test-Path -LiteralPath ''C:\rock5t\rk_d3d12_fl11_off.txt'')"') }
        @{ Name = 'fl11-set'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'New-Item -ItemType File -Force -Path ''C:\rock5t\rk_d3d12_fl11_off.txt'' | Out-Null; "ENBL-FILE off present=$(Test-Path -LiteralPath ''C:\rock5t\rk_d3d12_off.txt'') fl11_off present=$(Test-Path -LiteralPath ''C:\rock5t\rk_d3d12_fl11_off.txt'')"') }
        @{ Name = 'fl11'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-caps'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'off-set'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'Remove-Item -LiteralPath ''C:\rock5t\rk_d3d12_fl11_off.txt'' -Force -ErrorAction SilentlyContinue; New-Item -ItemType File -Force -Path ''C:\rock5t\rk_d3d12_off.txt'' | Out-Null; "ENBL-FILE off present=$(Test-Path -LiteralPath ''C:\rock5t\rk_d3d12_off.txt'') fl11_off present=$(Test-Path -LiteralPath ''C:\rock5t\rk_d3d12_fl11_off.txt'')"') }
        @{ Name = 'off'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-caps'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'off-clr'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'Remove-Item -LiteralPath ''C:\rock5t\rk_d3d12_off.txt'' -Force -ErrorAction SilentlyContinue; "ENBL-FILE off present=$(Test-Path -LiteralPath ''C:\rock5t\rk_d3d12_off.txt'') fl11_off present=$(Test-Path -LiteralPath ''C:\rock5t\rk_d3d12_fl11_off.txt'')"') }
        @{ Name = 'env0'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-caps'); Env = @{ RK_D3D12 = '0' }; TimeoutSec = 120 }
        @{ Name = 'lvl'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-caps'); Env = @{ RK_D3D12_LEVEL = '11_1' }; TimeoutSec = 120 }
        @{ Name = 'after'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-caps'); TimeoutSec = 120; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'fl11'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
      )
      Checks  = @(
        @{ Id = 'clean.state'; From = 'clean'; Kind = 'match'; Pattern = '^ENBL-FILE off present=False fl11_off present=False$' }
        # ---- rk_d3d12_fl11_off.txt：放行仍然打开，等级压到 1_0_CORE ----
        @{ Id = 'fl11-set.state'; From = 'fl11-set'; Kind = 'match'; Pattern = '^ENBL-FILE off present=False fl11_off present=True$' }
        @{ Id = 'fl11.result'; From = 'fl11'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'fl11.accept'; From = 'fl11-umd12'; Kind = 'match'; Pattern = '(?i)OpenAdapter12: ACCEPT process d3d12probe\.exe \(d3d12 on: default\)' }
        @{ Id = 'fl11.level'; From = 'fl11-umd12'; Kind = 'match'; Pattern = 'caps level=1_0_CORE source=file C:\\rock5t\\rk_d3d12_fl11_off\.txt ' }
        @{ Id = '{adapter}.fl11.core'; ForEach = 'adapter'; From = 'fl11'; Kind = 'match'
          Pattern = '^D12P-CREATE {adapter} via=dxgi fl=1_0_core hr=0x00000000 ' }
        @{ Id = '{adapter}.fl11.no11'; ForEach = 'adapter'; From = 'fl11'; Kind = 'match'
          Pattern = '^D12P-CREATE {adapter} via=dxgi fl=11_0 hr=0x(?!00000000)' }
        @{ Id = 'fl11.klog'; From = 'fl11:klog'; Kind = 'klog-clean' }
        # ---- C:\rock5t\rk_d3d12_off.txt：放行门拒绝 ----
        @{ Id = 'off-set.state'; From = 'off-set'; Kind = 'match'; Pattern = '^ENBL-FILE off present=True fl11_off present=False$' }
        @{ Id = 'off.result'; From = 'off'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'off.refuse'; From = 'off-umd12'; Kind = 'match'
          Pattern = '(?i)OpenAdapter12: REFUSE process d3d12probe\.exe \(d3d12 off: file C:\\rock5t\\rk_d3d12_off\.txt\)' }
        @{ Id = '{adapter}.off.nocreate'; ForEach = 'adapter'; From = 'off'; Kind = 'match'
          Pattern = '^D12P-CREATE {adapter} via=dxgi fl=1_0_core hr=0x(?!00000000)' }
        @{ Id = '{adapter}.off.nodev'; ForEach = 'adapter'; From = 'off'; Kind = 'absent'; Pattern = '^D12P-DEVICE {adapter} ' }
        @{ Id = 'off.klog'; From = 'off:klog'; Kind = 'klog-clean' }
        # ---- RK_D3D12=0：同样拒绝 ----
        @{ Id = 'off-clr.state'; From = 'off-clr'; Kind = 'match'; Pattern = '^ENBL-FILE off present=False fl11_off present=False$' }
        @{ Id = 'env0.result'; From = 'env0'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'env0.refuse'; From = 'env0-umd12'; Kind = 'match'
          Pattern = '(?i)OpenAdapter12: REFUSE process d3d12probe\.exe \(d3d12 off: env RK_D3D12=0\)' }
        @{ Id = '{adapter}.env0.nodev'; ForEach = 'adapter'; From = 'env0'; Kind = 'absent'; Pattern = '^D12P-DEVICE {adapter} ' }
        # ---- RK_D3D12_LEVEL=11_1：不被接受，等级仍是 11_0 ----
        @{ Id = 'lvl.result'; From = 'lvl'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'lvl.ignored'; From = 'lvl-umd12'; Kind = 'match'
          Pattern = 'caps switch: RK_D3D12_LEVEL="11_1": unknown value, ignored \(accepted: core, generic, 11_0; the level stays 11_0\)' }
        @{ Id = 'lvl.level'; From = 'lvl-umd12'; Kind = 'match'; Pattern = 'caps level=11_0 source=default ' }
        @{ Id = '{adapter}.lvl.create11'; ForEach = 'adapter'; From = 'lvl'; Kind = 'match'
          Pattern = '^D12P-CREATE {adapter} via=dxgi fl=11_0 hr=0x00000000 ' }
        # ---- 删掉文件、不设开关：回到 11_0 ----
        @{ Id = 'after.result'; From = 'after'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'after.accept'; From = 'after-umd12'; Kind = 'match'; Pattern = '(?i)OpenAdapter12: ACCEPT process d3d12probe\.exe \(d3d12 on: default\)' }
        @{ Id = 'after.level'; From = 'after-umd12'; Kind = 'match'; Pattern = 'caps level=11_0 source=default ' }
        @{ Id = '{adapter}.after.create11'; ForEach = 'adapter'; From = 'after'; Kind = 'match'
          Pattern = '^D12P-CREATE {adapter} via=dxgi fl=11_0 hr=0x00000000 ' }
        @{ Id = 'after.klog'; From = 'after:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
