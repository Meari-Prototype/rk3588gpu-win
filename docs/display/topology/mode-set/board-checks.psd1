# 模式设置的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"硬件设不上请求的模式"一组。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 本文件的切片都有可执行的判据。提交失败的准备片与注入片成对运行（每片换模式不超过 3 次），前提与顺序见 testing.md。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-TOP-MODE'
  Title   = 'Mode set: a commit that keeps failing is recovered once, a transient failure is recovered, and the first port desktop goes back to CLUSTER2 after a failed commit'
  Minutes = 5
  Visible = 'none'
  # 前提：本次开机固件点亮了第一个口（读法、出处与四份逐字相同的脚本见 docs\display\hdmi\
  # port0-mode-switch\board-checks.psd1 的 takeover 前提注释）。提交失败之后驱动按快照写回第一个口；整板上电时第一个口
  # 的显示器关着，快照是待机，写回把第一个口放回待机：cfg_done 不自清、cmu_status 0x25a，带出 E 行 'port 0 link:
  # cmu_status has clock off bits'，klog 判 FAIL（开发板实测：20261225-0934 一批 desk-back 的 inject-klog.txt 快照
  # vp2 8001000f、esmart2 1920x1080 未使能；20261225-0246 一批是 Pixio 开着开的机，快照 0000000f、写回完成、PASS）。
  # persistent-fail、transient-fail 与 desk-back 都注入提交失败、都判 klog，写在模块顶层一次护住它们；db-prep 与
  # prep-transient 只是前两片注入的准备，一并不跑。不满足时各片 INVALID，原因写出那一行与要怎么做。
  Preflight = @{
    Steps  = @(
      @{ Name = 'scan'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
        Args = @('-NoProfile', '-Command', @'
$L = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log'
$read = { param($f, [long]$n) if (-not (Test-Path -LiteralPath $f)) { return '' }; $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite, Delete'); try { if ($n -gt 0) { [void]$s.Seek([Math]::Max([long]0, $s.Length - $n), 'Begin') }; (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }
$rx = 'rk3588gpu [0-9.]+ loaded \([^\r\n]*'
$k = & $read $L 16MB
$ld = [regex]::Matches($k, $rx)
if (-not $ld.Count) { $k = & $read $L 0; $ld = [regex]::Matches($k, $rx) }
if (-not $ld.Count) { $k = (& $read "$L.1" 0) + "`n" + $k; $ld = [regex]::Matches($k, $rx) }
if (-not $ld.Count) { 'PORT0-SCAN unknown: no driver load line (rk3588gpu <version> loaded) in ' + $L + ' or ' + $L + '.1'; return }
$m = $ld[$ld.Count - 1]
'LOAD ' + $m.Value
$t = [regex]::new('disp: port 0 takeover scan state: vp2 (is NOT scanning out|is scanning out) [^\r\n]*').Match($k, $m.Index)
if (-not $t.Success) { 'PORT0-SCAN unknown: no ''disp: port 0 takeover scan state'' line after the last driver load line in ' + $L; return }
if ($t.Groups[1].Value -ceq 'is scanning out') { 'PORT0-SCAN lit: ' + $t.Value; return }
'PORT0-SCAN dark: the firmware did not light the first HDMI port at this boot (its display was off at power-on); turn both displays on and reboot the whole board, then run again. Every GPU device restart and failed commit of this boot writes that standby state back to port 0: ' + $t.Value
'@) }
    )
    Checks = @(
      @{ Id = 'scan.read'; From = 'scan'; Kind = 'match'; Pattern = '^PORT0-SCAN (lit|dark|unknown): ' }
      @{ Id = 'scan.lit'; From = 'scan'; Kind = 'absent'; Pattern = '^PORT0-SCAN (?!lit: )' }
    )
  }
  Slices  = @(
    # 提交失败后的恢复拆成四片，每片换模式不超过 3 次（P0 不闪烁）：
    #   - db-prep：做 testing.md"硬件设不上请求的模式"第 6 条的准备（存一个非固件时序进显示配置数据库，
    #     再把第一个口换回固件时序、桌面回原尺寸），3 次换模式。判据看 -Query 的 saved mode 行与 target 0 的路径，
    #     期望值由读数推出（存进去的尺寸、桌面尺寸、目标时序都不写死）。
    #   - persistent-fail：开关 DispTestCommitFail = 5，注入第 6 条的持续失败，判恢复只开始一次、接回之后
    #     系统按数据库提交的那一次失败、这个口进入恢复挂起；片末删开关并按保存的文件恢复拓扑（共 2 次切换）。
    #   - prep-transient：为第 8 条重做准备（persistent-fail 恢复拓扑时把数据库写回准备之前），3 次换模式。
    #   - transient-fail：开关 = 1，注入第 8 条的转瞬失败，判恢复一次、接回之后那一次提交成功、桌面窗口打开，
    #     没有挂起行；片末删开关并恢复拓扑（共 2 次切换）。
    # persistent-fail 与 transient-fail 的前提是前一片留下的读数（数据库里存的尺寸不等于第一个口的固件时序）。
    # 前提不满足判 INVALID 并写出读到的 saved mode 与 target 时序，不判 FAIL；不依赖另一片的运行结果，
    # 单独运行时不满足前提就停下，由 testing.md 第 6、8 条的人工步骤说明顺序。
    @{
      Name     = 'db-prep'
      Minutes  = 3
      Visible  = 'static'
      Screen   = 'The desktop; three mode changes (the first port may go dark about 1 s each) record a saved timing, put the first port on its firmware timing and set the desktop back; no test picture.'
      Seconds  = 150
      Why      = 'three display-mode changes measured about 10 to 20 s each on the board with a 3 s settle, plus three -Query reads (the database write is part of the first change)'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-mode.ps1 changes the display configuration there)' }
      )
      Steps    = @(
        # 只读：存下现在的拓扑，persistent-fail 与 transient-fail 片末按这个文件恢复。
        @{ Name = 'save'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-topo.ps1'' -Mode save -File ''C:\rock5t\tmp\commit-fail-topo.json'' *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''PREP-TOPO '' + $_.Line.Trim() }') }
        # 第 2、3 步的三次换模式：存一个与固件时序不同的尺寸进数据库；把第一个口换到固件时序；
        # 再把桌面换回原来的尺寸。所有尺寸与刷新率由 -Query 与 -ListModes 读数取。
        # 第三步用 -Target 把固件时序一起交上去，不能只换桌面分辨率：系统在只看桌面的请求里自己重挑目标时序，
        # 保留还是换掉与显示器首选、数据库里存的那一条都有关，本批实测两种结果都出现过（包 30.26.1213.2244 里
        # 桌面回 1920x1080、口留在 3840x2160；包 30.26.1214.1709 里口跟着掉到 1920x1080，本片前提于是反过来）。
        # 桌面与目标同尺寸时按 identity 交，此时路径缩放没有别的可能，也不会要求系统做缩放。
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Capture = @(
            @{ Name = 'gdi'; Pattern = '^PREP-TARGET gdi=(?<value>\S+) tgt='
               Premise = 'A display is connected to the first HDMI port: display-mode.ps1 -Query lists an active path to it.' }
            @{ Name = 'tgt0'; Pattern = '^PREP-TARGET gdi=\S+ tgt=(?<value>[0-9]+) ' }
            @{ Name = 'desk'; Pattern = '^PREP-TARGET gdi=\S+ tgt=[0-9]+ sourceMode=(?<value>[0-9]+x[0-9]+) ' }
            @{ Name = 'fw'; Pattern = '^PREP-TARGET gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=(?<value>[0-9]+x[0-9]+) ' }
            @{ Name = 'fwhz'; Pattern = '^PREP-TARGET gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=[0-9]+x[0-9]+ vsync=(?<value>[0-9]+)hz$' }
            @{ Name = 'req'; Pattern = '^PREP-REQ mode=(?<value>[0-9]+x[0-9]+@[0-9]+)$' }
            @{ Name = 'reqdims'; Pattern = '^PREP-REQ-DIMS (?<value>[0-9]+x[0-9]+)$' }
          )
          Args = @('-NoProfile', '-Command', '$q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ '' | ForEach-Object { $_.Line.Trim() }); $p = $null; foreach ($line in $q) { if ($line -match ''gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@([0-9.]+)'') { if (-not $p -or [int]$Matches[2] -lt [int]$p.Tgt) { $p = [pscustomobject]@{ Gdi = $Matches[1]; Tgt = $Matches[2]; SW = $Matches[3]; SH = $Matches[4]; TW = $Matches[5]; TH = $Matches[6]; HZ = [int][Math]::Round([double]$Matches[7]) } } } }; if (-not $p) { ''PREP-TARGET none: no active path to a HDMI target''; return }; if ($p.Tgt -ne 0) { ''PREP-TARGET none: the lowest active target reads as '' + $p.Tgt + '', not the first HDMI port''; return }; $fhz = $p.HZ; ''PREP-TARGET gdi='' + $p.Gdi + '' tgt='' + $p.Tgt + '' sourceMode='' + $p.SW + ''x'' + $p.SH + '' targetMode='' + $p.TW + ''x'' + $p.TH + '' vsync='' + $fhz + ''hz''; $l = @(& ''{pkg}\display-mode.ps1'' -ListModes -Display $p.Gdi *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() }); $fwl = 0; foreach ($line in $l) { if ($line -match (''^MODE '' + $p.TW + ''x'' + $p.TH + ''@([0-9]+)$'')) { $fwl = [int]$Matches[1]; break } }; if ($fwl -gt 0) { $fhz = $fwl }; $rw = 0; $rh = 0; $rz = 0; foreach ($line in $l) { if ($line -match ''^MODE ([0-9]+)x([0-9]+)(i?)@([0-9]+)$'' -and $Matches[3] -eq '''' -and ($Matches[1] -ne $p.TW -or $Matches[2] -ne $p.TH) -and ($Matches[1] -ne $p.SW -or $Matches[2] -ne $p.SH)) { $rw = [int]$Matches[1]; $rh = [int]$Matches[2]; $rz = [int]$Matches[4]; break } }; if ($rw -eq 0) { ''PREP-REQ none: the mode list of '' + $p.Gdi + '' has no size besides the desk '' + $p.SW + ''x'' + $p.SH + '' and the target '' + $p.TW + ''x'' + $p.TH; return }; ''PREP-REQ mode='' + $rw + ''x'' + $rh + ''@'' + $rz; ''PREP-REQ-DIMS '' + $rw + ''x'' + $rh; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $rw -Height $rh -Hz $rz -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|^ *saved mode'' | ForEach-Object { ''PREP-SAVE '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $p.TW -Height $p.TH -Hz $fhz -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''PREP-FW '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; $sc = ''aspect''; if ($p.SW -eq $p.TW -and $p.SH -eq $p.TH) { $sc = ''identity'' }; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $p.SW -Height $p.SH -Target (''{0}x{1}@{2}'' -f $p.TW, $p.TH, $fhz) -Scaling $sc *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''PREP-DESK '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; $q2 = @(& ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); $sv = $q2 | Where-Object { $_ -match ''^saved mode of '' } | Select-Object -First 1; ''PREP-SAVED '' + $(if ($sv) { $sv } else { ''none: display-mode -Query printed no saved mode line'' }); $a = $q2 | Select-String -Pattern ''gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@'' | Where-Object { [int]$_.Matches[0].Groups[2].Value -eq [int]$p.Tgt } | Select-Object -First 1; ''PREP-AFTER '' + $(if ($a) { ''gdi='' + $a.Matches[0].Groups[1].Value + '' tgt='' + $a.Matches[0].Groups[2].Value + '' sourceMode='' + $a.Matches[0].Groups[3].Value + ''x'' + $a.Matches[0].Groups[4].Value + '' targetMode='' + $a.Matches[0].Groups[5].Value + ''x'' + $a.Matches[0].Groups[6].Value } else { ''none: no active path to the first port'' })') }
      )
      SkipWhen = @(
        @{ Id = 'request'; From = 'prep'; Present = @('(?m)^PREP-REQ none')
           Text = 'the mode list of the first port has no size besides its current desktop size and its target mode, so no saved timing could be requested'; Quote = '^PREP-REQ none' }
      )
      Checks   = @(
        @{ Id = 'topo'; From = 'save'; Kind = 'match'; Pattern = '^PREP-TOPO *RESULT mode=save validate=none apply=none verify=ok' }
        @{ Id = 'save'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-SAVE *RESULT action=.* saved=yes' }
        @{ Id = 'firmware'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-FW *RESULT action=.* failed=no' }
        @{ Id = 'desktop'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-DESK *RESULT action=.* failed=no' }
        # 数据库里存的尺寸等于请求的尺寸，不等于当前的桌面尺寸（same=no）；当前桌面回到换之前，目标时序仍是固件时序。
        @{ Id = 'saved'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-SAVED saved mode of \S+ \(ENUM_REGISTRY_SETTINGS\): {reqdims}@[0-9]+Hz/orient[0-9]; current {desk}@[0-9]+Hz/orient[0-9]; same=no$' }
        @{ Id = 'after'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-AFTER gdi=\S+ tgt={tgt0} sourceMode={desk} targetMode={fw}$' }
        @{ Id = 'fw-line'; From = 'prep'; Kind = 'info'; Pattern = '^PREP-FW ' }
      )
    }
    # 持续失败（testing.md 第 6 条）：数据库里存的是非固件时序、第一个口在固件时序上时，开关 5（bit0 与 bit2）
    # 让注入的换时序与接回之后系统按数据库提交的那一次都在第 4 步失败；恢复只开始一次，第二次失败让这个口挂起。
    # 判据取注入那一步的内核日志：失败行、写回固件时序、排恢复、模拟拔插、接回之后的 put-back 与挂起各一行/多行。
    # 片末删除开关并按 db-prep 存下的文件恢复拓扑（第二次切换）。单独运行时前提不满足判 INVALID。
    @{
      Name     = 'persistent-fail'
      Minutes  = 4
      Visible  = 'static'
      Screen   = 'The desktop; the injected mode change blanks the first port for about 7 s and the recovery brings the desktop back; no test picture.'
      Seconds  = 300
      Why      = 'three display-mode changes measured about 10 to 20 s each with a 3 s settle to rewrite the display database right before the injection, the injection waits 20 s, then reads the paths and the desk line once more, and holds another 60 s for the os to put the port back and the driver to hold the recovery; the restore at the end changes the topology once'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-mode.ps1 changes the display configuration there)' }
      )
      Steps    = @(
        # 自己再做一次准备（与 db-prep 的 prep 相同，3 次换模式）：本片要判的是“接回之后系统按数据库提交的那
        # 一次也在第 4 步失败”，那要求数据库里存的显示配置把桌面与目标都换成存下来的时序（不是固件时序）。
        # 开发板实测 30.26.1213.2244：db-prep 早跑、中间隔了别的片（带 -Save 的 takeover 等）之后，check 读到
        # saved=1920x1080@60，接回之后系统提交的路径是 desktop 1920x1080 -> target 3840x2160（固件时序）：口上
        # 没换时序，注入开关的 bit0/bit2 都作用不到，失败只有注入那 1 行、也没有 recovery held 行。所以这里紧挨
        # 着注入重新写一遍数据库，注入之前不再有别的片改它。
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command', '$q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ '' | ForEach-Object { $_.Line.Trim() }); $p = $null; foreach ($line in $q) { if ($line -match ''gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@([0-9.]+)'') { if (-not $p -or [int]$Matches[2] -lt [int]$p.Tgt) { $p = [pscustomobject]@{ Gdi = $Matches[1]; Tgt = $Matches[2]; SW = $Matches[3]; SH = $Matches[4]; TW = $Matches[5]; TH = $Matches[6]; HZ = [int][Math]::Round([double]$Matches[7]) } } } }; if (-not $p) { ''PREP-TARGET none: no active path to a HDMI target''; return }; if ($p.Tgt -ne 0) { ''PREP-TARGET none: the lowest active target reads as '' + $p.Tgt + '', not the first HDMI port''; return }; $fhz = $p.HZ; ''PREP-TARGET gdi='' + $p.Gdi + '' tgt='' + $p.Tgt + '' sourceMode='' + $p.SW + ''x'' + $p.SH + '' targetMode='' + $p.TW + ''x'' + $p.TH + '' vsync='' + $fhz + ''hz''; $l = @(& ''{pkg}\display-mode.ps1'' -ListModes -Display $p.Gdi *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() }); $fwl = 0; foreach ($line in $l) { if ($line -match (''^MODE '' + $p.TW + ''x'' + $p.TH + ''@([0-9]+)$'')) { $fwl = [int]$Matches[1]; break } }; if ($fwl -gt 0) { $fhz = $fwl }; $rw = 0; $rh = 0; $rz = 0; foreach ($line in $l) { if ($line -match ''^MODE ([0-9]+)x([0-9]+)(i?)@([0-9]+)$'' -and $Matches[3] -eq '''' -and ($Matches[1] -ne $p.TW -or $Matches[2] -ne $p.TH) -and ($Matches[1] -ne $p.SW -or $Matches[2] -ne $p.SH)) { $rw = [int]$Matches[1]; $rh = [int]$Matches[2]; $rz = [int]$Matches[4]; break } }; if ($rw -eq 0) { ''PREP-REQ none: the mode list of '' + $p.Gdi + '' has no size besides the desk '' + $p.SW + ''x'' + $p.SH + '' and the target '' + $p.TW + ''x'' + $p.TH; return }; ''PREP-REQ mode='' + $rw + ''x'' + $rh + ''@'' + $rz; ''PREP-REQ-DIMS '' + $rw + ''x'' + $rh; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $rw -Height $rh -Hz $rz -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|^ *saved mode'' | ForEach-Object { ''PREP-SAVE '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $p.TW -Height $p.TH -Hz $fhz -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''PREP-FW '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; $sc = ''aspect''; if ($p.SW -eq $p.TW -and $p.SH -eq $p.TH) { $sc = ''identity'' }; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $p.SW -Height $p.SH -Target (''{0}x{1}@{2}'' -f $p.TW, $p.TH, $fhz) -Scaling $sc *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''PREP-DESK '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; $q2 = @(& ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); $sv = $q2 | Where-Object { $_ -match ''^saved mode of '' } | Select-Object -First 1; ''PREP-SAVED '' + $(if ($sv) { $sv } else { ''none: display-mode -Query printed no saved mode line'' }); $a = $q2 | Select-String -Pattern ''gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@'' | Where-Object { [int]$_.Matches[0].Groups[2].Value -eq [int]$p.Tgt } | Select-Object -First 1; ''PREP-AFTER '' + $(if ($a) { ''gdi='' + $a.Matches[0].Groups[1].Value + '' tgt='' + $a.Matches[0].Groups[2].Value + '' sourceMode='' + $a.Matches[0].Groups[3].Value + ''x'' + $a.Matches[0].Groups[4].Value + '' targetMode='' + $a.Matches[0].Groups[5].Value + ''x'' + $a.Matches[0].Groups[6].Value } else { ''none: no active path to the first port'' })') }
        # 前提：第一个口有活动路径，数据库里存的是非固件时序、第一个口在固件时序（本片的 prep 刚写好的那一步）。
        @{ Name = 'check'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @(
            @{ Name = 'gdi'; Pattern = '^CFAIL-PREP gdi=(?<value>\S+) tgt='
               Premise = 'A display is connected to the first HDMI port: display-mode.ps1 -Query lists an active path to it.' }
            @{ Name = 'fw'; Pattern = '^CFAIL-PREP gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=(?<value>[0-9]+x[0-9]+) vsync=' }
            @{ Name = 'ready'; Pattern = '^CFAIL-READY saved=(?<value>[0-9]+x[0-9]+@[0-9]+) dims='
               Premise = 'The display database holds a non-firmware timing for the first port and the port is at its firmware timing (the db-prep slice prepared this).' }
            @{ Name = 'saveddims'; Pattern = '^CFAIL-READY saved=[0-9]+x[0-9]+@[0-9]+ dims=(?<value>[0-9]+x[0-9]+) ' }
            @{ Name = 'savedhz'; Pattern = '^CFAIL-READY saved=[0-9]+x[0-9]+@[0-9]+ dims=[0-9]+x[0-9]+ vsync=(?<value>[0-9]+)hz$' }
          )
          Args = @('-NoProfile', '-Command', '$q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); $p = $null; foreach ($line in $q) { if ($line -match ''gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@([0-9.]+)'') { if (-not $p -or [int]$Matches[2] -lt [int]$p.Tgt) { $p = [pscustomobject]@{ Gdi = $Matches[1]; Tgt = $Matches[2]; SW = $Matches[3]; SH = $Matches[4]; TW = $Matches[5]; TH = $Matches[6]; HZ = [int][Math]::Round([double]$Matches[7]) } } } }; if (-not $p) { ''CFAIL-PREP none: no active path to a HDMI target''; return }; if ($p.Tgt -ne 0) { ''CFAIL-PREP none: the lowest active target reads as '' + $p.Tgt + '', not the first HDMI port''; return }; ''CFAIL-PREP gdi='' + $p.Gdi + '' tgt='' + $p.Tgt + '' sourceMode='' + $p.SW + ''x'' + $p.SH + '' targetMode='' + $p.TW + ''x'' + $p.TH + '' vsync='' + $p.HZ + ''hz''; $sv = $(@(& ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }) | Where-Object { $_ -match ''^saved mode of '' } | Select-Object -First 1); if (-not $sv) { ''CFAIL-READY none: display-mode -Query printed no saved mode line''; return }; $m = [regex]::Match($sv, ''saved mode of (\S+) \(ENUM_REGISTRY_SETTINGS\): ([0-9]+)x([0-9]+)@([0-9]+)Hz/orient[0-9]; current ([0-9]+)x([0-9]+)@([0-9]+)Hz/orient[0-9]; same=(\w+)''); if (-not $m.Success) { ''CFAIL-READY none: the saved mode line was not parsed: '' + $sv; return }; $savedw = $m.Groups[2].Value; $savedh = $m.Groups[3].Value; $savedhz = $m.Groups[4].Value; if ($savedw -eq $p.TW -and $savedh -eq $p.TH -and [int]$savedhz -eq $p.HZ) { ''CFAIL-READY none: the saved mode '' + $savedw + ''x'' + $savedh + ''@'' + $savedhz + '' equals the target (firmware) timing '' + $p.TW + ''x'' + $p.TH + ''@'' + $p.HZ + ''; run the db-prep slice first''; return }; ''CFAIL-READY saved='' + $savedw + ''x'' + $savedh + ''@'' + $savedhz + '' dims='' + $savedw + ''x'' + $savedh + '' vsync='' + $savedhz + ''hz''') }
        @{ Name = 'arm'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'armed'; Pattern = '^CFAIL-ARM DispTestCommitFail (?<value>0x5)$'
                       Premise = 'The switch DispTestCommitFail reads back 5 right before the injection (the arm step writes it).' }
          Args = @('-NoProfile', '-Command', '& reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v DispTestCommitFail /t REG_DWORD /d 5 /f | Out-Null; $v = (Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' -Name DispTestCommitFail -ErrorAction SilentlyContinue).DispTestCommitFail; ''CFAIL-ARM DispTestCommitFail '' + $(if ($null -eq $v) { ''unreadable'' } else { ''0x{0:x}'' -f $v })') }
        # 注入：把第一个口换到数据库里存的尺寸（-Native，不保存），失败、写回、恢复、接回，开关 5 让接回之后的
        # 那一次也失败，这个口进入恢复挂起。内核日志覆盖整步（约 90 s 的等待之内）。
        @{ Name = 'inject'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$p = (''{ready}'' -split ''[x@]''); & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|^ *request:'' | ForEach-Object { ''CFAIL-INJECT '' + $_.Line.Trim() }; Start-Sleep -Seconds 20; $q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); foreach ($line in $q) { ''CFAIL-AFTER '' + $line }; Start-Sleep -Seconds 60; $q2 = @(& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); foreach ($line in $q2) { ''CFAIL-AFTER-LATE '' + $line }') }
        # 片末一定做：删开关，按 db-prep 存下的文件恢复拓扑（数据库同时写回）。文件不存在时只删开关，恢复行记 none。
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; Finally = $true
          Args = @('-NoProfile', '-Command', '& reg.exe delete HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v DispTestCommitFail /f 2>&1 | Out-Null; ''CFAIL-OFF removed the switch DispTestCommitFail''; $f = ''C:\rock5t\tmp\commit-fail-topo.json''; if (Test-Path -LiteralPath $f) { & ''{pkg}\display-topo.ps1'' -Mode restore -File $f *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''CFAIL-RESTORE '' + $_.Line.Trim() } } else { ''CFAIL-RESTORE none: no saved topology file '' + $f }') }
      )
      SkipWhen = @(
        @{ Id = 'preprequest'; From = 'prep'; Present = @('(?m)^PREP-REQ none')
           Text = 'the mode list of the first port has no size besides its current desktop size and its target mode, so no saved timing could be written into the display database'; Quote = '^PREP-REQ none' }
      )
      Checks   = @(
        # 准备那一步的读数：数据库里存成非当前时序（same=no），第一个口回到固件时序、桌面回到原尺寸。
        @{ Id = 'prep.saved'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-SAVED saved mode of \S+ \(ENUM_REGISTRY_SETTINGS\): [0-9]+x[0-9]+@[0-9]+Hz/orient[0-9]; current [0-9]+x[0-9]+@[0-9]+Hz/orient[0-9]; same=no$' }
        @{ Id = 'prep.write'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-SAVE *RESULT action=.* saved=yes' }
        @{ Id = 'prep.fw'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-FW *RESULT action=.* failed=no' }
        @{ Id = 'prep.desk'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-DESK *RESULT action=.* failed=no' }
        @{ Id = 'armed'; From = 'arm'; Kind = 'match'; Pattern = '^CFAIL-ARM DispTestCommitFail 0x5$' }
        # 注入那一次与接回之后系统按数据库提交的那一次都在第 4 步失败（2 行以上）。
        @{ Id = 'failed'; From = 'inject:klog'; Kind = 'match'; Min = 2; Pattern = 'disp\.mode: port 0 commit: {saveddims} clk [0-9]+ khz failed at step 4 \(phy lane failed \(DispTestCommitFail bit0\)\); writing the snapshot back' }
        @{ Id = 'back'; From = 'inject:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 back: the pre-commit mode {fw} clk [0-9]+ khz is the firmware timing the snapshot write back restored' }
        @{ Id = 'rearmed'; From = 'inject:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: commit: recovery armed for port mask 0x[0-9a-f]+' }
        # 恢复只开始一次：整段恢复行恰好 1 行，模拟拔掉与接回各一行。
        @{ Id = 'recover'; From = 'inject:klog'; Kind = 'match'; Count = 1; Pattern = 'disp\.hpd: port 0: target 0 still has no source' }
        @{ Id = 'unplugged'; From = 'inject:klog'; Kind = 'match'; Count = 1; Pattern = 'disp\.hpd: hdmi0 status change: soc_status1 0x[0-9a-f]+ -> connected 0 \(child 0, hpd read as low by the commit-fail recovery\)' }
        @{ Id = 'over'; From = 'inject:klog'; Kind = 'match'; Pattern = 'disp\.hpd: port 0: the simulated unplug of the commit-fail recovery is over' }
        # 接回之后系统按数据库提交，这一位被用掉但开关仍是 5：那一次仍失败并让这个口挂起，不再排第二次恢复。
        @{ Id = 'putback'; From = 'inject:klog'; Kind = 'match'; Count = 1; Pattern = 'disp\.vidpn: commit: port mask 0x[0-9a-f]+ is put back by the os after the commit-fail recovery: DispTestCommitFail 0x5 does not apply to this commit \(0x5 used\)' }
        @{ Id = 'held'; From = 'inject:klog'; Kind = 'match'; Count = 1; Pattern = 'disp\.vidpn: commit: port mask 0x[0-9a-f]+ failed the commit that put it back after the commit-fail recovery: no second recovery; recovery held' }
        @{ Id = 'klog'; From = 'inject:klog'; Kind = 'klog-clean' }
        @{ Id = 'after'; From = 'inject'; Kind = 'info'; Pattern = '^CFAIL-AFTER ' }
        @{ Id = 'late'; From = 'inject'; Kind = 'info'; Pattern = '^CFAIL-AFTER-LATE ' }
        @{ Id = 'request'; From = 'inject'; Kind = 'info'; Pattern = '^CFAIL-INJECT ' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'info'; Pattern = '^CFAIL-RESTORE ' }
        @{ Id = 'off'; From = 'restore'; Kind = 'info'; Pattern = '^CFAIL-OFF ' }
        @{ Id = 'heldfails'; From = 'inject:klog'; Kind = 'info'; Pattern = 'failed while its recovery is held' }
      )
    }
    # 为第 8 条重做准备：persistent-fail 恢复拓扑时把数据库写回准备之前，转瞬失败要的前提
    # （数据库里存非固件时序、第一个口在固件时序）要再做一次。步骤与 db-prep 相同，3 次换模式。
    @{
      Name     = 'prep-transient'
      Minutes  = 3
      Visible  = 'static'
      Screen   = 'The desktop; three mode changes (the first port may go dark about 1 s each) record a saved timing, put the first port on its firmware timing and set the desktop back; no test picture.'
      Seconds  = 150
      Why      = 'three display-mode changes measured about 10 to 20 s each on the board with a 3 s settle, plus three -Query reads (the database write is part of the first change)'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-mode.ps1 changes the display configuration there)' }
      )
      Steps    = @(
        @{ Name = 'save'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-topo.ps1'' -Mode save -File ''C:\rock5t\tmp\commit-fail-topo.json'' *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''PREP-TOPO '' + $_.Line.Trim() }') }
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Capture = @(
            @{ Name = 'gdi'; Pattern = '^PREP-TARGET gdi=(?<value>\S+) tgt='
               Premise = 'A display is connected to the first HDMI port: display-mode.ps1 -Query lists an active path to it.' }
            @{ Name = 'tgt0'; Pattern = '^PREP-TARGET gdi=\S+ tgt=(?<value>[0-9]+) ' }
            @{ Name = 'desk'; Pattern = '^PREP-TARGET gdi=\S+ tgt=[0-9]+ sourceMode=(?<value>[0-9]+x[0-9]+) ' }
            @{ Name = 'fw'; Pattern = '^PREP-TARGET gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=(?<value>[0-9]+x[0-9]+) ' }
            @{ Name = 'fwhz'; Pattern = '^PREP-TARGET gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=[0-9]+x[0-9]+ vsync=(?<value>[0-9]+)hz$' }
            @{ Name = 'req'; Pattern = '^PREP-REQ mode=(?<value>[0-9]+x[0-9]+@[0-9]+)$' }
            @{ Name = 'reqdims'; Pattern = '^PREP-REQ-DIMS (?<value>[0-9]+x[0-9]+)$' }
          )
          Args = @('-NoProfile', '-Command', '$q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ '' | ForEach-Object { $_.Line.Trim() }); $p = $null; foreach ($line in $q) { if ($line -match ''gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@([0-9.]+)'') { if (-not $p -or [int]$Matches[2] -lt [int]$p.Tgt) { $p = [pscustomobject]@{ Gdi = $Matches[1]; Tgt = $Matches[2]; SW = $Matches[3]; SH = $Matches[4]; TW = $Matches[5]; TH = $Matches[6]; HZ = [int][Math]::Round([double]$Matches[7]) } } } }; if (-not $p) { ''PREP-TARGET none: no active path to a HDMI target''; return }; if ($p.Tgt -ne 0) { ''PREP-TARGET none: the lowest active target reads as '' + $p.Tgt + '', not the first HDMI port''; return }; $fhz = $p.HZ; ''PREP-TARGET gdi='' + $p.Gdi + '' tgt='' + $p.Tgt + '' sourceMode='' + $p.SW + ''x'' + $p.SH + '' targetMode='' + $p.TW + ''x'' + $p.TH + '' vsync='' + $fhz + ''hz''; $l = @(& ''{pkg}\display-mode.ps1'' -ListModes -Display $p.Gdi *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() }); $fwl = 0; foreach ($line in $l) { if ($line -match (''^MODE '' + $p.TW + ''x'' + $p.TH + ''@([0-9]+)$'')) { $fwl = [int]$Matches[1]; break } }; if ($fwl -gt 0) { $fhz = $fwl }; $rw = 0; $rh = 0; $rz = 0; foreach ($line in $l) { if ($line -match ''^MODE ([0-9]+)x([0-9]+)(i?)@([0-9]+)$'' -and $Matches[3] -eq '''' -and ($Matches[1] -ne $p.TW -or $Matches[2] -ne $p.TH) -and ($Matches[1] -ne $p.SW -or $Matches[2] -ne $p.SH)) { $rw = [int]$Matches[1]; $rh = [int]$Matches[2]; $rz = [int]$Matches[4]; break } }; if ($rw -eq 0) { ''PREP-REQ none: the mode list of '' + $p.Gdi + '' has no size besides the desk '' + $p.SW + ''x'' + $p.SH + '' and the target '' + $p.TW + ''x'' + $p.TH; return }; ''PREP-REQ mode='' + $rw + ''x'' + $rh + ''@'' + $rz; ''PREP-REQ-DIMS '' + $rw + ''x'' + $rh; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $rw -Height $rh -Hz $rz -Native -Save *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|^ *saved mode'' | ForEach-Object { ''PREP-SAVE '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $p.TW -Height $p.TH -Hz $fhz -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''PREP-FW '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; $sc = ''aspect''; if ($p.SW -eq $p.TW -and $p.SH -eq $p.TH) { $sc = ''identity'' }; & ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Width $p.SW -Height $p.SH -Target (''{0}x{1}@{2}'' -f $p.TW, $p.TH, $fhz) -Scaling $sc *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''PREP-DESK '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; $q2 = @(& ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); $sv = $q2 | Where-Object { $_ -match ''^saved mode of '' } | Select-Object -First 1; ''PREP-SAVED '' + $(if ($sv) { $sv } else { ''none: display-mode -Query printed no saved mode line'' }); $a = $q2 | Select-String -Pattern ''gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@'' | Where-Object { [int]$_.Matches[0].Groups[2].Value -eq [int]$p.Tgt } | Select-Object -First 1; ''PREP-AFTER '' + $(if ($a) { ''gdi='' + $a.Matches[0].Groups[1].Value + '' tgt='' + $a.Matches[0].Groups[2].Value + '' sourceMode='' + $a.Matches[0].Groups[3].Value + ''x'' + $a.Matches[0].Groups[4].Value + '' targetMode='' + $a.Matches[0].Groups[5].Value + ''x'' + $a.Matches[0].Groups[6].Value } else { ''none: no active path to the first port'' })') }
      )
      SkipWhen = @(
        @{ Id = 'request'; From = 'prep'; Present = @('(?m)^PREP-REQ none')
           Text = 'the mode list of the first port has no size besides its current desktop size and its target mode, so no saved timing could be requested'; Quote = '^PREP-REQ none' }
      )
      Checks   = @(
        @{ Id = 'topo'; From = 'save'; Kind = 'match'; Pattern = '^PREP-TOPO *RESULT mode=save validate=none apply=none verify=ok' }
        @{ Id = 'save'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-SAVE *RESULT action=.* saved=yes' }
        @{ Id = 'firmware'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-FW *RESULT action=.* failed=no' }
        @{ Id = 'desktop'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-DESK *RESULT action=.* failed=no' }
        @{ Id = 'saved'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-SAVED saved mode of \S+ \(ENUM_REGISTRY_SETTINGS\): {reqdims}@[0-9]+Hz/orient[0-9]; current {desk}@[0-9]+Hz/orient[0-9]; same=no$' }
        @{ Id = 'after'; From = 'prep'; Kind = 'match'; Pattern = '^PREP-AFTER gdi=\S+ tgt={tgt0} sourceMode={desk} targetMode={fw}$' }
        @{ Id = 'fw-line'; From = 'prep'; Kind = 'info'; Pattern = '^PREP-FW ' }
      )
    }
    # 转瞬失败（testing.md 第 8 条）：开关 1 只让注入那一次失败；接回之后系统按数据库提交的那一次用掉
    # "重新套用"位、不受开关影响，成功点亮并打开桌面窗口。判据取注入那一步的内核日志与 -Query 读数。
    @{
      Name     = 'transient-fail'
      Minutes  = 3
      Visible  = 'static'
      Screen   = 'The desktop; the injected mode change blanks the first port for about 7 s and the recovery brings the desktop back; no test picture.'
      Seconds  = 150
      Why      = 'the injection waits 20 s, then reads the paths, and holds another 40 s for the os to put the port back and the driver to light it; the restore at the end changes the topology once'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-mode.ps1 changes the display configuration there)' }
      )
      Steps    = @(
        @{ Name = 'check'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @(
            @{ Name = 'gdi'; Pattern = '^CFAIL-PREP gdi=(?<value>\S+) tgt='
               Premise = 'A display is connected to the first HDMI port: display-mode.ps1 -Query lists an active path to it.' }
            @{ Name = 'fw'; Pattern = '^CFAIL-PREP gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=(?<value>[0-9]+x[0-9]+) vsync=' }
            @{ Name = 'ready'; Pattern = '^CFAIL-READY saved=(?<value>[0-9]+x[0-9]+@[0-9]+) dims='
               Premise = 'The display database holds a non-firmware timing for the first port and the port is at its firmware timing (the prep-transient slice prepared this).' }
            @{ Name = 'saveddims'; Pattern = '^CFAIL-READY saved=[0-9]+x[0-9]+@[0-9]+ dims=(?<value>[0-9]+x[0-9]+) ' }
            @{ Name = 'savedhz'; Pattern = '^CFAIL-READY saved=[0-9]+x[0-9]+@[0-9]+ dims=[0-9]+x[0-9]+ vsync=(?<value>[0-9]+)hz$' }
          )
          Args = @('-NoProfile', '-Command', '$q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); $p = $null; foreach ($line in $q) { if ($line -match ''gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@([0-9.]+)'') { if (-not $p -or [int]$Matches[2] -lt [int]$p.Tgt) { $p = [pscustomobject]@{ Gdi = $Matches[1]; Tgt = $Matches[2]; SW = $Matches[3]; SH = $Matches[4]; TW = $Matches[5]; TH = $Matches[6]; HZ = [int][Math]::Round([double]$Matches[7]) } } } }; if (-not $p) { ''CFAIL-PREP none: no active path to a HDMI target''; return }; if ($p.Tgt -ne 0) { ''CFAIL-PREP none: the lowest active target reads as '' + $p.Tgt + '', not the first HDMI port''; return }; ''CFAIL-PREP gdi='' + $p.Gdi + '' tgt='' + $p.Tgt + '' sourceMode='' + $p.SW + ''x'' + $p.SH + '' targetMode='' + $p.TW + ''x'' + $p.TH + '' vsync='' + $p.HZ + ''hz''; $sv = $(@(& ''{pkg}\display-mode.ps1'' -Display $p.Gdi -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }) | Where-Object { $_ -match ''^saved mode of '' } | Select-Object -First 1); if (-not $sv) { ''CFAIL-READY none: display-mode -Query printed no saved mode line''; return }; $m = [regex]::Match($sv, ''saved mode of (\S+) \(ENUM_REGISTRY_SETTINGS\): ([0-9]+)x([0-9]+)@([0-9]+)Hz/orient[0-9]; current ([0-9]+)x([0-9]+)@([0-9]+)Hz/orient[0-9]; same=(\w+)''); if (-not $m.Success) { ''CFAIL-READY none: the saved mode line was not parsed: '' + $sv; return }; $savedw = $m.Groups[2].Value; $savedh = $m.Groups[3].Value; $savedhz = $m.Groups[4].Value; if ($savedw -eq $p.TW -and $savedh -eq $p.TH -and [int]$savedhz -eq $p.HZ) { ''CFAIL-READY none: the saved mode '' + $savedw + ''x'' + $savedh + ''@'' + $savedhz + '' equals the target (firmware) timing '' + $p.TW + ''x'' + $p.TH + ''@'' + $p.HZ + ''; run the prep-transient slice first''; return }; ''CFAIL-READY saved='' + $savedw + ''x'' + $savedh + ''@'' + $savedhz + '' dims='' + $savedw + ''x'' + $savedh + '' vsync='' + $savedhz + ''hz''') }
        @{ Name = 'arm'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'armed'; Pattern = '^CFAIL-ARM DispTestCommitFail (?<value>0x1)$'
                       Premise = 'The switch DispTestCommitFail reads back 1 right before the injection (the arm step writes it).' }
          Args = @('-NoProfile', '-Command', '& reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v DispTestCommitFail /t REG_DWORD /d 1 /f | Out-Null; $v = (Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' -Name DispTestCommitFail -ErrorAction SilentlyContinue).DispTestCommitFail; ''CFAIL-ARM DispTestCommitFail '' + $(if ($null -eq $v) { ''unreadable'' } else { ''0x{0:x}'' -f $v })') }
        @{ Name = 'inject'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$p = (''{ready}'' -split ''[x@]''); & ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Width $p[0] -Height $p[1] -Hz $p[2] -Native *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|^ *request:'' | ForEach-Object { ''CFAIL-INJECT '' + $_.Line.Trim() }; Start-Sleep -Seconds 20; $q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); foreach ($line in $q) { ''CFAIL-AFTER '' + $line }; Start-Sleep -Seconds 40; $q2 = @(& ''{pkg}\display-mode.ps1'' -Display ''{gdi}'' -Query *>&1 | Out-String -Stream | ForEach-Object { $_.Trim() }); foreach ($line in $q2) { ''CFAIL-AFTER-LATE '' + $line }') }
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; Finally = $true
          Args = @('-NoProfile', '-Command', '& reg.exe delete HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v DispTestCommitFail /f 2>&1 | Out-Null; ''CFAIL-OFF removed the switch DispTestCommitFail''; $f = ''C:\rock5t\tmp\commit-fail-topo.json''; if (Test-Path -LiteralPath $f) { & ''{pkg}\display-topo.ps1'' -Mode restore -File $f *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''CFAIL-RESTORE '' + $_.Line.Trim() } } else { ''CFAIL-RESTORE none: no saved topology file '' + $f }') }
      )
      Checks   = @(
        @{ Id = 'armed'; From = 'arm'; Kind = 'match'; Pattern = '^CFAIL-ARM DispTestCommitFail 0x1$' }
        # 只有注入那一次失败；接回之后系统按数据库提交，这一次用掉"重新套用"位、不受开关影响，成功点亮。
        @{ Id = 'failed'; From = 'inject:klog'; Kind = 'match'; Count = 1; Pattern = 'disp\.mode: port 0 commit: {saveddims} clk [0-9]+ khz failed at step 4 \(phy lane failed \(DispTestCommitFail bit0\)\); writing the snapshot back' }
        @{ Id = 'back'; From = 'inject:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 back: the pre-commit mode {fw} clk [0-9]+ khz is the firmware timing the snapshot write back restored' }
        @{ Id = 'recover'; From = 'inject:klog'; Kind = 'match'; Count = 1; Pattern = 'disp\.hpd: port 0: target 0 still has no source' }
        @{ Id = 'unplugged'; From = 'inject:klog'; Kind = 'match'; Count = 1; Pattern = 'disp\.hpd: hdmi0 status change: soc_status1 0x[0-9a-f]+ -> connected 0 \(child 0, hpd read as low by the commit-fail recovery\)' }
        @{ Id = 'over'; From = 'inject:klog'; Kind = 'match'; Pattern = 'disp\.hpd: port 0: the simulated unplug of the commit-fail recovery is over' }
        @{ Id = 'putback'; From = 'inject:klog'; Kind = 'match'; Count = 1; Pattern = 'disp\.vidpn: commit: port mask 0x[0-9a-f]+ is put back by the os after the commit-fail recovery: DispTestCommitFail 0x1 does not apply to this commit \(0x0 used\)' }
        @{ Id = 'applied'; From = 'inject:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 0 commit: {saveddims} clk [0-9]+ khz vic [0-9]+ applied' }
        @{ Id = 'opened'; From = 'inject:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: visibility: source [0-9]+ port 0 window [0-9]+: desktop window opened' }
        @{ Id = 'noheld'; From = 'inject:klog'; Kind = 'absent'; Pattern = 'failed the commit that put it back after the commit-fail recovery' }
        @{ Id = 'noholdfail'; From = 'inject:klog'; Kind = 'absent'; Pattern = 'failed while its recovery is held' }
        @{ Id = 'klog'; From = 'inject:klog'; Kind = 'klog-clean' }
        @{ Id = 'after'; From = 'inject'; Kind = 'info'; Pattern = '^CFAIL-AFTER ' }
        @{ Id = 'late'; From = 'inject'; Kind = 'info'; Pattern = '^CFAIL-AFTER-LATE ' }
        @{ Id = 'request'; From = 'inject'; Kind = 'info'; Pattern = '^CFAIL-INJECT ' }
        @{ Id = 'restore'; From = 'restore'; Kind = 'info'; Pattern = '^CFAIL-RESTORE ' }
        @{ Id = 'off'; From = 'restore'; Kind = 'info'; Pattern = '^CFAIL-OFF ' }
      )
    }
    # 提交失败、按快照写回之后第一个口的桌面窗口退回 CLUSTER2（testing.md"硬件设不上请求的模式"第 9 条）。
    # 故障注入：开关 DispTestCommitFail = 1，bit0 让第一个口换时序的提交在第 4 步（PHY0 lane）按失败处理，走与 lane 真失败
    # 同一条写回快照的路径（dispout_mode.c 的 RkgDispPort0SetMode）。驱动每次提交都重读这个开关（dispout_core.c 的
    # RkgDispReadTestCommitFail），所以不重启 GPU 设备；运行器在组首写入，组末写回组首读到的值（组首没有这个值时删除）。取 1 而不取开发板上用过的 5：
    # bit2 会让恢复之后系统按显示配置数据库重新提交的那一次也失败，数据库里第一个口存的不是固件时序时第一个口会挂起，
    # 切片结束时没有桌面；bit0 一位时那一次用掉"重新套用"位、不失败，第一个口回到数据库里的配置。
    # 不绑定拓扑：哪台显示器接第一个口、第二个口接不接都可以；第二个口没接显示器时第二个口的两项判 SKIP（见下文）。
    # 第一个口要先在固件时序上（下文 back 一项），切片自己做到，不靠开发板留下的状态：开发板实测（驱动包 30.0.1207.724）
    # 显示配置数据库让第一个口开机后停在 1920x1080，不是固件时序 3840x2160；只换桌面分辨率那一步系统就把输出时序换成
    # 首选时序（commit: source 1 1280x720 target 0 mode 3840x2160 scaling 3），开关是 1 时这一步在第 4 步失败，提交前是
    # 1920x1080，驱动按六步换回，back 判 INVALID。驱动把第一个口的固件时序排在模式表第一条（dispout_vidpn.c 的
    # RkgDispPortModeTable，日志 "the firmware mode, the first commit keeps it"），RkgDispAddTargetModes 把第一条标首选，所以开关为 0
    # 时先换一次桌面分辨率，系统把第一个口换到首选时序，即固件时序；再把开关写回 1 注入。
    #   - desk0：gpudiag disp 的 desk 行，前提是第一个口的桌面记录在 CLUSTER2（DeskCluster bit0 与接管后的换窗都成），
    #     记下 ->cluster2 的 tries 与 ok。不在 CLUSTER2 时写回快照没有桌面要搬回，判 INVALID 并写出 desk 行。
    #     读完把开关写 0（DESKBACK-OFF 一行），让 prep 那一次换时序不被注入；组末运行器照常写回组首读到的值。记录已在
    #     CLUSTER2 时换模式第 6 步的换窗是空操作（dispout_vop2.c 的 RkgDispPort0DeskToCluster 开头），tries 不变。
    #   - prep：-Query 认出目标 0 的路径、桌面分辨率与目标时序，从下文同一张请求表里取第一个在模式表里、宽高既不同于
    #     当前目标时序也不同于当前桌面的，只换桌面分辨率（不带 -Native、不保存）；3 s 后再 -Query 一次，写出目标 0 的路径
    #     （DESKBACK-PREP-AFTER）。第一个口已在固件时序上时这一步只重写窗口。
    #   - arm：开关写回 1，读回不是 0x1 时判 INVALID（premise.armed）。
    #   - inject：display-mode.ps1 -Query 认出目标 0（第一个口）的路径、GDI 名与当前目标时序；没有目标 0 的路径时不注入，
    #     判 INVALID 并写出读到的全部路径。请求的模式从 1280x720@60、1920x1080@60、1024x768@60、800x600@60、640x480@60 里
    #     取第一个在这台显示器的模式表里、宽高又不同于当前目标时序的；一个都没有时不注入，整片判 SKIP 并写出这一行。
    #     按 -Native 换时序（不保存），换桌面分辨率那一步时序不变时只重写窗口，换时序那一步失败；-Native 自己在提交之后
    #     1.5 s 与 6 s 各读回一次，再等 14 s，内核日志覆盖失败之后约 20 s：开发板实测失败到第一个口重新出桌面约 7 s
    #     （1.25 s 后开始模拟拔掉、拔掉 5 s、接回 0.2 s 后系统重新提交）。末尾再 -Query 一次，写出这时的全部活动路径
    #     （DESKBACK-AFTER 一行），供第二个口的 p1path 判。
    #   - desk1：失败之后约 20 s 再读一次 desk 行。
    # 判据只在"提交前第一个口在固件时序上"时成立：写回快照之后只记回生效模式，没有换模式第 6 步，桌面要由
    # RkgDispCommitPort0DeskReclaim 搬回（dispout_vidpn.c 的 RkgDispCommitPort0Back）。提交前在别的时序上时驱动按六步换回，
    # 第 6 步自己搬桌面，测不到这处修复，back 一项判 INVALID 并由 back.read 写出读到的那一行。注入没有生效（没有第 4 步
    # 失败的行）时 fail 一项同样判 INVALID，不判通过。
    # 期望行取驱动源码的格式串：disp.mode 的写回与搬回两行（dispout_mode.c、dispout_vidpn.c），提交失败的结论行
    # （dispout_vidpn.c 的 RkgDispCommitHwCheck 一段），桌面窗口打开（visibility 一行，窗口 6 = CLUSTER2）或翻页写成整张
    # 窗口表（disp.flip 一行，desktop window 6），2 秒没写成窗口描述的 W 行（dispout_flip.c 的 RkgDispFlipPort0Watch）。
    # tries 与 ok 的增量出处：搬回经 RkgDispPort0DeskToClusterClosed 记一次 ->cluster2 的尝试与成功（kshim 用例
    # test_kmd_dispback 核对由 1 变 2）；恢复中的模拟拔插可能另换一次窗口，所以 tries 只要求至少多 1、并与 ok 的增量相等。
    # 第二个口（testing.md 第 9 条“结果”里关于第二个口的三项）：时序提交失败时只给请求的模式没有生效的路径报 0xD，没有变化
    # 的路径报 0xE，不连带关掉没有失败的口（design.md“提交失败”一节的判定次序第 4 条）。这三项判的就是这一半，与第一个口
    # 提交前在不在固件时序上无关，不随 back 判：
    #   - p1open：inject 一步的内核日志里，每一行第二个口的 desktop window closed 之后都有一行第二个口的 desktop window
    #     opened（两行都由 dispout_vidpn.c 的 RkgDispVisibilityApply 写）。没有 closed 行时判 SKIP，原文写“第二个口没有关过”，
    #     并引出第二个口到点时的恢复判定行（第二个口没接显示器时没有这一行，引文写 no line matching）。用 each 逐行配对，
    #     不用 match 加 After：After 只取第一条 closed 行，失败之前（例如换桌面分辨率那一步）若已关开过一次，失败之后再关而没开也会判通过。
    #     each 必须写 WithinMs，取这一步的 TimeoutSec（240 s）：这一步的内核日志不会长过它，这个界不截任何一对，只判
    #     “其后有”；从关到开的用时写在结果行里，只记录（第 9 条把这段时间列为记录）。
    #   - notwritten：两个口都不许有 2 秒没写成窗口描述的 W 行（第一个口由 dispout_flip.c 的 RkgDispFlipPort0Watch 写，
    #     第二个口由同一文件的 RkgDispFlipDeskWatch 写）。这一行说明翻页 2 秒都没写成窗口描述，与搬回走哪一支无关，也不随 back 判。
    #     第一个口的守护不计"源不可见、又还没有翻页来过"的那一段（dispout_calc.c 的 RkgDispCalcPort0WaitPlan）：失败的路径报
    #     0xD 之后系统让源不可见，模拟拔插、重新提交之前不送翻页（开发板实测 6.6 s），驱动包 30.0.1207.724 在这一段写过
    #     "no flip arrived" 一行；有翻页来过而没写成（例如 AFBC 缓冲而桌面窗口不是 Cluster）照常 2 秒写出。
    #   - p1path：注入之前 -Query 有目标 1（第二个口）的活动路径时，失败之后约 20 s 的 DESKBACK-AFTER 里仍有。报 0xD 时
    #     系统把这条路径的源置为不活动、删掉它的路径，第二台显示器离开桌面；这一项是“第二台显示器是桌面”的程序判法
    #     （不请人看屏）。注入之前就没有目标 1 的路径时判 SKIP 并写出读到的路径。
    # 只记录：kept 是失败的提交按路径报结果的一行（经 DxgkDdiSetTimingsFromVidPn 提交时才有），recover1 是第二个口到点时
    # 的恢复判定，vis 是失败之后的第一行可见性（哪个源）与行数。
    @{
      Name     = 'desk-back'
      Visible  = 'static'
      Screen   = 'The desktop; a desktop size change (the first port may go dark about 1 s), then the injected mode change blanks the first port for about 7 s and brings the desktop back; no test picture.'
      Seconds  = 160
      Why      = 'fault injection (DispTestCommitFail bit0 fails the first port commit at step 4; read at every commit, no GPU device restart); one console step that takes the kernel log (35 to 45 s measured per console step with the log, DSP-HDMI-P0SW board-checks header) and holds 20 s after the failed commit for the recovery (about 7 s measured) before it queries the active paths again; one console step without the log that changes the desktop size with the switch off and waits 3 s (the first port onto its firmware timing, see the desk-back header); three service steps (gpudiag disp twice, the switch write)'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-mode.ps1 changes the display configuration there)' }
      )
      Switches = @(@{ Name = 'DispTestCommitFail'; Value = 1; Scope = 'Parameters'; Restart = 'none' })
      Steps    = @(
        @{ Name = 'desk0'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @(
            @{ Name = 'tries0'; Pattern = '^DESK-BEFORE desk: .*port0 desktop CLUSTER2 \(mst 0x1410\),.*->cluster2 tries (?<value>[0-9]+) ok [0-9]+,'
               Premise = 'Before the injection the first port desktop record is on CLUSTER2 (DeskCluster bit0 set and the switch after the takeover done), so the snapshot write back has a desktop to move back.' }
            @{ Name = 'ok0'; Pattern = '^DESK-BEFORE desk: .*->cluster2 tries [0-9]+ ok (?<value>[0-9]+),' }
          )
          Args = @('-NoProfile', '-Command', '$x = Join-Path $PSHOME ''pwsh.exe''; $o = @(& $x -NoProfile -File ''{pkg}\gpudiag.ps1'' disp 2>&1 | ForEach-Object { "$_" }); $d = "$($o | Where-Object { $_ -match ''^\s*desk: '' } | Select-Object -First 1)".Trim(); if ($d) { ''DESK-BEFORE '' + $d } else { ''DESK-BEFORE none: gpudiag disp printed no desk line (first line: '' + "$($o | Select-Object -First 1)".Trim() + '')'' }; $o; & reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v DispTestCommitFail /t REG_DWORD /d 0 /f | Out-Null; $v = (Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' -Name DispTestCommitFail -ErrorAction SilentlyContinue).DispTestCommitFail; ''DESKBACK-OFF DispTestCommitFail '' + $(if ($null -eq $v) { ''unreadable'' } else { ''0x{0:x}'' -f $v }) + '' (the prep step changes the desktop size with the switch off)''') }
        # 开关为 0 时只换桌面分辨率：第一个口不在固件时序上时系统把它换到首选时序（即固件时序），已在上面时只重写窗口。
        @{ Name = 'prep'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Capture = @(
            @{ Name = 'tgt0'; Pattern = '^DESKBACK-PREP gdi=\S+ tgt=(?<value>[0-9]+) '
               Premise = 'A display is connected to the first HDMI port: display-mode.ps1 -Query lists an active path to it.' }
          )
          Args = @('-NoProfile', '-Command', @'
$q = @(& '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream | Select-String -Pattern 'path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ ' | ForEach-Object { $_.Line.Trim() })
$p = $null
foreach ($line in $q) { if ($line -match 'gdi=(\S+) source=[0-9]+ target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@') { if (-not $p -or [int]$Matches[2] -lt $p.Tgt) { $p = [pscustomobject]@{ Gdi = $Matches[1]; Tgt = [int]$Matches[2]; DW = [int]$Matches[3]; DH = [int]$Matches[4]; TW = [int]$Matches[5]; TH = [int]$Matches[6] } } } }
if (-not $p) { 'DESKBACK-PREP none: no active path to an HDMI target'; return }
if ($p.Tgt -ne 0) { 'DESKBACK-PREP none: the lowest active target reads as ' + $p.Tgt + ', not the first HDMI port'; return }
$g = $p.Gdi
'DESKBACK-PREP gdi=' + $g + ' tgt=' + $p.Tgt + ' target=' + $p.TW + 'x' + $p.TH + ' desktop=' + $p.DW + 'x' + $p.DH
$l = @(& '{pkg}\display-mode.ps1' -ListModes -Display $g *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() })
$rw = 0; $rh = 0; $rz = 0
foreach ($line in $l) { if ($line -match '^MODE ([0-9]+)x([0-9]+)(i?)@([0-9]+)$' -and $Matches[3] -eq '' -and (($Matches[1] -ne $p.TW) -or ($Matches[2] -ne $p.TH)) -and (($Matches[1] -ne $p.DW) -or ($Matches[2] -ne $p.DH))) { $rw = [int]$Matches[1]; $rh = [int]$Matches[2]; $rz = [int]$Matches[4]; break } }
if ($rw -eq 0) { 'DESKBACK-PREP none: the mode list of ' + $g + ' has no size besides the current target ' + $p.TW + 'x' + $p.TH + ' and desktop ' + $p.DW + 'x' + $p.DH + '; nothing changed'; return }
'DESKBACK-PREP request desktop ' + $rw + 'x' + $rh + '@' + $rz
& '{pkg}\display-mode.ps1' -Display $g -Width $rw -Height $rh -Hz $rz *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'PREP ' + $_.Line.Trim() }
Start-Sleep -Seconds 3
$a = @(& '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream | Select-String -Pattern 'path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ ' | ForEach-Object { $_.Line.Trim() })
'DESKBACK-PREP-AFTER ' + $(if ($a.Count) { $a -join ' | ' } else { 'none: no active path' })
'@) }
        @{ Name = 'arm'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @{ Name = 'armed'; Pattern = '^DESKBACK-ARM DispTestCommitFail (?<value>0x1)$'
                       Premise = 'The switch DispTestCommitFail reads back 1 right before the injection (the arm step writes it after the prep step).' }
          Args = @('-NoProfile', '-Command', '& reg.exe add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v DispTestCommitFail /t REG_DWORD /d 1 /f | Out-Null; $v = (Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' -Name DispTestCommitFail -ErrorAction SilentlyContinue).DispTestCommitFail; ''DESKBACK-ARM DispTestCommitFail '' + $(if ($null -eq $v) { ''unreadable'' } else { ''0x{0:x}'' -f $v })') }
        @{ Name = 'inject'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Capture = @{ Name = 'port0'; Pattern = '^DESKBACK-PORT0 gdi=(?<value>\S+) '
                       Premise = 'A display is on the first HDMI port: display-mode.ps1 -Query lists an active path to target 0.' }
          Args = @('-NoProfile', '-Command', @'
$q = @(& '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream | Select-String -Pattern 'path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ ' | ForEach-Object { $_.Line.Trim() })
'DESKBACK-PATHS ' + $q.Count + ' active path(s): ' + $(if ($q.Count) { $q -join ' | ' } else { 'none' })
$m = $q | Select-String -Pattern ('gdi=(\S+) source=[0-9]+ target={tgt0} .*targetMode=([0-9]+)x([0-9]+)@([0-9.]+)') | Select-Object -First 1
if (-not $m) { 'DESKBACK-PORT0 none: no active path to the first HDMI port; nothing injected'; return }
$g = $m.Matches[0].Groups[1].Value; $w = $m.Matches[0].Groups[2].Value; $h = $m.Matches[0].Groups[3].Value
'DESKBACK-PORT0 gdi=' + $g + ' target=' + $w + 'x' + $h
$l = @(& '{pkg}\display-mode.ps1' -ListModes -Display $g *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() })
$rw = 0; $rh = 0; $rz = 0
foreach ($line in $l) { if ($line -match '^MODE ([0-9]+)x([0-9]+)(i?)@([0-9]+)$' -and $Matches[3] -eq '' -and (($Matches[1] -ne $w) -or ($Matches[2] -ne $h))) { $rw = [int]$Matches[1]; $rh = [int]$Matches[2]; $rz = [int]$Matches[4]; break } }
if ($rw -eq 0) { 'DESKBACK-REQ none: the mode list of ' + $g + ' has no size besides the current ' + $w + 'x' + $h + '; nothing injected'; return }
'DESKBACK-REQ ' + $rw + 'x' + $rh + '@' + $rz
& '{pkg}\display-mode.ps1' -Display $g -Width $rw -Height $rh -Hz $rz -Native *>&1 | Out-String -Stream | Select-String -Pattern '^ *RESULT' | ForEach-Object { 'MODE ' + $_.Line.Trim() }
Start-Sleep -Seconds 14
$a = @(& '{pkg}\display-mode.ps1' -Query *>&1 | Out-String -Stream | Select-String -Pattern 'path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ ' | ForEach-Object { $_.Line.Trim() })
'DESKBACK-AFTER ' + $a.Count + ' active path(s): ' + $(if ($a.Count) { $a -join ' | ' } else { 'none' })
'@) }
        @{ Name = 'desk1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @(
            @{ Name = 'tries1'; Pattern = '^DESK-AFTER desk: .*->cluster2 tries (?<value>[0-9]+) ok [0-9]+,' }
            @{ Name = 'ok1'; Pattern = '^DESK-AFTER desk: .*->cluster2 tries [0-9]+ ok (?<value>[0-9]+),' }
          )
          Args = @('-NoProfile', '-Command', '$x = Join-Path $PSHOME ''pwsh.exe''; $o = @(& $x -NoProfile -File ''{pkg}\gpudiag.ps1'' disp 2>&1 | ForEach-Object { "$_" }); $d = "$($o | Where-Object { $_ -match ''^\s*desk: '' } | Select-Object -First 1)".Trim(); if ($d) { ''DESK-AFTER '' + $d } else { ''DESK-AFTER none: gpudiag disp printed no desk line (first line: '' + "$($o | Select-Object -First 1)".Trim() + '')'' }; $o') }
      )
      SkipWhen = @(
        @{ Id = 'modes'; From = 'inject'; Present = @('(?m)^DESKBACK-REQ none')
           Text = 'the display on the first port lists none of the requested modes besides its current timing, so no failing mode change was requested'; Quote = '^DESKBACK-REQ none' }
      )
      Extract  = @(
        # 注入生效：换时序的那一次提交在第 4 步按开关失败、写回快照（dispout_mode.c 的 RkgDispPort0SetMode）。
        @{ Name = 'fail'; From = 'inject:klog'
           Premise = 'The injected mode change reached the first port as a timing change and DispTestCommitFail bit0 failed it at step 4 (the injection took effect).'
           Pattern = 'disp\.mode: port 0 commit: (?<req>[0-9]+x[0-9]+) clk [0-9]+ khz failed at step 4 \(phy lane failed \(DispTestCommitFail bit0\)\); writing the snapshot back' }
        # 提交前在固件时序上（或没有生效模式）：写回之后只记回生效模式，桌面由搬回函数搬回 CLUSTER2。
        @{ Name = 'back'; From = 'inject:klog'
           Premise = 'The first port was at the firmware timing before the injected commit, so the driver only records the mode back and moves the desktop itself (back.read gives the line read).'
           Pattern = 'disp\.mode: port 0 back: (?:the pre-commit mode (?<pre>[0-9]+x[0-9]+) clk [0-9]+ khz is the firmware timing the snapshot write back restored|no applied mode before this commit)' }
      )
      Checks   = @(
        @{ Id = 'failed'; From = 'inject:klog'; Kind = 'match'; ForEach = 'fail'; Pattern = 'disp\.vidpn: commit: the hardware did not take the requested mode \(port 0: failed, back to the pre-commit mode; ' }
        @{ Id = 'moved'; From = 'inject:klog'; Kind = 'match'; ForEach = 'back'; Pattern = 'disp\.mode: port 0 desktop window \(commit-fail back\): the record was on esmart2 after a snapshot write back; moved back to cluster2 ' }
        @{ Id = 'stays'; From = 'inject:klog'; Kind = 'absent'; ForEach = 'back'; Pattern = 'stays on esmart2' }
        @{ Id = 'opened'; From = 'inject:klog'; Kind = 'match'; ForEach = 'back'; After = 'disp\.mode: port 0 commit: [0-9]+x[0-9]+ clk [0-9]+ khz failed at step 4 '
           Pattern = 'disp\.vidpn: visibility: source [0-9]+ port 0 window 6: desktop window opened|disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip \(.*, desktop window 6\)' }
        @{ Id = 'notwritten'; From = 'inject:klog'; Kind = 'absent'; Pattern = 'disp\.flip: port [0-9]+ window description [0-9]+x[0-9]+ pitch [0-9]+ of commit #[0-9]+ not written after ' }
        @{ Id = 'notcluster'; From = 'inject:klog'; Kind = 'absent'; ForEach = 'back'; Pattern = ' W disp\.flip: .*the desktop window is not a cluster window' }
        @{ Id = 'desk'; From = 'desk1'; Kind = 'match'; ForEach = 'back'; Pattern = '^DESK-AFTER desk: .*port0 desktop CLUSTER2 \(mst 0x1410\),' }
        @{ Id = 'tries'; Kind = 'value'; ForEach = 'back'; Value = '{tries1}-{tries0}'; Min = '1' }
        @{ Id = 'ok'; Kind = 'value'; ForEach = 'back'; Value = '{ok1}-{ok0}'; Equals = '{tries1}-{tries0}' }
        @{ Id = 'p1open'; From = 'inject:klog'; Kind = 'each'; Key = 'port'; WithinMs = 240000
           Trigger = 'disp\.vidpn: visibility: source [0-9]+ port (?<port>1) window [0-9]+: desktop window closed'
           Response = 'disp\.vidpn: visibility: source [0-9]+ port (?<port>1) window [0-9]+: desktop window opened'
           SkipWhen = @{ From = 'inject:klog'; Absent = @('disp\.vidpn: visibility: source [0-9]+ port 1 window [0-9]+: desktop window closed')
                         Text = 'the second port desktop window was not closed (no "port 1 window <n>: desktop window closed" line in the injection step)'; Quote = 'disp\.hpd: port 1: ' } }
        @{ Id = 'p1path'; From = 'inject'; Kind = 'match'; Pattern = '^DESKBACK-AFTER .* target=(?!{tgt0} )[0-9]+ '
           SkipWhen = @{ From = 'inject'; Absent = @('(?m)^DESKBACK-PATHS [^\n]* target=1 ')
                         Text = 'the second port had no active path before the injection (no display on it, or not in the desktop)'; Quote = '^DESKBACK-PATHS ' } }
        @{ Id = 'klog'; From = 'inject:klog'; Kind = 'klog-clean' }
        @{ Id = 'off'; From = 'desk0'; Kind = 'info'; Pattern = '^DESKBACK-OFF ' }
        @{ Id = 'prep'; From = 'prep'; Kind = 'info'; Pattern = '^DESKBACK-PREP ' }
        @{ Id = 'prep.mode'; From = 'prep'; Kind = 'info'; Pattern = '^PREP ' }
        @{ Id = 'prep.after'; From = 'prep'; Kind = 'info'; Pattern = '^DESKBACK-PREP-AFTER ' }
        @{ Id = 'switch'; From = 'inject:klog'; Kind = 'info'; Pattern = 'disp: DispTestCommitFail 0x[0-9a-f]+ -> 0x' }
        @{ Id = 'req'; From = 'inject'; Kind = 'info'; Pattern = '^DESKBACK-REQ ' }
        @{ Id = 'mode'; From = 'inject'; Kind = 'info'; Pattern = '^MODE ' }
        @{ Id = 'back.read'; From = 'inject:klog'; Kind = 'info'; Pattern = 'disp\.mode: port 0 back: ' }
        @{ Id = 'recover'; From = 'inject:klog'; Kind = 'info'; Pattern = 'disp\.hpd: port 0: target 0 ' }
        @{ Id = 'recover1'; From = 'inject:klog'; Kind = 'info'; Pattern = 'disp\.hpd: port 1: ' }
        @{ Id = 'kept'; From = 'inject:klog'; Kind = 'info'; Pattern = 'disp\.mode: set timings: the commit failed \(0x[0-9a-f]{8}\), failed port mask 0x[0-9a-f]+: the unchanged path\(s\) of target mask 0x[0-9a-f]+ report 0xe' }
        @{ Id = 'vis'; From = 'inject:klog'; Kind = 'info'; After = 'disp\.mode: port 0 commit: [0-9]+x[0-9]+ clk [0-9]+ khz failed at step 4 '; Pattern = 'disp\.vidpn: visibility: ' }
        @{ Id = 'putback'; From = 'inject:klog'; Kind = 'info'; Pattern = 'is put back by the os after the commit-fail recovery' }
      )
    }
  )
}
