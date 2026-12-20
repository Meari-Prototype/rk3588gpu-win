# Linux 来宾内核传输（WSL 的 /dev/dxg）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板测试"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 本文件的切片要开虚拟机监控程序的那次启动（这次启动可能停止响应或蓝屏，前提与恢复见 docs\virtualization\platform\testing.md）与板上
# 已装好的 WSL 发行版（docs\virtualization\linux-guest\reference.md）。切片自己不改启动项、不重启整板，普通启动下
# 第一步的前提判 INVALID。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VRT-LNX-DXG'
  Title   = 'WSL guest: D3DKMTEnumAdapters3 works through libdxcore and the WSL VM is handed to the driver with the Linux flag'
  Minutes = 3
  # 只在 WSL 里运行命令行探针，不出画面。
  Visible = 'none'
  Paths   = @('tools/wsl/dxgprobe.c')
  Slices  = @(
    # wsl-enum3：design.md"上板结果与未验证"里的两项。
    # 1. hv 步只读：这次开机有没有监控程序与 vmms（前提）。
    # 2. stage 步展开 virt-tools.zip（同 VRT-PLAT-VM:recover），其中的 aarch64 dxgprobe 是电脑上的 WSL 交叉编出的。
    # 3. wsl 步：列出发行版（至少一个，前提），wsl --shutdown 让 WSL 的虚拟机停下，再在缺省发行版里运行
    #    dxgprobe -enum3。WSL 的虚拟机这时重新开机，系统把它的工作者进程交给驱动，内核日志写一行
    #    SetVirtualMachineData（docs\virtualization\kmd-pv\vm-data\reference.md）。
    # 判据由读数推出：
    #   - dxgprobe 的主流程认出本 GPU（RESULT ... rk3588=1 exit=0）；
    #   - ENUM3 RESULT export=1 nt=0：libdxcore 导出 D3DKMTEnumAdapters3 且两趟调用都成功；本 GPU 在 EnumAdapters2
    #     里的 LUID 也出现在 EnumAdapters3 的结果里（mesa 的传输先用 EnumAdapters3，失败才退回 EnumAdapters2）；
    #   - 这一步的内核日志有 SetVirtualMachineData 一行带 linux 1（DXGK_VIRTUALMACHINEDATAFLAGS 位 1，
    #     docs\virtualization\kmd-pv\vm-data\platform.md），没有 E 级行与故障。
    #   - 本适配器的 ADAPTERREGISTRYINFO 答得出来（判据 reg.ours，读数见 ADAPTERREGISTRYINFO RESULT 行的
    #     ours 与 other_ok；INF 没写 HardwareInformation.* 时这一项回 0xC0000033）。
    # 导出不在（export=0）时判 FAIL：设计里那一条"是否可用"就有了结论，传输照旧退回 EnumAdapters2，结论写进 design.md。
    @{
      Name     = 'wsl-enum3'
      Seconds  = 150
      Why      = 'wsl --shutdown and the first command after it boot the WSL utility VM again (tens of seconds on the board, not measured yet); dxgprobe itself takes about 1 s on the PC WSL. Budget 150 s.'
      Steps    = @(
        @{ Name = 'hv'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$hv = $false; try { $hv = [bool](Get-CimInstance Win32_ComputerSystem -ErrorAction Stop).HypervisorPresent } catch { $hv = $false }
$vmms = "$((Get-Service -Name vmms -ErrorAction SilentlyContinue).Status)"; if (-not $vmms) { $vmms = 'none' }
"HV-STATE hypervisor=$([int]$hv) vmms=$vmms"
'@)
          Capture = @(
            @{ Name = 'hv'; Pattern = '^HV-STATE hypervisor=(?<value>1) vmms=Running$'; Carry = $true
               Premise = 'The board booted with the hypervisor running and vmms up (the one-shot rk-hv-probe boot, docs/virtualization/platform/testing.md)' }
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
        @{ Name = 'wsl'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$wsl = Join-Path $env:SystemRoot 'System32\wsl.exe'
if (-not (Test-Path -LiteralPath $wsl)) { 'WSL-STATE present=0 distros=0 first=none'; exit 0 }
$list = @(& $wsl -l -q 2>&1 | ForEach-Object { ("$_" -replace "`0", '').Trim() } | Where-Object { $_ })
"WSL-STATE present=1 distros=$($list.Count) first=$(if ($list.Count) { $list[0] } else { 'none' })"
if (-not $list.Count) { exit 0 }
& $wsl --shutdown 2>&1 | Out-Null
"WSL-SHUTDOWN rc=$LASTEXITCODE"
Start-Sleep -Seconds 3
$p = '/mnt/c/rock5t/tmp/virt-tools/dxgprobe'
& $wsl --exec /bin/sh -c "chmod +x $p 2>/dev/null; $p -enum3" 2>&1 | ForEach-Object { "$_" -replace "`0", '' }
"WSL-PROBE rc=$LASTEXITCODE"
'@)
          Capture = @(
            @{ Name = 'distros'; Pattern = '^WSL-STATE present=1 distros=(?<value>[1-9][0-9]*) '; Carry = $true
               Premise = 'WSL with at least one Linux distribution is installed on the board (docs/virtualization/linux-guest/reference.md)' }
          ) }
      )
      Extract  = @(
        # 本 GPU 在 EnumAdapters2 里的序号与 LUID（dxgprobe 按驱动描述与 Vulkan 驱动名路径认本 GPU）。
        @{ Name = 'rk'; From = 'wsl'; Pattern = '^ADAPTER (?<idx>\d+) RK3588 match=1$' }
        @{ Name = 'luid'; From = 'wsl'; Join = 'rk'; On = 'idx'; Pattern = '^ADAPTER (?<idx>\d+) LUID=(?<luid>0x[0-9A-F]{8}:0x[0-9A-F]{8}) sources=\d+$' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [1-9][0-9]* file\(s\) in ' }
        @{ Id = 'probe'; From = 'wsl'; Kind = 'match'; Pattern = '^RESULT libdxcore=1 dxg=1 adapters=[1-9][0-9]* rk3588=1 exit=0$' }
        @{ Id = 'enum3'; From = 'wsl'; Kind = 'match'; Pattern = '^ENUM3 RESULT export=1 nt=0x00000000 count=[1-9][0-9]* in_enum2=[1-9][0-9]* exit=0$' }
        @{ Id = 'enum3.ours'; ForEach = 'luid'; From = 'wsl'; Kind = 'match'; Pattern = '^ENUM3 ADAPTER \d+ LUID={luid} sources=\d+ in_enum2=1$' }
        # ADAPTERREGISTRYINFO（适配器名与芯片名）的对照读数。本驱动在 WSL 里这一项回 0xC0000033；
        # 探针把每个适配器的这一项都查一次，只有 EnumAdapters3 才给出的
        # 适配器（WARP、计算专用、显示专用）另查一次，末行 ADAPTERREGISTRYINFO RESULT 汇总成
        #   queried ok bad ours=<ok|bad|n-a> other_ok other_bad
        # 判据推出方式：
        #   - ours=ok：本适配器答出来了（INF 的 HardwareInformation.* 起作用），绿；
        #   - ours=bad 而 other_ok>=1：同一路查询对别家适配器成、对本驱动不成，只有本驱动失败；
        #   - ours=bad 而 other_ok=0：两家都不成，归 WSL 一侧（reference.md 的“已知限制”），
        #     结论由这一次的读数定，不改判据；
        #   - 只给出本 GPU 一个适配器（other_ok=0 other_bad=0）时没有对照，这一条照 ours 判。
        @{ Id = 'reg.ours'; From = 'wsl'; Kind = 'match'; Pattern = '^ADAPTERREGISTRYINFO RESULT queried=[1-9]\d* ok=[1-9]\d* bad=\d+ ours=ok other_ok=\d+ other_bad=\d+$'
          SkipWhen = @{ From = 'wsl'; Present = @('ours=n-a')
            Text = 'no RK3588 adapter is visible in the WSL guest, so no adapter of this driver answered ADAPTERREGISTRYINFO'
            Quote = 'ADAPTERREGISTRYINFO RESULT ' } }
        @{ Id = 'vmdata.linux'; From = 'wsl:klog'; Kind = 'match'; Pattern = 'ddi: SetVirtualMachineData worker \S+: vm [0-9a-f-]{36} secure [01] linux 1 \(flags 0x' }
        @{ Id = 'klog'; From = 'wsl:klog'; Kind = 'klog-clean' }
        @{ Id = 'info.wsl'; From = 'wsl'; Kind = 'info'; Pattern = '^(WSL-|ENUM3 |ADAPTERREGISTRYINFO RESULT |ADAPTER \d+ (LUID|ADAPTERTYPE|RK3588|ADAPTERREGISTRYINFO))' }
        @{ Id = 'info.vmdata'; From = 'wsl:klog'; Kind = 'info'; Pattern = 'ddi: SetVirtualMachineData ' }
      )
    }
  )
}
