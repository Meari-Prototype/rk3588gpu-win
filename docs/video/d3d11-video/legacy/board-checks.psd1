# 旧格式解码接入（D3D11 与 DXVA2 的 MPEG-1/2、MPEG-4 Part 2、VP8）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的
# 文件头；由 tools\ci\board-run.ps1 读取。判据的文字说明写在同目录 testing.md 的“开发板测试”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-D11V-LEGCY'
  Title   = 'Legacy decode through D3D11 and DXVA2 with the main decoder unit switched off: the six legacy profiles are reported and decode on VDPU121 alone'
  Minutes = 4
  # D3D11 一步在会话 0 运行、不出画面；D3D9 一步在控制台会话里运行，转会话的计划任务起一个控制台窗口，探针结束时消失。
  Visible = 'static'
  Screen  = 'A console window (dark background, light title bar, no text) appears once for the D3D9 step and closes when the probe ends; the probe draws nothing.'
  # 改动到模块的对应：同目录 README.md“代码位置”里旧格式专有的几个文件（mesa 树，含公共层旧格式结束帧的 vcore_decode_legacy.cpp），加上探针的旧格式两组。
  Paths   = @(
    'src/rockchip/vcore/VideoLegacyState.h'
    'src/rockchip/vcore/VideoNativeState.h'
    'src/rockchip/vcore/VideoCaps.h'
    'src/rockchip/vcore/vcore_decode_legacy.cpp'
    'src/gallium/frontends/d3d10umd/video/VideoNativeNir.h'
    'mesa/tests/vdecprobe/vdecprobe_mpeg_d3d.h'
    'mesa/tests/vdecprobe/vdecprobe_d3d11_vp8.h'
  )
  Slices  = @(
    # vdec0-off：关掉主解码单元 vdec0（Parameters\VideoEnable = 0）、旧格式单元按缺省开（VideoLegacy 没写或 1）时，
    # VDPU121 的六行仍报出并能解（设计：旧格式解码器以 VDPU121 自己的上下文作主上下文，不要求 vdec0 在运行）。
    # 开关由运行器写入并重启 GPU 设备，组末写回原值再重启一次；这一配置就是被测对象。
    # 1. d3d11（会话 0）：vdecprobe -d3d11legacy（MPEG 一半与 VP8 一半，经 D3D11 视频接口解码，与内置参照逐块比对；
    #    组内前后读 0xE08，VDPU121 的完成计数增加、失败与超时不变）。探针退出后按它的进程号取用户态驱动日志
    #    C:\rock5t\tmp\d3d10umd-<pid>.log 的 video: caps summary 行（加前缀 CAPS）：读数 video-enable=0、节点映射里
    #    VDPU381=0 而 VDPU121 非 0；六个旧格式 profile 在 reported 里；H.264、HEVC 两行、VP9 两行与 AV1 在 not-reported
    #    里且原因是 node-unavailable（这四种格式要 vdec0 在运行，见 docs/video/d3d11-video/caps/reference.md）。
    # 2. d3d9（控制台会话，D3D9 各组照视频回归在会话 1 运行）：vdecprobe -d3d9mpeg2 经 DXVA2 解 MPEG-2，同样取
    #    d3d9ddi: video: caps summary 一行，判同样的节点映射与六行报出。
    # 两步的探针末行 RESULT fail=0、exit=0、进程退出码 0，内核日志干净。D3D9 一侧的 VP8 探针没有对应的组，不在这里判。
    @{
      Name      = 'vdec0-off'
      Seconds   = 180
      Why       = 'subject under test: Parameters\VideoEnable = 0 (vdec0 off) is the configuration under test, so the runner writes it and restarts the GPU device once at the start and once when restoring. Not measured on the board in this configuration: -d3d11legacy (34 items) and -d3d9mpeg2 (5 items) took part of the legacy decode checks on the board; with two GPU device restarts (about 20 s each), the console-session start and the kernel logs about 100 to 140 s, budget 180 s.'
      Switches  = @(
        @{ Name = 'VideoEnable'; Value = 0; Scope = 'Parameters'; Restart = 'gpu-device' }
      )
      Needs     = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the D3D9 group runs there)' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoLegacy='' + (Read-Sw $p ''VideoLegacy'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'legacy.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoLegacy=' }
          @{ Id = 'legacy.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoLegacy=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'd3d11'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp''; $o = ''C:\rock5t\tmp\legacy-d3d11.txt''; $p = Start-Process -FilePath ''{probe}\vdecprobe.exe'' -ArgumentList ''-d3d11legacy'' -NoNewWindow -Wait -PassThru -RedirectStandardOutput $o; Get-Content -LiteralPath $o; ''EXIT '' + $p.ExitCode; $l = ''C:\rock5t\tmp\d3d10umd-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $l) { Get-Content -LiteralPath $l | Select-String -SimpleMatch -Pattern ''video: caps summary'' | ForEach-Object { ''CAPS '' + $_.Line } } else { ''CAPS no log file '' + $l }') }
        @{ Name = 'd3d9'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp''; $o = ''C:\rock5t\tmp\legacy-d3d9.txt''; $p = Start-Process -FilePath ''{probe}\vdecprobe.exe'' -ArgumentList ''-d3d9mpeg2'' -NoNewWindow -Wait -PassThru -RedirectStandardOutput $o; Get-Content -LiteralPath $o; ''EXIT '' + $p.ExitCode; $l = ''C:\rock5t\tmp\d3d10umd-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $l) { Get-Content -LiteralPath $l | Select-String -SimpleMatch -Pattern ''video: caps summary'' | ForEach-Object { ''CAPS '' + $_.Line } } else { ''CAPS no log file '' + $l }') }
      )
      Checks    = @(
        # D3D11：解码结果与能力汇总行。
        @{ Id = 'd3d11.result'; From = 'd3d11'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'd3d11.exit'; From = 'd3d11'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'd3d11.log'; From = 'd3d11'; Kind = 'absent'; Pattern = '^CAPS no log file ' }
        @{ Id = 'd3d11.node-map'; From = 'd3d11'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*video: caps summary .* video-enable=0 running=[01] node-map VDPU381=0 VDPU981=[0-9]+ VEPU580=[0-9]+ VDPU121=[1-9][0-9]* ' }
        @{ Id = 'd3d11.mpeg2'; From = 'd3d11'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*video: caps summary .* reported=\[([^\]]*;)?MPEG-2[;\]]' }
        @{ Id = 'd3d11.mpeg1'; From = 'd3d11'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*video: caps summary .* reported=\[([^\]]*;)?MPEG-1[;\]]' }
        @{ Id = 'd3d11.mpeg2and1'; From = 'd3d11'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*video: caps summary .* reported=\[([^\]]*;)?MPEG-2 and 1[;\]]' }
        @{ Id = 'd3d11.mpeg4-sp'; From = 'd3d11'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*video: caps summary .* reported=\[([^\]]*;)?MPEG-4 Part 2 Simple[;\]]' }
        @{ Id = 'd3d11.mpeg4-asp'; From = 'd3d11'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*video: caps summary .* reported=\[([^\]]*;)?MPEG-4 Part 2 Advanced Simple[;\]]' }
        @{ Id = 'd3d11.vp8'; From = 'd3d11'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*video: caps summary .* reported=\[([^\]]*;)?VP8[;\]]' }
        @{ Id = 'd3d11.vdec0-rows'; From = 'd3d11'; Kind = 'match'; Min = 1
           Pattern = '^CAPS .*video: caps summary .* not-reported=\[(?=[^\]]*\bH\.264:node-unavailable)(?=[^\]]*HEVC Main:node-unavailable)(?=[^\]]*HEVC Main10:node-unavailable)(?=[^\]]*VP9 Profile 0:node-unavailable)(?=[^\]]*VP9 Profile 2:node-unavailable)(?=[^\]]*AV1 Main:node-unavailable)' }
        @{ Id = 'd3d11.summary'; From = 'd3d11'; Kind = 'info'; Pattern = '^CAPS ' }
        @{ Id = 'd3d11.klog'; From = 'd3d11:klog'; Kind = 'klog-clean' }
        # D3D9：MPEG-2 经 DXVA2 解码，汇总行（前缀 d3d9ddi:）同样只报六个旧格式行。
        @{ Id = 'd3d9.result'; From = 'd3d9'; Kind = 'match'; Count = 1; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'd3d9.exit'; From = 'd3d9'; Kind = 'match'; Count = 1; Pattern = '^EXIT 0$' }
        @{ Id = 'd3d9.log'; From = 'd3d9'; Kind = 'absent'; Pattern = '^CAPS no log file ' }
        @{ Id = 'd3d9.node-map'; From = 'd3d9'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*d3d9ddi: video: caps summary .* video-enable=0 running=[01] node-map VDPU381=0 VDPU981=[0-9]+ VEPU580=[0-9]+ VDPU121=[1-9][0-9]* ' }
        @{ Id = 'd3d9.mpeg2'; From = 'd3d9'; Kind = 'match'; Min = 1; Pattern = '^CAPS .*d3d9ddi: video: caps summary .* reported=\[([^\]]*;)?MPEG-2[;\]]' }
        @{ Id = 'd3d9.vdec0-rows'; From = 'd3d9'; Kind = 'match'; Min = 1
           Pattern = '^CAPS .*d3d9ddi: video: caps summary .* not-reported=\[(?=[^\]]*\bH\.264:node-unavailable)(?=[^\]]*AV1 Main:node-unavailable)' }
        @{ Id = 'd3d9.summary'; From = 'd3d9'; Kind = 'info'; Pattern = '^CAPS ' }
        @{ Id = 'd3d9.klog'; From = 'd3d9:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
