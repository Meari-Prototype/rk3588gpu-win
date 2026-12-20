# VidPn 与模式枚举的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-TOP-VIDPN'
  Title   = 'A smaller same-aspect source shown on an active HDMI target native mode with centered scaling is supplied with SetDisplayConfig, committed and read back.'
  Minutes = 1
  # 选中的口换一次源模式、最后按存档恢复一次，各让屏上黑一下再亮，两次之间隔数秒；不绘制测试画面。
  Visible = 'static'
  Screen  = 'An active HDMI display blanks once and shows a smaller same-aspect desktop centered inside its native target mode with black borders, then blanks once more as the saved topology comes back.'
  Needs   = @(
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the display configuration is read and set there)' }
  )
  Slices  = @(
    # testing.md 开发板测试第 7 步：从活动 HDMI 目标的原生（preferred）模式与 -ListModes 模式表动态挑出一组
    # "较小、同宽高比、同刷新率的逐行源模式 + 原生目标模式 + 路径缩放 centered"，在同一次 SetDisplayConfig 里交。
    # 两侧宽高比相同时驱动只报 centered 与 stretched 两个缩放支持位（0x06），脚本缺省的 aspect 会被系统拒绝。
    # 不用 stretched：源换成较小同宽高比模式时系统自己就选原生目标加 stretched，脚本写 nothing to set、不走显式提交。
    # 不写死目标号、1280x720 与 1920x1080：setup 一步先存拓扑（已有存档时沿用），再从 gpudiag.ps1 ports 取活动 HDMI 目标的
    # preferred 模式、从 display-mode.ps1 -ListModes 取最大一个较小同宽高比同刷新率逐行模式，经 Capture 交给后续步骤与判据；
    # 没有任何活动 HDMI 目标具备这种组合时，Capture 的 Premise 在 setup 停下并写出读到的目标与模式数。
    # restore 按存档恢复，读回一致才删存档。
    @{
      Name     = 'target-scale'
      Minutes  = 1
      # 开发板实测 39.6 s 与 42.9 s（包 30.0.1208.428，含 scale 与 restore 末尾各 3 s 等待让显示器稳定再截 Linkr 图），
      # setup 另调 gpudiag ports 与 -ListModes 约增 4 s，预算取 60 s。
      Seconds  = 60
      Why      = 'measured 39.6 s and 42.9 s on the board (package 30.0.1208.428) across three console steps and two linkr-snap steps; the two 3 s Start-Sleep waits in scale and restore let the monitor settle on the new timing before each Linkr snapshot; setup also queries gpudiag ports and display-mode -ListModes dynamically'
      Switches = @()
      Steps    = @(
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vidpn''; $null = New-Item -ItemType Directory -Force $d; if (-not (Test-Path -LiteralPath "$d\topo.json")) { & ''{pkg}\display-topo.ps1'' -Mode save -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() } } else { ''TOPO keep the saved file from an earlier run'' }; $pw = ''C:\Program Files\PowerShell\7\pwsh.exe''; $pref = @{}; foreach ($l in @(& $pw -NoProfile -File ''{pkg}\gpudiag.ps1'' ports 2>&1 | ForEach-Object { "$_" })) { if ($l -match ''^\s*port ([01])\s+.*; preferred (\d+)x(\d+)@(\d+),'') { $pref[[int]$Matches[1]] = [pscustomobject]@{ W = [int]$Matches[2]; H = [int]$Matches[3]; Hz = [int]$Matches[4] }; ''PORT '' + $l.Trim() } }; $cands = @(); foreach ($l in @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream)) { if ($l -match ''\bpath\[\d+\] gdi=(\S+) source=\d+ target=(\d+) '') { $t = [int]([uint32]$Matches[2] -band 0xFFFFFF); if ($pref.ContainsKey($t)) { $p = $pref[$t]; $cands += [pscustomobject]@{ Target = $t; Gdi = $Matches[1]; TW = $p.W; TH = $p.H; THz = $p.Hz; Area = [int64]$p.W * [int64]$p.H } } } }; $pick = $null; foreach ($c in @($cands | Sort-Object Area, Target)) { $ms = @(& ''{pkg}\display-mode.ps1'' -ListModes -Display $c.Gdi *>&1 | Out-String -Stream); $fit = @(); foreach ($m in $ms) { if ($m -match ''^MODE (\d+)x(\d+)@(\d+)$'') { $sw = [int]$Matches[1]; $sh = [int]$Matches[2]; $shz = [int]$Matches[3]; if ($sw -lt $c.TW -and $sh -lt $c.TH -and ([int64]$sw * [int64]$c.TH) -eq ([int64]$sh * [int64]$c.TW) -and $shz -eq $c.THz) { $fit += [pscustomobject]@{ SW = $sw; SH = $sh; Area = [int64]$sw * [int64]$sh } } } }; ''CAND target={0} gdi={1} native={2}x{3}@{4} smaller_same_aspect={5}'' -f $c.Target, $c.Gdi, $c.TW, $c.TH, $c.THz, $fit.Count; if ($fit.Count) { $best = @($fit | Sort-Object Area -Descending)[0]; $pick = [pscustomobject]@{ Target = $c.Target; Gdi = $c.Gdi; SW = $best.SW; SH = $best.SH; TW = $c.TW; TH = $c.TH; THz = $c.THz }; break } }; if ($pick) { ''G1 '' + $pick.Gdi; ''SCALE-PICK target={0} gdi={1} src={2}x{3} tgt={4}x{5} hz={6}'' -f $pick.Target, $pick.Gdi, $pick.SW, $pick.SH, $pick.TW, $pick.TH, $pick.THz } else { ''SCALE-PICK none'' }')
          Capture = @(
            @{ Name = 'tgt'; Pattern = '^SCALE-PICK target=(?<value>\d+) '; Premise = 'An active HDMI target has a preferred mode in gpudiag ports and a smaller same-aspect progressive source mode in display-mode -ListModes.' }
            @{ Name = 'gdi'; Pattern = '^SCALE-PICK target=\d+ gdi=(?<value>\S+) '; Premise = 'An active HDMI target has a preferred mode in gpudiag ports and a smaller same-aspect progressive source mode in display-mode -ListModes.' }
            @{ Name = 'src_w'; Pattern = '^SCALE-PICK .* src=(?<value>\d+)x\d+ ' }
            @{ Name = 'src_h'; Pattern = '^SCALE-PICK .* src=\d+x(?<value>\d+) ' }
            @{ Name = 'tgt_w'; Pattern = '^SCALE-PICK .* tgt=(?<value>\d+)x\d+ ' }
            @{ Name = 'tgt_h'; Pattern = '^SCALE-PICK .* tgt=\d+x(?<value>\d+) ' }
            @{ Name = 'tgt_hz'; Pattern = '^SCALE-PICK .* hz=(?<value>\d+)$' }
          ) }
        @{ Name = 'scale'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width {src_w} -Height {src_h} -Target {tgt_w}x{tgt_h}@{tgt_hz} -Scaling centered *>&1 | Out-String -Stream | ForEach-Object { $_; if ($_ -match ''^ *RESULT '') { ''MODE '' + $_.Trim() } }; ''EXIT '' + $LASTEXITCODE; Start-Sleep -Seconds 3') }
        @{ Name = 'shot'; Action = 'linkr-snap' }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\vidpn''; $t = & ''{pkg}\display-topo.ps1'' -Mode restore -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() }; $t; if (($t | Out-String) -match ''verify=ok'') { Remove-Item -LiteralPath "$d\topo.json" } else { ''TOPO the saved file is kept for the next run'' }; Start-Sleep -Seconds 3') }
        @{ Name = 'final'; Action = 'linkr-snap' }
      )
      Checks   = @(
        @{ Id = 'g1'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^G1 \\\\\.\\DISPLAY\d+$' }
        @{ Id = 'saved'; From = 'setup'; Kind = 'info'; Pattern = '^TOPO ' }
        @{ Id = 'picked'; From = 'setup'; Kind = 'info'; Pattern = '^(PORT|CAND|SCALE-PICK) ' }
        # 路径的组合：源 {src_w}x{src_h}、目标 {tgt_w}x{tgt_h}，总尺寸与像素时钟由所选目标模式的时序决定（非零），路径缩放 2（centered）。
        # 两种写法都认：脚本交出这个组合（target supply 行，分号结尾），或改源模式之后系统已经给出这个组合、脚本无需再设
        # （target before 行，随后一行 nothing to set）。后一种出现在系统的显示配置库记住了上一轮给这个源模式定的路径时，
        # 驱动包 30.0.1208.428 的开发板读数就是这样。
        @{ Id = 'supply'; From = 'scale'; Kind = 'match'; Pattern = 'target (supply: .*sourceMode={src_w}x{src_h} targetMode={tgt_w}x{tgt_h} total=[1-9]\d*x[1-9]\d* .*pixelRate=[1-9]\d* .*scaling=2;|before: .*sourceMode={src_w}x{src_h} targetMode={tgt_w}x{tgt_h} total=[1-9]\d*x[1-9]\d* .*pixelRate=[1-9]\d* .*scaling=2 )' }
        @{ Id = 'combo'; From = 'scale'; Kind = 'info'; Pattern = '^ *target: ' }
        # 读回：源 {src_w}x{src_h}@{tgt_hz}Hz、目标 {tgt_w}x{tgt_h}@{tgt_hz}，脚本退出码 0。
        @{ Id = 'result'; From = 'scale'; Kind = 'match'; Pattern = '^MODE RESULT action=size .*after={src_w}x{src_h}@{tgt_hz}Hz/orient0 target={tgt_w}x{tgt_h}@{tgt_hz}(?:\.\d+)? .*failed=no' }
        @{ Id = 'exit'; From = 'scale'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'validate'; From = 'scale'; Kind = 'info'; Pattern = 'SetDisplayConfig\(' }
        # 驱动记下的提交：目标 {tgt} 的模式是 {tgt_w}x{tgt_h}、缩放 centered。
        @{ Id = 'commit'; From = 'scale:klog'; Kind = 'match'; Pattern = 'commit: source [0-9]+ {src_w}x{src_h} target {tgt} mode {tgt_w}x{tgt_h} scaling [0-9]+ \(centered\) ' }
        @{ Id = 'enum'; From = 'scale:klog'; Kind = 'info'; Pattern = 'enum: path [0-9]+->{tgt} ' }
        @{ Id = 'klog'; From = 'scale:klog'; Kind = 'klog-clean' }
        @{ Id = 'restored'; From = 'restore'; Kind = 'match'; Pattern = '^TOPO +RESULT mode=restore .*verify=ok' }
      )
    }
  )
}
