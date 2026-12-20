# 图形测试程序的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 程序、参数、画面与判据写在同目录 README.md，判据汇总表与原文写在 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# d3d11probe -hwfq 的上板由 DSP-SCAN-HWFQ:queue-late 运行与判定，本文件不重复。
@{
  Schema  = 2
  Module  = 'TST-BRD-PROBE'
  Title   = 'd3d11probe -pdur: the present duration queries succeed on the board and the 24 fps segment keeps its interval'
  Minutes = 1
  Visible = 'slow'
  Screen  = 'A borderless window covers the primary display: fixed dark gray (26,26,31) with one 48x48 teal square sliding sideways for about 2 s.'
  Paths   = @('mesa/tests/d3d11probe/')
  Slices  = @(
    # README.md 的 -pdur 一节：取 IDXGISwapChainMedia，对四个呈现时长各查一次最近可达值，第一个值的 smaller 非 0 时设成
    # 交换链的呈现时长，以 24 帧每秒提交 2 秒，最后复位成 0。窗口与画面同 -dflip，窗口第一次显示就是深灰底，不做整屏
    # 换色，画面里只有一个小方块平移（docs/testing/display-safety.md 允许的慢速变化）；交帧要交互桌面，在会话 1 运行。
    # 判据：四次查询都返回 S_OK（TEST pdur_query PASS），没有建窗口、交换链失败的 pdur_setup，末行 fail=0；用户态驱动回
    # 0/0 时 pdur_present 记 SKIP，非 0 时要 PASS（间隔中位数与设置值相差不超过 2%，探针自判），两种都只记录原文；
    # 内核日志没有页错误、超时恢复与 E 级行。不需要人在场：判据只读探针的结构化输出，不靠看屏。
    @{
      Name    = 'pdur'
      Seconds = 60
      Steps   = @(
        @{ Name = 'pdur'; Session = 'console'; Exe = '{probe}\d3d11probe.exe'; Args = @('-pdur'); TimeoutSec = 60; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'pdur'; Kind = 'probe-result' }
        @{ Id = 'media'; From = 'pdur'; Kind = 'match'; Pattern = 'pdur media QueryInterface\(IDXGISwapChainMedia\)=0x00000000' }
        @{ Id = 'queries'; From = 'pdur'; Kind = 'match'; Count = 4; Pattern = 'pdur query duration \d+: hr=0x00000000 ' }
        @{ Id = 'query'; From = 'pdur'; Kind = 'match'; Pattern = '^TEST pdur_query +PASS' }
        @{ Id = 'present'; From = 'pdur'; Kind = 'match'; Pattern = '^TEST pdur_present +(PASS|SKIP)' }
        @{ Id = 'nosetup'; From = 'pdur'; Kind = 'absent'; Pattern = '^TEST pdur_setup' }
        @{ Id = 'readings'; From = 'pdur'; Kind = 'info'; Pattern = 'pdur (query|set|present|reset) ' }
        @{ Id = 'klog'; From = 'pdur:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
