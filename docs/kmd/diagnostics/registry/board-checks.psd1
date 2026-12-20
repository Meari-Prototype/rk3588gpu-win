# 注册表参数的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 reference.md 的"读取通道"与"驱动写入的值"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{ 
  Schema  = 2
  Module  = 'KMD-DIAG-REG'
  Title   = 'Registry parameters: INF defaults present in Parameters and read through IoOpenDriverRegistryKey'
  Minutes = 2
  # 只读注册表与内核日志，不出画面。
  Visible = 'none'
  Slices  = @(
    # 从缺省状态验证：不写任何开关、不重启。前提是这十个面向用户的开关在 `Parameters` 下处于缺省值（运行前
    # 删去常设的测试值；判据本身就是核对它们等于 INF 的缺省值）。
    #   1. 装包之后 `Parameters` 里有 INF 写入的十个缺省值（0x00010003 = REG_DWORD + 不覆盖已有值）。
    #   2. 本次开机的内核日志里，驱动经新的打开方式读到参数键，并按 INF 的缺省值走：`GpuDisplay` 一行写
    #      "from Parameters\GpuDisplay"（装配默认值时写 "by default (... unset)"，那样本判据不成立）。不在 INF 十个
    #      面向用户开关里的项（`ColorTransform`、`Displayable`、`ConnChange`）来源写成 default，值仍按代码缺省
    #      （前两项为 1）；不要为提高这几项往 INF 里写。
    # 持久状态键（驱动运行时写回的值）与读取顺序的核对在主机单测 test_kmd_reg 里，上板不写开关就不产生写回。
    @{
      Name    = 'inf-defaults'
      Minutes = 2
      # 开发板实测 4.4 s（10 次 PASS 的中位，20261210-1603～20261212-1311），另加首步重启 GPU 设备约 20 s。
      Seconds = 60
      Why     = 'platform constraint: the klog step reads the lines of this driver load from the current kernel log file, which rotates several generations in a long batch; one GPU device restart (about 20 s) writes GpuLogInit and the disp: lines into the current file again'
      Steps   = @(
        # 先重启一次 GPU 设备：下一步从当前日志文件里最后一行 GpuLogInit 起取本次加载的行，批里排在开机几小时之后
        # 时日志已轮转过多代，当前文件里没有那一行，五条 disp: 判据一行都取不到（开发板实测）。
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'params'; Session = 'service'; Exe = 'reg.exe'; TimeoutSec = 30
           Args = @('query', 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters') }
        # 直接读日志文件取本次加载的行：从最后一行 'I log: live log file limit'（GpuLogInit 的第一行）起。
        # 文件不在时（LiveLog 为 0）只打一行原因，判据据此判 FAIL。
        @{ Name = 'klog'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30
           Args = @('-NoProfile', '-Command', '$f = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log''; if (-not (Test-Path -LiteralPath $f)) { ''no kernel log file: set Parameters\LiveLog = 1 and restart the GPU device''; return }; $s = [IO.File]::Open($f, ''Open'', ''Read'', ''ReadWrite''); try { $t = (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() }; $i = $t.LastIndexOf(''] I log: live log file limit '', [StringComparison]::Ordinal); if ($i -ge 0) { $t = $t.Substring($i) }; $t -split "`r?`n" | Where-Object { $_ -match ''disp: GpuDisplay|disp: ColorTransform|disp: Displayable|disp: Port0ScdcWatch|disp: Parameters\\ConnChange|start device: gpu-pv'' } | Select-Object -Last 20') }
      )
      Checks  = @(
        @{ Id = 'gpudisplay'; From = 'params'; Kind = 'match'; Pattern = '^\s+GpuDisplay\s+REG_DWORD\s+0x1$' }
        @{ Id = 'postcomp'; From = 'params'; Kind = 'match'; Pattern = '^\s+PostComp\s+REG_DWORD\s+0x0$' }
        @{ Id = 'hwsch'; From = 'params'; Kind = 'match'; Pattern = '^\s+HwSch\s+REG_DWORD\s+0x1$' }
        @{ Id = 'hwfq'; From = 'params'; Kind = 'match'; Pattern = '^\s+HwFlipQueue\s+REG_DWORD\s+0x0$' }
        @{ Id = 'vrr'; From = 'params'; Kind = 'match'; Pattern = '^\s+Vrr\s+REG_DWORD\s+0x1$' }
        @{ Id = 'pfn'; From = 'params'; Kind = 'match'; Pattern = '^\s+PeriodicFrame\s+REG_DWORD\s+0x1$' }
        @{ Id = 'gpupv'; From = 'params'; Kind = 'match'; Pattern = '^\s+GpuPv\s+REG_DWORD\s+0x1$' }
        @{ Id = 'gpurptm'; From = 'params'; Kind = 'match'; Pattern = '^\s+GpuRtpm\s+REG_DWORD\s+0x0$' }
        @{ Id = 'videorptm'; From = 'params'; Kind = 'match'; Pattern = '^\s+VideoRtpm\s+REG_DWORD\s+0x2$' }
        @{ Id = 'displayrtpm'; From = 'params'; Kind = 'match'; Pattern = '^\s+DisplayRtpm\s+REG_DWORD\s+0x0$' }
        @{ Id = 'gpudisplay-read'; From = 'klog'; Kind = 'match'; Pattern = 'disp: GpuDisplay 1 from Parameters\\GpuDisplay \(persistent switch; no RKGPUDISPLAY boot option\)' }
        @{ Id = 'gpudisplay-default'; From = 'klog'; Kind = 'absent'; Pattern = 'disp: GpuDisplay 1 by default \(Parameters\\GpuDisplay unset' }
        @{ Id = 'colortransform'; From = 'klog'; Kind = 'match'; Pattern = 'disp: ColorTransform 1 \(default\)' }
        @{ Id = 'displayable'; From = 'klog'; Kind = 'match'; Pattern = 'disp: Displayable 1 \(default\)' }
        @{ Id = 'connchange'; From = 'klog'; Kind = 'match'; Pattern = 'disp: Parameters\\ConnChange 1 \(default\): DxgkDdiQueryConnectionChange and DxgkDdiDisplayDetectControl are hooked' }
        @{ Id = 'params-lines'; From = 'params'; Kind = 'info'; Pattern = '^\s+(GpuDisplay|PostComp|HwSch|HwFlipQueue|Vrr|PeriodicFrame|GpuPv|GpuRtpm|VideoRtpm|DisplayRtpm)\s+REG_DWORD\s+0x' }
        @{ Id = 'klog-lines'; From = 'klog'; Kind = 'info'; Pattern = '^.*(disp: GpuDisplay|disp: ColorTransform|disp: Displayable|disp: Port0ScdcWatch|disp: Parameters\\ConnChange|start device: gpu-pv)' }
      )
    }
  )
}
