# Windows 采集接口的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 只读驱动自己给出的计数：包根的 hrx-check.ps1 先跑 smoke（设备、开关、驱动结论与日志，不满足即停），再在控制台会话
#   里跑 edge：用 Edge 打开包根的 hrx-capture.html（Media Foundation 的 getUserMedia 路径），URL 带锁定的宽、高、扫描
#   方式与交帧率（隔行时场率 ÷ 2），页面按这些理想值打开，并把 Settings、Track delivered、Track total 三行每秒写进
#   窗口标题；脚本按本次 --user-data-dir 找浏览器进程、读以 HRXCAP 开头的标题，取第 4 秒以后的读数；随后关掉这次
#   启动的 Edge（关窗，3 秒后仍在则结束它的进程树），等 perf 行变成 none（采集引脚停止）。
# 判据：Settings 的宽高与帧率对锁定值（帧率 ±1%）；Track delivered 与 Track total 的平均不低于锁定交帧率的 95%；
#   关窗后 5 秒内释放。浏览器协商出别的时序判 SKIP（不判 FAIL）。
# 每个 hrx-check 步骤两条判据：probe-result 读末行 RESULT（fail 0、exit 0、pass 不少于 1），absent 核对没有 ERR 行。
#   末行为 INVALID（没有信号源、有 5V 而 TMDS 时钟为 0、另有应用在采集、开发板上没有 Edge）或 SKIP（时序超出能力、
#   浏览器协商出的时序与锁定值不同、浏览器没有 track.stats）时切片级 SkipWhen 成立，切片判 INVALID（skipped），
#   读数在 ENV、SKIP 行与转储里。
#   输出的写法见 docs\hdmi-rx\capture\controller\testing.md 的"末行与错误行"。SkipWhen 另认 hrx-check 分四类之前的
#   smoke 末行 "STOP ready: not ready: no source on HDMI IN (no 5V)"：那时没有 5V 也写 STOP，旧证据回放时按 INVALID 判。
# 画面：Edge 页面是深灰底、白字，<video> 里是信号源的画面，文字每秒更新一次，页面本身没有动画与颜色交替
#   （tools\board\hrx-capture.html 的文件头）。不需要有人在场。
@{
  Schema  = 2
  Module  = 'HRX-CAP-AVS'
  Title   = 'Edge captures the HDMI input at the locked frame rate and releases the device when the page closes.'
  Minutes = 1
  Visible = 'static'
  Screen  = 'An Edge page shows the still picture from the HDMI source and white text lines on dark grey that update once a second.'
  Slices  = @(
    # edge：smoke 约 3 秒，Edge 启动与读数 8 秒，关闭与释放不超过 5 秒。
    @{
      Name    = 'edge'
      Minutes = 1
      Seconds = 90
      Why     = 'the edge step runs in the console session through a scheduled task (start, wait, collect); measured 51.6 s and 62.1 s for the whole slice'
      Steps   = @(
        @{ Name = 'smoke'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'smoke') }
        @{ Name = 'edge'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'edge', '-Sec', '8') }
      )
      SkipWhen = @(
        @{ Id = 'smoke-invalid'; From = 'smoke'; Present = @('(?m)^HRXCHECK smoke (INVALID |STOP ready: not ready: no source on HDMI IN \(no 5V\))')
          Text = 'smoke: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN)' }
        @{ Id = 'smoke-skip'; From = 'smoke'; Present = @('(?m)^HRXCHECK smoke SKIP ')
          Text = 'smoke: the source timing is beyond the capture limits (the SKIP line gives the readings)' }
        @{ Id = 'edge-invalid'; From = 'edge'; Present = @('(?m)^HRXCHECK edge INVALID ')
          Text = 'edge: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN or another application capturing)' }
        @{ Id = 'edge-skip'; From = 'edge'; Present = @('(?m)^HRXCHECK edge SKIP ')
          Text = 'edge: the source timing is beyond the capture limits, the browser negotiated a timing other than the locked one, or the browser has no track.stats (the SKIP line gives the readings)' }
      )
      Checks  = @(
        @{ Id = 'smoke'; From = 'smoke'; Kind = 'probe-result' }
        @{ Id = 'smoke-errors'; From = 'smoke'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'smoke-end'; From = 'smoke'; Kind = 'info'; Pattern = '^HRXCHECK smoke ' }
        @{ Id = 'pass'; From = 'edge'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'edge'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'edge'; Kind = 'info'; Pattern = '^HRXCHECK edge ' }
        @{ Id = 'issues'; From = 'edge'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'settings'; From = 'edge'; Kind = 'info'; Pattern = '^EDGE settings ' }
        @{ Id = 'track'; From = 'edge'; Kind = 'info'; Pattern = '^EDGE fps ' }
        @{ Id = 'release'; From = 'edge'; Kind = 'info'; Pattern = '^EDGE (released after|not released within) ' }
        @{ Id = 'reading'; From = 'edge'; Kind = 'info'; Pattern = '^EDGE \+' }
      )
    }
  )
}
