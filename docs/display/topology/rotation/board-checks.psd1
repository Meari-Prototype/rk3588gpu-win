# 屏幕旋转的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板测试"一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 文件级 Paths 必须写：不写时运行器取同目录 README"代码位置"表第一列，本模块那一列写的是内容名，不是路径。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-TOP-ROT'
  Title   = 'Screen rotation: rotate the primary display to 90 degrees and back; the commit carries the rotation and every primary surface description reports rotation -1 with a real refresh rate'
  Minutes = 3
  Visible = 'static'
  Screen  = 'The desktop; rotating to 90 degrees and back blanks the display about 1 s each time and redraws the desktop upright or sideways; no test picture.'
  Paths   = @('driver/alloc.c', 'driver/dispout_vidpn.c', 'tools/board/display-mode.ps1')
  Slices  = @(
    # testing.md"开发板测试"的第 2～4 步：存下开始时的拓扑，转 90°（日志有 commit 的 rot 2，主表面的描述行旋转 -1、刷新率不是
    # 0/0），读一次 -Query，再转回 0°（rot 1），片末按存下的文件恢复拓扑。描述行经 alloc.c 的 RkgDxgkDescribeAllocation（旋转
    # 经 RKG_CORE_HOOKS.DispRotation、共享表面的刷新率经 DispRefreshRate）；期望值都由读数推出，不写死尺寸、源号与刷新率。
    @{
      Name     = 'rotate-describe'
      Minutes  = 3
      Visible  = 'static'
      Screen   = 'The desktop; rotating to 90 degrees and back blanks the display about 1 s each time and redraws the desktop upright or sideways; no test picture.'
      Seconds  = 180
      Why      = 'two display-mode.ps1 rotations measured about 10 to 20 s each with the kernel log and a 3 s settle, one -Query read, and the topology save and restore at both ends (about 30 s together)'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (display-mode.ps1 changes the display configuration there)' }
      )
      Steps    = @(
        # 只读：存下开始时的显示配置，片末的 restore 按这个文件重建。
        @{ Name = 'save'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp\dsp-top-rot''; & ''{pkg}\display-topo.ps1'' -Mode save -File ''C:\rock5t\tmp\dsp-top-rot\topo.json'' *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''ROT TOPO '' + $_.Line.Trim() }') }
        # 转 90°：脚本的 request: 一行写对换后的宽高，RESULT 行 failed=no；内核日志覆盖整步。
        @{ Name = 'rot90'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Rotate 90 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|^ *request:'' | ForEach-Object { ''ROT90 '' + $_.Line.Trim() }; Start-Sleep -Seconds 3') }
        # 只读：转过之后的尺寸与方向（只记录）。
        @{ Name = 'query'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Query *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|sourceMode'' | ForEach-Object { ''ROTQ '' + $_.Line.Trim() }') }
        # 转回 0°。
        @{ Name = 'rot0'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '& ''{pkg}\display-mode.ps1'' -Rotate 0 *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT|^ *request:'' | ForEach-Object { ''ROT0 '' + $_.Line.Trim() }; Start-Sleep -Seconds 3') }
        # 片末一定做：按 save 存下的文件恢复开始时的拓扑。文件不存在时恢复行记 none。
        @{ Name = 'restore'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; Finally = $true
          Args = @('-NoProfile', '-Command', '$f = ''C:\rock5t\tmp\dsp-top-rot\topo.json''; if (Test-Path -LiteralPath $f) { & ''{pkg}\display-topo.ps1'' -Mode restore -File $f *>&1 | Out-String -Stream | Select-String -Pattern ''^ *RESULT'' | ForEach-Object { ''ROT BACK '' + $_.Line.Trim() } } else { ''ROT BACK none: no saved topology file '' + $f }') }
      )
      Checks   = @(
        @{ Id = 'saved'; From = 'save'; Kind = 'match'; Pattern = '^ROT TOPO *RESULT mode=save validate=none apply=none verify=ok' }
        # 两次旋转的结果行都成功。
        @{ Id = 'rot90.result'; From = 'rot90'; Kind = 'match'; Pattern = '^ROT90 *RESULT action=rotate .* failed=no' }
        @{ Id = 'rot0.result'; From = 'rot0'; Kind = 'match'; Pattern = '^ROT0 *RESULT action=rotate .* failed=no' }
        # 转 90° 的提交带 rot 2；转回之后 rot 1（源号随主显示器，不写死）。
        @{ Id = 'rot90.commit'; From = 'rot90:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: commit: source [0-9]+ #[0-9]+ [0-9]+x[0-9]+ stride [0-9]+ fmt [0-9]+ (\(pinned fmt [0-9]+[^)]*\) )?rot 2 -> visible' }
        @{ Id = 'rot0.commit'; From = 'rot0:klog'; Kind = 'match'; Pattern = 'disp\.vidpn: commit: source [0-9]+ #[0-9]+ [0-9]+x[0-9]+ stride [0-9]+ fmt [0-9]+ (\(pinned fmt [0-9]+[^)]*\) )?rot 1 -> visible' }
        # 转 90° 之后主表面的描述行（标准主表面或共享主表面，每一条都记）：旋转 -1、刷新率不是 0/0。
        @{ Id = 'rot90.describe'; From = 'rot90:klog'; Kind = 'match'; Pattern = 'alloc: describe #[0-9]+ \S+ \([a-z ]+ main\) flags 0x[0-9a-f]+: [0-9]+x[0-9]+ fmt [0-9]+ refresh [1-9][0-9]*/[1-9][0-9]* rotation -1' }
        @{ Id = 'rot90.describe-bad'; From = 'rot90:klog'; Kind = 'absent'; Pattern = 'alloc: describe #[0-9]+ \S+ \([a-z ]+ main\) flags 0x[0-9a-f]+: .*(refresh 0/[0-9]+ rotation|rotation (?!-1\b))' }
        @{ Id = 'rot0.describe-bad'; From = 'rot0:klog'; Kind = 'absent'; Pattern = 'alloc: describe #[0-9]+ \S+ \([a-z ]+ main\) flags 0x[0-9a-f]+: .*(refresh 0/[0-9]+ rotation|rotation (?!-1\b))' }
        # 旋转后的源与目标尺寸核对没有拒绝，路径支持信息没有报错。
        @{ Id = 'rot90.mismatch'; From = 'rot90:klog'; Kind = 'absent'; Pattern = 'does not match target .* rejected' }
        @{ Id = 'rot0.mismatch'; From = 'rot0:klog'; Kind = 'absent'; Pattern = 'does not match target .* rejected' }
        @{ Id = 'rot90.support'; From = 'rot90:klog'; Kind = 'absent'; Pattern = 'update scaling/rotation support failed' }
        @{ Id = 'rot0.support'; From = 'rot0:klog'; Kind = 'absent'; Pattern = 'update scaling/rotation support failed' }
        @{ Id = 'klog90'; From = 'rot90:klog'; Kind = 'klog-clean' }
        @{ Id = 'klog0'; From = 'rot0:klog'; Kind = 'klog-clean' }
        @{ Id = 'request'; From = 'rot90'; Kind = 'info'; Pattern = '^ROT90 *request:' }
        @{ Id = 'query'; From = 'query'; Kind = 'info'; Pattern = '^ROTQ ' }
        @{ Id = 'back'; From = 'restore'; Kind = 'match'; Pattern = '^ROT BACK *RESULT mode=restore .* verify=ok' }
      )
    }
  )
}
