# 交换链维护扩展与 FIFO_LATEST_READY 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在本目录 testing.md 的“开发板判据”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 两个切片都在控制台会话里开 480x270 的窗口：固定深灰背景加一个 48x48 的灰块慢速平移，按慢速画面记。
# 前提：驱动包已安装；控制台会话已登录；窗口在会话 1 里呈现。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-WSI-SWAP'
  Title   = 'Swapchain maintenance1 and FIFO_LATEST_READY on the board'
  Minutes = 3
  # 两个切片都有窗口，慢速画面。
  Visible = 'slow'
  Screen  = 'A 480x270 dark grey window with a 48x48 grey block panning left and right.'
  Needs   = @(
    @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (vkswap shows a window in session 1)' }
  )
  Paths   = @(
    'mesa/src/vulkan/wsi/wsi_common_win32.cpp'
    'mesa/src/vulkan/wsi/wsi_common.c'
    'mesa/src/vulkan/wsi/meson.build'
    'mesa/src/panfrost/vulkan/panvk_wsi.c'
  )
  Slices  = @(
    # testing.md“开发板测试”第 1 段：维护扩展的五项 TEST 与两条读数。
    # 兼容组按 `wsi_common.h` 的纯函数给出的值核对：`FIFO` 与 `FIFO_LATEST_READY` 互兼容时 count=2。
    # 探针在加载器列出的一代扩展名（KHR 或 EXT）上运行；两代都没有、或特性为假时写 skip=unsupported 的 RESULT 行，
    # 整片判 SKIP 并接那一行（testing.md“开发板判据”一节），不因结果行多出 skip、missing 两个字段判 FAIL。
    @{
      Name    = 'maint1'
      Minutes = 3
      Visible = 'slow'
      Screen  = 'A 480x270 dark grey window with a 48x48 grey block panning left and right.'
      Seconds = 30   # 开发板实测 13.1 s（探针在实例扩展一步跳过）；改用 EXT 名字后跑 300 帧的路径尚未在开发板上实测，预算按实测估计
      Steps   = @(
        @{ Name = 'maint1'; Session = 'console'; Exe = '{pkg}\vulkan\vkswap.exe'
          Args = @('-show', '-maint1', '-frames', '300', '-size', '480x270'); TimeoutSec = 240; KernelLog = $true }
      )
      SkipWhen = @(
        @{ Id = 'unsupported'; From = 'maint1'; Present = @('(?m)^RESULT maint1 [^\n]* skip=unsupported ')
          Quote = '^RESULT maint1 .* skip=unsupported '
          Text = 'vkswap -maint1 found no usable generation (KHR or EXT) of the surface and swapchain maintenance extensions, or no swapchainMaintenance1 feature, so the maintenance checks did not run; the RESULT line names what is missing' }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'maint1'; Kind = 'match'; Pattern = '^RESULT maint1 .* failures=0 exit=0$' }
        @{ Id = 'nofail'; From = 'maint1'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'compat'; From = 'maint1'; Kind = 'match'
          Pattern = '^MAINT1 compat mode=fifo count=2 modes=fifo,fifo_latest_ready$' }
        @{ Id = 'fence'; From = 'maint1'; Kind = 'match'
          Pattern = '^TEST maint1_present +PASS .* fence_timeouts=0$' }
        @{ Id = 'switch'; From = 'maint1'; Kind = 'match'
          Pattern = '^TEST maint1_modes +PASS .* mode_switches=[1-9]' }
        @{ Id = 'release'; From = 'maint1'; Kind = 'match'; Pattern = '^TEST maint1_release +PASS' }
        @{ Id = 'stats'; From = 'maint1'; Kind = 'match'; Pattern = '^STATS .* d3d11=yes dcomp=yes$' }
        # 只记读数：加载器的实例版本与列出的两代名字，以及实际启用的一代
        @{ Id = 'loader'; From = 'maint1'; Kind = 'info'; Pattern = 'maint1: loader instance version ' }
        @{ Id = 'ext'; From = 'maint1'; Kind = 'info'; Pattern = '^MAINT1 ext ' }
        @{ Id = 'klog'; From = 'maint1:klog'; Kind = 'klog-clean' }
      )
    }
    # testing.md“开发板测试”第 2 段：新模式的统计与呈现等待，再以显式 -mode fifo 同样跑一次作对照。
    # 两次都要求 STATS 的 d3d11=yes dcomp=yes、PWAIT 的 timeouts=0 与 RESULT 的 failures=0 exit=0；
    # 新模式的 STATS 还要求 mode=fifo_latest_ready，对照一次要求 mode=FIFO。fps 只记读数，不设门槛。
    @{
      Name    = 'latest-ready'
      Minutes = 3
      Visible = 'slow'
      Screen  = 'A 480x270 dark grey window with a 48x48 grey block panning left and right; the FIFO control shows the same picture.'
      # 开发板实测（按各步输出文件的写入时刻分步）：整片 89.0 秒。latest 一步 39.6 秒、fifo 一步 36.6 秒，各含转到控制台会话
      # 约 6～7 秒；vkswap 进程各约 30 秒，其中枚举物理设备 6～8 秒、建交换链 10～17 秒，FIFO 对照的 600 帧按 60 Hz 要 10 秒。
      # 两步各取内核日志 6.9 秒与 5.1 秒。帧数沿用 WSI 回归的 600 帧（testing.md），预算取实测加约 25%。
      Seconds = 115
      Why = '开发板实测 89.0 s：latest 一步 39.6 s、fifo 一步 36.6 s（vkswap 进程各约 30 s：枚举物理设备 6～8 s、建交换链 10～17 s，fifo 的 600 帧按 60 Hz 要 10 s；其余是转到控制台会话），两步各取内核日志 6.9 s 与 5.1 s'
      Steps   = @(
        @{ Name = 'latest'; Session = 'console'; Exe = '{pkg}\vulkan\vkswap.exe'
          Args = @('-show', '-mode', 'latest', '-pwait', '2', '-frames', '600', '-size', '480x270')
          TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'fifo'; Session = 'console'; Exe = '{pkg}\vulkan\vkswap.exe'
          Args = @('-show', '-mode', 'fifo', '-pwait', '2', '-frames', '600', '-size', '480x270')
          TimeoutSec = 300; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'latest.stats'; From = 'latest'; Kind = 'match'
          Pattern = '^STATS .* mode=fifo_latest_ready .* d3d11=yes dcomp=yes$' }
        @{ Id = 'latest.wait'; From = 'latest'; Kind = 'match'; Pattern = '^PWAIT wait gen=2 .* timeouts=0' }
        @{ Id = 'latest.result'; From = 'latest'; Kind = 'match'
          Pattern = '^RESULT pwait gen=2 .* failures=0 exit=0$' }
        @{ Id = 'latest.nofail'; From = 'latest'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'fifo.stats'; From = 'fifo'; Kind = 'match'; Pattern = '^STATS .* mode=FIFO .* d3d11=yes dcomp=yes$' }
        @{ Id = 'fifo.wait'; From = 'fifo'; Kind = 'match'; Pattern = '^PWAIT wait gen=2 .* timeouts=0' }
        @{ Id = 'fifo.result'; From = 'fifo'; Kind = 'match'; Pattern = '^RESULT pwait gen=2 .* failures=0 exit=0$' }
        @{ Id = 'fifo.nofail'; From = 'fifo'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'latest.klog'; From = 'latest:klog'; Kind = 'klog-clean' }
        @{ Id = 'fifo.klog'; From = 'fifo:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
