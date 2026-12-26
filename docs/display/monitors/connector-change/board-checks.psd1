# 连接变化的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"显示设置里的检测按钮"一节；"判据汇总"表引用这里的切片。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'DSP-MON-CCHG'
  Title   = 'Connector change: the Detect request of the display settings reaches the driver as POLLALL and changes no mode'
  Minutes = 1
  Visible = 'static'
  Screen  = 'The desktop as it is; nothing is drawn. If the system re-applies the same mode after the detect, the displays may go dark once for about 1 s and come back.'
  # 两个 DDI 与热插拔线程的核对行在 dispout_hpd.c，判定在 dispout_calc.c；开关与挂接在 dispout_core.c、ddi.c；
  # 队列与锁在 dispout_state.h（RKG_DISP 的 ConnChg 子结构，只经 dispout.h 包含）；
  # 触发与读回是 display-topo.ps1 的 detect 模式。改这些文件时选中本模块的切片。
  Paths   = @('driver/dispout_hpd.c', 'driver/dispout_calc.c', 'driver/dispout_calc.h', 'driver/dispout.h',
              'driver/dispout_state.h', 'driver/dispout_core.c', 'driver/ddi.c', 'tools/board/display-topo.ps1')
  Needs   = @(@{ Fact = 'display.paths'; Min = 1; Text = 'at least one display shows the desktop, so the detect has an active topology to keep' })
  Slices  = @(
    # 从缺省状态验证：不写开关、不重启，不需要人在场，也不改接线。
    # 步骤照显示设置的"检测"按钮调一次 D3DKMTPollDisplayChildren（hAdapter 0，标志 0x1A），前后各读一次活动路径，
    # 6 s 后逐条比（display-topo.ps1 文件头 detect 一条）。系统对本驱动发 DxgkDdiDisplayDetectControl(POLLALL)，驱动
    # 唤醒热插拔线程，这一拍采完写一行核对。期望值都由读数推出：不写死口数、显示器与模式。
    @{
      Name    = 'detect'
      Seconds = 30
      Why     = 'one console step: the console-session hand-off, display-topo detect (one active-path read, one synchronous D3DKMTPollDisplayChildren, a second read 6 s later, the same settle time as after APPLY) and the kernel log read; estimated from those parts, not yet measured as a whole'
      Steps   = @(
        @{ Name = 'detect'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90; KernelLog = $true
           Args = @('-NoProfile', '-File', '{pkg}\display-topo.ps1', '-Mode', 'detect') }
      )
      Checks  = @(
        # 检测调用回 0，6 s 后每条活动路径的源、位置、源模式与目标模式、旋转与缩放都与检测前相同，路径不多不少。
        @{ Id = 'result'; From = 'detect'; Kind = 'match'; Pattern = '^RESULT mode=detect validate=none apply=none verify=ok poll=0x00000000$' }
        # 请求经 dxgkrnl 到了驱动，驱动接受（POLLALL 的目标号是 0，非破坏位由系统给）。
        @{ Id = 'pollall'; From = 'detect:klog'; Kind = 'match'
           Pattern = 'disp\.cchg: detect control: type POLLALL\(2\) target 0 non-destructive [01] -> 0x00000000$' }
        # 热插拔线程被唤醒、三个来源采完：采样后的连接态与最后给系统的显示器状态一致。
        @{ Id = 'sampled'; From = 'detect:klog'; Kind = 'match'
           Pattern = 'disp\.cchg: poll: sampled on request: connected 0x[0-9a-f]+ of reported 0x[0-9a-f]+, given to the system as connected 0x[0-9a-f]+; 0 target\(s\) differ \(0x0\)$' }
        @{ Id = 'detect-reject'; From = 'detect:klog'; Kind = 'absent'; Pattern = 'disp\.cchg: detect control: reject: ' }
        @{ Id = 'queue-reject'; From = 'detect:klog'; Kind = 'absent'; Pattern = 'disp\.cchg: reject: ' }
        @{ Id = 'notify-fail'; From = 'detect:klog'; Kind = 'absent'; Pattern = 'disp\.cchg: DxgkCbIndicateConnectorChange\(' }
        @{ Id = 'clean'; From = 'detect:klog'; Kind = 'klog-clean' }
        # 只记录：检测前后的活动路径；这段时间里的入队与取走（连接态没变时应当没有）；系统有没有在检测之后重设模式
        # （有 set timings 行即重设过一次，verify 已核对模式没变）。
        @{ Id = 'paths'; From = 'detect'; Kind = 'info'; Pattern = '^(before|after) rk=' }
        @{ Id = 'queue'; From = 'detect:klog'; Kind = 'info'; Pattern = 'disp\.cchg: (queued|query:)' }
        @{ Id = 'timings'; From = 'detect:klog'; Kind = 'info'; Pattern = 'disp\.mode: set timings:' }
      )
    }
  )
}
