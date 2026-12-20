# 紧密放置对齐的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板上的检查”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 按切片组织：引用写 'D12-TEX-TALN:mem-tight'。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的硬件适配器，逐个适配器核对。
# 测试的条数不写死：以探针自己的 RESULT 行与逐项的 TEST 行为准。
# 两种“不支持”分开判（mem_tight_caps 的明细行 runtime_hr=<CheckFeatureSupport 的返回值> driver_tier=<等级|none> sdk=<…>）：
#   运行时不认得特性 54（runtime_hr 失败）是缺前提，判不出驱动，整片只出一行 SKIP，切片判 INVALID；原文在证据里：
#   mem_tight_caps 一行写出 runtime_hr 与 sdk，D12P loader 一行写出装载的运行时；
#   运行时认得而驱动经运行时答等级 0（driver_tier=0）才是驱动不支持，判 FAIL。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-TEX-TALN'
  Title   = 'd3d12probe-agility -mem: the four tight placed alignment items'
  Minutes = 1
  # 离屏渲染，不出画面。
  Visible = 'none'
  Slices  = @(
    # d3d12probe-agility -mem 一次运行：紧密对齐的四项与每份纹理描述的对齐。
    @{
      Name    = 'mem-tight'
      # 没有本切片的实测：按 20261204-1815 里同为一次 d3d12probe 运行、两台设备、取驱动日志的 -cache 一步 33.4 秒估计。
      Seconds = 45
      Steps   = @(
        # 紧密对齐要 Agility 运行时：d3d12probe-agility.exe 装载包里 D3D12\ 目录的运行时。只有 ARM64 的一份。
        # 不设环境变量：D3D12 缺省打开。超时沿用改前的 230 秒：这一步还没有上板实测的用时。
        @{ Name = 'taln'; Session = 'service'; Exe = '{pkg}\d3d12probe-agility.exe'; Args = @('-mem'); TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'taln'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
      )
      # 运行时不认得特性 54：CheckFeatureSupport 回失败（runtime_hr 的最高位为 1），整片只出一行 SKIP。
      SkipWhen = @(
        @{ Id = 'runtime'; From = 'taln'; Present = @('(?m)^D12P-MEM a\d+ test=mem_tight_caps runtime_hr=0x[89a-f]')
          Text = 'the D3D12 runtime does not know feature 54 (tight alignment): the mem_tight_caps line gives runtime_hr and sdk, the D12P loader line the runtime that was loaded; the driver cannot be judged' }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'taln'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'nofail'; From = 'taln'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 运行时认得特性 54 时，驱动经运行时答的等级不低于 1（每个适配器一行）；答 0 就是驱动不支持。
        @{ Id = '{adapter}.driver_tier'; ForEach = 'adapter'; From = 'taln'; Kind = 'match'; Count = 1
          Pattern = '^D12P-MEM {adapter} test=mem_tight_caps runtime_hr=0x0\S* driver_tier=[1-9]' }
        # 四项各自每个适配器一行 PASS；出现 SKIP 说明驱动经运行时答等级 0，判不通过。
        @{ Id = 'tex'; From = 'taln'; Kind = 'match'; Count = '{#adapter}'; Pattern = '^TEST mem_tight_tex +PASS' }
        @{ Id = 'mem_tight_caps'; From = 'taln'; Kind = 'match'; Pattern = '^TEST mem_tight_caps +PASS' }
        @{ Id = 'mem_tight_info'; From = 'taln'; Kind = 'match'; Pattern = '^TEST mem_tight_info +PASS' }
        @{ Id = 'mem_tight_placed'; From = 'taln'; Kind = 'match'; Pattern = '^TEST mem_tight_placed +PASS' }
        @{ Id = 'items.allpass'; From = 'taln'; Kind = 'absent'; Pattern = '^TEST (mem_tight_tex|mem_tight_caps|mem_tight_info|mem_tight_placed)\s+(?!\s|PASS\b)' }
        # 四份纹理描述的对齐：依次是 4096、65536、65536、4096。四个值的由来见同目录 testing.md 的 mem_tight_tex 一条。
        @{ Id = '{adapter}.align.tight'; ForEach = 'adapter'; From = 'taln'; Kind = 'match'; Count = 1
          Pattern = '^D12P-MEM {adapter} test=mem_tight_tex item=tight .* align=4096$' }
        @{ Id = '{adapter}.align.tight_rt'; ForEach = 'adapter'; From = 'taln'; Kind = 'match'; Count = 1
          Pattern = '^D12P-MEM {adapter} test=mem_tight_tex item=tight_rt .* align=65536$' }
        @{ Id = '{adapter}.align.plain'; ForEach = 'adapter'; From = 'taln'; Kind = 'match'; Count = 1
          Pattern = '^D12P-MEM {adapter} test=mem_tight_tex item=plain .* align=65536$' }
        @{ Id = '{adapter}.align.small'; ForEach = 'adapter'; From = 'taln'; Kind = 'match'; Count = 1
          Pattern = '^D12P-MEM {adapter} test=mem_tight_tex item=small .* align=4096$' }
        # 大小是 UINT64_MAX 说明分配信息的查询失败。
        @{ Id = 'size'; From = 'taln'; Kind = 'absent'; Pattern = 'test=mem_tight_tex item=.* size=18446744073709551615' }
        # 来源是用户态驱动日志：驱动收到了紧密标志（tight=1），资源数据的对齐回答 256（缓冲）或 4096（小纹理）。
        @{ Id = 'umd.tight'; From = 'taln-umd12'; Kind = 'match'; Pattern = 'tight=1' }
        @{ Id = 'umd.rda'; From = 'taln-umd12'; Kind = 'match'; Pattern = 'ResourceDataAlignment=(256|4096)( |,|$)' }
        @{ Id = 'klog'; From = 'taln:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
