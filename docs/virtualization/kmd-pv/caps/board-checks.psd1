# GPU 半虚拟化能力声明的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板测试"一节，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VRT-KPV-CAPS'
  Title   = 'GPU paravirtualization capability: default-on reporting without setting switches or restarting'
  Minutes = 1
  # 只读注册表、内核日志、宿主机监控程序状态与 kmtprobe open（不出画面）。
  Visible = 'none'
  Paths   = @('driver/vmpolicy.h', 'driver/device.c')
  Slices  = @(
    # 从缺省状态验证：不写开关、不重启 GPU 设备。
    # 1. state 步：读 Parameters\GpuPv（未设或非 0 为缺省开；若板上被手工写 0 则 SKIP）；
    #    读本次驱动加载的内核日志（从最后一个 'I log: live log file limit ' 起）最后一行 'start device: gpu-pv '，
    #    核对驱动在缺省态下启用了半虚拟化能力位（gpu-pv 1）；
    #    再按当前启动是否启用了虚拟机监控程序（Win32_ComputerSystem.HypervisorPresent）动态推出宿主机侧期望：
    #      - 监控程序在运行且 Hyper-V cmdlet 可用时，要求 Get-VMHostPartitionableGpu 列出本适配器（RKCP3005 / GPUPARAV）；
    #      - 普通宿主机启动（hypervisorlaunchtype Off，板上常态）时 vmms 起不来、列不出可分区 GPU（见 guest-vm 的
    #        reference.md"PowerShell Direct 进不去"第 4 条），gpupv.host 一项判 SKIP 并写明原因，不再借 pvgpu=na 判 PASS。
    #        这一项在开监控程序的那次启动里（同一切片原样运行）判定。
    # 2. iface 步：经 cfgmgr32 列出 GPU 半虚拟化设备接口 {064092b3-625e-43bf-9eb5-dc845897dd59} 现有的实例，
    #    记本适配器（ACPI#RKCP3005）有没有 \GPUPARAV 一项，只记录：它是可分区 GPU 列表的名字来源，普通启动下系统
    #    启不启用这个接口还没有开发板读数；读数确认之后可改成普通启动下的判定项。
    # 3. open 步：运行 kmtprobe open，核对缺省开启半虚拟化能力位后适配器查询正常、内核日志无 E 行或故障。
    # 预算：state <= 30 s，iface <= 20 s（Add-Type 编一次小类型），open <= 30 s，合计 80 s。
    @{
      Name    = 'default-on'
      Seconds = 80
      # state 一步按新到旧读当前日志与轮转的各代（rk3588gpu-kernel.log.1、.2……，driver/log.c）：开机行与启动设备行可能已经
      # 轮转出去（开发板实测 30.26.1212.1508：开机两个多小时后当前文件里没有 start device 行）。在含开机行的那一代停下，不跨到上一次开机。
      Why     = 'Measured 8.2 s on the board for state and open (package 30.26.1210.1513); the iface step adds one Add-Type compile of a small cfgmgr32 wrapper (a few seconds), so 80 s keeps the old 60 s for state and open plus 20 s for iface.'
      Steps   = @(
        @{ Name = 'state'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30
           Args = @('-NoProfile', '-Command', '$p = Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' -ErrorAction SilentlyContinue; $v = if ($null -ne $p -and $null -ne $p.GpuPv) { "$($p.GpuPv)" } else { ''absent'' }; "GPUPV-REG gpupv=$v"; $f = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log''; if (-not (Test-Path -LiteralPath $f)) { ''no kernel log file: set Parameters\LiveLog = 1 and restart the GPU device''; return }; $pvLine = $null; foreach ($g in @($f) + @(1..99 | ForEach-Object { "$f.$_" } | Where-Object { Test-Path -LiteralPath $_ })) { $s = [IO.File]::Open($g, ''Open'', ''Read'', ''ReadWrite''); try { $t = (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() }; $i = $t.LastIndexOf(''] I log: live log file limit '', [StringComparison]::Ordinal); if ($i -ge 0) { $t = $t.Substring($i) }; $pvLine = @($t -split "`r?`n" | Where-Object { $_ -match ''start device: gpu-pv '' }) | Select-Object -Last 1; if ($pvLine -or $i -ge 0) { break } }; if ($pvLine) { $pvLine; $m = [regex]::Match($pvLine, ''start device: gpu-pv (\d+) ''); $kv = if ($m.Success) { $m.Groups[1].Value } else { ''unknown'' } } else { $kv = ''none'' }; "GPUPV-KLOG value=$kv"; $hv = $false; try { $hv = [bool](Get-CimInstance Win32_ComputerSystem -ErrorAction Stop).HypervisorPresent } catch { $hv = $false }; if ($hv -and (Get-Command Get-VMHostPartitionableGpu -ErrorAction SilentlyContinue)) { $g = @(Get-VMHostPartitionableGpu -ErrorAction SilentlyContinue); $ours = @($g | Where-Object { $_.Name -match ''RKCP3005.*GPUPARAV'' }); foreach ($x in $ours) { "GPUPV-ITEM name=$($x.Name) count=$($x.PartitionCount)" }; "GPUPV-HOST hypervisor=1 pvgpu=$($ours.Count) ok=$([int]($ours.Count -ge 1))" } else { "GPUPV-HOST hypervisor=$([int]$hv) pvgpu=na ok=1 (hypervisor or Hyper-V cmdlet not active on this boot)" }') }
        @{ Name = 'iface'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30
          Args = @('-NoProfile', '-Command', @'
$src = @"
using System;
using System.Runtime.InteropServices;
public static class RkPvIface {
  [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
  static extern int CM_Get_Device_Interface_List_SizeW(out int len, ref Guid g, string dev, int flags);
  [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
  static extern int CM_Get_Device_Interface_ListW(ref Guid g, string dev, char[] buf, int len, int flags);
  public static string[] Present(string guid) {
    Guid g = new Guid(guid); int len; int cr = CM_Get_Device_Interface_List_SizeW(out len, ref g, null, 0);
    if (cr != 0) return new string[] { "CR=" + cr };
    char[] b = new char[len]; cr = CM_Get_Device_Interface_ListW(ref g, null, b, len, 0);
    if (cr != 0) return new string[] { "CR=" + cr };
    return new string(b).Split(new char[] { '\0' }, StringSplitOptions.RemoveEmptyEntries);
  }
}
"@
$hv = $false; try { $hv = [bool](Get-CimInstance Win32_ComputerSystem -ErrorAction Stop).HypervisorPresent } catch { $hv = $false }
try { Add-Type -TypeDefinition $src -ErrorAction Stop } catch { "GPUPV-IFACE hypervisor=$([int]$hv) present=unknown ours=unknown reason=add-type"; return }
$all = @([RkPvIface]::Present('{064092b3-625e-43bf-9eb5-dc845897dd59}'))
if ($all.Count -eq 1 -and $all[0] -like 'CR=*') { "GPUPV-IFACE hypervisor=$([int]$hv) present=unknown ours=unknown reason=$($all[0])"; return }
foreach ($i in $all) { "GPUPV-IFACE-ITEM $i" }
$ours = @($all | Where-Object { $_ -match 'RKCP3005.*\\GPUPARAV$' })
"GPUPV-IFACE hypervisor=$([int]$hv) present=$($all.Count) ours=$($ours.Count)"
'@) }
        @{ Name = 'open'; Session = 'service'; Exe = '{pkg}\kmtprobe-arm64.exe'; Args = @('open'); TimeoutSec = 30; KernelLog = $true }
      )
      SkipWhen = @(
        @{ Id = 'override'; From = 'state'; Present = @('(?m)^GPUPV-REG gpupv=0\b')
           Text = 'Parameters\GpuPv is explicitly set to 0 on the board, so the default-on state was not tested' }
      )
      Checks  = @(
        @{ Id = 'gpupv.klog'; From = 'state'; Kind = 'match'; Pattern = '^GPUPV-KLOG value=1\b' }
        @{ Id = 'gpupv.line'; From = 'state'; Kind = 'match'; Pattern = 'start device: gpu-pv 1 \(GpuPv;' }
        # 可分区 GPU 列表只在监控程序运行、Hyper-V cmdlet 可用时判：此时要求列出本适配器（pvgpu 不为 0）。
        @{ Id = 'gpupv.host'; From = 'state'; Kind = 'match'; Pattern = '^GPUPV-HOST hypervisor=1 pvgpu=[1-9]\d* ok=1\b'
           SkipWhen = @{ From = 'state'; Present = @('(?m)^GPUPV-HOST (hypervisor=0 |[^\n]* pvgpu=na )'); Quote = '^GPUPV-HOST '
             Text = 'no hypervisor or no Hyper-V cmdlet on this boot (vmms runs only with the hypervisor), so the partitionable GPU listing is judged on a hypervisor boot' } }
        @{ Id = 'gpupv.reg'; From = 'state'; Kind = 'info'; Pattern = '^GPUPV-REG ' }
        @{ Id = 'gpupv.iface'; From = 'iface'; Kind = 'info'; Pattern = '^GPUPV-IFACE' }
        @{ Id = 'open.result'; From = 'open'; Kind = 'probe-result' }
        @{ Id = 'open.clean'; From = 'open:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
