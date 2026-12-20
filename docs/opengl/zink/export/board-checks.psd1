# zink 导出 GL 对象的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“探针 glprobe -glexport”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 按切片组织：引用写 'GL-ZINK-EXP:glexport'。
# 测试的条数不写死：以探针自己的 RESULT 行与逐项的 TEST 行为准。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'GL-ZINK-EXP'
  Title   = 'glprobe -glexport: GL objects exported by zink and read back through D3D12'
  Minutes = 3
  # 探针只建隐藏窗口，不调 ShowWindow、SwapBuffers 与 Present，不出画面。
  Visible = 'none'
  Needs   = @(
    # 探针要在驱动包的 vulkan\ 目录里运行：本项目的 OpenGL 库在这个目录，换到别的目录时装载到的是系统的 OpenGL，
    # 没有导出入口，整组跳过。驱动包不带这个探针时不运行。
    @{ Fact = 'package.glprobe'; Equals = 'yes'; Text = 'glprobe.exe in the vulkan directory of the driver package (the package has to carry this probe)' }
  )
  Slices  = @(
    # glprobe -glexport 一次运行：九项导出与 D3D12 一侧的读回。
    @{
      Name   = 'glexport'
      # 开发板实测：一次 glprobe -glexport 7.9～14.0 s（20261207-0732、20261208-0013、20261208-0036、20261210-1841），预算取 20 s。
      Seconds = 20
      Why     = 'measured on the board: 9.5, 11.0, 7.9 and 14.0 s in runs 20261207-0732, 20261208-0013, 20261208-0036 and 20261210-1841 for the one glprobe -glexport run; the budget is 20 s'
      Steps  = @(
        # RK_D3D12=1 打开本驱动的 D3D12（探针在同一进程里用 D3D12 打开导出的句柄）；功能级 11_0。
        @{ Name = 'glx'; Session = 'service'; Exe = '{pkg}\vulkan\glprobe.exe'; Args = @('-glexport')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 230; KernelLog = $true }
      )
      Checks = @(
        @{ Id = 'info'; From = 'glx'; Kind = 'match'; Pattern = '^GLX-INFO .*rc=0\(SUCCESS\)' }
        @{ Id = 'result'; From = 'glx'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'nofail'; From = 'glx'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'glx_buf'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_buf +PASS' }
        @{ Id = 'glx_tex2d'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_tex2d +PASS' }
        @{ Id = 'glx_tex_npot'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_tex_npot +PASS' }
        @{ Id = 'glx_rb'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_rb +PASS' }
        @{ Id = 'glx_rebind_keep'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_rebind_keep +PASS' }
        @{ Id = 'glx_twice'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_twice +PASS' }
        @{ Id = 'glx_array'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_array +PASS' }
        @{ Id = 'glx_3d'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_3d +PASS' }
        @{ Id = 'glx_reject'; From = 'glx'; Kind = 'match'; Pattern = '^TEST glx_reject +PASS' }
        # 上面九项的 TEST 行没有一行不是 PASS。
        @{ Id = 'items.allpass'; From = 'glx'; Kind = 'absent'
          Pattern = '^TEST (glx_buf|glx_tex2d|glx_tex_npot|glx_rb|glx_rebind_keep|glx_twice|glx_array|glx_3d|glx_reject)\s+(?!\s|PASS\b)' }
        # 多重采样的纹理被拒绝，进程不崩溃。
        @{ Id = 'reject'; From = 'glx'; Kind = 'match'; Pattern = '^GLX-REJECT test=glx_reject object=multisample_4x .*result=rejected' }
        # 缓冲与三维纹理由 D3D12 按堆打开，堆的大小是 64 KiB 的整数倍（这两个对象恰是 65536）。
        @{ Id = 'heap.buf'; From = 'glx'; Kind = 'match'; Pattern = '^GLX-D3D12 test=glx_buf opened_as=heap size=65536( |$)' }
        @{ Id = 'heap.3d'; From = 'glx'; Kind = 'match'; Pattern = '^GLX-D3D12 test=glx_3d opened_as=heap size=65536( |$)' }
        @{ Id = 'fmt.summary'; From = 'glx'; Kind = 'match'; Pattern = '^GLX-FMT-SUMMARY .*failed=0( |$)' }
        # 导出时换了后备对象（rebind=1）。zink 只在第一次成功导出时写这一行，写在标准错误里，与探针的输出在同一个文件。
        @{ Id = 'rebind'; From = 'glx'; Kind = 'match'; Pattern = 'zink: win32 export: .* rebind=1( |$)' }
        # 来源是用户态驱动日志：D3D12 一侧没有拒绝打开导出的堆。
        @{ Id = 'heap.rejected'; From = 'glx-umd12'; Kind = 'absent'; Pattern = 'opened heap rejected' }
        @{ Id = 'klog'; From = 'glx:klog'; Kind = 'klog-clean' }
        @{ Id = 'fault'; From = 'glx:klog'; Kind = 'absent'; Pattern = '\] E mmu:|\] E vm:|\] W sched: CS_FATAL|DMA_PAGE_FAULTED|\bpagefault:' }
        @{ Id = 'opened'; From = 'glx'; Kind = 'info'; Pattern = 'opened_as=' }
        @{ Id = 'nonpass'; From = 'glx'; Kind = 'info'; Pattern = '^TEST \S+\s+(?!\s|PASS\b)' }
        @{ Id = 'count'; From = 'glx'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
  )
}
