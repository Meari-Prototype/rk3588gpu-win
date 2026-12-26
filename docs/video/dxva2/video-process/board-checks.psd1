# DXVA2 视频处理与 DXVA-HD 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-D9V-VP'
  Title   = 'DXVA2 video processing and DXVA-HD in the x64 and x86 processes: every case within tolerance, draw lines and no rejects in the user-mode driver log'
  Minutes = 3
  # 两个架构各在控制台会话里运行一次探针（离屏表面，不开探针窗口）；转会话的计划任务起一个控制台窗口，探针结束时消失。
  Visible = 'static'
  Screen  = 'A console window (dark background, light title bar, no text) appears once for each probe architecture and closes when the probe ends; the probe itself draws only to offscreen surfaces.'
  # 改动到模块的对应：驱动源码在 mesa 树（同目录 README.md 的“代码位置”），探针的两组在本仓库的 mesa\tests\vdecprobe\。
  Paths   = @(
    'src/gallium/frontends/d3d10umd/video/D3D9VideoProcess.cpp'
    'src/gallium/frontends/d3d10umd/video/D3D9VideoState.h'
    'src/gallium/frontends/d3d10umd/video/D3D9VideoCaps.h'
    'mesa/tests/vdecprobe/vdecprobe_d3d9vp.h'
    'mesa/tests/vdecprobe/vdecprobe_vp.h'
  )
  Slices  = @(
    # vp-arch：testing.md“开发板测试”第 1、2、4 步在 x64 与 x86 两种进程里各做一次（ARM64 一次在视频回归的 dec-d3d9 一步里）。
    # 每个架构一步：在控制台会话里起 vdecprobe -d3d9vp -dxvahd（D3D9 各组照视频回归在会话 1 运行），等它退出后按它的
    # 进程号取 C:\rock5t\tmp\d3d10umd-<pid>.log，只摘视频处理的行（加前缀 UMDLOG）。按进程号取是为了不混进同一时刻
    # dwm 等进程的日志。判据：
    #   1. 末行 RESULT 的 fail=0、exit=0，探针进程退出码 0；两组没有一项 FAIL 或 SKIP（前提 d9_adapter、d9_device 也算），
    #      主路径的几项（解出第一帧直接交给 VideoProcessBlt、DXVA-HD 原尺寸、RGA3 路径、普通渲染目标输出）逐项 PASS；
    #   2. 用户态驱动日志有 video: VideoProcessorBlt draw 行，没有三个入口的 REJECT 行，没有 reason=no-pipe 与
    #      reason=surface-usage（输出表面两个用途位都没带）；逐行处理器收到隔行帧时的 NOT-APPLIED 行只记录；
    #   3. 内核日志没有 E 级的行、页错误与超时恢复。
    # 前提：视频单元按驱动缺省上电（Parameters\VideoEnable、VideoRga 没写或 1），适配器类键的 VideoDecodeH264 为 1
    # （d9_*_nv12_601 与 d9_vp_decoded 要解出 H.264 的第一帧）；控制台用户已登录由 Needs 判。
    # 本切片不写开关、不重启 GPU 设备。
    @{
      Name      = 'vp-arch'
      Seconds   = 120
      Why       = 'Not measured on the board yet. Two console-session runs (x64 and x86) of vdecprobe -d3d9vp -dxvahd, about 20 cases each; the ARM64 run of the same groups inside the video regression dec-d3d9 step took part of its 21.6 s together with -d3d11mf, -d3d9caps, -d3d9dec and -d3d9mf; each console step adds the scheduled-task start, the log read and the kernel log, so about 30 to 40 s per architecture, budget 120 s.'
      Needs     = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the D3D9 groups run there)' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) };',
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoRga='' + (Read-Sw $p ''VideoRga''); ''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'rga.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRga=' }
          @{ Id = 'rga.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRga=(?!(absent|1)$)' }
          @{ Id = 'h264.on'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=1$' }
        )
      }
      Steps     = @(
        @{ Name = 'vp'; Session = 'console'; PerArch = $true; Arches = @('x64', 'x86'); Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp''; $o = ''C:\rock5t\tmp\d9vp-{arch}.txt''; $p = Start-Process -FilePath ''{probe}\vdecprobe.exe'' -ArgumentList ''-d3d9vp'',''-dxvahd'' -NoNewWindow -Wait -PassThru -RedirectStandardOutput $o; Get-Content -LiteralPath $o; ''EXIT '' + $p.ExitCode; $l = ''C:\rock5t\tmp\d3d10umd-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $l) { Get-Content -LiteralPath $l | Select-String -SimpleMatch -Pattern ''VideoProcess'', ''REJECT'', ''NOT-APPLIED'' | ForEach-Object { ''UMDLOG '' + $_.Line } } else { ''UMDLOG no log file '' + $l }') }
      )
      Checks    = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>；EXIT 是探针的进程退出码。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.exit'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        # 两组的每一项（含前提 d9_adapter、d9_device）都不能是 FAIL 或 SKIP：testing.md 第 1、2 步要求每一例都在容差 3 之内。
        @{ Id = '{arch}.no-fail-skip'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'absent'; Pattern = '^TEST d9_\S+ (FAIL|SKIP)' }
        @{ Id = '{arch}.decoded'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'match'; Pattern = '^TEST d9_vp_decoded PASS' }
        @{ Id = '{arch}.vp-601'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'match'; Pattern = '^TEST d9_vp_nv12_601 PASS' }
        @{ Id = '{arch}.vp-rga'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'match'; Pattern = '^TEST d9_vp_rga_nv12_x8r8g8b8 PASS' }
        @{ Id = '{arch}.hd-601'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'match'; Pattern = '^TEST d9_hd_nv12_601 PASS' }
        @{ Id = '{arch}.hd-rt'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'match'; Pattern = '^TEST d9_hd_rt_output PASS' }
        @{ Id = '{arch}.hd-rga'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'match'; Pattern = '^TEST d9_hd_rga_nv12_x8r8g8b8 PASS' }
        # 用户态驱动日志：取到了这一进程的日志，有绘制行，没有拒绝行与两种“输出表面不能画”的原因。
        @{ Id = '{arch}.umd.log'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'absent'; Pattern = '^UMDLOG no log file ' }
        @{ Id = '{arch}.umd.draw'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'match'; Pattern = '^UMDLOG .*video: VideoProcessorBlt draw ' }
        @{ Id = '{arch}.umd.reject'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'absent'; Pattern = '^UMDLOG .*video: VideoProcess(or)?Blt(HD)? REJECT' }
        @{ Id = '{arch}.umd.surface'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'absent'; Pattern = '^UMDLOG .*reason=(no-pipe|surface-usage)' }
        @{ Id = '{arch}.umd.not-applied'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'info'; Pattern = '^UMDLOG .*NOT-APPLIED' }
        @{ Id = '{arch}.umd.calls'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'info'; Pattern = '^UMDLOG .*(CreateVideoProcessDevice|SetVideoProcessRenderTarget|CreateVideoProcessor|SetVideoProcessBltState|SetVideoProcessStreamState)' }
        @{ Id = '{arch}.tests'; ForEach = 'arch'; From = 'vp-{arch}'; Kind = 'info'; Pattern = '^TEST d9_' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'vp-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
