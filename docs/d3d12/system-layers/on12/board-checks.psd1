# 映射层（D3D11On12、D3D9On12）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 README.md 的“项”一节与 testing.md；手工运行用 tools\board\on12-run.ps1。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# d9on12-groups：d3d9probe -9on12 带可见画面的七组（-clear、-tri、-ff、-states、-tex、-const、-query）各运行一次。
# 11-26 这七组经 Blt 呈现时每组都有一次引擎复位、多组 fail，之后只复测过 -states。每组在会话 1 开 256x256 的
# 可见窗口，固定深灰底，画几幅静止画面、每幅保持约 1 秒并读回比对；相邻两组之间先停 2 秒（README 的“项”一节）。
# 判法与呈现的切片相同：末行 RESULT fail=0、退出码 0，内核日志干净（没有引擎复位、页错误与超时恢复）。
# 只运行 ARM64：映射层与本驱动之间的提交与呈现路径与进程架构无关；x86 只能运行不出窗口的两项。
@{
  Schema  = 2
  Module  = 'D12-LAYR-ON12'
  Title   = 'D3D9On12 on the board: the seven visible d3d9probe -9on12 groups render, read back and present without an engine reset'
  Minutes = 3
  Visible = 'slow'
  Screen  = 'A 256x256 window on a fixed dark grey background shows a few still test pictures per group, each held about one second; two seconds pass between groups.'
  Paths   = @(
    'mesa/tests/d3d9probe/'
    'src/gallium/frontends/d3d10umd/'
  )
  Slices  = @(
    @{
      Name    = 'd9on12-groups'
      Seconds = 180
      Why     = 'seven d3d9probe -9on12 groups of a few one-second still pictures each, plus a two-second gap and process start per group; budget 180 s'
      Steps   = @(
        @{ Name = 'clear'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; & ''{pkg}\d3d9probe.exe'' -9on12 -clear 2>&1; ''EXIT '' + $LASTEXITCODE') }
        @{ Name = 'tri'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; & ''{pkg}\d3d9probe.exe'' -9on12 -tri 2>&1; ''EXIT '' + $LASTEXITCODE') }
        @{ Name = 'ff'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; & ''{pkg}\d3d9probe.exe'' -9on12 -ff 2>&1; ''EXIT '' + $LASTEXITCODE') }
        @{ Name = 'states'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; & ''{pkg}\d3d9probe.exe'' -9on12 -states 2>&1; ''EXIT '' + $LASTEXITCODE') }
        @{ Name = 'tex'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; & ''{pkg}\d3d9probe.exe'' -9on12 -tex 2>&1; ''EXIT '' + $LASTEXITCODE') }
        @{ Name = 'const'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; & ''{pkg}\d3d9probe.exe'' -9on12 -const 2>&1; ''EXIT '' + $LASTEXITCODE') }
        @{ Name = 'query'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; & ''{pkg}\d3d9probe.exe'' -9on12 -query 2>&1; ''EXIT '' + $LASTEXITCODE') }
      )
      Checks  = @(
        @{ Id = 'clear.result'; From = 'clear'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=' }
        @{ Id = 'clear.exit'; From = 'clear'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'clear.klog'; From = 'clear:klog'; Kind = 'klog-clean' }
        @{ Id = 'tri.result'; From = 'tri'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=' }
        @{ Id = 'tri.exit'; From = 'tri'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'tri.klog'; From = 'tri:klog'; Kind = 'klog-clean' }
        @{ Id = 'ff.result'; From = 'ff'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=' }
        @{ Id = 'ff.exit'; From = 'ff'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'ff.klog'; From = 'ff:klog'; Kind = 'klog-clean' }
        @{ Id = 'states.result'; From = 'states'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=' }
        @{ Id = 'states.exit'; From = 'states'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'states.klog'; From = 'states:klog'; Kind = 'klog-clean' }
        @{ Id = 'tex.result'; From = 'tex'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=' }
        @{ Id = 'tex.exit'; From = 'tex'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'tex.klog'; From = 'tex:klog'; Kind = 'klog-clean' }
        @{ Id = 'const.result'; From = 'const'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=' }
        @{ Id = 'const.exit'; From = 'const'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'const.klog'; From = 'const:klog'; Kind = 'klog-clean' }
        @{ Id = 'query.result'; From = 'query'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=' }
        @{ Id = 'query.exit'; From = 'query'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'query.klog'; From = 'query:klog'; Kind = 'klog-clean' }
        # 各组的 TEST 行与 Present 的 SKIP 原因只记录。
        @{ Id = 'clear.items'; From = 'clear'; Kind = 'info'; Pattern = '^TEST ' }
        @{ Id = 'tri.items'; From = 'tri'; Kind = 'info'; Pattern = '^TEST ' }
        @{ Id = 'ff.items'; From = 'ff'; Kind = 'info'; Pattern = '^TEST ' }
        @{ Id = 'states.items'; From = 'states'; Kind = 'info'; Pattern = '^TEST ' }
        @{ Id = 'tex.items'; From = 'tex'; Kind = 'info'; Pattern = '^TEST ' }
        @{ Id = 'const.items'; From = 'const'; Kind = 'info'; Pattern = '^TEST ' }
        @{ Id = 'query.items'; From = 'query'; Kind = 'info'; Pattern = '^TEST ' }
      )
    }
  )
}
