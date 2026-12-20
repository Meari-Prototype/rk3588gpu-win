# 几何着色器模拟的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 测试的个数不写死：vkgeom 的首部写出每组的个数，判据以探针自己的 RESULT 行与逐项的 TEST 行为准。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 1
  Module  = 'VK-GTS-GEOM'
  Title   = 'vkgeom -gs'
  Minutes = 3
  # 几何组 24 项在 arm64 与 x64 各跑一步，用时在建设备与逐项建管线上；预算取实测加约 25%。
  Seconds = 160
  Why     = '开发板实测 125.2 s：vkgeom -gs 在 arm64、x64 两步，几何组 24 项逐项建管线'
  # 离屏渲染到 64x64 的画布，不出画面。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Steps   = @(
    # vkgeom 不在驱动包里：取电脑上探针产物目录的一份，传到板上再运行。
    # vkgeom 只编 arm64 与 x64，x86 的程序表里没有它：按架构展开时只在有它的这两个架构上运行。
    @{ Name = 'gs'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
      Upload = '{arch}/vkgeom.exe'; Exe = '{stage}\{arch}\vkgeom.exe'; Args = @('-gs')
      TimeoutSec = 230; KernelLog = $true }
  )
  Checks  = @(
    @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 exit=0 ' }
    @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
    @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'gs-{arch}:klog'; Kind = 'klog-clean' }
    # 多边形模式与几何链相接的七项，逐项点名：项被删掉或改名时这里判不通过，不靠总数发现。
    # 间接绘制的起始实例：firstInstance 为 1，中位三角形右移 16 像素。
    @{ Id = '{arch}.gs-indirect-inst'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = '^TEST gs-indirect-inst +PASS' }
    @{ Id = '{arch}.gs-polymode-flat'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = '^TEST gs-polymode-flat +PASS' }
    @{ Id = '{arch}.gs-polymode-adj'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = '^TEST gs-polymode-adj +PASS' }
    @{ Id = '{arch}.gs-polymode-xfb'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = '^TEST gs-polymode-xfb +PASS' }
    @{ Id = '{arch}.gs-polymode-vsxfb'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = '^TEST gs-polymode-vsxfb +PASS' }
    @{ Id = '{arch}.gs-polymode-vsxfb-point'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = '^TEST gs-polymode-vsxfb-point +PASS' }
    @{ Id = '{arch}.gs-polymode-smoothlines'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = '^TEST gs-polymode-smoothlines +PASS' }
    @{ Id = '{arch}.polymode.allpass'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'absent'
      Pattern = '^TEST gs-polymode-(flat|adj|xfb|vsxfb|vsxfb-point|smoothlines)\s+(?!\s|PASS\b)' }
    # 驱动不报告平滑线：多边形模式是线时没有平滑线的实现。
    @{ Id = '{arch}.smooth'; ForEach = 'arch'; From = 'gs-{arch}'; Kind = 'match'; Pattern = 'smoothLines=0' }
  )
}
