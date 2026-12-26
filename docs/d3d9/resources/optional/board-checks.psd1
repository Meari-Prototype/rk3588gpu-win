# D3D9 资源可选入口的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“上板测试”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 本切片没有开关：D3D9 前端的跟踪由进程环境变量 D3D10UMD_D3D9_TRACE=1 打开，只对这一个探针进程有效。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# d3d9probe -ropt 在功能等级 9_3 的 D3D11 设备（被测侧）与同等级的 WARP 设备（参照侧）上各做四项，结果相同才通过；
# 另在 D3D9Ex 设备上记录单色卷积与一位格式的回答（ropt_conv，只记录、计入 pass）。不显示窗口、不交帧。
# 探针的结论只说明运行时的行为对；走哪一个驱动接口由探针进程的用户态驱动日志回答。开发板实测（30.26.1212.1519）9_3
# 设备走 D3D11 驱动接口：UpdateSubresource 落到 D3D11 一侧的 ResourceUpdateSubResourceUP（日志 "UMD ResourceUpdateSubResourceUP"），
# 没有 D3D9 UpdateSubresourceUP 与 D3D9 discard 行（README 的"谁会调这四个入口"）。判据按这个实测核对路径：D3D11 入口被调到，
# D3D9 两个入口没有被调到（被调到说明运行时换了路径，要重看 README 的结论）。
@{
  Schema  = 2
  Module  = 'D9-RES-OPT'
  Title   = 'D3D9 optional resource entries: d3d9probe -ropt on every architecture, and on feature level 9_3 UpdateSubresource reaches the D3D11 driver interface, not the D3D9 one'
  Minutes = 2
  # none 表示不出画面：纹理、缓冲与渲染目标都是离屏资源，读回后比对。
  Visible = 'none'
  Paths   = @(
    'mesa/tests/d3d9probe/'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9ResOpt.h'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable.h'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the D3D9 runtime needs the interactive desktop)' }
  )
  Slices  = @(
    @{
      Name    = 'ropt'
      Seconds = 120
      Why     = 'estimated: one console step per staged probe architecture (25 to 33 s measured for other console steps, the probe itself takes a few seconds)'
      # 每个架构一步：在控制台会话里起 d3d9probe -ropt，等它退出后按它的进程号取 C:\rock5t\tmp\d3d10umd-<pid>.log，
      # 只摘这几个入口与 E_NOTIMPL 两类行（加前缀 UMD）。按进程号取是为了不混进同一时刻 dwm 等进程的日志。
      Steps   = @(
        @{ Name = 'ropt'; Session = 'console'; PerArch = $true; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180; KernelLog = $true
           Args = @('-NoProfile', '-Command', '$o = ''C:\rock5t\tmp\d9ropt-{arch}.txt''; $env:D3D10UMD_D3D9_TRACE = ''1''; $p = Start-Process -FilePath ''{probe}\d3d9probe.exe'' -ArgumentList ''-ropt'' -NoNewWindow -Wait -PassThru -RedirectStandardOutput $o; Get-Content -LiteralPath $o; ''EXIT '' + $p.ExitCode; $l = ''C:\rock5t\tmp\d3d10umd-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $l) { Get-Content -LiteralPath $l | Select-String -Pattern ''UpdateSubresourceUP|D3D9 discard:|Discard data=|SetConvolutionKernelMono|ComposeRects|E_NOTIMPL'' | ForEach-Object { ''UMD '' + $_.Line } } else { ''UMD no log file '' + $l }') }
      )
      Checks  = @(
        # 探针：四项两侧相同，卷积一项只记录。d3d9probe 的 RESULT 行没有 skip= 字段，probe-result 判法不适用。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=ropt( |$)' }
        @{ Id = '{arch}.exit'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = '{arch}.items'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'match'; Count = 4; Pattern = '^TEST ropt_(update_full|update_box|update_buf|discard) +PASS' }
        @{ Id = '{arch}.log'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'absent'; Pattern = '^UMD no log file ' }
        # 驱动接口：9_3 设备的 UpdateSubresource 落到 D3D11 入口；D3D9 的两个入口不被调到；没有 E_NOTIMPL。
        @{ Id = '{arch}.update'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'match'; Pattern = '^UMD ResourceUpdateSubResourceUP$' }
        @{ Id = '{arch}.d3d9'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'absent'; Pattern = '^UMD .*D3D9 (UpdateSubresourceUP #[0-9]+|discard): ' }
        @{ Id = '{arch}.notimpl'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'absent'; Pattern = '^UMD .*E_NOTIMPL' }
        # 卷积与按位合成：能力位不报、一位格式不在格式表里，运行时先挡掉，两个入口预期不被调到；读数只记录。
        @{ Id = '{arch}.conv'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'info'; Pattern = '(test=ropt_conv |^UMD .*(SetConvolutionKernelMono|ComposeRects))' }
        @{ Id = '{arch}.level'; ForEach = 'arch'; From = 'ropt-{arch}'; Kind = 'info'; Pattern = 'test=ropt_level ' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'ropt-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
