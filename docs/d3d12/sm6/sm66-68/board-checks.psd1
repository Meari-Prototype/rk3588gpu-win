# 着色器模型 6.6～6.8 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板上的检查”一节。
# 按切片组织：引用写 'D12-SM6-SM66:sm6'。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的各行，逐个适配器核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-SM6-SM66'
  Title   = 'd3d12probe -sm6 on every adapter of this driver'
  Minutes = 8
  # 离屏渲染，不出画面。
  Visible = 'none'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'mesa/tests/d3d12probe/'
    'src/panfrost/d3d12/d3d12_sm_rules.h'
    'src/panfrost/d3d12/d3d12_shader_caps.h'
    'src/panfrost/d3d12/d3d12_shader_dxil.c'
    'src/panfrost/d3d12/d3d12_shader_dxil.h'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # d3d12probe -sm6 在每个探针架构上各运行一次。
    @{
      Name    = 'sm6'
      Steps   = @(
        # RK_D3D12=1 打开本驱动的 D3D12；不设时装载策略拒绝进程，探针一项都不运行。
        @{ Name = 'sm6'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-sm6')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'sm6-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 ' }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=\d+ fail=0 exit=0( |$)' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+ FAIL' }
        # 带梯度与偏置的比较采样：三个读数依次是 1.0、0.2、1.0，来自探针自己的 want 字段。
        @{ Id = '{arch}.{adapter}.cmp_bias'; ForEach = 'adapter'; From = 'sm6-{arch}'; Kind = 'match'; Count = 1
          Pattern = '^D12P-SM6 {adapter} test=sm68_cmp_sampler_bias level=\d+ got=0x3f800000,0x3e4ccccd,0x3f800000 want=0x3f800000,0x3e4ccccd,0x3f800000' }
        @{ Id = '{arch}.bias'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'match'; Count = '{#adapter}'; Pattern = '^TEST sm68_cmp_sampler_bias +PASS' }
        # 细节级别的计算：探针每一轮写一行，读数 got 要等于它自己的期望 want；轮数不写死。
        @{ Id = '{arch}.{adapter}.lod'; ForEach = 'adapter'; From = 'sm6-{arch}'; Kind = 'match'
          Pattern = '^D12P-SM6 {adapter} test=sm66_calc_lod round=\d+ .*got=(\S+) want=\1$' }
        @{ Id = '{arch}.lod.mismatch'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'absent'
          Pattern = 'test=sm66_calc_lod round=\d+ .*got=(\S+) want=(?!\1$)' }
        # 比较采样与计算着色器导数的四项，逐项点名。
        @{ Id = '{arch}.sm68_cmp'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'match'; Pattern = '^TEST sm68_cmp +PASS' }
        @{ Id = '{arch}.sm67_cmp_level'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'match'; Pattern = '^TEST sm67_cmp_level +PASS' }
        @{ Id = '{arch}.sm66_deriv_1d'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'match'; Pattern = '^TEST sm66_deriv_1d +PASS' }
        @{ Id = '{arch}.sm66_deriv_2d'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'match'; Pattern = '^TEST sm66_deriv_2d +PASS' }
        @{ Id = '{arch}.items.allpass'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'absent'
          Pattern = '^TEST (sm68_cmp|sm67_cmp_level|sm66_deriv_1d|sm66_deriv_2d)\s+(?!\s|PASS\b)' }
        # 内部 Vulkan 设备建成时写在标准错误里的一行（与探针的输出在同一个文件）：重心坐标的扩展与特性、长向量的扩展都已启用。
        @{ Id = '{arch}.ready.bary'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'match'
          Pattern = 'internal logical device ready.*(VK_KHR_fragment_shader_barycentric.*fragmentShaderBarycentric=1|fragmentShaderBarycentric=1.*VK_KHR_fragment_shader_barycentric)' }
        @{ Id = '{arch}.ready.longvec'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'match'
          Pattern = 'internal logical device ready.*VK_EXT_shader_long_vector' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'sm6-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.skips'; ForEach = 'arch'; From = 'sm6-{arch}'; Kind = 'info'; Pattern = '^TEST \S+ SKIP' }
        # 来源是用户态驱动日志：着色器缓存没有命中的行数，只记录。
        @{ Id = '{arch}.cachemiss'; ForEach = 'arch'; From = 'sm6-{arch}-umd12'; Kind = 'info'; Pattern = 'shader cache miss|deserialize failed' }
      )
    }
  )
}
