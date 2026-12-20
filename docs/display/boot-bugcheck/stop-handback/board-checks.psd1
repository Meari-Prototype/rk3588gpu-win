# 停机交回的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“判据汇总”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 两个切片都靠重启 GPU 设备走停止设备与启动，读这一次重启的内核日志：
#   - both-restart：两个口都亮时重启一次（testing.md“双口交回与启动收尾的开发板判据”第 1、2 条，“通用开发板判据”第 3 条与
#     第 5 条）。交回入口被调时只接受“两个口都亮”的拒绝行，没被调时是普通停止的写回行；第二个口先关输出，待机回执按三种
#     处置之一（关之前已在待机、第一次就确认、再关一次确认），第一次没确认时必须有再关一次确认的行；停止汇总的扫描块与上下文
#     两个泄漏计数为 0。重启之后第一个口接管、第二个口没有推迟连接；启动预检发现 hdmi1 遗留时先收尾、清位成功、再复检
#     （没遗留时这几条判 SKIP）；gpudiag link 读到两个口都点亮。
#   - single-mask：开关 HdmiTestMask 写 2（第二个口的 HPD 按低读，dispout_hpd.h），只亮第一个口时重启一次（testing.md
#     “双口交回与启动收尾的开发板判据”第 3 条、“通用开发板判据”第 4 条）。系统调不调交回入口由系统定（testing.md 的验证记录：
#     同样的重启有时调、有时不调），没调时清黑、关光标、点亮保留口与交回行几条判 SKIP，原文写明；调了时交回保留第一个口，
#     交回行之前依次有清黑、两个口的光标窗口、保留口可见三行，清黑范围与交回行报出去的宽、高、行距相同。
# 两个口是不是都亮、第一个口有没有显示器都由 gpudiag link 的读数判（前提取不到判 INVALID），不写死显示器与口号。
# 原地升级（换驱动包）走的交回由 INS-HU-PROC:upgrade-once 判（hot-update-check.ps1 的 kernel.handback），本文件不再装一次包。
# 画面：重启 GPU 设备各黑一次；single-mask 写开关与恢复开关各重启一次，第二台显示器在开关生效期间无信号；不画测试图，按 static 记。
@{
  Schema  = 2
  Module  = 'DSP-BOOT-HAND'
  Title   = 'Stop hand back: both ports lit across a GPU device restart, and the single-port hand back cleanup when the system calls the entry'
  Minutes = 9
  Visible = 'static'
  Screen  = 'The desktops on both displays; every GPU device restart blanks them once and brings them back; single-mask leaves the second display without signal while its switch is set; no test pattern is drawn.'
  Paths   = @('driver/dispout_post.c', 'driver/dispout_core.c', 'driver/dispout_mode.c')
  Needs   = @(
    @{ Fact = 'display.paths'; Min = 1; Text = 'the first HDMI port shows the desktop (the premises below read gpudiag link for each port)' }
  )
  Slices  = @(
    # testing.md“双口交回与启动收尾的开发板判据”第 1、2 条，“通用开发板判据”第 3、5 条。
    @{
      Name    = 'both-restart'
      Minutes = 4
      Seconds = 210
      Why     = 'subject under test: the stop path and the start preflight run only when the GPU device stops and starts, so the slice restarts the GPU device once (the runner waits 30 s after it and polls the device state; measured 47 s in DSP-HDMI-P0SW) between two gpudiag link reads (about 25 to 33 s each as a service step); the second read waits up to 90 s for the hotplug thread to light the second port again'
      Steps   = @(
        # 重启之前两个口都点亮（gpudiag link 的 lit 一格）；任一口不亮时这一片不是“两个口都亮”的情形，判 INVALID。
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link')
          Capture = @(
            @{ Name = 'lit0'; Pattern = '^\s+port0: lit (?<value>on),'; Premise = 'The first HDMI port is lit before the restart (gpudiag link).' }
            @{ Name = 'lit1'; Pattern = '^\s+port1: lit (?<value>on),'; Premise = 'The second HDMI port is lit before the restart (gpudiag link): the both-ports case needs two monitors.' }
          ) }
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # 重启之后等热插拔线程把第二个口重新点亮。
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link')
          WaitFor = @{ Pattern = '^\s+port1: lit on,'; TimeoutSec = 90; IntervalSec = 5 } }
      )
      Checks  = @(
        # 停止一侧：交回入口没被调时是普通停止的写回行；被调时只许“两个口都亮”的拒绝（testing.md 通用判据第 3 条）。
        @{ Id = 'stop.path'; From = 'restart:klog'; Kind = 'match'; Pattern = '(?:disp\.post: stop\+release: target [0-9]+ -> keep port none \(both ports are lit;|disp: port 0 released)' }
        @{ Id = 'stop.refusal'; From = 'restart:klog'; Kind = 'absent'; Pattern = '-> keep port none \((?!both ports are lit;)' }
        @{ Id = 'stop.port1off'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.mode: port 1 off: link off, layer closed, vp restored \(wait hold [0-9]+\), phy1 reset, tx_on ' }
        @{ Id = 'stop.destroyed'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp: context destroyed' }
        # 第二个口的待机回执（通用判据第 5 条）：三种处置只记录是哪一种；第一次没确认时必须有再关一次确认的行，两次都没确认的 E 行不出现。
        @{ Id = 'stop.standby'; From = 'restart:klog'; Kind = 'info'; Pattern = 'disp\.vop2: port 1 (?:was already in standby before the close|standby was not confirmed by the close|standby confirmed on the second close)' }
        @{ Id = 'stop.second'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.vop2: port 1 standby confirmed on the second close: '
          SkipWhen = @{ From = 'restart:klog'; Absent = @('standby was not confirmed by the close')
            Text = 'the first close confirmed the port 1 standby or the port was already in standby, so there was no second close' } }
        @{ Id = 'stop.still'; From = 'restart:klog'; Kind = 'absent'; Pattern = 'standby still NOT confirmed after the second close' }
        @{ Id = 'stop.summary'; From = 'restart:klog'; Kind = 'match'; Pattern = 'stop device: disp leaks: scanout block 0, display context 0, ' }
        # 启动一侧（新起的这一次）：第一个口接管，第二个口没有推迟连接（通用判据第 3 条、双口判据第 1 条）。
        @{ Id = 'start.taken'; From = 'restart:klog'; Kind = 'match'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp: port 0 taken over: ' }
        @{ Id = 'start.deferred'; From = 'restart:klog'; Kind = 'absent'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'port 1 connect deferred' }
        # 启动预检发现 hdmi1 遗留时（双口判据第 2 条）：先走停设备的收尾，清位成功，再复检；没遗留时 SKIP。
        @{ Id = 'start.cleanup'; From = 'restart:klog'; Kind = 'order'; Before = 'port 1 start preflight: hdmi1 is still enabled'; After = 'port 1 start preflight recheck: '
          SkipWhen = @{ From = 'restart:klog'; Absent = @('port 1 start preflight: hdmi1 is still enabled')
            Text = 'the start preflight found no hdmi1 leftover, so the start cleanup did not run' } }
        @{ Id = 'start.clear'; From = 'restart:klog'; Kind = 'match'; Pattern = 'port 1 start preflight: hdmi1 enable clear succeeded \(dsp_if_en before 0x[0-9a-f]{8}, wrote 0x[0-9a-f]{8}, readback 0x[0-9a-f]{8}\)'
          SkipWhen = @{ From = 'restart:klog'; Absent = @('port 1 start preflight: hdmi1 enable clear ')
            Text = 'the start cleanup left the hdmi1 enable bit clear, so no clear was written' } }
        # 重启之后两个口都点亮（双口判据第 1 条）。
        @{ Id = 'after.port0'; From = 'after'; Kind = 'match'; Pattern = '^\s+port0: lit on,' }
        @{ Id = 'after.port1'; From = 'after'; Kind = 'match'; Pattern = '^\s+port1: lit on,' }
      )
    }
    # testing.md“双口交回与启动收尾的开发板判据”第 3 条（以重启 GPU 设备代替原地升级），“通用开发板判据”第 4 条。
    @{
      Name     = 'single-mask'
      Minutes  = 5
      Seconds  = 300
      Why      = 'diagnostic: HdmiTestMask bit1 reads the second port HPD as low so only the first port is lit without unplugging a cable; the switch is set and restored with a GPU device restart each (the second restart also clears a basic display adapter that an accepted hand back can leave, see the hot update procedure), plus the restart under test (measured 47 s each in DSP-HDMI-P0SW) and two gpudiag link reads'
      Switches = @(@{ Name = 'HdmiTestMask'; Value = 2; Scope = 'Parameters'; Restart = 'gpu-device' })
      Steps    = @(
        # 开关生效之后只有第一个口点亮：第一个口没有显示器时判 INVALID；第二个口仍亮说明开关没有生效，同样不是本片的情形。
        @{ Name = 'before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'link')
          Capture = @(
            @{ Name = 'lit0'; Pattern = '^\s+port0: lit (?<value>on),'; Premise = 'The first HDMI port is lit (gpudiag link).' }
            @{ Name = 'off1'; Pattern = '^\s+port1: lit (?<value>off),'; Premise = 'With HdmiTestMask = 2 the second HDMI port is not lit (gpudiag link).' }
          ) }
        @{ Name = 'restart'; Action = 'restart-gpu' }
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '& ''{pkg}\gpudiag.ps1'' link *>&1 | Out-String -Stream; & ''{pkg}\display-topo.ps1'' -Mode query *>&1 | Out-String -Stream')
          WaitFor = @{ Pattern = '^\s+port0: lit on,'; TimeoutSec = 90; IntervalSec = 5 } }
      )
      Checks   = @(
        # 交回入口被调与否只记录；被调时保留第一个口（入参目标 0 原样保留，入参是没接显示器的目标时改选第一个口）。
        @{ Id = 'called'; From = 'restart:klog'; Kind = 'info'; Pattern = 'disp\.post: stop\+release: target [0-9]+ -> keep port ' }
        @{ Id = 'keep0'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.post: stop\+release: target [0-9]+ -> keep port 0 \([^)]*\): firmware fb 0x[0-9a-f]{16} [0-9]+x[0-9]+ pitch [0-9]+ fmt [0-9]+ acpi [0-9]+, port 0 .*; the buffer is cleared to black, the cursor layer is off and the kept port is visible'
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart (StopDevice ran instead), so the hand-back cleanup lines cannot be judged here' } }
        @{ Id = 'black'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.post: stop\+release: firmware framebuffer 0x[0-9a-f]{16} cleared to black \([0-9]+x[0-9]+ pitch [0-9]+, [0-9]+ bytes through a write-combined mapping, unmapped\)'
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart, so there is no cleanup to judge' } }
        @{ Id = 'cursor0'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.post: stop\+release: the hardware cursor layer \(esmart3\) (?:is off \(region0_ctrl 0x[0-9a-f]{8}\)|was still on, now closed: .*readback win_en 0)'
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart, so there is no cleanup to judge' } }
        @{ Id = 'cursor1'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.post: stop\+release: the hardware cursor layer \(esmart1\) (?:is off \(region0_ctrl 0x[0-9a-f]{8}\)|was still on, now closed: .*readback win_en 0)'
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart, so there is no cleanup to judge' } }
        @{ Id = 'visible'; From = 'restart:klog'; Kind = 'match'; Pattern = 'disp\.post: stop\+release: port 0 window [0-9]+ (?:is already visible \(|visible: .*readback win_en 1)'
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart, so there is no cleanup to judge' } }
        # 各行的先后按 design.md 的顺序：第一个口的光标窗口 → 第二个口的光标窗口（第 6 步，关任何口之前确认光标关着）→ 清黑
        # → 保留口可见（第 11 步）→ 交回行；清黑与交回行按同一组宽、高、行距配对。
        @{ Id = 'order.cursor'; From = 'restart:klog'; Kind = 'order'; Before = 'the hardware cursor layer \(esmart1\)'; After = 'cleared to black \('
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart, so there is no cleanup to judge' } }
        @{ Id = 'order.cursor1'; From = 'restart:klog'; Kind = 'order'; Before = 'the hardware cursor layer \(esmart3\)'; After = 'the hardware cursor layer \(esmart1\)'
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart, so there is no cleanup to judge' } }
        @{ Id = 'order.visible'; From = 'restart:klog'; Kind = 'order'; Before = 'cleared to black \('; After = 'stop\+release: port 0 window [0-9]+ '
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart, so there is no cleanup to judge' } }
        @{ Id = 'order.geometry'; From = 'restart:klog'; Kind = 'order'; Key = 'geo'
          Before = 'stop\+release: firmware framebuffer 0x[0-9a-f]{16} cleared to black \((?<geo>[0-9]+x[0-9]+ pitch [0-9]+),'
          After = 'stop\+release: target [0-9]+ -> keep port 0 \([^)]*\): firmware fb 0x[0-9a-f]{16} (?<geo>[0-9]+x[0-9]+ pitch [0-9]+) fmt '
          SkipWhen = @{ From = 'restart:klog'; Absent = @('disp\.post: stop\+release: target ')
            Text = 'the system did not call the hand-back entry on this GPU device restart, so there is no cleanup to judge' } }
        # 交回入口被调或没被调都不许有交回失败的拒绝行（只亮一个口时没有“两个口都亮”的理由）。
        @{ Id = 'refusal'; From = 'restart:klog'; Kind = 'absent'; Pattern = '-> keep port none \(' }
        @{ Id = 'start.taken'; From = 'restart:klog'; Kind = 'match'; After = 'rk3588gpu [0-9.]+ loaded \('; Pattern = 'disp: port 0 taken over: ' }
        @{ Id = 'after.port0'; From = 'after'; Kind = 'match'; Pattern = '^\s+port0: lit on,' }
        # 交回被受理时系统可能留下基本显示适配器（testing.md“单口原地升级后的交回判据”第 2 条），只记录；恢复开关的那一次重启把它清掉。
        @{ Id = 'after.basic'; From = 'after'; Kind = 'info'; Pattern = 'ROOT[\\#]BASICDISPLAY' }
      )
    }
  )
}
