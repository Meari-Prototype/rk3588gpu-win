# 帧写入与缓冲的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 只读驱动自己给出的计数：包根的 hrx-check.ps1 先跑 smoke（设备、开关、驱动结论与日志，不满足即停），再跑 perf：
#   按 hrxdiag signal 锁定的宽高与四舍五入的交帧率（隔行时场率 ÷ 2），用 ffmpeg dshow 逐个格式（NV12、YUY2、RGB32）
#   采集 2 秒并丢弃输出，采集中读 hrxdiag ready 的 perf 行（驱动最近一秒的交帧率、输入画面数、转换最长用时、丢帧与
#   FIFO 上溢）。perf 开始前跑一次 ffmpeg -list_options 读驱动报的子类型，-Fmt 里驱动没报的格式判 SKIP（不判 FAIL）。
# 判据：帧率在锁定交帧率的 ±2% 之内（驱动按样本间隔计的"最近一秒"相差一个样本约 1.7%）、丢帧 0、转换最长用时小于
#   一个交帧间隔（1e6 × 交帧率分母 ÷ 分子 微秒）；期望值都由锁定的时序推出，不写死分辨率。ffmpeg 在
#   C:\rock5t\tools\ffmpeg.exe。
# 每个 hrx-check 步骤两条判据：probe-result 读末行 RESULT（fail 0、exit 0、pass 不少于 1），absent 核对没有 ERR 行。
#   末行为 INVALID（没有信号源、有 5V 而 TMDS 时钟为 0、另有应用在采集、开发板上没有 ffmpeg）或 SKIP（时序超出能力、
#   驱动没报这个像素格式）时切片级 SkipWhen 成立，切片判 INVALID（skipped），读数在 ENV、SKIP 行与转储里。输出的写法见
#   docs\hdmi-rx\capture\controller\testing.md 的"末行与错误行"。SkipWhen 另认 hrx-check 分四类之前的 smoke 末行
#   "STOP ready: not ready: no source on HDMI IN (no 5V)"：那时没有 5V 也写 STOP，旧证据回放时按 INVALID 判。
@{
  Schema  = 2
  Module  = 'HRX-CAP-FDMA'
  Title   = 'Frame DMA and format conversion keep up with the locked frame rate in NV12, YUY2 and RGB32 without drops.'
  Minutes = 1
  Visible = 'none'
  Slices  = @(
    # perf：smoke 约 3 秒，三种格式各约 4 秒（启动 ffmpeg、采集 2 秒、停止）；实测约 22 秒。
    @{
      Name    = 'perf'
      Minutes = 1
      Seconds = 60
      Steps   = @(
        @{ Name = 'smoke'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'smoke') }
        @{ Name = 'perf'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'perf', '-Fmt', 'nv12,yuyv422,bgr0', '-Sec', '2') }
      )
      SkipWhen = @(
        @{ Id = 'smoke-invalid'; From = 'smoke'; Present = @('(?m)^HRXCHECK smoke (INVALID |STOP ready: not ready: no source on HDMI IN \(no 5V\))')
          Text = 'smoke: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN)' }
        @{ Id = 'smoke-skip'; From = 'smoke'; Present = @('(?m)^HRXCHECK smoke SKIP ')
          Text = 'smoke: the source timing is beyond the capture limits (the SKIP line gives the readings)' }
        @{ Id = 'perf-invalid'; From = 'perf'; Present = @('(?m)^HRXCHECK perf INVALID ')
          Text = 'perf: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN or another application capturing)' }
        @{ Id = 'perf-skip'; From = 'perf'; Present = @('(?m)^HRXCHECK perf SKIP ')
          Text = 'perf: the source timing is beyond the capture limits or the driver does not offer one of the requested formats (the SKIP line gives the readings)' }
      )
      Checks  = @(
        @{ Id = 'smoke'; From = 'smoke'; Kind = 'probe-result' }
        @{ Id = 'smoke-errors'; From = 'smoke'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'smoke-end'; From = 'smoke'; Kind = 'info'; Pattern = '^HRXCHECK smoke ' }
        @{ Id = 'pass'; From = 'perf'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'perf'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'perf'; Kind = 'info'; Pattern = '^HRXCHECK perf ' }
        @{ Id = 'issues'; From = 'perf'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'signal'; From = 'perf'; Kind = 'info'; Pattern = '^SIGNAL ' }
        @{ Id = 'reading'; From = 'perf'; Kind = 'info'; Pattern = '^PERF ' }
      )
    }
    # frame：先跑 smoke（前提），再 hrxdiag frame compare（模式 2）导出两块原始帧与第一块的三份转换。
    # 实测约 59.4 秒（两次导出各约 2 秒，整片含 smoke 与等待约 10 秒）。
    @{
      Name    = 'frame'
      Minutes = 2
      Seconds = 75
      Why     = 'measured on the board: 59.4 s for the frame slice (smoke, two exports and three format conversions); budget 75 s'
      Steps   = @(
        @{ Name = 'smoke'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'smoke') }
        @{ Name = 'frame'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'frame') }
      )
      SkipWhen = @(
        @{ Id = 'smoke-invalid'; From = 'smoke'; Present = @('(?m)^HRXCHECK smoke (INVALID |STOP ready: not ready: no source on HDMI IN \(no 5V\))')
          Text = 'smoke: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN)' }
        @{ Id = 'smoke-skip'; From = 'smoke'; Present = @('(?m)^HRXCHECK smoke SKIP ')
          Text = 'smoke: the source timing is beyond the capture limits (the SKIP line gives the readings)' }
        @{ Id = 'frame-invalid'; From = 'frame'; Present = @('(?m)^HRXCHECK frame INVALID ')
          Text = 'frame: a premise is not met (the ENV line gives the readings, for example another application capturing or no 5V)' }
        @{ Id = 'frame-skip'; From = 'frame'; Present = @('(?m)^HRXCHECK frame SKIP ')
          Text = 'frame: the source is not BGR24, the picture is moving or the driver could not export the three conversions (the SKIP line gives the readings)' }
      )
      Checks  = @(
        @{ Id = 'smoke'; From = 'smoke'; Kind = 'probe-result' }
        @{ Id = 'smoke-errors'; From = 'smoke'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'smoke-end'; From = 'smoke'; Kind = 'info'; Pattern = '^HRXCHECK smoke ' }
        @{ Id = 'pass'; From = 'frame'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'frame'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'frame'; Kind = 'info'; Pattern = '^HRXCHECK frame ' }
        @{ Id = 'issues'; From = 'frame'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'picture'; From = 'frame'; Kind = 'info'; Pattern = '^FRAME picture ' }
        @{ Id = 'compare'; From = 'frame'; Kind = 'info'; Pattern = '^FRAME compare ' }
        @{ Id = 'metrics'; From = 'frame'; Kind = 'info'; Pattern = '^STAT hrx-check case=frame (coverage=|picture=noise)' }
        @{ Id = 'metrics-more'; From = 'frame'; Kind = 'info'; Pattern = '^STAT hrx-check case=frame (fresh=|format=|grid_changes=)' }
      )
    }
  )
}
