# 协作矩阵的开发板判据：vkcompute -cmat 按设备报的属性逐组核对乘加。格式见 tools\ci\lib\board-checks.ps1
# 的文件头；由 tools\ci\board-run.ps1 读取。判据的文字说明在同目录 testing.md 的“开发板测试”一节。
# 离屏运行，不出画面：探针不开窗口、不绘制任何内容。
# 16 行 PASS 的前提是设备档案（VK-DEV-PROF）报出 VK_KHR_cooperative_matrix 与主特性，属性表里有上游
# PanVK 的六组形状；v10 缺省不报这个扩展，所以打开的一步显式带 RK_VK_CMAT=1。未报出时探针写一行
# "TEST cmat SKIP reason=no-extension"，本判据随之不成立。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-CMD-CMAT'
  Title   = 'vkcompute -cmat: cooperative matrix multiply-accumulate over the device property sets'
  Minutes = 3
  # none 表示不出画面。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name = 'cmat'
      Seconds = 130
      Why = '开发板实测 121.0 s：arm64 与 x64 各一遍 19 项探针、各一遍 noext，各取内核日志'
      Steps = @(
        # vkcompute 经系统的 Vulkan 装载器找到驱动，放在哪个目录运行都一样：取电脑上探针产物目录的一份，
        # 传到板上再运行。六组属性各跑行主序与列主序（12 行），ncnn 取法的 f16 累加矩阵按两组形状各跑
        # 两行（4 行），加上缺省三项，共 19 项。v10 缺省不报这个扩展，这一步显式打开。
        @{ Name = 'probe'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkcompute.exe'
          Exe = '{stage}\{arch}\vkcompute.exe'; Args = @('-cmat'); Env = @{ RK_VK_CMAT = '1' }
          TimeoutSec = 180; KernelLog = $true }
        # 同一命令关掉协作矩阵（RK_VK_CMAT=0）：扩展不报出，探针只写一行 SKIP，缺省三项照旧通过。
        @{ Name = 'noext'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkcompute.exe'
          Exe = '{stage}\{arch}\vkcompute.exe'; Args = @('-cmat'); Env = @{ RK_VK_CMAT = '0' }
          TimeoutSec = 180; KernelLog = $true }
      )
      Checks  = @(
        # 开协作矩阵：3 项缺省加 16 项协作矩阵，skip=0 说明六组属性的类型组合都有对应的着色器。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=19 fail=0 skip=0 exit=0 ' }
        # 16 行逐项点名：属性组少一组、某种布局没跑或记 SKIP 时这里判不通过，不靠总数发现。
        @{ Id = '{arch}.cmat16'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST cmat_.* PASS'; Count = 16 }
        @{ Id = '{arch}.noother'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'absent'
          Pattern = '^TEST cmat_.* (FAIL|SKIP)' }
        # 关协作矩阵：一行整组 SKIP，缺省三项照旧。
        @{ Id = '{arch}.noext'; ForEach = 'arch'; From = 'noext-{arch}'; Kind = 'match'
          Pattern = '^TEST cmat SKIP reason=no-extension' }
        @{ Id = '{arch}.defaults'; ForEach = 'arch'; From = 'noext-{arch}'; Kind = 'match'
          Pattern = '^TEST (dispatch|fill\+copy|resubmit) +PASS'; Count = 3 }
        @{ Id = '{arch}.noext-result'; ForEach = 'arch'; From = 'noext-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=3 fail=0 skip=1 exit=0 ' }
        # 两步的内核日志都不出现 E 级行、页错误与超时恢复事件。
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'probe-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.noext-klog'; ForEach = 'arch'; From = 'noext-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
