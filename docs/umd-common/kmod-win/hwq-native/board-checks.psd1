# 硬件队列的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“UMC-KMOD-HWQ-TEST-SLICE 开发板切片”一节。
# 按切片组织：引用写 'UMC-KMOD-HWQ:hwsch-on'。
# 本模块的改动只在系统打开硬件调度时生效。开关 HwSch 缺省为 1（驱动报告支持、启动时询问系统），是否启用由系统定：
# 切片不写开关、不重启，从开发板的当前状态运行；Vulkan 一路的能力查询读到 HwSchEnabled=1 是前提，读不到（系统没有打开，
# 或板上把 HwSch 显式写成 0）时整片判 INVALID，不判 FAIL。
# 两个探针都离屏，不开窗口：Vulkan 一路取 vkgfx（直接调 D3DKMT 的传输，组带三条队列，图形提交的流分在队列 0、1 上，
# GPU 信号前在最后一条队列上等前两条的进度栅栏，即跨队列汇合）；D3D 一路取 d3d11probe 缺省（经运行时回调的传输，第一次
# 建上下文时探测）。用户态的 pan_wddm 行由 mesa 的日志写进程序的标准错误，与输出一起取回。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'UMC-KMOD-HWQ'
  Title   = 'Hardware queues with hardware scheduling on: the HwQueueSupported probe of the D3D path and the cross-queue join of a three-queue Vulkan group'
  Minutes = 3
  # 不开窗口，不出画面。
  Visible = 'none'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'src/panfrost/lib/kmod/pan_wddm_kmod.c'
    'src/panfrost/lib/kmod/pan_wddm_kmod_submit.c'
    'src/panfrost/lib/kmod/pan_wddm_fence.c'
    'src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c'
    'src/panfrost/lib/kmod/pan_wddm_xport_kmt.c'
    'src/gallium/frontends/d3d10umd/d3d11/PresentHwq.h'
    'mesa/tests/d3d11probe/'
    'mesa/tests/vkgfx/'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # testing.md“开发板切片”第 1～3 条。
    @{
      Name     = 'hwsch-on'
      Seconds  = 150
      Why      = 'budget: one uploaded vkgfx run and one d3d11probe run, each with the kernel log (about 25 to 35 s per step on the board plus the program time); not yet measured as a whole'
      Steps    = @(
        # Vulkan 一路：vkgfx 经系统的 Vulkan 装载器找到驱动，取电脑上探针产物目录的一份，传到板上再运行。
        # 前提 hwsch：能力查询报 HwSchEnabled=1。板上一批里不变，写 Carry。
        @{ Name = 'vkgfx'; Session = 'service'; Upload = 'arm64/vkgfx.exe'; Exe = '{stage}\arm64\vkgfx.exe'; TimeoutSec = 230; KernelLog = $true
          Capture = @{ Name = 'hwsch'; Pattern = 'pan_wddm_kmod: hardware scheduling caps: HwSchSupported=1 HwSchEnabled=(?<value>1) '
            Premise = 'Hardware scheduling is on for this adapter: the KMT caps query of the Vulkan driver reports HwSchEnabled=1 (Parameters\HwSch is absent or 1 and the system enabled it).'; Carry = $true } }
        # D3D 一路：第一次建组时按 Flags = 0 建上下文，被系统拒绝后带 HwQueueSupported（0x10）再建一次。
        @{ Name = 'd3d11'; Session = 'service'; Exe = '{pkg}\d3d11probe.exe'; Args = @(); TimeoutSec = 120; KernelLog = $true }
      )
      Checks   = @(
        # ---- 第 2 条：D3D 一路的探测（被拒返回码） ----
        @{ Id = 'd3d11.result'; From = 'd3d11'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        # 探测只在第一次建上下文回 STATUS_UNSUCCESSFUL（0xC0000001）时带 0x10 重试：运行时回的 HRESULT 经回调传输的
        # 折算（rt_hr_to_nt）折成这个码，重试建成即这一行。折成别的码时不重试、建组失败，下面的 nogroupfail 判 FAIL
        # 并写出那个码。
        @{ Id = 'd3d11.enabled'; From = 'd3d11'; Kind = 'match'
          Pattern = 'pan_wddm_kmod: hardware scheduling enabled for device \S+ \(Flags=0 was refused with 0xC0000001, the retry with HwQueueSupported succeeded\)' }
        @{ Id = 'd3d11.retry'; From = 'd3d11'; Kind = 'info'
          Pattern = 'pan_wddm_kmod: context create with Flags=0x0 on device \S+ returned nt=0x[0-9A-F]{8}; retrying once with HwQueueSupported' }
        @{ Id = 'd3d11.nogroupfail'; From = 'd3d11'; Kind = 'absent'; Pattern = 'pan_wddm_kmod: D3DKMTCreateContextVirtual\(group\) failed' }
        @{ Id = 'd3d11.noprobefail'; From = 'd3d11'; Kind = 'absent'; Pattern = 'pan_wddm_kmod: hardware scheduling probe failed' }
        @{ Id = 'd3d11.nohwqfail'; From = 'd3d11'; Kind = 'absent'
          Pattern = 'pan_wddm_kmod: (hw queue create failed|submit to hw queue failed)|pan_wddm_fence: (wait|signal|join) on hw queue failed' }
        # 内核建了带硬件队列的上下文（D3D 的组一条队列），只记录。
        @{ Id = 'd3d11.context'; From = 'd3d11:klog'; Kind = 'info'; Pattern = 'ddi: create context \S+ \(wddm group \d+\) on device \S+: .* queues \d+ qs ' }
        @{ Id = 'd3d11.klog'; From = 'd3d11:klog'; Kind = 'klog-clean' }
        # ---- 第 3 条：Vulkan 一路的跨队列汇合 ----
        @{ Id = 'vkgfx.result'; From = 'vkgfx'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0( |$)' }
        @{ Id = 'vkgfx.nofail'; From = 'vkgfx'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 内核为 PanVK 的组建了三条硬件队列的上下文：汇合只在队列数大于 1 时发生。
        @{ Id = 'vkgfx.three'; From = 'vkgfx:klog'; Kind = 'match'
          Pattern = 'ddi: create context \S+ \(wddm group \d+\) on device \S+: .* queues 3 qs ' }
        # 汇合等待、队列上的等待与信号、队列提交都被系统受理（CPU 等栅栏的超时由 RESULT 与内核日志的超时恢复判）。
        @{ Id = 'vkgfx.nojoinfail'; From = 'vkgfx'; Kind = 'absent'
          Pattern = 'pan_wddm_fence: (wait|signal|join) on hw queue failed' }
        @{ Id = 'vkgfx.nosubmitfail'; From = 'vkgfx'; Kind = 'absent'
          Pattern = 'pan_wddm_kmod: (hw queue create failed|submit to hw queue failed)' }
        @{ Id = 'vkgfx.klog'; From = 'vkgfx:klog'; Kind = 'klog-clean' }
        @{ Id = 'vkgfx.count'; From = 'vkgfx'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
  )
}
