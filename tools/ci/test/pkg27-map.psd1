# pkg27-map.psd1：把一次整包上板的证据目录（按段存放）对应到判据文件的步骤，供 tools\ci\board-run.ps1 -Replay 回放。
# 证据目录不入库（logs\board\ 被 .gitignore 排除），本文件只写相对路径。用法：
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -Replay <证据目录> -Map tools\ci\test\pkg27-map.psd1
# Facts 的出处（都在证据目录内）：
#   display.paths        disp\scanline.txt 的“2 on this adapter (targets 1,0)”
#   session.console  disp\scanline.txt 的“display config session 1”
#   probe.arches         d12\ 与 vkg\ 下各有 arm64 与 x64 两份输出
#   package.version      各段 summary.txt 首行的 board package
# Modules 的键：第 1 版的判据文件写文档号，第 2 版写 '<文档号>:<切片名>'，与运行器选取与查找对应表的写法相同；
#   写成文档号时第 2 版的切片不会被选中。
# Expect 是人工按程序原始输出判读的结论，tools\test\test-board-run.ps1 在证据目录存在时逐条核对回放结果。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Facts   = @{
    'display.paths'       = 2
    'session.console' = 'yes'
    'probe.arches'        = @('arm64', 'x64')
    'package.version'     = '30.0.1129.2247'
  }
  Modules = @{
    'DSP-SCAN-SLINE' = @{
      'scanline'      = 'disp/scanline.txt'
      'scanline:klog' = 'disp/scanline-klog.txt'
    }
    'D12-SM6-SM66:sm6' = @{
      'sm6-arm64'      = 'd12/sm6-arm64.txt'
      'sm6-arm64:klog' = 'd12/sm6-arm64-klog.txt'
      'sm6-x64'        = 'd12/sm6-x64.txt'
      'sm6-x64:klog'   = 'd12/sm6-x64-klog.txt'
      # 用户态驱动日志在判据文件里写成名为 <步骤实例名>-umd12 的来源。
      'sm6-arm64-umd12' = 'd12/sm6-arm64-umd12.txt'
      'sm6-x64-umd12'   = 'd12/sm6-x64-umd12.txt'
    }
    'VK-GTS-GEOM'    = @{
      'gs-arm64'      = 'vkg/gs-arm64.txt'
      'gs-arm64:klog' = 'vkg/gs-arm64-klog.txt'
      'gs-x64'        = 'vkg/gs-x64.txt'
      'gs-x64:klog'   = 'vkg/gs-x64-klog.txt'
    }
  }
  Expect  = @{
    # 这一包的 kmtprobe 没有复制拓扑的修正：两个目标共用源 0，同一个源取样了两遍，第二遍的读数（仍是 1080 行那个目标的）
    # 被按 2160 行的目标判，报出的 vblank 失败是探针的误判。判据对这份输出不适用，整个模块一行 SKIP。
    'DSP-SCAN-SLINE.old-probe' = 'SKIP'
    Summary                    = 'BOARD-RUN: PASS (pass=54 fail=0 skip=1 invalid=0)'
  }
}
