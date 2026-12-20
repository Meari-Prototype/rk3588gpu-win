# 可变刷新率与周期帧通知的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 与 ..\periodic-frame\testing.md 的"开发板测试"一节，判据汇总表在 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-SCAN-VRR'
  Title   = 'Variable refresh rate and periodic frame notification: capability reporting and notifications from the default state'
  Minutes = 1
  # 只读注册表、内核日志与周期帧通知探针（不开窗口、不改刷新率、不出画面）。
  Visible = 'none'
  # 只列本模块与周期帧通知自有源文件（同 testing.md 判据汇总表的源码范围），不含共用翻页入口 dispout_flip.c。
  Paths   = @('driver/dispout_vrr.h', 'driver/dispout_vrr_calc.c', 'driver/dispout_vrr_k.h', 'driver/dispout_vrr.c', 'driver/dispout_pfn.c')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'at least one active display path on this adapter (a sink on any port)' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (QueryDisplayConfig and periodic frame notification see active paths only there)' }
  )
  Slices  = @(
    # 从缺省状态验证：不写开关、不重启 GPU 设备。
    # 1. state 步：核对 Parameters\Vrr 与 Parameters\PeriodicFrame 处于缺省态（未设或 1；若板上被手工置 0 则 SKIP），
    #    读本次驱动加载的内核日志（从最后一个 'I log: live log file limit ' 起）：
    #      - Vrr 开关生效（disp.vrr: switch 1）且 PeriodicFrame 两个 DDI 已挂（PeriodicFrame=1）；
    #      - 凡本次开机有 EDID 模式表的目标（disp.vidpn: target <t> mode list: <n> mode(s) from edid，n > 0），
    #        都写出了 disp.vrr: target <t> variable refresh (capable|not capable): <原因> 行。
    #    已知限制（testing.md 验证记录）：板上现有显示器（HDMI 与 USB-C DP 接 Pixio）的 EDID 均不声明 Adaptive-Sync，
    #    因此本片判"能力判定已报告，接收端不声明时如实写出原因（如 hdmi vrr not implemented / edid below 1.4）"，
    #    不要求切到可变刷新率或拉长帧长。期望目标集合由内核日志里实际读到 EDID 的目标动态推出，不写死口数或型号。
    # 2. pfn 步：在控制台会话对目标 0..2 运行 kmtprobe pfn -Target <t> -Frames 60（约 1 秒/活动目标，只读、不开窗），
    #    要求至少一个活动目标通过（fail=0、pass>=1）且零失败，内核日志出现 create 与 destroy 行且无错误/故障。
    # 预算：state <= 30 s，pfn <= 30 s，合计 60 s。
    @{
      Name    = 'default-on'
      Seconds = 60
      Steps   = @(
        @{ Name = 'state'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30
           Args = @('-NoProfile', '-Command', '$p = Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' -ErrorAction SilentlyContinue; $v = if ($null -ne $p -and $null -ne $p.Vrr) { "$($p.Vrr)" } else { ''absent'' }; $pf = if ($null -ne $p -and $null -ne $p.PeriodicFrame) { "$($p.PeriodicFrame)" } else { ''absent'' }; "VRR-REG vrr=$v pfn=$pf"; $f = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log''; if (-not (Test-Path -LiteralPath $f)) { ''no kernel log file: set Parameters\LiveLog = 1 and restart the GPU device''; return }; $s = [IO.File]::Open($f, ''Open'', ''Read'', ''ReadWrite''); try { $t = (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() }; $i = $t.LastIndexOf(''] I log: live log file limit '', [StringComparison]::Ordinal); if ($i -ge 0) { $t = $t.Substring($i) }; $lines = $t -split "`r?`n"; $lines | Where-Object { $_ -match ''disp\.vrr: switch |ddi: periodic frame notification DDIs hooked|disp\.vrr: target '' } | Select-Object -Last 20; $edid = @([regex]::Matches($t, ''disp\.vidpn: target ([0-2]) mode list: [1-9]\d* mode\(s\) from edid'') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique); $rep = @([regex]::Matches($t, ''disp\.vrr: target ([0-2]) variable refresh (?:capable|not capable): '') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique); $miss = @($edid | Where-Object { $rep -notcontains $_ }); "VRR-BIND edid={0} reported={1} missing={2} all={3}" -f ($edid -join '',''), ($rep -join '',''), ($miss -join '',''), [int]($edid.Count -gt 0 -and $miss.Count -eq 0)') }
        @{ Name = 'pfn'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 30; KernelLog = $true
           Args = @('-NoProfile', '-Command', '$pass = 0; $fail = 0; $skip = 0; foreach ($tid in 0..2) { "--- target $tid ---"; $o = (& "{pkg}\kmtprobe-arm64.exe" pfn -Target $tid -Frames 60 2>&1 | Out-String); $rc = $LASTEXITCODE; $o.TrimEnd(); if ($rc -eq 0 -and $o -match ''(?m)^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0\b'') { $pass++ } elseif ($o -match ''(?m)^SKIP: '') { $skip++ } else { $fail++ } }; "PFN-BIND passed=$pass failed=$fail skipped=$skip all=$([int]($pass -ge 1 -and $fail -eq 0))"') }
      )
      SkipWhen = @(
        @{ Id = 'override'; From = 'state'; Present = @('(?m)^VRR-REG (?:vrr=0\b|.*pfn=0\b)')
           Text = 'Parameters\Vrr or Parameters\PeriodicFrame is explicitly set to 0 on the board, so the default-on state was not tested' }
      )
      Checks  = @(
        @{ Id = 'vrr.switch'; From = 'state'; Kind = 'match'; Pattern = 'disp\.vrr: switch 1 ' }
        @{ Id = 'pfn.hooked'; From = 'state'; Kind = 'match'; Pattern = 'ddi: periodic frame notification DDIs hooked \(PeriodicFrame=1;' }
        @{ Id = 'vrr.bind'; From = 'state'; Kind = 'match'
           Pattern = '^VRR-BIND edid=[0-2](,[0-2])* reported=[0-2](,[0-2])* missing= all=1$' }
        @{ Id = 'vrr.caps'; From = 'state'; Kind = 'info'; Pattern = 'disp\.vrr: target [0-2] variable refresh ' }
        @{ Id = 'vrr.reg'; From = 'state'; Kind = 'info'; Pattern = '^VRR-REG ' }
        @{ Id = 'pfn.bind'; From = 'pfn'; Kind = 'match'
           Pattern = '^PFN-BIND passed=[1-3] failed=0 skipped=[0-2] all=1$' }
        @{ Id = 'pfn.create'; From = 'pfn:klog'; Kind = 'match'; Pattern = 'disp\.pfn: create target [0-2] time 20000 ' }
        @{ Id = 'pfn.destroy'; From = 'pfn:klog'; Kind = 'match'; Pattern = 'disp\.pfn: destroy target [0-2] handle 0x' }
        @{ Id = 'pfn.clean'; From = 'pfn:klog'; Kind = 'klog-clean' }
        @{ Id = 'pfn.lead'; From = 'pfn'; Kind = 'info'; Pattern = '^pfn target [0-2] time 20000: ' }
      )
    }
  )
}
