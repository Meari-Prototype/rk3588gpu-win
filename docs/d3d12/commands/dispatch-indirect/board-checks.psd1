# 间接派发的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“上板时要核对的项”一节第 1、3、5 条；第 2 条（-compute 的计数缓冲派发）与
# 第 4 条（详细日志的展开行）只记录读数，没有写进本文件。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取厂商号是本驱动（0x50434b52）的各行。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-CMD-DINDR'
  Title   = 'd3d12probe -indir and -istat: indirect draws, dispatches and state-changing signatures against direct calls'
  Minutes = 5
  # 两组都离屏渲染到 64x64 的纹理再读回比较，不开窗口，屏幕上不绘制。
  Visible = 'none'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'mesa/tests/d3d12probe/'
    'src/panfrost/d3d12/d3d12_indirect_rules.h'
    'src/panfrost/d3d12/d3d12_cmd_signature.c'
    'src/panfrost/d3d12/d3d12_cmd_signature.h'
    'src/panfrost/d3d12/d3d12_cmd_indirect.c'
    'src/panfrost/d3d12/d3d12_cmd_istat.c'
    'src/panfrost/d3d12/d3d12_cmd_istat.h'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name    = 'indir'
      Seconds = 150
      Why     = 'two d3d12probe runs (-indir and -istat) on each probe architecture, each with its kernel log read; 118.0 s measured on the board (package 30.0.1205.146), budget 150 s'
      Steps   = @(
        # RK_D3D12=1 打开本驱动的 D3D12；不设时装载策略拒绝进程，探针一项都不运行。
        @{ Name = 'indir'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-indir')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 170; KernelLog = $true }
        @{ Name = 'istat'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-istat')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 170; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'indir-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 ' }
      )
      Checks  = @(
        @{ Id = '{arch}.indir.result'; ForEach = 'arch'; From = 'indir-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = '{arch}.indir.nofail'; ForEach = 'arch'; From = 'indir-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 带填充的派发签名（步长 16、两条、参数缓冲正好 28 字节）：区间按 (条数 - 1) x 步长 + 12 核对，
        # 按"条数 x 步长"核对时 32 字节超出缓冲、整条被拒。每个适配器一行 PASS。
        @{ Id = '{arch}.indir.range'; ForEach = 'arch'; From = 'indir-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST indir_dispatch_range +PASS' }
        # 计数缓冲 0、2、9 三次（上限 4 条）与 GPU 写参数：每个适配器各一行 PASS。
        @{ Id = '{arch}.indir.count'; ForEach = 'arch'; From = 'indir-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST indir_count +PASS' }
        @{ Id = '{arch}.indir.gpu'; ForEach = 'arch'; From = 'indir-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST indir_gpu +PASS' }
        @{ Id = '{arch}.indir.klog'; ForEach = 'arch'; From = 'indir-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.istat.result'; ForEach = 'arch'; From = 'istat-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = '{arch}.istat.nofail'; ForEach = 'arch'; From = 'istat-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = '{arch}.istat.klog'; ForEach = 'arch'; From = 'istat-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.indir.count_line'; ForEach = 'arch'; From = 'indir-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = '{arch}.istat.count_line'; ForEach = 'arch'; From = 'istat-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
  )
}
