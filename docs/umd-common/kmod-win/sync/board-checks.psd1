# 同步的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“共享栅栏的开发板判据”一节。
# 按切片组织：引用写 'UMC-KMOD-SYNC:share-interop'。
# clinterop 不在驱动包里：取电脑上探针产物目录的一份，传到板上再运行。
# 只判本切片加的两项与内核日志，clinterop 的其余各项不判。
# 不开窗口，不出画面。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'UMC-KMOD-SYNC'
  Title   = 'clinterop -loader: D3D11 opens the fence exported by OpenCL, waiting and signalling both ways'
  Minutes = 2
  # 不开窗口，不出画面。
  Visible = 'none'
  # 路径相对各自的仓库：mesa 的 tests 目录在本仓库，src 在 mesa 树。
  Paths   = @(
    'mesa/tests/clinterop/'
    'src/panfrost/lib/kmod/pan_wddm_fence.c'
    'src/panfrost/lib/kmod/pan_wddm_fence.h'
    'src/gallium/drivers/panfrost/pan_fence.c'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # clinterop -loader：extsema12 与 extsemaexp 两项。两项都要本驱动的 OpenCL 实现，
    # 都要 D3D 设备建在同一块适配器上。
    @{
      Name     = 'share-interop'
      Seconds  = 150
      Why      = 'one clinterop -loader run on each probe architecture (three architectures) plus their kernel log reads; 119.8 s measured on the board (package 30.0.1204.2212), budget 150 s'
      # 要 opencl 部分：extsema 一组要本驱动的 OpenCL 实现（extsemaexp 由 D3D11 打开 OpenCL 建的可导出信号量），
      # dev 档缺省不带它；板上的包缺这一部分时本切片判 INVALID，不判 FAIL。
      Parts    = @('opencl')
      Steps    = @(
        # RK_D3D12=1 打开本驱动的 D3D12（extsema12 用），功能级 11_0。
        # clinterop 三个架构都编（x86 的程序表里有它）：按板上备好的探针架构各运行一次。
        @{ Name = 'cli'; Session = 'service'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 180; KernelLog = $true }
      )
      Checks   = @(
        # 两项的 TEST 行逐项点名：项被删掉或改名时这里判不通过，不靠总数发现。
        @{ Id = '{arch}.extsema12'; ForEach = 'arch'; From = 'cli-{arch}'; Kind = 'match'
          Pattern = '^TEST extsema12 +PASS' }
        @{ Id = '{arch}.extsemaexp'; ForEach = 'arch'; From = 'cli-{arch}'; Kind = 'match'
          Pattern = '^TEST extsemaexp +PASS' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'cli-{arch}:klog'; Kind = 'klog-clean' }
        # 只记录总数：clinterop 的其余各项不出自本模块，不按失败数判。
        @{ Id = '{arch}.count'; ForEach = 'arch'; From = 'cli-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
        # 来源是用户态驱动日志：运行时给 D3D12 建的栅栏映不映射 GPU 地址，只记录。
        @{ Id = '{arch}.judged'; ForEach = 'arch'; From = 'cli-{arch}-umd12'; Kind = 'info'
          Pattern = 'pfnCreateFence: fence .* created' }
      )
    }
  )
}
