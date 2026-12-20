# 共享堆与资源的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 按切片组织：引用写 'D12-SHR-RES:share-ds'。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的各行，逐个适配器核对。
# 子进程的明细行在父进程的输出里带 "    child: " 前缀（父进程逐行转印），判据按带前缀的行认。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-SHR-RES'
  Title   = 'd3d12probe -share on every adapter of this driver'
  Minutes = 6
  # 离屏共享，不开窗口，不绘制。
  Visible = 'none'
  # 路径相对各自的仓库：mesa\tests\ 在本仓库，src\ 在 mesa 树。
  Paths   = @(
    'mesa/tests/d3d12probe/'
    'src/panfrost/lib/kmod/pan_wddm_shared_desc.h'
    'src/panfrost/d3d12/d3d12_shared.c'
    'src/panfrost/d3d12/d3d12_shared.h'
    'src/panfrost/d3d12/d3d12_shared_rules.h'
    'src/panfrost/d3d12/d3d12_texture.c'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name    = 'share-ds'
      # 预算按 12-07 包 30.0.1207.553 的实测（两个 RK3588 适配器）加约一成：六步共 244.0 秒，每步约 40 秒；
      # -share 三步各读回约 6.4 MB（约 5.47 万行）内核日志。上板汇总只记整片用时，没有逐步用时。
      Seconds = 270
      Why     = 'measured on the board with two RK3588 adapters (package 30.0.1207.553): 244.0 s in all for six steps, -share and -share -d3d11 on arm64, x64 and x86, about 40 s each; each -share step also reads back about 6.4 MB (54700 lines) of kernel log'
      Steps   = @(
        # RK_D3D12=1 打开本驱动的 D3D12；不设时装载策略拒绝进程，探针一项都不运行。
        @{ Name = 'share'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'; Args = @('-share')
          Env = @{ RK_D3D12 = '1' }; TimeoutSec = 230; KernelLog = $true }
        # 同一支再带 -d3d11：D3D11 与 D3D12 互开的六项验证经公共核对打开的路径没有回退。
        @{ Name = 'share11'; Session = 'service'; PerArch = $true; Exe = '{probe}\d3d12probe.exe'
          Args = @('-share', '-d3d11'); Env = @{ RK_D3D12 = '1' }; TimeoutSec = 230 }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'share-{arch}'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 ' }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=\d+ fail=0 exit=0( |$)' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+ FAIL' }
        # 深度模板共享那一项每个适配器一行 PASS：四种格式有一例失败即整项 FAIL。
        @{ Id = '{arch}.ds_passed'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST share_tex_ds +PASS' }
        # 四种格式各一个适配器一行：子进程打开成功、读回不符像素数为 0（平面数、行距与修饰符不写进
        # 判据，由驱动选择，只要求打开方与创建方相同，相同由日志里没有不符行证明）。
        @{ Id = '{arch}.ds_opened_d32'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-DS outcome=opened fmt=D32_FLOAT .* bad=0$' }
        @{ Id = '{arch}.ds_opened_d16'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-DS outcome=opened fmt=D16_UNORM .* bad=0$' }
        @{ Id = '{arch}.ds_opened_d24s8'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-DS outcome=opened fmt=D24_UNORM_S8_UINT .* bad=0$' }
        @{ Id = '{arch}.ds_opened_d32s8'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-DS outcome=opened fmt=D32_FLOAT_S8X24_UINT .* bad=0$' }
        # 反向写四例各一行（不带模板的两例清模板 0、带模板的两例清模板 5），每个适配器四行。
        @{ Id = '{arch}.ds_write_d32'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-DS write fmt=D32_FLOAT depth=0\.25 stencil=0 close_hr=0x00000000 wait=0$' }
        @{ Id = '{arch}.ds_write_d16'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-DS write fmt=D16_UNORM depth=0\.25 stencil=0 close_hr=0x00000000 wait=0$' }
        @{ Id = '{arch}.ds_write_d24s8'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-DS write fmt=D24_UNORM_S8_UINT depth=0\.25 stencil=5 close_hr=0x00000000 wait=0$' }
        @{ Id = '{arch}.ds_write_d32s8'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-DS write fmt=D32_FLOAT_S8X24_UINT depth=0\.25 stencil=5 close_hr=0x00000000 wait=0$' }
        @{ Id = '{arch}.ds_read_d32'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-SHARE a\d+ test=share_tex_ds item=d32 readback .* bad=0$' }
        @{ Id = '{arch}.ds_read_d16'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-SHARE a\d+ test=share_tex_ds item=d16 readback .* bad=0$' }
        @{ Id = '{arch}.ds_read_d24s8'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-SHARE a\d+ test=share_tex_ds item=d24s8 readback .* bad=0$' }
        @{ Id = '{arch}.ds_read_d32s8'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^D12P-SHARE a\d+ test=share_tex_ds item=d32s8 readback .* bad=0$' }
        # 本驱动上不应再出现打开被拒：出现即说明创建方没写类别 4，或打开方不认。
        @{ Id = '{arch}.ds_rejected'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'absent'
          Pattern = 'D12P-SHARECHILD-DS outcome=rejected' }
        # 一维 256×1、三维 32×32×4 与 64×64 4 采样三项各一行 PASS，每个适配器一行。
        @{ Id = '{arch}.t1d_passed'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST share_tex_1d +PASS' }
        @{ Id = '{arch}.t3d_passed'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST share_tex_3d +PASS' }
        @{ Id = '{arch}.msaa_passed'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST share_tex_msaa +PASS' }
        # 子进程明细：一维与三维读回逐字节相同；多采样先核对维度、采样数与格式，再解算成 1 采样后
        # 比首像素（父进程清成 64/128/192/255）。
        @{ Id = '{arch}.t1d_child'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD share_tex_1d PASS step=all' }
        @{ Id = '{arch}.t3d_child'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD share_tex_3d PASS step=all' }
        @{ Id = '{arch}.msaa_child'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^\s+child: D12P-SHARECHILD-MSAA outcome=opened dimension=3 samples=4 fmt=R8G8B8A8_UNORM 64x64 px=64,128,192,255 bad=0$' }
        @{ Id = '{arch}.msaa_rejected'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'absent'
          Pattern = 'D12P-SHARECHILD-MSAA outcome=rejected' }
        # 来源是用户态驱动日志：打开方走的是“按同一组建图参数重建”那一支，创建方的建成后核对与
        # 打开方的逐值比较都没有写不符。
        @{ Id = '{arch}.umd.rebuild'; ForEach = 'arch'; From = 'share-{arch}-umd12'; Kind = 'match'
          Pattern = 'route=D3D12 rebuild' }
        @{ Id = '{arch}.umd.mismatch'; ForEach = 'arch'; From = 'share-{arch}-umd12'; Kind = 'absent'
          Pattern = 'the built image has modifier|fails its own check|only a D3D12 rebuild description block opens a 1D or 3D texture' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'share-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.skips'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = '^TEST \S+ SKIP' }
        # D3D11 与 D3D12 互开的六项：全过，或运行时拒开扩展组合的 SKIP（与 11-25 的总包 30.0.1125.1200 同判定）。
        @{ Id = '{arch}.share11.result'; ForEach = 'arch'; From = 'share11-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=\d+ fail=0 exit=0( |$)' }
        @{ Id = '{arch}.share11.nofail'; ForEach = 'arch'; From = 'share11-{arch}'; Kind = 'absent'
          Pattern = '^TEST \S+ FAIL' }
        @{ Id = '{arch}.share11.items'; ForEach = 'arch'; From = 'share11-{arch}'; Kind = 'absent'
          Pattern = '^TEST (share11_to_12|share12_to_11)_\S+\s+(?!\s|PASS\b|SKIP \S* ?reason=cross_api_open)' }
        @{ Id = '{arch}.share11.skips'; ForEach = 'arch'; From = 'share11-{arch}'; Kind = 'info'
          Pattern = '^TEST (share11_to_12|share12_to_11)_\S+\s+SKIP' }
      )
    }
  )
}
