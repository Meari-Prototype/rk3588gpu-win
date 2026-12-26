# 共享资源与显存让出的开发板判据。格式见 tools/ci/lib/board-checks.ps1 的文件头；由 tools/ci/board-run.ps1 读取。
# 判据的文字说明写在 docs/d3d9/testing/d3d9probe/testing.md 的“开发板测试”一节（-share 的两行）。
# 按切片组织：引用写 'D9-RES-SHR:share-d3d12' 或 'D9-RES-SHR:share-formats'，
# 切片按名字选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# 本切片没有开关：D3D12 用户态驱动要的 RK_D3D12 由步骤的 Env 给出，不写注册表。
# 判据的条数不写死：以探针自己的 RESULT 行与逐项的 TEST 行为准。x86 进程用不上只注册 ARM64X 的
# D3D12 用户态驱动，sh_d3d12、sh_d12_f16、sh_d12_srgb 与两条 sRGB 子判在 x86 上预期是 SKIP，
# 因此这三项只判 ARM64 与 x64，x86 只记录；sh_d11_f16、sh_d11_srgb、sh_d9_f16 三个架构都判。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D9-RES-SHR'
  Title   = 'd3d9probe -share: D3D9Ex opens textures shared by the D3D11 and D3D12 drivers'
  Minutes = 1
  # none 表示不出画面：-share 在隐藏焦点窗口上建设备，纹理都是离屏的。
  Visible = 'none'
  # 改动到模块的对应：探针在本仓库的 mesa/tests，驱动源码在 mesa 树。同目录 README.md 没有“代码位置”
  # 一张表（本模块的驱动源码都在 mesa 树），因此判据文件自己写明这四条。
  Paths   = @(
    'mesa/tests/d3d9probe/'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp'
    'src/gallium/frontends/d3d10umd/d3d9/D3D9SharedDesc.h'
    'src/panfrost/lib/kmod/pan_wddm_shared_desc.h'
  )
  Slices  = @(
    @{
      Name    = 'share-d3d12'
      Minutes = 1
      # 开发板实测 40.2 s（包 30.0.1207.413）；与 share-formats 共用同一次 -share 运行（Share = 'd9-share'），
      # 合并后两片合计只跑一次约 41 s，单跑预算取 60 s。
      Seconds = 60
      Why     = 'measured 40.2 s on the board (package 30.0.1207.413); shares d9-share with share-formats so both slices judge one per-arch d3d9probe -share run'
      # D3D9 探针要在控制台会话（会话 1）运行，转会话由运行器做。
      Steps   = @(
        @{ Name = 'share'; Session = 'console'; PerArch = $true; Exe = '{probe}\d3d9probe.exe'; Args = @('-share')
           Env = @{ RK_D3D12 = '1' }; TimeoutSec = 120; KernelLog = $true; Share = 'd9-share' }
      )
      Checks = @(
        # d3d9probe 的 RESULT 行没有 skip= 字段，probe-result 判法不适用，用 match。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=default( |$)' }
        @{ Id = '{arch}.sh_child'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST sh_child +PASS' }
        @{ Id = '{arch}.sh_d3d9'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST sh_d3d9 +PASS' }
        @{ Id = 'arm64.sh_d3d12'; From = 'share-arm64'; Kind = 'match'; Pattern = '^TEST sh_d3d12 +PASS' }
        @{ Id = 'x64.sh_d3d12'; From = 'share-x64'; Kind = 'match'; Pattern = '^TEST sh_d3d12 +PASS' }
        @{ Id = '{arch}.sh_d3d12.line'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = '^TEST sh_d3d12 ' }
        @{ Id = '{arch}.kmt'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = 'share: kmt d3d12-created ' }
        # 来源是运行器取回的 D3D12 用户态驱动日志：这张纹理的共享计划行。
        @{ Id = '{arch}.plan'; ForEach = 'arch'; From = 'share-{arch}-umd12'; Kind = 'info'; Pattern = 'shared desc: heap .* cross_api=' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'share-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    @{
      Name    = 'share-formats'
      Minutes = 1
      # 开发板实测 39.6 s（包 30.0.1207.413）；与 share-d3d12 共用同一次 -share 运行（Share = 'd9-share'），
      # 合并后两片合计只跑一次约 41 s，单跑预算取 60 s。
      Seconds = 60
      Why     = 'measured 39.6 s on the board (package 30.0.1207.413); shares d9-share with share-d3d12 so both slices judge one per-arch d3d9probe -share run'
      # FP16 与 sRGB 五项。D3D9 探针要在控制台会话（会话 1）运行，转会话由运行器做。
      # 步骤、会话与 RK_D3D12=1 同切片 share-d3d12：sh_d12_* 走 D3D12 用户态驱动，
      # sh_d11_* 与 sh_d9_f16 只用 D3D9 与 D3D10/11 两个前端。
      Steps   = @(
        @{ Name = 'share'; Session = 'console'; PerArch = $true; Exe = '{probe}\d3d9probe.exe'; Args = @('-share')
           Env = @{ RK_D3D12 = '1' }; TimeoutSec = 120; KernelLog = $true; Share = 'd9-share' }
      )
      Checks = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0 mode=default( |$)' }
        @{ Id = '{arch}.sh_d11_f16'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST sh_d11_f16 +PASS' }
        @{ Id = '{arch}.sh_d11_srgb'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST sh_d11_srgb +PASS' }
        @{ Id = '{arch}.sh_d9_f16'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST sh_d9_f16 +PASS' }
        # sh_d12_* 与两条 sRGB 子判只在 ARM64 与 x64 上判：x86 进程用不上只注册 ARM64X 的 D3D12
        # 用户态驱动，预期 SKIP。
        @{ Id = 'arm64.sh_d12_f16'; From = 'share-arm64'; Kind = 'match'; Pattern = '^TEST sh_d12_f16 +PASS' }
        @{ Id = 'x64.sh_d12_f16'; From = 'share-x64'; Kind = 'match'; Pattern = '^TEST sh_d12_f16 +PASS' }
        @{ Id = 'arm64.sh_d12_srgb'; From = 'share-arm64'; Kind = 'match'; Pattern = '^TEST sh_d12_srgb +PASS' }
        @{ Id = 'x64.sh_d12_srgb'; From = 'share-x64'; Kind = 'match'; Pattern = '^TEST sh_d12_srgb +PASS' }
        @{ Id = 'arm64.srgb_read'; From = 'share-arm64'; Kind = 'match'; Pattern = 'share: sh_d12_srgb srgb-read match' }
        @{ Id = 'x64.srgb_read'; From = 'share-x64'; Kind = 'match'; Pattern = 'share: sh_d12_srgb srgb-read match' }
        @{ Id = 'arm64.srgb_write'; From = 'share-arm64'; Kind = 'match'; Pattern = 'share: sh_d12_srgb srgb-write match' }
        @{ Id = 'x64.srgb_write'; From = 'share-x64'; Kind = 'match'; Pattern = 'share: sh_d12_srgb srgb-write match' }
        # 记录项：各架构的逐项行、两条 DXGI 91/93 的记录行、五组内核侧记录行与 D3D12 的共享计划行。
        @{ Id = '{arch}.sh_d12_fmt.line'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = '^TEST sh_d12_(f16|srgb) ' }
        @{ Id = '{arch}.record'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = 'share: record sh_d12_srgb dxgi=' }
        @{ Id = '{arch}.kmt'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = 'share: kmt (d3d12|d3d11|d3d9)-(f16|srgb)-created ' }
        @{ Id = '{arch}.plan'; ForEach = 'arch'; From = 'share-{arch}-umd12'; Kind = 'info'; Pattern = 'shared desc: heap .* cross_api=' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'share-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
