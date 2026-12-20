# 隔行输出的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-TOP-ILACE'
  Title   = 'The second port switches to 1080i60 from an EDID that lists VIC 5, programs the interlaced timing and comes back to 1080p60.'
  Minutes = 4
  # 两次 GPU 设备重启与两次换模式，每次屏上黑一下再亮，相邻两次之间隔 10 秒以上；不绘制测试画面。
  Visible = 'static'
  Screen  = 'The second port blanks four times, each more than 10 s apart: two GPU device restarts and two mode switches (1080i60, then back to 1080p60); the desktop shows in between.'
  Needs   = @(
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the display configuration is read and set there)' }
  )
  Slices  = @(
    # testing.md 开发板判据第 1～5 步。开发板上 Linkr 自己的 EDID 不带隔行项，第 1 步把单测里的 g_EdidLinkr
    # （test\edid_test.c，SAMZHE，CTA 视频块带 VIC 5）的 256 字节写进 Parameters\EdidTestPort1，重启 GPU 设备让第二个口
    # 重读 EDID。开关只能写 REG_DWORD，这一项由 edid 一步用 reg add 写，undo 一步删去后再重启一次；中间任何一步失败，
    # 其后的步骤照常运行，第二个口不会留着替换的 EDID。
    # 第 4 步看画面改由 Linkr 截图（Linkr 接的就是第二个口），只记录：采集卡不一定锁得住隔行信号，驱动一侧以寄存器
    # 读回与内核日志判。寄存器取值见 testing.md 第 4 步：VP1 的 DSP_CTRL 含 0xE0 三位、VTOTAL_VS_END = 0x04650005、
    # VS_ST_END_F1 = 0x02320237。
    @{
      Name     = 'i1080'
      # 开发板实测 163.7 s（30.0.1207.336）。
      Seconds  = 200
      Why      = 'subject under test: the replaced EDID, the GPU device restart that makes the second port reread it, and the interlaced timing are what this slice judges; two GPU device restarts and four mode changes: the edid step writes the test EDID and restarts the GPU device, the console steps set 1080i60, read VP1 back, set 1080p60, undo deletes the EDID and restarts the device again, and final restores the mode, each mode change waiting for the display to settle (163.7 s measured on 30.0.1207.336)'
      Switches = @()
      Steps    = @(
        @{ Name = 'setup'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Capture = @(
            @{ Name = 't1'; Pattern = '^T1 (?<value>[0-9]+)$'
               Premise = 'A display is connected to the second HDMI port: display-topo -Mode query lists two HDMI targets.' }
            @{ Name = 'desk'; Pattern = '^DESK (?<value>[0-9]+x[0-9]+@[0-9]+)$'
               Premise = 'The second HDMI port has an active path: display-mode.ps1 -Query lists its source and target timing.' }
          )
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\ilace'
$null = New-Item -ItemType Directory -Force $d
if (-not (Test-Path -LiteralPath "$d\topo.json")) {
  & '{pkg}\display-topo.ps1' -Mode save -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'TOPO ' + $_.Line.Trim() }
} else { 'TOPO keep the saved file from an earlier run' }
$q = @(& '{pkg}\display-topo.ps1' -Mode query *>&1 | Out-String -Stream)
$h = @($q | Select-String -Pattern 'rk target ([0-9]+): .* output=HDMI' | ForEach-Object { $id = [long]$_.Matches[0].Groups[1].Value; if ($_.Line -match ' child=(\d+)\s*$') { $id = [long]$Matches[1] }; $id } | Sort-Object -Unique)
$t1 = if ($h.Count -ge 2) { $h[1] } else { $null }
if ($null -eq $t1) { 'G1 none: display-topo -Mode query lists fewer than two HDMI targets'; return }
$m = @(& '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream) | Select-String -Pattern ('gdi=(\S+) source=[0-9]+ target=' + $t1 + ' .* sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=[0-9]+x[0-9]+@([0-9.]+)') | Select-Object -First 1
$g = if ($m) { $m.Matches[0].Groups[1].Value } else { '' }
'T1 ' + $t1
'G1 ' + $g
if ($m) { $sw = $m.Matches[0].Groups[2].Value; $sh = $m.Matches[0].Groups[3].Value; $hz = [double]($m.Matches[0].Groups[4].Value); 'DESK ' + $sw + 'x' + $sh + '@' + [int][math]::Round($hz) }
& '{pkg}\display-mode.ps1' -Display $g -ListModes *>&1 | Out-String -Stream | Select-String -Pattern '^ *(MODES|MODE [0-9]+x[0-9]+i@)' | ForEach-Object { 'LIST0 ' + $_.Line.Trim() }
'@) }
        @{ Name = 'edid'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'reg add ''HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' /v EdidTestPort1 /t REG_BINARY /d 00FFFFFFFFFFFF0054F2FFFF100220201C1A0103803E2278EA08A5A2574FA2280F5054A54B00D1C0A94081808100714F010101010101023A801871382D40582C450020C23100001E011D007251D01E206E28550020C23100001E000000FC0053414D5A484520202020202020000000FD001D781F8C3C000A20202020202001F902032BF44C1005040302015D5E5F20212223090707830100006D030C001000383C200060010203E30E6061352F00A0A0A029503020350080682100001A713400A0A0402E603020360080902100001A0474801871382D40582C4500E00E1100001E063B00A0F0703E8030203500C01C3200001E00000000000000000000000059 /f 2>&1; ''REGADD exit='' + $LASTEXITCODE') }
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'list'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\ilace''; Start-Sleep -Seconds 15; $g = & ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''gdi=(\S+) source=[0-9]+ target={t1} '' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Select-Object -First 1; Set-Content -LiteralPath "$d\g1.txt" -Value $g; ''G1 '' + $g; & ''{pkg}\display-mode.ps1'' -Display $g -ListModes *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(MODES|MODE |RESULT)'' | ForEach-Object { $_.Line.Trim() }') }
        @{ Name = 'i60'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\ilace''; $g = Get-Content -LiteralPath "$d\g1.txt"; & ''{pkg}\display-mode.ps1'' -Display $g -Width 1920 -Height 1080 -Hz 60 -Native -Interlaced *>&1 | Out-String -Stream; ''EXIT '' + $LASTEXITCODE; Start-Sleep -Seconds 10') }
        @{ Name = 'vp1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '& ''{pkg}\gpudiag.ps1'' rphys 0xFDD90D00 24 *>&1 | Out-String -Stream; & ''{pkg}\gpudiag.ps1'' disp *>&1 | Out-String -Stream') }
        @{ Name = 'shot'; Action = 'linkr-snap' }
        @{ Name = 'p60'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\ilace''; $p = ''{desk}'' -split ''[x@]''; $g = Get-Content -LiteralPath "$d\g1.txt"; & ''{pkg}\display-mode.ps1'' -Display $g -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''MODE '' + $_.Line.Trim() }; ''EXIT '' + $LASTEXITCODE; Start-Sleep -Seconds 10') }
        @{ Name = 'undo'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'reg delete ''HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' /v EdidTestPort1 /f 2>&1; ''REGDEL exit='' + $LASTEXITCODE') }
        @{ Name = 'restart2'; Action = 'restart-gpu' }
        @{ Name = 'final'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\ilace''; Start-Sleep -Seconds 15; $g = & ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''gdi=(\S+) source=[0-9]+ target={t1} '' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Select-Object -First 1; ''G1 '' + $g; & ''{pkg}\display-mode.ps1'' -Display $g -ListModes *>&1 | Out-String -Stream | Select-String -Pattern ''^ *(MODES|MODE [0-9]+x[0-9]+i@)'' | ForEach-Object { ''LIST2 '' + $_.Line.Trim() }; $t = & ''{pkg}\display-topo.ps1'' -Mode restore -File "$d\topo.json" *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''TOPO '' + $_.Line.Trim() }; $t; if (($t | Out-String) -match ''verify=ok'') { Remove-Item -LiteralPath "$d\topo.json" } else { ''TOPO the saved file is kept for the next run'' }; Start-Sleep -Seconds 3') }
        @{ Name = 'finalshot'; Action = 'linkr-snap' }
      )
      Checks   = @(
        @{ Id = 'g1'; From = 'setup'; Kind = 'match'; Count = 1; Pattern = '^G1 \\\\\.\\DISPLAY\d+$' }
        @{ Id = 'list0'; From = 'setup'; Kind = 'info'; Pattern = '^(TOPO|LIST0) ' }
        @{ Id = 'regadd'; From = 'edid'; Kind = 'match'; Count = 1; Pattern = '^REGADD exit=0$' }
        # 第 1 步：第二个口改用注册表里的 256 字节。
        @{ Id = 'replaced'; From = 'restart:klog'; Kind = 'match'; Pattern = 'EdidTestPort1 replaced target {t1}''s edid: 256 byte\(s\) from the registry' }
        # 第 2 步：模式表列出隔行项（替换进去的 EDID 只带 VIC 5 一项），键里的刷新率是帧频；尺寸不写死，由 testing.md 第 2～4 步的寄存器判据钉住时序。
        @{ Id = 'listed'; From = 'list'; Kind = 'match'; Pattern = '^MODE [0-9]+x[0-9]+i@[0-9]+$' }
        # 第 3 步：脚本换到 1080i60、读回不失败。
        @{ Id = 'mode'; From = 'i60'; Kind = 'match'; Pattern = '^ *RESULT action=size .*failed=no' }
        @{ Id = 'mode.exit'; From = 'i60'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        # 第 4 步：时序写 7 笔、第二场的场同步字，三处寄存器读回。
        @{ Id = 'write'; From = 'i60:klog'; Kind = 'match'; Pattern = 'port {t1} vp timing write group \(7 timing regs.*field 2 0x02470463' }
        @{ Id = 'lit'; From = 'i60:klog'; Kind = 'info'; Pattern = 'port 1 (lit|commit)|target 1 timing|scanline' }
        @{ Id = 'ctrl'; From = 'vp1'; Kind = 'match'; Pattern = '0xFDD90D00 = 0x[0-9A-F]{6}[EF][0-9A-F]' }
        @{ Id = 'vtotal'; From = 'vp1'; Kind = 'match'; Pattern = '0xFDD90D50 = 0x04650005' }
        @{ Id = 'f1'; From = 'vp1'; Kind = 'match'; Pattern = '0xFDD90D58 = 0x02320237' }
        @{ Id = 'disp'; From = 'vp1'; Kind = 'info'; Pattern = 'port ?{t1}|refresh|vsync' }
        @{ Id = 'klog'; From = 'i60:klog'; Kind = 'klog-clean' }
        # 第 5 步：换回 1080p60（逐行 5 笔），删去替换的 EDID 后模式表不再有隔行项，拓扑按存档恢复。
        @{ Id = 'back'; From = 'p60'; Kind = 'match'; Pattern = '^MODE RESULT action=size .*after={desk}Hz/orient0 .*failed=no' }
        @{ Id = 'prog'; From = 'p60:klog'; Kind = 'match'; Pattern = 'port {t1} vp timing write group \(5 timing regs' }
        @{ Id = 'regdel'; From = 'undo'; Kind = 'match'; Count = 1; Pattern = '^REGDEL exit=0$' }
        @{ Id = 'noi'; From = 'final'; Kind = 'absent'; Pattern = '^LIST2 MODE [0-9]+x[0-9]+i@' }
        @{ Id = 'list2'; From = 'final'; Kind = 'match'; Pattern = '^LIST2 MODES count=[1-9]' }
        @{ Id = 'restored'; From = 'final'; Kind = 'match'; Pattern = '^TOPO +RESULT mode=restore .*verify=ok' }
      )
    }
  )
}
