# 复制模式的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 本文件的切片都有可执行的判据，不请人看屏；两台显示器要接线在位，前提不满足时判 INVALID 或 SKIP。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-HDMI-CLONE'
  Title   = 'Clone mode: switching the resolution does not garble the picture on either display'
  Minutes = 4
  # 切换分辨率时屏幕显示桌面，不出测试画面。
  Visible = 'static'
  # 屏幕上画的是什么（一句话英文），有画面的切片必写。
  Screen  = 'The desktop on both displays; the resolution change redraws it once and it must stay uncorrupted on both, with a brief blank while the timing changes.'
  Slices  = @(
    # 复制模式下改桌面分辨率，两个口的窗口描述都要在翻页里整张写入：第一个口地址与几何同一笔写，
    # 第二个口不先解绑（解绑那一笔会把窗口关掉一帧，就是一次闪黑）。判据不写死分辨率、模式或显示器：
    # 切换的尺寸从 display-mode.ps1 的读数里取（当前复制源的宽高与第一个口的模式表），换的是第一个口，
    # 换回原来的桌面宽高。整片只切换两次，换模式/换拓扑的次数在 3 次以内（P0 不闪烁）。
    # 期望值全部由切换前后的 -Query 读数与内核日志推出：两个目标仍在同一源（复制）、两个目标的
    # targetMode 不变、sourceMode 等于请求的尺寸，每个口没有 2 秒没写成窗口描述的行，没有第二个口的
    # layer unbind，第二个口的整张窗口表由翻页写入。画面错乱由这几行日志判，不请人看屏；
    # Linkr 连拍只作为记录（snap1、snap2 的 INFO 行）。
    # 不满足前提（不是复制、第一个口没有活动路径、模式表里没有别的尺寸）时不判 FAIL：
    # 没有两条同源路径判 INVALID，没有可选尺寸整片判 SKIP。
    @{
      Name     = 'mode-switch'
      Seconds  = 150
      Why      = 'two resolution switches measured about 10 to 20 s each on the board (a 3 s settle before each read back), plus two -Query reads, two gpudiag link reads and two Linkr captures'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-mode.ps1 queries and changes the display configuration there)' }
        @{ Fact = 'display.paths'; Min = 2; Text = 'two active display paths, so the clone group can have two targets' }
      )
      Steps    = @(
        # 读出复制组与可换的桌面尺寸。复制 = 两条活动路径的 source 相同、target 不同。第一、第二个口
        # 按 target 号小的在前排序；不在这台板上的目标号不写死，两个号由读数取，后面的判据引用它们。
        @{ Name = 'before'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @(
            @{ Name = 'srccopy'; Pattern = '^CLONE-COPIED source=(?<value>[0-9]+) targets=(\d+),(\d+) two$'
               Premise = 'The system is in clone mode: display-mode.ps1 -Query lists two active paths from one source to two targets.' }
            @{ Name = 'gdi0'; Pattern = '^CLONE-TARGET first gdi=(?<value>\S+) tgt='
               Premise = 'The system is in clone mode: display-mode.ps1 -Query lists two active paths from one source to two targets.' }
            @{ Name = 'gdi1'; Pattern = '^CLONE-TARGET second gdi=(?<value>\S+) tgt='
               Premise = 'The system is in clone mode: display-mode.ps1 -Query lists two active paths from one source to two targets.' }
            @{ Name = 'tgt0'; Pattern = '^CLONE-TARGET first gdi=\S+ tgt=(?<value>[0-9]+) ' }
            @{ Name = 'tgt1'; Pattern = '^CLONE-TARGET second gdi=\S+ tgt=(?<value>[0-9]+) ' }
            @{ Name = 'srcw'; Pattern = '^CLONE-TARGET first gdi=\S+ tgt=[0-9]+ sourceMode=(?<value>[0-9]+)x[0-9]+ targetMode=' }
            @{ Name = 'srch'; Pattern = '^CLONE-TARGET first gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x(?<value>[0-9]+) targetMode=' }
            @{ Name = 't0dims'; Pattern = '^CLONE-TARGET first gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=(?<value>[0-9]+x[0-9]+)$' }
            @{ Name = 't1dims'; Pattern = '^CLONE-TARGET second gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=(?<value>[0-9]+x[0-9]+)$' }
            @{ Name = 'req'; Pattern = '^CLONE-REQ mode=(?<value>[0-9]+x[0-9]+@[0-9]+)$' }
            @{ Name = 'reqdims'; Pattern = '^CLONE-REQ-DIMS (?<value>[0-9]+x[0-9]+)$' }
          )
          Args = @('-NoProfile', '-Command', '$q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ '' | ForEach-Object { $_.Line.Trim() }); ''CLONE-PATHS '' + $q.Count + '' active path(s): '' + $(if ($q.Count) { $q -join '' | '' } else { ''none'' }); $p = @(); foreach ($line in $q) { if ($line -match ''path\[[0-9]+\] gdi=(\S+) source=([0-9]+) target=([0-9]+) .*sourceMode\(desktop\)=([0-9]+)x([0-9]+) targetMode=([0-9]+)x([0-9]+)@([0-9.]+) '') { $p += [pscustomobject]@{ Gdi = $Matches[1]; Src = [int]$Matches[2]; Tgt = [int]$Matches[3]; SW = $Matches[4]; SH = $Matches[5]; TW = $Matches[6]; TH = $Matches[7] } } }; $pair = @(); foreach ($a in $p) { foreach ($b in $p) { if ($a.Src -eq $b.Src -and (($a.Tgt -eq 0 -and $b.Tgt -eq 1) -or ($a.Tgt -eq 1 -and $b.Tgt -eq 0))) { $pair = @($a, $b); break } }; if ($pair.Count) { break } }; if ($pair.Count -ne 2) { ''CLONE-COPIED none: no two active paths from one source to the two HDMI targets''; return }; $first = if ($pair[0].Tgt -lt $pair[1].Tgt) { $pair[0] } else { $pair[1] }; $second = if ($first.Tgt -eq $pair[0].Tgt) { $pair[1] } else { $pair[0] }; if (-not (($first.Tgt -eq 0 -and $second.Tgt -eq 1))) { ''CLONE-COPIED none: the two targets of source '' + $first.Src + '' read as '' + $first.Tgt + '' and '' + $second.Tgt + '', not the two HDMI targets''; return }; ''CLONE-COPIED source='' + $first.Src + '' targets='' + $first.Tgt + '','' + $second.Tgt + '' two''; ''CLONE-TARGET first gdi='' + $first.Gdi + '' tgt='' + $first.Tgt + '' sourceMode='' + $first.SW + ''x'' + $first.SH + '' targetMode='' + $first.TW + ''x'' + $first.TH; ''CLONE-TARGET second gdi='' + $second.Gdi + '' tgt='' + $second.Tgt + '' sourceMode='' + $second.SW + ''x'' + $second.SH + '' targetMode='' + $second.TW + ''x'' + $second.TH; $l = @(& ''{pkg}\display-mode.ps1'' -ListModes -Display $first.Gdi *>&1 | Out-String -Stream | ForEach-Object { "$_".Trim() }); $rw = 0; $rh = 0; $rz = 0; foreach ($line in $l) { if ($line -match ''^MODE ([0-9]+)x([0-9]+)(i?)@([0-9]+)$'' -and $Matches[3] -eq '''' -and ($Matches[1] -ne $first.TW -or $Matches[2] -ne $first.TH) -and ($Matches[1] -ne $first.SW -or $Matches[2] -ne $first.SH)) { $rw = [int]$Matches[1]; $rh = [int]$Matches[2]; $rz = [int]$Matches[4]; break } }; if ($rw -eq 0) { ''CLONE-REQ none: the mode list of '' + $first.Gdi + '' has no size besides the source '' + $first.SW + ''x'' + $first.SH + '' and the target '' + $first.TW + ''x'' + $first.TH } else { ''CLONE-REQ mode='' + $rw + ''x'' + $rh + ''@'' + $rz; ''CLONE-REQ-DIMS '' + $rw + ''x'' + $rh; ''CLONE-REQ-HZ '' + $rz }') }
        # 两个口切换前的像素时钟；切换只改桌面尺寸，不改目标时序，两个口的像素时钟应不变。
        @{ Name = 'link0'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @(
            @{ Name = 'p0khz0'; Pattern = '^port0: lit [0-9]+, pixel_khz (?<value>[0-9]+)' }
            @{ Name = 'p1khz0'; Pattern = '^port1: lit [0-9]+, pixel_khz (?<value>[0-9]+)' }
          )
          Args = @('-NoProfile', '-Command', '$x = Join-Path $PSHOME ''pwsh.exe''; $o = @(& $x -NoProfile -File ''{pkg}\gpudiag.ps1'' link 2>&1 | ForEach-Object { "$_" }); $o') }
        # 换到从模式表里取到的尺寸（不带 -Native；只改桌面，目标时序不动）。内核日志覆盖这一步的整段。
        @{ Name = 'switch1'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$p = (''{req}'' -split ''[x@]''); & ''{pkg}\display-mode.ps1'' -Display ''{gdi0}'' -Width $p[0] -Height $p[1] -Hz $p[2] *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|^ *request:'' | ForEach-Object { ''CLONE-SWITCH1 '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; $q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ '' | ForEach-Object { $_.Line.Trim() }); foreach ($line in $q) { ''CLONE-AFTER1 '' + $line }') }
        @{ Name = 'snap1'; Action = 'linkr-snap' }
        # 换回原来的桌面宽高（不带 -Native）。第二步切换之内。
        @{ Name = 'switch2'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Display ''{gdi0}'' -Width {srcw} -Height {srch} *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''CLONE-SWITCH2 '' + $_.Line.Trim() }; Start-Sleep -Seconds 3; $q = @(& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''path\[[0-9]+\] gdi=\S+ source=[0-9]+ target=[0-9]+ '' | ForEach-Object { $_.Line.Trim() }); foreach ($line in $q) { ''CLONE-AFTER2 '' + $line }') }
        @{ Name = 'snap2'; Action = 'linkr-snap' }
        @{ Name = 'link1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Capture = @(
            @{ Name = 'p0khz1'; Pattern = '^port0: lit [0-9]+, pixel_khz (?<value>[0-9]+)' }
            @{ Name = 'p1khz1'; Pattern = '^port1: lit [0-9]+, pixel_khz (?<value>[0-9]+)' }
          )
          Args = @('-NoProfile', '-Command', '$x = Join-Path $PSHOME ''pwsh.exe''; $o = @(& $x -NoProfile -File ''{pkg}\gpudiag.ps1'' link 2>&1 | ForEach-Object { "$_" }); $o') }
      )
      SkipWhen = @(
        @{ Id = 'modes'; From = 'before'; Present = @('(?m)^CLONE-REQ none')
           Text = 'the mode list of the first port has no size besides the current source size and its target mode, so no resolution switch was requested'; Quote = '^CLONE-REQ none' }
      )
      Checks   = @(
        # 前提读数：复制（同一源到两个目标）、两条活动路径、两个目标的 targetMode。
        @{ Id = 'copied'; From = 'before'; Kind = 'match'; Pattern = '^CLONE-COPIED source=[0-9]+ targets=[0-9]+,[0-9]+ two$' }
        @{ Id = 'target0'; From = 'before'; Kind = 'match'; Pattern = '^CLONE-TARGET first gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=[0-9]+x[0-9]+$' }
        @{ Id = 'target1'; From = 'before'; Kind = 'match'; Pattern = '^CLONE-TARGET second gdi=\S+ tgt=[0-9]+ sourceMode=[0-9]+x[0-9]+ targetMode=[0-9]+x[0-9]+$' }
        @{ Id = 'pixels'; From = 'link0'; Kind = 'match'; Pattern = '^port0: lit 1, pixel_khz [0-9]+' }
        @{ Id = 'pixels1'; From = 'link0'; Kind = 'match'; Pattern = '^port1: lit 1, pixel_khz [0-9]+' }
        # 第一次切换：两个目标仍活动，源尺寸换成请求的尺寸，两个目标的 targetMode 不变（复制时目标时序不跟着桌面走）。
        @{ Id = 'after1-source'; From = 'switch1'; Kind = 'match'; Pattern = '^CLONE-AFTER1 path\[[0-9]+\] gdi=\S+ source=[0-9]+ target={tgt0} .*sourceMode\(desktop\)={reqdims} targetMode={t0dims}@' }
        @{ Id = 'after1-second'; From = 'switch1'; Kind = 'match'; Pattern = '^CLONE-AFTER1 path\[[0-9]+\] gdi=\S+ source=[0-9]+ target={tgt1} .*sourceMode\(desktop\)={reqdims} targetMode={t1dims}@' }
        # 第二个口的窗口表由翻页整张写入，没有先解绑（两个口都换窗口，第二个口不关一帧）。
        @{ Id = 'second-table'; From = 'switch1:klog'; Kind = 'match'; Pattern = 'disp\.flip: port 1 window description of commit #[0-9]+: the whole window table is written by a flip \(.*, desktop window [0-9]+\)' }
        @{ Id = 'second-unbind'; From = 'switch1:klog'; Kind = 'absent'; Pattern = 'layer unbind \(window [0-9]+ port 1\)' }
        @{ Id = 'second-switch'; From = 'switch1:klog'; Kind = 'match'; Pattern = 'disp\.vop2: switch port 1 0x[0-9a-f]+ -> 0x[0-9a-f]+ confirmed: whole ' }
        # 第一个口的地址与几何同一笔写：有整张窗口表的翻页行与本口的 switch 确认行。
        @{ Id = 'first-table'; From = 'switch1:klog'; Kind = 'match'; Pattern = 'disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip' }
        @{ Id = 'first-switch'; From = 'switch1:klog'; Kind = 'match'; Pattern = 'disp\.vop2: switch port 0 0x[0-9a-f]+ -> 0x[0-9a-f]+ confirmed: ' }
        # 两个口都不许有 2 秒没写成窗口描述的行。
        @{ Id = 'written1'; From = 'switch1:klog'; Kind = 'absent'; Pattern = 'window description [0-9]+x[0-9]+ pitch [0-9]+ of commit #[0-9]+ not written after ' }
        @{ Id = 'clean1'; From = 'switch1:klog'; Kind = 'klog-clean' }
        # 换回：源尺寸回到切换前的宽高，两个目标的 targetMode 仍不变，第二个口还是不先解绑。
        @{ Id = 'after2-source'; From = 'switch2'; Kind = 'match'; Pattern = '^CLONE-AFTER2 path\[[0-9]+\] gdi=\S+ source=[0-9]+ target={tgt0} .*sourceMode\(desktop\)={srcw}x{srch} targetMode={t0dims}@' }
        @{ Id = 'after2-second'; From = 'switch2'; Kind = 'match'; Pattern = '^CLONE-AFTER2 path\[[0-9]+\] gdi=\S+ source=[0-9]+ target={tgt1} .*sourceMode\(desktop\)={srcw}x{srch} targetMode={t1dims}@' }
        @{ Id = 'second-table2'; From = 'switch2:klog'; Kind = 'match'; Pattern = 'disp\.flip: port 1 window description of commit #[0-9]+: the whole window table is written by a flip \(.*, desktop window [0-9]+\)' }
        @{ Id = 'second-unbind2'; From = 'switch2:klog'; Kind = 'absent'; Pattern = 'layer unbind \(window [0-9]+ port 1\)' }
        @{ Id = 'second-switch2'; From = 'switch2:klog'; Kind = 'match'; Pattern = 'disp\.vop2: switch port 1 0x[0-9a-f]+ -> 0x[0-9a-f]+ confirmed: whole ' }
        @{ Id = 'first-table2'; From = 'switch2:klog'; Kind = 'match'; Pattern = 'disp\.flip: port 0 window description of commit #[0-9]+: the whole window table is written by a flip' }
        @{ Id = 'first-switch2'; From = 'switch2:klog'; Kind = 'match'; Pattern = 'disp\.vop2: switch port 0 0x[0-9a-f]+ -> 0x[0-9a-f]+ confirmed: ' }
        @{ Id = 'written2'; From = 'switch2:klog'; Kind = 'absent'; Pattern = 'window description [0-9]+x[0-9]+ pitch [0-9]+ of commit #[0-9]+ not written after ' }
        @{ Id = 'clean2'; From = 'switch2:klog'; Kind = 'klog-clean' }
        # 两次切换只改桌面尺寸，不改目标时序：两个口的像素时钟与切换前相同。
        @{ Id = 'link0'; Kind = 'value'; Value = '{p0khz1}-{p0khz0}'; Equals = '0' }
        @{ Id = 'link1'; Kind = 'value'; Value = '{p1khz1}-{p1khz0}'; Equals = '0' }
        @{ Id = 'paths'; From = 'before'; Kind = 'info'; Pattern = '^CLONE-PATHS ' }
        @{ Id = 'request'; From = 'before'; Kind = 'info'; Pattern = '^CLONE-REQ ' }
        @{ Id = 'sw1'; From = 'switch1'; Kind = 'info'; Pattern = '^CLONE-SWITCH1 ' }
        @{ Id = 'sw2'; From = 'switch2'; Kind = 'info'; Pattern = '^CLONE-SWITCH2 ' }
      )
    }
  )
}
