# CPU 访问纹理的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板上的检查”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 按切片组织：引用写 'D12-TEX-TCPU:default-heap-layout'。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的各行，逐个适配器核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-TEX-TCPU'
  Title   = 'd3d12probe -tex: default-heap textures keep their layout, and CPU access still works'
  Minutes = 10
  # 离屏建拆纹理，不开窗口，不绘制。
  Visible = 'none'
  Slices  = @(
    # d3d12probe -tex 一次运行：默认堆的纹理按普通布局建（不是运行时填回的 ROW_MAJOR
    # 所对应的线性布局），CPU 可见堆上的 WriteToSubresource 与 ReadFromSubresource 仍逐字节相同。
    @{
      Name    = 'default-heap-layout'
      Steps   = @(
        # RK_D3D12=1 打开本驱动的 D3D12；不设时装载策略拒绝进程，探针一项都不运行。
        @{ Name = 'tex'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-tex')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 600; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'tex-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'tex-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'tex-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 默认堆的九种提交纹理建出；CPU 可见堆上的单张与多子资源纹理读写逐字节相同。
        @{ Id = '{arch}.create'; ForEach = 'arch'; From = 'tex-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST tex_create +PASS' }
        @{ Id = '{arch}.cpu'; ForEach = 'arch'; From = 'tex-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST tex_cpu +PASS' }
        @{ Id = '{arch}.shapes'; ForEach = 'arch'; From = 'tex-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST tex_cpu_shapes +PASS' }
        # 来源是用户态驱动日志：默认堆上的单采样颜色纹理以 Layout=1、不带
        # pRowMajorLayout 到达时按普通描述的掩码建（一维与三维是提交纹理的三类全允许
        # 0x7；二维走计划记下的显式修饰符），建成行不是线性。
        @{ Id = '{arch}.umd.fillback'; ForEach = 'arch'; From = 'tex-{arch}-umd12'; Kind = 'match'
          Pattern = 'descriptor Layout=1 .* layout mask 0x7: the descriptor is row-major without pRowMajorLayout' }
        @{ Id = '{arch}.umd.nonlinear'; ForEach = 'arch'; From = 'tex-{arch}-umd12'; Kind = 'match'
          Pattern = 'created in heap .* type 2D, 256x256x1, mips 1, samples 1, format 28 \(PIPE_FORMAT_R8G8B8A8_UNORM\), layout (afbc|u-interleaved)' }
        # 补丁不应产生的行：默认堆上 256×256 的单采样颜色纹理（格式 28）查三类全允许的
        # 掩码 0x7 失败，说明判定次序与后端回答不符。`texture desc rejected` 不判：探针
        # 故意建 2、16 采样的纹理与三个只打印 hr 的大纹理，健康的构建也会写这些行。
        @{ Id = '{arch}.umd.queryfail'; ForEach = 'arch'; From = 'tex-{arch}-umd12'; Kind = 'absent'
          Pattern = 'querying a texture with layout mask 0x7 failed: format 28 .*256x256x1, mips 1, samples 1' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'tex-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.skips'; ForEach = 'arch'; From = 'tex-{arch}'; Kind = 'info'; Pattern = '^TEST \S+ SKIP' }
      )
    }
  )
}
