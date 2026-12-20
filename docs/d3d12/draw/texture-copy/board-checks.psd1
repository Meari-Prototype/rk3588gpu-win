# 纹理拷贝的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。
# 按切片组织：引用写 'D12-DRAW-TCOPY:copy'。
# CopyTextureRegion 的三种组合各由一个子测试走到：纹理到缓冲是 -draw 的 draw_tcopy，缓冲到纹理是 -draw 的
# draw_tcopy_bc（BC1、BC7 的上传），纹理到纹理是 -pred 的 pred_copy（两端都按子资源下标的整子资源拷贝）。
# 子测试只判数据；驱动走的是哪一种组合由用户态驱动日志的录制行判（运行器给引用 -umd12 的步骤设 RK_D3D12_VERBOSE=1）。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取厂商号是本驱动（0x50434b52）的各行。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-DRAW-TCOPY'
  Title   = 'CopyTextureRegion on the board: texture to buffer, buffer to texture and texture to texture, data and the recording lines'
  Minutes = 7
  # 两组都离屏：拷进回读缓冲后在 CPU 上比对，不开窗口，屏幕上不绘制。
  Visible = 'none'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'mesa/tests/d3d12probe/'
    'src/panfrost/d3d12/d3d12_tcopy_rules.h'
    'src/panfrost/d3d12/d3d12_cmd_tcopy.c'
    'src/panfrost/d3d12/d3d12_cmd_tcopy.h'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # testing.md“开发板判据”第 1～4 条：每个探针架构各运行一次 -draw 与 -pred。
    @{
      Name    = 'copy'
      Seconds = 420
      Why     = 'probe work: d3d12probe -draw and -pred run once per probe architecture (up to three), each step reads the kernel log and the user-mode driver log; -draw is about 50 s per run on the board (the draw step of D12-INTG-ENBL:default-on), -pred is shorter; not yet measured as a whole'
      Steps   = @(
        # RK_D3D12=1 打开本驱动的 D3D12（缺省已开，写上与同组其它切片一致）。
        @{ Name = 'draw'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-draw')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 230; KernelLog = $true }
        @{ Name = 'pred'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-pred')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 170; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'draw-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 ' }
      )
      Checks  = @(
        # ---- 第 1 条：-draw 的三项拷贝，每个适配器各一行 PASS ----
        @{ Id = '{arch}.draw.result'; ForEach = 'arch'; From = 'draw-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = '{arch}.draw.tcopy'; ForEach = 'arch'; From = 'draw-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST draw_tcopy +PASS' }
        @{ Id = '{arch}.draw.tcopy_bc'; ForEach = 'arch'; From = 'draw-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST draw_tcopy_bc +PASS' }
        @{ Id = '{arch}.draw.rcopy'; ForEach = 'arch'; From = 'draw-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST draw_rcopy +PASS' }
        # 三项都没有被设备移除：每一种都写 removed=0x00000000。
        @{ Id = '{arch}.draw.removed'; ForEach = 'arch'; From = 'draw-{arch}'; Kind = 'absent'
          Pattern = '^D12P-DRAW a\d+ test=draw_(tcopy|tcopy_bc|rcopy) .*removed=0x(?!00000000)' }
        # 第 2 条：缓冲到纹理的录制行（draw_tcopy_bc 的上传；不是 UMA 时 draw_tcopy 写图样也走这一路）。
        @{ Id = '{arch}.draw.to_image'; ForEach = 'arch'; From = 'draw-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCopyTextureRegion: command list \S+: copied [1-9]\d* region\(s\) buffer to image: ' }
        # 纹理到缓冲的录制行（draw_tcopy 与各项的读回）。
        @{ Id = '{arch}.draw.to_buffer'; ForEach = 'arch'; From = 'draw-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCopyTextureRegion: command list \S+: copied [1-9]\d* region\(s\) image to buffer: ' }
        # 两个方向的足迹与计划行（每类第一次），供核对按行拆段与片距；只记录。
        @{ Id = '{arch}.draw.plan'; ForEach = 'arch'; From = 'draw-{arch}-umd12'; Kind = 'info'
          Pattern = 'pfnCopyTextureRegion: command list \S+: (destination|source) footprint layout=' }
        # 一次拷贝都没有被跳过或录不进：拒绝行与后端失败行都不出现。
        @{ Id = '{arch}.draw.noskip'; ForEach = 'arch'; From = 'draw-{arch}-umd12'; Kind = 'absent'
          Pattern = 'pfnCopyTextureRegion: .*the copy is (skipped|not recorded)' }
        @{ Id = '{arch}.draw.klog'; ForEach = 'arch'; From = 'draw-{arch}:klog'; Kind = 'klog-clean' }
        # ---- 第 3 条：-pred 的 pred_copy（纹理到纹理） ----
        @{ Id = '{arch}.pred.result'; ForEach = 'arch'; From = 'pred-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = '{arch}.pred.copy'; ForEach = 'arch'; From = 'pred-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST pred_copy +PASS' }
        @{ Id = '{arch}.pred.to_texture'; ForEach = 'arch'; From = 'pred-{arch}-umd12'; Kind = 'match'
          Pattern = 'pfnCopyTextureRegion: command list \S+: copied texture \S+ subresource 0 to texture \S+ subresource 0: src=0,0,0 dst=0,0,0 extent=[1-9]\d*x[1-9]\d*x1' }
        @{ Id = '{arch}.pred.noskip'; ForEach = 'arch'; From = 'pred-{arch}-umd12'; Kind = 'absent'
          Pattern = 'pfnCopyTextureRegion: .*the copy is (skipped|not recorded)' }
        @{ Id = '{arch}.pred.klog'; ForEach = 'arch'; From = 'pred-{arch}:klog'; Kind = 'klog-clean' }
        # 其余子测试不归本模块，只记录不判。
        @{ Id = '{arch}.draw.nonpass'; ForEach = 'arch'; From = 'draw-{arch}'; Kind = 'info'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.pred.nonpass'; ForEach = 'arch'; From = 'pred-{arch}'; Kind = 'info'; Pattern = '^TEST \S+\s+FAIL' }
      )
    }
  )
}
