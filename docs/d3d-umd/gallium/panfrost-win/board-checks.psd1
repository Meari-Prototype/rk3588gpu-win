# panfrost Windows 后端的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”一节第一段：d3d11probe 的缺省套走一遍建组、提交、栅栏与读回，
# 证明本模块的提交路径通。“多层目标的清除”（OpenCL 一致性测试）与“投屏时线程栈块的复用”两段不在本文件。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D3D-GAL-PANF'
  Title   = 'd3d11probe default suite: adapter selection, device creation, clear readback, three draws and two uploads'
  Minutes = 2
  # 离屏渲染再读回，不开窗口，屏幕上不绘制。
  Visible = 'none'
  # 缺省套走过的提交路径（同目录 README.md 的“代码位置”）与探针源码。改动它们时本切片要重跑。
  Paths   = @(
    'mesa/tests/d3d11probe/'
    'src/gallium/drivers/panfrost/pan_csf.c'
    'src/gallium/drivers/panfrost/pan_csf_wddm.c'
    'src/gallium/drivers/panfrost/pan_device.c'
    'src/gallium/drivers/panfrost/pan_bo.c'
    'src/gallium/drivers/panfrost/pan_bo_wddm.c'
    'src/gallium/drivers/panfrost/pan_fence.c'
    'src/gallium/targets/d3d10umd/d3d10_panfrost.c'
  )
  Slices  = @(
    # default：包根的 ARM64 d3d11probe 不带参数运行一次。外部审查报告的几处修复（只有 GPU 地址的平铺资源解除写映射、
    # 提交路径持 VM 同步锁、修饰符转换与帧缓冲预载的空指针、建上下文失败的拆除次序）都在这条提交路径上，缺省套通过
    # 且内核日志干净即说明修复没有让路径退步。
    @{
      Name    = 'default'
      Seconds = 60
      Why     = 'one d3d11probe default-suite run; PASS runs on the board measured 11.2, 7.8, 2.7, 4.5, 2.7 and 4.5 s (median 4.5 s), budget 60 s'
      Steps   = @(
        @{ Name = 'd3d11'; Session = 'service'; Exe = '{pkg}\d3d11probe.exe'; Args = @(); TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'd3d11'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'nofail'; From = 'd3d11'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'klog'; From = 'd3d11:klog'; Kind = 'klog-clean' }
        @{ Id = 'count'; From = 'd3d11'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
    # x86-repeat：包里的 32 位 d3d11probe（probe-x86 目录）不带参数连跑 50 次。10-24 回归里它在 "clear + staging
    # readback" 偶发 0xc0000005（单独连跑 10 次崩 1 次），之后没有再记到；50 次每次都要走到末行 RESULT、退出码 0，
    # 一次崩溃都没有才算排除。缺省套在开发板上单次中位数 4.5 秒，50 次加进程起停约 6 分钟。
    @{
      Name    = 'x86-repeat'
      Seconds = 600
      Why     = 'fifty x86 d3d11probe default-suite runs; one arm64 run measures 4.5 s median on the board, so fifty runs plus process start and exit take about 6 minutes; budget 600 s'
      Steps   = @(
        @{ Name = 'x86'; Session = 'service'; Exe = '{pkg}\probe-x86\d3d11probe.exe'; Args = @(); TimeoutSec = 120; KernelLog = $true
          Repeat = @{ Count = 50; Why = 'one crash in ten runs was seen on 10-24, so fifty clean runs make a missed recurrence unlikely' } }
      )
      Checks  = @(
        @{ Id = 'x86.result'; From = 'x86'; Kind = 'probe-result'; Repeat = 'all' }
        @{ Id = 'x86.nofail'; From = 'x86'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL'; Repeat = 'all' }
        @{ Id = 'x86.klog'; From = 'x86:klog'; Kind = 'klog-clean'; Repeat = 'all' }
        @{ Id = 'x86.count'; From = 'x86'; Kind = 'info'; Pattern = '^RESULT '; Repeat = 'all' }
      )
    }
  )
}
