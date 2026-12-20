# 热插拔的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板判据"一节，切片与条目的对应也写在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-MON-HPD'
  Title   = 'Hotplug: each port writes one ready-or-where-it-stopped conclusion and gpudiag reads it back'
  Minutes = 2
  Visible = 'none'
  # 结论行由 dispout_vidpn.c 的 RkgDispPortReadyNote 写、dispout_hpd.c 的接上处置补一行，组装在 dispout_calc.c；
  # 读回是 gpudiag.ps1 的 ports 命令（Escape 0xE0E）。改这些文件时选中本模块的切片。
  Paths   = @('driver/dispout_vidpn.c', 'driver/dispout_hpd.c', 'driver/dispout_calc.c', 'tools/gpudiag.ps1', 'tools/board/display-topo.ps1')
  Needs   = @(@{ Fact = 'display.paths'; Min = 1; Text = 'at least one HDMI port shows the desktop' })
  Slices  = @(
    # 从缺省状态验证：不写开关、不重启设备。两个口都接显示器时系统有两条活动路径，两个口在系统提交之后都要有
    # "就绪"结论；只有一个口接显示器时只要求那一个口。口与路径的对应由步骤自己算：先读 QueryDisplayConfig 的活动
    # 路径（display-topo.ps1 -Mode query 的 `rk target <号>: … active=True` 行，带 child= 的按 child 字段识别目标号），
    # 再读 gpudiag ports 的每口结论，最后输出一行 `PORTS-BIND targets=… ready=… all=1`；判据只 match 这一行，
    # 不假定活动路径是哪一口、也不写固定的口数。两个工具都直接写控制台（gpudiag 的 Out-Line 走
    # [Console]::Out.WriteLine、display-topo 的 Say 走 Write-Host），管道收不到，所以各起一个 pwsh 子进程并捕获
    # 它的标准输出；步骤输出同时保留 gpudiag 的原文供证据查看。
    @{
      Name    = 'ports'
      Minutes = 3
      Steps   = @(
        @{ Name = 'ports'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '$p = (& (Join-Path $PSHOME "pwsh.exe") -NoProfile -File "{pkg}\gpudiag.ps1" ports 2>&1 | Out-String); $p; $q = (& (Join-Path $PSHOME "pwsh.exe") -NoProfile -File "{pkg}\display-topo.ps1" -Mode query 2>&1 | Out-String); $t = @(); foreach ($m in [regex]::Matches($q, "(?m)^\s*rk target (\d+): available=\S+ active=True\b(.*)$")) { $c = [regex]::Match($m.Groups[2].Value, "child=(\d+)"); $id = if ($c.Success) { $c.Groups[1].Value } else { $m.Groups[1].Value }; if ($id -eq "0" -or $id -eq "1") { $t += $id } }; $t = @($t | Sort-Object -Unique); $r = @([regex]::Matches($p, "(?m)^\s+port ([01])\s+ready in \d+ ms; ready, scan ok, connected") | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique); $miss = @($t | Where-Object { $r -notcontains $_ }); "PORTS-BIND targets={0} ready={1} all={2}" -f ($t -join ","), ($r -join ","), [int]($t.Count -gt 0 -and $miss.Count -eq 0)') }
      )
      Checks  = @(
        @{ Id = 'ok'; From = 'ports'; Kind = 'match'; Pattern = '^ports: OK$' }
        @{ Id = 'size'; From = 'ports'; Kind = 'match'; Pattern = '^\s+size\s+304\s+\[ok\]' }
        @{ Id = 'version'; From = 'ports'; Kind = 'match'; Pattern = '^\s+version\s+1\s+\[ok\]' }
        @{ Id = 'query'; From = 'ports'; Kind = 'match'; Pattern = '^\s+query\s+\d+ ms after start, 2 port\(s\)' }
        # 至少一个口有一行结论（接了显示器并已由系统提交）。
        @{ Id = 'conclusion'; From = 'ports'; Kind = 'match'; Min = 1
          Pattern = '^\s+port [01]\s+(ready in \d+ ms|not ready: )' }
        # 每个活动路径对应的口在提交之后都是就绪的（扫描正常、连着、有 EDID）：all=1 由步骤按活动路径与每口结论
        # 逐项配对后算出，两个口都接显示器时 targets=0,1 要求 ready 也含 0 与 1。
        @{ Id = 'bind'; From = 'ports'; Kind = 'match'
          Pattern = '^PORTS-BIND targets=[01](,[01])* ready=[01](,[01])* all=1$' }
        # 硬件翻转队列的合计随时可读（与开关无关，未声明时为 0）。
        @{ Id = 'hwfq'; From = 'ports'; Kind = 'match'
          Pattern = '^\s+hwfq\s+queued \d+, shown \d+, late \d+, cancelled \d+, flushed \d+, os late \d+, \d+ layer\(s\) with counters' }
      )
    }
  )
}
