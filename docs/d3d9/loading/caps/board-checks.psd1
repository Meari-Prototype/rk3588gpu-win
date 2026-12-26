# 能力与格式表的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# 本切片没有开关：D3D9 前端的跟踪由进程环境变量 D3D10UMD_D3D9_TRACE=1 打开，只对这一个探针进程有效。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D9-LOAD-CAPS'
  Title   = 'The D3D9 runtime keeps the HAL after reading the 47-row format table and the fixed-size caps answers, and d3d9probe -clear passes on every architecture.'
  Minutes = 2
  # none 表示不出画面：-clear 在隐藏窗口的离屏表面上清屏并读回。
  Visible = 'none'
  # 改动到模块的对应：驱动源码在 mesa 树，同目录 README.md 的“代码位置”写的是 mesa 树里的文件。
  Paths   = @(
    'mesa/tests/d3d9probe/'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9Caps.h'
    'src/gallium/frontends/d3d10umd/common/ArchCaps.h'
  )
  Slices  = @(
    @{
      Name     = 'caps'
      Switches = @()
      # 每个架构一步：在控制台会话里起 d3d9probe -clear，等它退出后按它的进程号取 C:\rock5t\tmp\d3d10umd-<pid>.log，
      # 只摘 GetCaps 与格式表自查两类行（加前缀 CAPS）。按进程号取是为了不混进同一时刻 dwm 等进程的日志。
      # 探针要在控制台会话（会话 1）运行，转会话由运行器做。
      Steps    = @(
        @{ Name = 'clear'; Session = 'console'; PerArch = $true; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
           Args = @('-NoProfile', '-Command', '$o = ''C:\rock5t\tmp\d9caps-{arch}.txt''; $env:D3D10UMD_D3D9_TRACE = ''1''; $p = Start-Process -FilePath ''{probe}\d3d9probe.exe'' -ArgumentList ''-clear'' -NoNewWindow -Wait -PassThru -RedirectStandardOutput $o; Get-Content -LiteralPath $o; ''EXIT '' + $p.ExitCode; $l = ''C:\rock5t\tmp\d3d10umd-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $l) { Get-Content -LiteralPath $l | Select-String -Pattern ''GetCaps|OpenAdapter: format table'' | ForEach-Object { ''CAPS '' + $_.Line } } else { ''CAPS no log file '' + $l }') }
      )
      Checks   = @(
        # 运行时没有停用 HAL：建设备、清屏与读回都过。d3d9probe 的 RESULT 行没有 skip= 字段，probe-result 判法不适用。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'clear-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=default( |$)' }
        @{ Id = '{arch}.exit'; ForEach = 'arch'; From = 'clear-{arch}'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = '{arch}.log'; ForEach = 'arch'; From = 'clear-{arch}'; Kind = 'absent'; Pattern = '^CAPS no log file ' }
        # 缺省格式表：裁后 43 行加 4 行视频格式，47 行 × 20 字节；末尾不带 (round-1)，即没有走退回表。
        @{ Id = '{arch}.formats'; ForEach = 'arch'; From = 'clear-{arch}'; Kind = 'match'; Pattern = '^CAPS .*GetCaps FORMATDATA bytes=940 count=47 ms=0x[0-9a-f]{8}$' }
        # 定长应答的四类（45、46、50、51）不再回 E_NOTIMPL；尺寸不对时回 E_INVALIDARG 并写 rejected 行。
        @{ Id = '{arch}.word'; ForEach = 'arch'; From = 'clear-{arch}'; Kind = 'absent'; Pattern = 'GetCaps: (unsupported type=(45|46|50|51) |type=(45|46|50|51) \S+ rejected )' }
        @{ Id = '{arch}.rule'; ForEach = 'arch'; From = 'clear-{arch}'; Kind = 'absent'; Pattern = 'OpenAdapter: format table breaks a D3D9 runtime rule' }
        # 运行时是否查询这四类、交的 DataSize 是多少，只记录（设计里写明尚未取得）。
        @{ Id = '{arch}.answered'; ForEach = 'arch'; From = 'clear-{arch}'; Kind = 'info'; Pattern = 'GetCaps type=(45|46|50|51) ' }
        @{ Id = '{arch}.unsupported'; ForEach = 'arch'; From = 'clear-{arch}'; Kind = 'info'; Pattern = 'GetCaps: unsupported type=' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'clear-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
