# 变换反馈的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 测试的个数不写死：判据以探针自己的 RESULT 行与逐项的 TEST 行为准。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 1
  Module  = 'VK-GTS-XFB'
  Title   = 'vkgeom -xfb'
  Minutes = 1
  # 开发板实测：vkgeom -xfb 在 arm64 与 x64 两步 19.6 s（20261212-1424），预算取 30 s。
  Seconds = 30
  Why     = 'measured on the board: 19.6 s in run 20261212-1424 for vkgeom -xfb on arm64 and x64; the budget is 30 s'
  # 离屏渲染到 64x64 的画布，不出画面。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Steps   = @(
    # vkgeom 不在驱动包里：取电脑上探针产物目录的一份，传到板上再运行。
    # vkgeom 只编 arm64 与 x64，x86 的程序表里没有它：按架构展开时只在有它的这两个架构上运行。
    @{ Name = 'xfb'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
      Upload = '{arch}/vkgeom.exe'; Exe = '{stage}\{arch}\vkgeom.exe'; Args = @('-xfb')
      TimeoutSec = 230; KernelLog = $true }
  )
  Checks  = @(
    @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'xfb-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0\b' }
    # 流输出步长 2048 字节：16 位 dword 保存之后不再截成 0。
    @{ Id = '{arch}.xfb-stride2048'; ForEach = 'arch'; From = 'xfb-{arch}'; Kind = 'match'; Pattern = '^TEST xfb-stride2048 +PASS' }
    @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'xfb-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
    @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'xfb-{arch}:klog'; Kind = 'klog-clean' }
    @{ Id = '{arch}.nonpass'; ForEach = 'arch'; From = 'xfb-{arch}'; Kind = 'info'; Pattern = '^TEST \S+\s+(?!\s|PASS\b)' }
  )
}
