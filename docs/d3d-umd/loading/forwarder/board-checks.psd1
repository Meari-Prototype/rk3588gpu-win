# D3D 用户态驱动转发 DLL 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的开发板步骤第 1～4 条；第 5、6 条（各进程装了哪几件、原地升级）与第 7 条
# （d3d11probe -appsel）不在本文件。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D3D-LOAD-FWD'
  Title   = 'The ARM64X forwarder of the D3D user-mode driver: views, imports, the loaded entity per machine and the export surface'
  Minutes = 2
  # 只装载与解析 DLL，不建设备，屏幕上不绘制。
  Visible = 'none'
  Paths   = @('umdfwd/')
  Slices  = @(
    # shim：包里的检查工具对已装的 wddm\rk3588gpu_umd.dll 各跑一次。
    #   peview：两个视图、没有转发导出、导入只有 KERNEL32.dll。
    #   arm64、x64：shimcheck 在原生进程与 x64 模拟进程里各装一次垫片，核对装到同目录的哪一份实体。
    #   slash：同一个 shimcheck-arm64 改用正斜杠写的路径（reference.md：分隔符可以是反斜杠或正斜杠），结论相同。
    #   fwd：fwdcheck 按运行时的标志核对导出面。
    @{
      Name    = 'shim'
      Seconds = 60
      Why     = 'five read-only shim checks (peview, shimcheck arm64 and x64, the slash path, fwdcheck); PASS runs on the board measured 34.6, 5.5 and 5.0 s (median 5.5 s), budget 60 s'
      Steps   = @(
        @{ Name = 'peview'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\umdfwd\peview.ps1', '-Quiet', '-Path', '{pkg}\wddm\rk3588gpu_umd.dll') }
        @{ Name = 'arm64'; Session = 'service'; Exe = '{pkg}\umdfwd\shimcheck-arm64.exe'; Args = @('{pkg}\wddm\rk3588gpu_umd.dll', '-d3d'); TimeoutSec = 60 }
        @{ Name = 'x64'; Session = 'service'; Exe = '{pkg}\umdfwd\shimcheck-x64.exe'; Args = @('{pkg}\wddm\rk3588gpu_umd.dll', '-d3d'); TimeoutSec = 60 }
        @{ Name = 'slash'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '& ''{pkg}\umdfwd\shimcheck-arm64.exe'' (''{pkg}\wddm\rk3588gpu_umd.dll'' -replace ''\\'', ''/'') -d3d; exit $LASTEXITCODE') }
        @{ Name = 'fwd'; Session = 'service'; Exe = '{pkg}\umdfwd\fwdcheck-arm64.exe'; Args = @('{pkg}\wddm\rk3588gpu_umd.dll', '-shim'); TimeoutSec = 60 }
      )
      Checks  = @(
        @{ Id = 'peview.views'; From = 'peview'; Kind = 'match'; Count = 2; Pattern = '^VIEW ' }
        @{ Id = 'peview.forwarded'; From = 'peview'; Kind = 'absent'; Pattern = '^VIEW .*forwarded=(?!0\b)' }
        @{ Id = 'peview.imports'; From = 'peview'; Kind = 'absent'; Pattern = '^VIEW .*imports=(?!KERNEL32\.dll(\s|$))' }
        @{ Id = 'arm64.load'; From = 'arm64'; Kind = 'match'; Pattern = '^SHIMCHECK-LOAD .*machine=0xAA64' }
        @{ Id = 'arm64.call'; From = 'arm64'; Kind = 'match'; Pattern = '^SHIMCHECK-CALL D3DKMTCloseAdapter\(hAdapter=0\) ret=0x\S+ ok' }
        @{ Id = 'arm64.entity'; From = 'arm64'; Kind = 'match'; Pattern = '^SHIMCHECK-ENTITY path="rk3588gpu_umd_arm64\.dll" loaded=1 machine=0xAA64 same_dir=1' }
        @{ Id = 'arm64.result'; From = 'arm64'; Kind = 'match'; Pattern = '^RESULT pass' }
        @{ Id = 'x64.load'; From = 'x64'; Kind = 'match'; Pattern = '^SHIMCHECK-LOAD .*machine=0x8664' }
        @{ Id = 'x64.entity'; From = 'x64'; Kind = 'match'; Pattern = '^SHIMCHECK-ENTITY path="rk3588gpu_umd_x64\.dll" loaded=1 .*same_dir=1' }
        @{ Id = 'x64.result'; From = 'x64'; Kind = 'match'; Pattern = '^RESULT pass' }
        @{ Id = 'slash.entity'; From = 'slash'; Kind = 'match'; Pattern = '^SHIMCHECK-ENTITY path="rk3588gpu_umd_arm64\.dll" loaded=1 machine=0xAA64 same_dir=1' }
        @{ Id = 'slash.result'; From = 'slash'; Kind = 'match'; Pattern = '^RESULT pass' }
        @{ Id = 'fwd.summary'; From = 'fwd'; Kind = 'match'; Pattern = '^FWDCHECK-SUMMARY names=(\d+) forwarded=0 resolved=\1 failed=0 targets=1 same_dir=1' }
        @{ Id = 'fwd.shim'; From = 'fwd'; Kind = 'match'; Pattern = '^FWDCHECK-SHIM forwarded=0 resolved_in_self=1' }
        @{ Id = 'fwd.result'; From = 'fwd'; Kind = 'match'; Pattern = '^RESULT pass' }
      )
    }
    # 垫片跟踪开关（shimcore.h 的 rk_trace_on）：进程的环境变量 RKSHIM_TRACE 恰为 1 时才写跟踪行，缺省关闭时不打开
    # 跟踪文件、不写标准错误。负载是包里的 vkmini（经系统的 Vulkan 装载器装 vulkan_panfrost.dll 垫片，再装实体），不建窗口。
    #   off：不设开关运行一次，记跟踪文件 C:\rock5t\tmp\vkshim-trace.log 运行前后的字节数与标准错误里的跟踪行数。
    #   on：同一进程环境里设 RKSHIM_TRACE=1 再运行一次，另把跟踪文件新增的部分逐行带 SHIMFILE 前缀写出。
    # 判据：off 一次文件不增长、标准错误没有 RKSHIM TRACE 行；on 一次文件增长，文件与标准错误都有 entity-load ok 一行；
    # 两次 vkmini 都以 0 退出。期望由同一次运行的前后读数推出，不依赖文件原有的内容。
    @{
      Name    = 'trace-switch'
      Seconds = 30
      Steps   = @(
        @{ Name = 'off'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Capture = @(
             @{ Name = 'off_grow'; Pattern = '^SHIMTRACE off .* grew=(?<value>\d+) ' }
             @{ Name = 'off_lines'; Pattern = '^SHIMTRACE off .* stderr_trace=(?<value>\d+) ' }
           )
           Args = @('-NoProfile', '-Command', @'
$f = 'C:\rock5t\tmp\vkshim-trace.log'
Remove-Item Env:\RKSHIM_TRACE -ErrorAction SilentlyContinue
$a = if (Test-Path -LiteralPath $f) { (Get-Item -LiteralPath $f).Length } else { 0 }
$o = @(& '{pkg}\vulkan\vkmini.exe' 2>&1 | ForEach-Object { "$_" }); $c = $LASTEXITCODE
$b = if (Test-Path -LiteralPath $f) { (Get-Item -LiteralPath $f).Length } else { 0 }
$o | ForEach-Object { 'VKMINI ' + $_ }
'SHIMTRACE off before=' + $a + ' after=' + $b + ' grew=' + ($b - $a) + ' stderr_trace=' + @($o | Where-Object { $_ -match 'RKSHIM TRACE' }).Count + ' exit=' + $c
'@) }
        @{ Name = 'on'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Capture = @{ Name = 'on_grow'; Pattern = '^SHIMTRACE on .* grew=(?<value>\d+) ' }
           Args = @('-NoProfile', '-Command', @'
$f = 'C:\rock5t\tmp\vkshim-trace.log'
$env:RKSHIM_TRACE = '1'
$a = if (Test-Path -LiteralPath $f) { (Get-Item -LiteralPath $f).Length } else { 0 }
$o = @(& '{pkg}\vulkan\vkmini.exe' 2>&1 | ForEach-Object { "$_" }); $c = $LASTEXITCODE
$b = if (Test-Path -LiteralPath $f) { (Get-Item -LiteralPath $f).Length } else { 0 }
$o | ForEach-Object { 'VKMINI ' + $_ }
if ($b -gt $a) {
  $s = [IO.File]::Open($f, 'Open', 'Read', 'ReadWrite'); try { [void]$s.Seek($a, 'Begin'); $buf = [byte[]]::new($b - $a); [void]$s.Read($buf, 0, $buf.Length) } finally { $s.Dispose() }
  [Text.Encoding]::UTF8.GetString($buf) -split '\r?\n' | Where-Object { $_ } | ForEach-Object { 'SHIMFILE ' + $_ }
}
'SHIMTRACE on before=' + $a + ' after=' + $b + ' grew=' + ($b - $a) + ' stderr_trace=' + @($o | Where-Object { $_ -match 'RKSHIM TRACE' }).Count + ' exit=' + $c
'@) }
      )
      Checks  = @(
        @{ Id = 'off.grow'; Kind = 'value'; Value = '{off_grow}'; Equals = 0 }
        @{ Id = 'off.stderr'; Kind = 'value'; Value = '{off_lines}'; Equals = 0 }
        @{ Id = 'off.exit'; From = 'off'; Kind = 'match'; Pattern = '^SHIMTRACE off .* exit=0$' }
        @{ Id = 'on.grow'; Kind = 'value'; Value = '{on_grow}'; Min = 1 }
        @{ Id = 'on.file'; From = 'on'; Kind = 'match'; Pattern = '^SHIMFILE RKSHIM TRACE pid=\d+ entity-load ok path=' }
        @{ Id = 'on.stderr'; From = 'on'; Kind = 'match'; Pattern = '^VKMINI RKSHIM TRACE pid=\d+ entity-load ok path=' }
        @{ Id = 'on.exit'; From = 'on'; Kind = 'match'; Pattern = '^SHIMTRACE on .* exit=0$' }
        @{ Id = 'on.lines'; From = 'on'; Kind = 'info'; Pattern = '^SHIMFILE ' }
      )
    }
  )
}
