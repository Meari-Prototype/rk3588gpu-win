# 节点与上下文的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENG-NODE'
  Title   = 'Video nodes and on-demand power stay active under hardware scheduling (mixed scheduling)'
  Minutes = 3
  Visible = 'none'
  Package = 'any'
  Paths   = @('driver/video_calc.h', 'driver/video_node_calc.h', 'driver/vid_ids.h', 'driver/qai.c', 'driver/ddi.c', 'driver/ddi_ctx.c', 'driver/ddi_misc.c', 'driver/ddi_tdr.c', 'driver/video.h', 'driver/video_hw.c', 'driver/video_rtpm.c')
  Preflight = @{
    Steps  = @(
      @{ Name = 'gpu-device'; Action = 'pnp-check' }
    )
    Checks = @(
      @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
    )
  }
  Slices  = @(
    # 混合调度下的节点表与按需上电（节点 0 硬件调度，视频节点软件调度）：
    # 0. 开关段：本片专测两种调度的对照，基线要软件调度，而 HwSch 缺省为 1（INF 写 1），所以由切片的开关段把
    #    Parameters\HwSch 设为 0，运行器在组首重启一次 GPU 设备、组末还原原值并再重启一次（不用 Needs 跳过）。
    # 1. base-read：先在软件调度基线下用 [Console]::SetOut 捕获
    #    gpudiag state（0xE08）与 gpudiag video units（0xE11），并运行 kmtprobe -wddm27caps 核对基线 HwSchEnabled=0，
    #    从当次读数推出期望节点数（base_nodes）与运行时电源组件数（base_comps），不写死节点数。
    # 2. hwsch-arm + restart-drop + hwsch-arm2 + restart-hwsch：建好临时目录与 Parameters 键，保存原 HwSch 设置（若残留
    #    已消耗的一次性 Parameters\HwSch = 2，还原文件记 DWORD|0，防止还原后重激活），先写 Parameters\HwSch = 0 并重启一次
    #    GPU 设备：一次性开关写回的 0 存在持久状态键，只在参数键仍是 2 时作数，参数键不是 2 时驱动加载时删掉它，而用户态
    #    删不掉这个值（开发板实测删后仍剩 1 个，驱动报 held at 0 by the persistent state）。再写 2（一次性开关）并重启
    #    GPU 设备；核对内核日志读到一次性开关、没有被持久状态压成 0，
    #    声明节点 0 硬件调度、报出相同的 vdec: nodes {base_nodes}、GetNodeMetadata 节点 0 报 sched 1/1/0、视频节点报
    #    sched 0/0/0，无错误行。
    # 3. hwsch-read：在 HwSch=1 下用 [Console]::SetOut 读 gpudiag state 与 gpudiag video units，并运行 kmtprobe -wddm27caps；
    #    核对 HwSchEnabled=1、节点数与组件数均等于基线读数、开机未用到视频前 0 powered（boot-powered-off 与下文的
    #    idle-powered-off 依赖未设 VideoRtpm=1，缺省 VideoRtpm 0/2 由驱动按需自管 F1/F0）。
    # 4. hwsch-decode + hwsch-idle + hwsch-units-idle：在 HwSch=1 下运行 vdecprobe -h264（若板上未关 vdec0），验证软件调度
    #    视频提交与按需上电成功；空闲 2 s（超过 RKG_VID_RTPM_IDLE_MS = 100 ms）后再读 gpudiag video units，核对回到
    #    0 powered 且 0 VDPU381 ready / not powered / up >= 1 / down >= 1。
    # 5. hwsch-restore + restart-end：还原 HwSch 到第 2 步存下的值（开关段写的 0，还原值不为 2），重启 GPU 设备；核对重启后
    #    不再声明硬件调度（参数键不是 2，驱动加载时删掉持久状态键里写回的 0）。之后运行器在组末把 HwSch 还原成开关段之前
    #    的原值（缺省 1）并重启、读回核对。
    @{
      Name    = 'hwsch-nodes'
      Package = 'any'
      Seconds = 140
      Why     = 'measured 80 s on the board (package 30.26.1210.1844, run 20261210-2036): arming the one-shot HwSch=2 (write 0, restart the GPU device, write 2, restart again), four gpudiag reads, two kmtprobe -wddm27caps runs, vdecprobe -h264 and the restore restart. The HwSch = 0 switch is the software-scheduling baseline this comparison needs, a platform constraint: HwSch defaults to 1 (the INF writes 1) and the driver reads this switch only while the GPU device starts, so the baseline and its restore each cost one of the runner restarts of the GPU device at the group start and end, about 20 s each, so budget 140 s'
      Switches = @(
        @{ Name = 'HwSch'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Steps   = @(
        @{ Name = 'base-read'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$stLines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' state *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so });',
            '$uLines  = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so });',
            '$cLines  = @(& ''{pkg}\kmtprobe-arm64.exe'' -wddm27caps *>&1 | Out-String -Stream);',
            '$stLines | Where-Object { $_ -match ''video_jobs'' }; $uLines; $cLines')
          Capture = @(
            @{ Name = 'base_nodes'; Pattern = 'video_jobs\s+nodes (?<value>[2-9]|1[0-2]),'; Premise = 'At least one video node is enabled on the board before switching to HwSch=2.' }
            @{ Name = 'base_nodes'; Pattern = 'table\s+(?<value>[2-9]|1[0-2]) video node\(s\),'; Premise = 'At least one video node is enabled on the board before switching to HwSch=2.' }
            @{ Name = 'base_comps'; Pattern = 'table\s+\d+ video node\(s\), (?<value>\d+) component\(s\),' }
          ) }
        @{ Name = 'hwsch-arm'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$root = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu''; $pk = $root + ''\Parameters''; $f = ''C:\rock5t\tmp\vid-hwsch-nodes-restore.txt'';',
            'New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($f)) | Out-Null;',
            'if (-not (Test-Path -LiteralPath $pk)) { New-Item -Path $pk -Force | Out-Null };',
            '$pkItem = Get-Item -LiteralPath $pk; $pkPath = $pkItem.PSPath;',
            '$pers0 = @(Get-ChildItem -LiteralPath $root -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.PSPath -ne $pkPath -and $null -ne $_.GetValue(''HwSch'', $null) -and [uint32]$_.GetValue(''HwSch'', $null) -eq 0 }).Count;',
            'if (-not (Test-Path -LiteralPath $f)) { $cur = $pkItem.GetValue(''HwSch'', $null); if ($null -eq $cur) { Set-Content -LiteralPath $f -Value ''ABSENT'' -Encoding utf8NoBOM } elseif ([uint32]$cur -eq 2 -and $pers0 -gt 0) { Set-Content -LiteralPath $f -Value ''DWORD|0'' -Encoding utf8NoBOM; ''HWSCH-ARM collapsed consumed one-shot Parameters\HwSch=2 with persistent 0 to DWORD|0'' } else { Set-Content -LiteralPath $f -Value (''DWORD|'' + [uint32]$cur) -Encoding utf8NoBOM } } else { ''HWSCH-ARM keeping existing restore file'' };',
            'Get-ChildItem -LiteralPath $root -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.PSPath -ne $pkPath } | ForEach-Object { Remove-ItemProperty -LiteralPath $_.PSPath -Name ''HwSch'' -ErrorAction SilentlyContinue };',
            'New-ItemProperty -LiteralPath $pk -Name ''HwSch'' -Value 0 -PropertyType DWord -Force | Out-Null;',
            '$v = (Get-Item -LiteralPath $pk).GetValue(''HwSch'', $null);',
            '$left = @(Get-ChildItem -LiteralPath $root -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.PSPath -ne $pkPath -and $null -ne $_.GetValue(''HwSch'', $null) }).Count;',
            '''HWSCH-ARM Parameters\HwSch = '' + $v; ''HWSCH-ARM persistent remaining '' + $left') }
        @{ Name = 'restart-drop'; Action = 'restart-gpu' }
        @{ Name = 'hwsch-arm2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$pk = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; New-ItemProperty -LiteralPath $pk -Name ''HwSch'' -Value 2 -PropertyType DWord -Force | Out-Null;',
            '''HWSCH-ARM2 Parameters\HwSch = '' + (Get-Item -LiteralPath $pk).GetValue(''HwSch'', $null)') }
        @{ Name = 'restart-hwsch'; Action = 'restart-gpu' }
        @{ Name = 'hwsch-read'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$stLines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' state *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so });',
            '$uLines  = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so });',
            '$cLines  = @(& ''{pkg}\kmtprobe-arm64.exe'' -wddm27caps *>&1 | Out-String -Stream);',
            '$stLines | Where-Object { $_ -match ''video_jobs'' }; $uLines; $cLines')
          Capture = @(
            @{ Name = 'hwsch_nodes'; Pattern = 'video_jobs\s+nodes (?<value>\d+),' }
            @{ Name = 'hwsch_nodes'; Pattern = 'table\s+(?<value>\d+) video node\(s\),' }
            @{ Name = 'hwsch_comps'; Pattern = 'table\s+\d+ video node\(s\), (?<value>\d+) component\(s\),' }
            @{ Name = 'hwsch_boot_powered'; Pattern = 'query\s+\d+ ms after start, \d+ unit\(s\), (?<value>\d+) powered,' }
          ) }
        @{ Name = 'hwsch-decode'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-h264'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'hwsch-idle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; ''HWSCH-IDLE waited 2 s''') }
        @{ Name = 'hwsch-units-idle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$uLines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $uLines')
          Capture = @(
            @{ Name = 'hwsch_idle_powered'; Pattern = 'query\s+\d+ ms after start, \d+ unit\(s\), (?<value>\d+) powered,' }
          ) }
        @{ Name = 'hwsch-restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$root = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu''; $pk = $root + ''\Parameters''; $f = ''C:\rock5t\tmp\vid-hwsch-nodes-restore.txt'';',
            'if (-not (Test-Path -LiteralPath $pk)) { New-Item -Path $pk -Force | Out-Null };',
            '$pkItem = Get-Item -LiteralPath $pk; $pkPath = $pkItem.PSPath;',
            'if (Test-Path -LiteralPath $f) { $raw = (Get-Content -LiteralPath $f -Raw).Trim(); if ($raw -eq ''ABSENT'') { Remove-ItemProperty -LiteralPath $pk -Name ''HwSch'' -ErrorAction SilentlyContinue } elseif ($raw -match ''^DWORD\|(\d+)$'') { $rv = [uint32]$Matches[1]; if ($rv -eq 2) { $rv = 0 }; New-ItemProperty -LiteralPath $pk -Name ''HwSch'' -Value $rv -PropertyType DWord -Force | Out-Null }; Remove-Item -LiteralPath $f };',
            'Get-ChildItem -LiteralPath $root -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.PSPath -ne $pkPath } | ForEach-Object { Remove-ItemProperty -LiteralPath $_.PSPath -Name ''HwSch'' -ErrorAction SilentlyContinue };',
            '$now = (Get-Item -LiteralPath $pk).GetValue(''HwSch'', $null);',
            '$left = @(Get-ChildItem -LiteralPath $root -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.PSPath -ne $pkPath -and $null -ne $_.GetValue(''HwSch'', $null) }).Count;',
            '''HWSCH-RESTORE done params='' + $(if ($null -eq $now) { ''absent'' } else { $now }) + '' persistent_left='' + $left') }
        @{ Name = 'restart-end'; Action = 'restart-gpu' }
      )
      Checks  = @(
        @{ Id = 'base-wddm27-off'; From = 'base-read'; Kind = 'match'; Pattern = 'ours=1 .*HwSchEnabled=0' }
        @{ Id = 'arm-set'; From = 'hwsch-arm'; Kind = 'match'; Pattern = '^HWSCH-ARM Parameters\\HwSch = 0$' }
        @{ Id = 'arm2-set'; From = 'hwsch-arm2'; Kind = 'match'; Pattern = '^HWSCH-ARM2 Parameters\\HwSch = 2$' }
        @{ Id = 'arm-one-shot'; From = 'restart-hwsch:klog'; Kind = 'match'; Pattern = 'hwsch: switch 2 from Parameters\\HwSch: one-shot: written back to 0' }
        @{ Id = 'arm-not-held'; From = 'restart-hwsch:klog'; Kind = 'absent'; Pattern = 'held at 0 by the persistent state' }
        @{ Id = 'hwsch-declared'; From = 'restart-hwsch:klog'; Kind = 'match'; Pattern = 'hwsch: hardware scheduling declared on node 0 \(ContextSchedulingSupported 1, RingBufferFenceRelease 1, MaxInFlightHwQueueBuffers 0\)' }
        @{ Id = 'klog-nodes'; From = 'restart-hwsch:klog'; Kind = 'match'; Pattern = 'vdec: nodes {base_nodes} \(' }
        @{ Id = 'meta-node0'; From = 'restart-hwsch:klog'; Kind = 'match'; Pattern = 'ddi: GetNodeMetadata node 0 adapter 0 -> 0x00000000 \(engine type 1, name "GPU CSF", sched 1/1/0\)' }
        @{ Id = 'meta-vid1'; From = 'restart-hwsch:klog'; Kind = 'match'; Pattern = 'ddi: GetNodeMetadata node 1 adapter 0 -> 0x00000000 \(engine type [234], name "[^"]+", sched 0/0/0\)' }
        @{ Id = 'meta-no-vid-hwq'; From = 'restart-hwsch:klog'; Kind = 'absent'; Pattern = 'ddi: GetNodeMetadata node [1-9][0-9]* adapter 0 -> 0x00000000 \(.*, sched (?!0/0/0)' }
        @{ Id = 'boot-klog'; From = 'restart-hwsch:klog'; Kind = 'klog-clean' }
        @{ Id = 'wddm27-enabled'; From = 'hwsch-read'; Kind = 'match'; Pattern = 'ours=1 .*HwSchEnabled=1' }
        @{ Id = 'nodes-match'; Kind = 'value'; Value = '{hwsch_nodes}'; Equals = '{base_nodes}' }
        @{ Id = 'comps-match'; Kind = 'value'; Value = '{hwsch_comps}'; Equals = '{base_comps}' }
        @{ Id = 'boot-powered-off'; Kind = 'value'; Value = '{hwsch_boot_powered}'; Equals = 0 }
        @{ Id = 'decode-result'; From = 'hwsch-decode'; Kind = 'probe-result'
          SkipWhen = @{ From = 'base-read'; Present = @('0 VDPU381 .*switch off'); Text = 'vdec0 switch is off on this board; decode probe skipped' } }
        @{ Id = 'decode-refused'; From = 'hwsch-decode:klog'; Kind = 'absent'; Pattern = 'video: (([a-z0-9 ]+ )?power-on|vdpu get) refused:|could not be powered on|video unit [0-9]+: not ready:'
          SkipWhen = @{ From = 'base-read'; Present = @('0 VDPU381 .*switch off'); Text = 'vdec0 switch is off on this board; decode probe skipped' } }
        @{ Id = 'decode-klog'; From = 'hwsch-decode:klog'; Kind = 'klog-clean'
          SkipWhen = @{ From = 'base-read'; Present = @('0 VDPU381 .*switch off'); Text = 'vdec0 switch is off on this board; decode probe skipped' } }
        @{ Id = 'idle-powered-off'; Kind = 'value'; Value = '{hwsch_idle_powered}'; Equals = 0 }
        @{ Id = 'idle-vdec0'; From = 'hwsch-units-idle'; Kind = 'match'; Pattern = '0 VDPU381 +ready in [0-9]+ ms; .*not powered; up [1-9][0-9]*, down [1-9][0-9]*,'
          SkipWhen = @{ From = 'base-read'; Present = @('0 VDPU381 .*switch off'); Text = 'vdec0 switch is off on this board; vdec0 idle check skipped' } }
        @{ Id = 'restored'; From = 'hwsch-restore'; Kind = 'match'; Pattern = '^HWSCH-RESTORE done params=(absent|0|1|3) persistent_left=\d+$' }
        @{ Id = 'restored-off'; From = 'restart-end:klog'; Kind = 'absent'; Pattern = 'hwsch: hardware scheduling declared on node 0' }
      )
    }
  )
}
