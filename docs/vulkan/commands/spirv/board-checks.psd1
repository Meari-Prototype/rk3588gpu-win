# SPIR-V 能力的开发板判据：工作组内存的显式布局与无类型指针。格式见 tools\ci\lib\board-checks.ps1 的文件头；
# 由 tools\ci\board-run.ps1 读取。判据的文字说明在同目录 testing.md 的“开发板测试”一节。
# 离屏运行，不出画面：探针不开窗口、不绘制任何内容。
# skip=0 的前提是设备档案（VK-DEV-PROF）已报出 VK_KHR_workgroup_memory_explicit_layout 与
# VK_KHR_shader_untyped_pointers 及各自的主特性；未报出时探针按项写 SKIP，本判据随之不成立。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-CMD-SPV'
  Title   = 'vkcompute -wgexp -untyped: workgroup memory explicit layout and untyped pointers'
  Minutes = 3
  # none 表示不出画面。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name = 'spv-caps'
      Seconds = 50   # 开发板实测 45.0 s（包 30.0.1206.1242）
      Steps = @(
        # vkcompute 经系统的 Vulkan 装载器找到驱动，放在哪个目录运行都一样：取电脑上探针产物目录的一份，
        # 传到板上再运行。两组都选中，缺省三项与新的九项各出一行 TEST。
        @{ Name = 'probe'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkcompute.exe'
          Exe = '{stage}\{arch}\vkcompute.exe'; Args = @('-wgexp', '-untyped'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        # 缺省三项加本项九项共 12 项；skip=0 说明两个扩展与主特性都已报出，没有一项被跳过。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=12 fail=0 skip=0 exit=0 ' }
        # 九项逐项点名：某项被删掉、改名或记 SKIP 时这里判不通过，不靠总数发现。
        @{ Id = '{arch}.alias32'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST wgexp_alias32 +PASS' }
        @{ Id = '{arch}.alias8'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST wgexp_alias8 +PASS' }
        @{ Id = '{arch}.alias16'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST wgexp_alias16 +PASS' }
        @{ Id = '{arch}.scalar'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST wgexp_scalar +PASS' }
        @{ Id = '{arch}.size'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST wgexp_size +PASS' }
        @{ Id = '{arch}.pun'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST untyped_pun +PASS' }
        @{ Id = '{arch}.ptrchain'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST untyped_ptr_chain +PASS' }
        @{ Id = '{arch}.u8vec4'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST untyped_u8vec4 +PASS' }
        @{ Id = '{arch}.wgvar'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST untyped_wgvar +PASS' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'absent'
          Pattern = '^TEST \S+\s+(FAIL|SKIP)' }
        # 内核日志不出现 E 级行、页错误与超时恢复事件。
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'probe-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
