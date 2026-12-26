# 解码交换链的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 只运行 d3d11probe -dswap：在主显示器正中开一个 960x540 的无边框窗口，4 层 NV12 解码纹理数组建解码交换链，
# 每 500 ms 交下一层（层号 0、1、2、3 循环），共 12 秒。层号不为 0 的帧经驱动的合成路线交出时，探针进程的用户态
# 驱动日志（C:\rock5t\tmp\d3d10umd-<进程号>.log）先写一行 "PresentCb(comp): decode swap chain slice <k> of <n>
# presented as the whole allocation"（前 3 次全记，DxgiFns.cpp 的 PresentCbSubmit），没有交出时写
# "PresentCb(comp) skipped"。步骤在控制台会话里起探针、等它退出，再按它的进程号只摘这两类行，不混进 dwm 的日志。
# 合成进程取到哪一层（dwm 日志里视频处理器输入视图的起始层）不在这里判：dwm 的日志与探针的进程号对不上，只能人工对照。
# 画面：深灰底（约 26,26,31）加一个 48x48 的青绿方块，方块的位置每 500 ms 跳一次，底色不变，1 秒内变化不超过 2 次，按 slow 记。
@{
  Schema  = 2
  Module  = 'D3D-PRES-DSWAP'
  Title   = 'Decode swap chain: d3d11probe -dswap presents every slice of a 4-slice NV12 array and the driver hands slices 1 to 3 to the compose path as the whole allocation'
  Minutes = 1
  Visible = 'slow'
  Screen  = 'A borderless 960x540 dark grey window in the middle of the main display with one 48x48 teal square that jumps to the next slice position every 500 ms for 12 seconds.'
  Paths   = @(
    'mesa/tests/d3d11probe/'
    'src/gallium/frontends/d3d10umd/DxgiFns.cpp'
    'src/gallium/frontends/d3d10umd/common/UmdPolicy.h'
  )
  Needs   = @(
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the probe shows a DirectComposition window there)' }
  )
  Slices  = @(
    @{
      Name    = 'slices'
      # 探针 12 s，加建设备、建交换链与控制台步骤的投递取回（约 25～33 s）。
      Seconds = 60
      Steps   = @(
        @{ Name = 'dswap'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$o = ''C:\rock5t\tmp\dswap''; Remove-Item -LiteralPath "$o.out", "$o.err" -ErrorAction SilentlyContinue; $p = Start-Process -FilePath ''{pkg}\d3d11probe.exe'' -ArgumentList ''-dswap'', ''-seconds'', ''12'' -NoNewWindow -Wait -PassThru -RedirectStandardOutput "$o.out" -RedirectStandardError "$o.err"; Get-Content -LiteralPath "$o.out" -ErrorAction SilentlyContinue | ForEach-Object { ''PROBE '' + $_ }; Get-Content -LiteralPath "$o.err" -ErrorAction SilentlyContinue | ForEach-Object { ''PROBEERR '' + $_ }; ''EXIT '' + $p.ExitCode; $l = ''C:\rock5t\tmp\d3d10umd-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $l) { Select-String -LiteralPath $l -Pattern ''PresentCb\(comp\)'' | ForEach-Object { ''UMD '' + $_.Line } } else { ''UMD-MISSING '' + $l }') }
      )
      Checks  = @(
        # 探针判据 dswap：纹理与交换链建成、每次 PresentBuffer 回 S_OK、至少交 2 x 层数次。
        @{ Id = 'result'; From = 'dswap'; Kind = 'match'; Pattern = '^PROBE TEST dswap +PASS$' }
        @{ Id = 'exit'; From = 'dswap'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'presents'; From = 'dswap'; Kind = 'match'; Pattern = '^PROBE\s+dswap present total=[0-9]+ failed=0\b' }
        # 层号不为 0 的帧交出成功（逐帧行前 25 次全打）。
        @{ Id = 'slice-present'; From = 'dswap'; Kind = 'match'; Pattern = '^PROBE\s+dswap present n=[0-9]+ slice=[1-9][0-9]* hr=0x00000000$' }
        # 驱动按合成路线交整份分配：层号不为 0 的那一行至少一条，没有被判定挡下的帧。
        @{ Id = 'umd.log'; From = 'dswap'; Kind = 'absent'; Pattern = '^UMD-MISSING ' }
        @{ Id = 'umd.slice'; From = 'dswap'; Kind = 'match'; Pattern = '^UMD .*PresentCb\(comp\): decode swap chain slice [1-9][0-9]* of [0-9]+ presented as the whole allocation' }
        @{ Id = 'umd.skipped'; From = 'dswap'; Kind = 'absent'; Pattern = 'PresentCb\(comp\) skipped' }
        # 交出去之后回调的回答、合成状态与各层方块的坐标只记录。
        @{ Id = 'umd.cb'; From = 'dswap'; Kind = 'info'; Pattern = '^UMD .*PresentCb\(comp\) (ok|FAILED) ' }
        @{ Id = 'reading'; From = 'dswap'; Kind = 'info'; Pattern = '^PROBE\s+dswap (slice [0-9]+ marker|picture|swapchain|mode) ' }
        @{ Id = 'klog'; From = 'dswap:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
