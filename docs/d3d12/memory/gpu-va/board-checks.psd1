# GPU 地址的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板上的检查”一节。
# 写法规则见 docs/testing/board/criteria.md：缺省状态验证、期望值由读数推出、门槛写出处、维护者在场的窗口。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 应用堆（CreateHeap、提交资源与放置资源所在的堆）的 GPU 地址改从 PanVK 的数据窗取（文明 6
# 加载时首窗 [0x102000000, 0x200000000) 用尽、碎成 404 段，126.2 MiB 的堆取不到地址）。探针在 arm64 与 x64 上各跑
# 一次：x64 是文明 6 实际用的那一份用户态驱动。不设任何环境变量：D3D12 缺省打开。
# 探针因可用物理内存不足而停下时（开发板 12 GB、维护者在用），两条 PASS 判据判 SKIP，不判 FAIL。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-MEM-GVA'
  Title   = 'd3d12probe -gva: application heaps get GPU addresses above the first window, high-address copy and root SRV/UAV compute read back correctly, and a 126 MiB heap still fits after fragmentation'
  Minutes = 2
  # 只用计算与拷贝队列，不开窗口，屏幕上不绘制。
  Visible = 'none'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'mesa/tests/d3d12probe/d3d12probe_gva.h'
    'mesa/tests/d3d12probe/d3d12probe_gva_dxil.h'
    'mesa/tests/d3d12probe/hlsl/gva_root_copy.hlsl'
    'src/panfrost/d3d12/d3d12_heap.c'
    'src/panfrost/vulkan/panvk_d3d12_memory.c'
    'src/panfrost/vulkan/panvk_device.h'
    'src/panfrost/vulkan/panvk_va_budget.h'
    'src/panfrost/lib/kmod/pan_wddm_vm.c'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name    = 'gva'
      # 电脑上 d3d12probe -gva -warp 实测 0.84 秒；按 3 倍、两个架构估计。
      Seconds = 6
      Why     = '没有板上实测，按电脑上 WARP 的用时估计：d3d12probe -gva -warp 0.84 s，3 倍、两个架构约 6 s；板上要建拆约 1200 块堆，实际用时可能远超 WARP，TimeoutSec 240 兜底，等第一次上板读数回来再校正'
      Steps   = @(
        # 超时取 240 秒：板上要建满 5.5 GiB 的堆再建三轮小堆，还没有实测用时。
        @{ Name = 'gva'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-gva'); TimeoutSec = 240; KernelLog = $true }
      )
      Checks  = @(
        # 判据级 SkipWhen 的 From 不展开 {arch}（board-checks.ps1 的 Test-BoardSkipHit 按原文取来源），所以这三条按
        # 架构各写一份，不用 ForEach。包里总有 arm64 与 x64 两份探针；板上缺 x64 那份时 x64 的三条判 INVALID（文件不在），
        # 这时测不到文明 6 用的那一份用户态驱动，不能算通过。
        # 5.5 GiB 的应用堆全部建成、至少一块落在首窗之上，地址最高的一块上拷贝与根 SRV/UAV 的计算读回都对；文明 6 的
        # 失败形态（小堆建满、拆一半造出不大于 24 MiB 的空洞）之后三轮的 126.19 MiB 上传堆都建成。
        @{ Id = 'arm64.high'; From = 'gva-arm64'; Kind = 'match'; Pattern = '^TEST gva_high +PASS'
          SkipWhen = @{ From = 'gva-arm64'; Present = @('(?m)^D12P-GVA a\d+ test=gva_high stopped=low_memory ')
            Text = 'the probe stopped creating heaps because less than 2 GiB of physical memory was available (low_memory)'
            Quote = 'test=gva_high stopped=low_memory' } }
        @{ Id = 'arm64.frag'; From = 'gva-arm64'; Kind = 'match'; Pattern = '^TEST gva_frag +PASS'
          SkipWhen = @{ From = 'gva-arm64'; Present = @('(?m)^D12P-GVA a\d+ test=gva_frag stopped=low_memory ')
            Text = 'the probe stopped creating heaps because less than 2 GiB of physical memory was available (low_memory)'
            Quote = 'test=gva_frag stopped=low_memory' } }
        @{ Id = 'arm64.result'; From = 'gva-arm64'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0'
          SkipWhen = @{ From = 'gva-arm64'
            Present = @('(?m)^D12P-GVA a\d+ test=gva_high stopped=low_memory ', '(?m)^D12P-GVA a\d+ test=gva_frag stopped=low_memory ')
            Text = 'both subtests stopped for low memory, so nothing passed; their own lines report it' } }
        @{ Id = 'x64.high'; From = 'gva-x64'; Kind = 'match'; Pattern = '^TEST gva_high +PASS'
          SkipWhen = @{ From = 'gva-x64'; Present = @('(?m)^D12P-GVA a\d+ test=gva_high stopped=low_memory ')
            Text = 'the probe stopped creating heaps because less than 2 GiB of physical memory was available (low_memory)'
            Quote = 'test=gva_high stopped=low_memory' } }
        @{ Id = 'x64.frag'; From = 'gva-x64'; Kind = 'match'; Pattern = '^TEST gva_frag +PASS'
          SkipWhen = @{ From = 'gva-x64'; Present = @('(?m)^D12P-GVA a\d+ test=gva_frag stopped=low_memory ')
            Text = 'the probe stopped creating heaps because less than 2 GiB of physical memory was available (low_memory)'
            Quote = 'test=gva_frag stopped=low_memory' } }
        @{ Id = 'x64.result'; From = 'gva-x64'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0'
          SkipWhen = @{ From = 'gva-x64'
            Present = @('(?m)^D12P-GVA a\d+ test=gva_high stopped=low_memory ', '(?m)^D12P-GVA a\d+ test=gva_frag stopped=low_memory ')
            Text = 'both subtests stopped for low memory, so nothing passed; their own lines report it' } }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'gva-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 板上没有页错误与超时恢复：高地址上的映射与根描述符都对。
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'gva-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.addresses'; ForEach = 'arch'; From = 'gva-{arch}'; Kind = 'info'; Pattern = 'D12P-GVA .*test=gva_high .*high=' }
        @{ Id = '{arch}.memory'; ForEach = 'arch'; From = 'gva-{arch}'; Kind = 'info'; Pattern = 'avail_phys_mib' }
        # 来源是用户态驱动日志：应用堆的建成行写地址来自数据窗。
        @{ Id = '{arch}.data_heap'; ForEach = 'arch'; From = 'gva-{arch}-umd12'; Kind = 'info'
          Pattern = 'heap .* created: .*GPU address heap=data' }
      )
    }
  )
}
