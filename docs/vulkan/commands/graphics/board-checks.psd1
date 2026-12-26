# 图形管线绘制的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 按切片组织：其它文档以 'VK-CMD-GFX:<切片名>' 引用切片，运行器按切片名选取。
# 切片 all 是本模块的验收：多层无附件通道的增量渲染。判据的文字说明在同目录 testing.md 的“开发板测试”一节判据表的
# “多层无附件通道的增量渲染”一行。
# 改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 适配器的个数不写死：d3d12probe 对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的硬件适配器，
# 按这个个数核对每个适配器一行的读数。测试的条数不写死：以探针自己的 RESULT 行与逐项的 TEST 行为准。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-CMD-GFX'
  Title   = 'vkgfx and d3d12probe -rplayers: the 256-layer pass without attachments'
  Minutes = 7
  # 各片都离屏：结果只在存储缓冲或从不显示的纹理里，不上屏。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name    = 'all'
      Seconds = 100
      Why     = 'probe work: d3d12probe -rplayers and vkgfx run once per probe architecture, each builds its device and pipelines and renders the 256-layer pass without attachments, and each step reads the kernel log; 76.3 s measured on the board'
      # 两个探针都离屏：结果只在存储缓冲里，没有图像，不上屏。
      Steps   = @(
        # RK_D3D12_VERBOSE=1 让用户态的增量渲染记录写进标准错误，设备被移除时据此取证。
        @{ Name = 'rpl'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-rplayers')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_VERBOSE = '1' }; TimeoutSec = 230; KernelLog = $true }
        # vkgfx 经系统的 Vulkan 装载器找到驱动，放在哪个目录运行都一样：取电脑上探针产物目录的一份，传到板上再运行。
        @{ Name = 'vkgfx'; Session = 'service'; PerArch = $true; Upload = '{arch}/vkgfx.exe'; Exe = '{stage}\{arch}\vkgfx.exe'
          TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'rpl-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
      )
      Checks  = @(
        # ---- d3d12probe -rplayers ----
        @{ Id = '{arch}.rpl.result'; ForEach = 'arch'; From = 'rpl-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0( |$)' }
        @{ Id = '{arch}.rpl.nofail'; ForEach = 'arch'; From = 'rpl-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.rpl.flat'; ForEach = 'arch'; From = 'rpl-{arch}'; Kind = 'match'; Count = '{#adapter}'; Pattern = '^TEST rpl_flat +PASS' }
        @{ Id = '{arch}.rpl.layered.test'; ForEach = 'arch'; From = 'rpl-{arch}'; Kind = 'match'; Count = '{#adapter}'; Pattern = '^TEST rpl_layered_256 +PASS' }
        # 每个适配器一行：设备没有被移除，256 层都有计数，没有一层的计数不符。探针的 TEST 行在设备被移除时也写 PASS，以这一行为准。
        @{ Id = '{arch}.rpl.layered'; ForEach = 'arch'; From = 'rpl-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=rpl_layered_256 .*removed=0x00000000 .*layers_hit=256/256 .*mismatch_layers=0( |$)' }
        @{ Id = '{arch}.rpl.pf'; ForEach = 'arch'; From = 'rpl-{arch}:klog'; Kind = 'absent'; Pattern = 'unhandled page fault|CS_FATAL' }
        @{ Id = '{arch}.rpl.fault'; ForEach = 'arch'; From = 'rpl-{arch}:klog'; Kind = 'absent'
          Pattern = '\] E mmu:|\] E vm:|\] W sched: CS_FATAL|DMA_PAGE_FAULTED|\bpagefault:' }
        # 平铺器堆用满后由增量渲染接住，“not grown”的行可以出现，只记录。
        @{ Id = '{arch}.rpl.heap'; ForEach = 'arch'; From = 'rpl-{arch}:klog'; Kind = 'info'; Pattern = 'heap: .*not grown' }

        # ---- vkgfx ----
        @{ Id = '{arch}.vkgfx.result'; ForEach = 'arch'; From = 'vkgfx-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0( |$)' }
        @{ Id = '{arch}.vkgfx.nofail'; ForEach = 'arch'; From = 'vkgfx-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.vkgfx.noattach'; ForEach = 'arch'; From = 'vkgfx-{arch}'; Kind = 'match'
          Pattern = '^TEST noattach-layers-256 +PASS .*layers_hit=256/256' }
        @{ Id = '{arch}.vkgfx.pf'; ForEach = 'arch'; From = 'vkgfx-{arch}:klog'; Kind = 'absent'; Pattern = 'unhandled page fault|CS_FATAL' }
        @{ Id = '{arch}.vkgfx.fault'; ForEach = 'arch'; From = 'vkgfx-{arch}:klog'; Kind = 'absent'
          Pattern = '\] E mmu:|\] E vm:|\] W sched: CS_FATAL|DMA_PAGE_FAULTED|\bpagefault:' }
        @{ Id = '{arch}.vkgfx.heap'; ForEach = 'arch'; From = 'vkgfx-{arch}:klog'; Kind = 'info'; Pattern = 'heap: .*not grown' }
        @{ Id = '{arch}.vkgfx.nonpass'; ForEach = 'arch'; From = 'vkgfx-{arch}'; Kind = 'info'; Pattern = '^TEST \S+\s+(?!\s|PASS\b)' }
        @{ Id = '{arch}.vkgfx.count'; ForEach = 'arch'; From = 'vkgfx-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
  )
}
