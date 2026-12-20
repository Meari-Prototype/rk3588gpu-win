# 管线库的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 按切片组织：引用写 'D12-CACH-PLIB:cache'。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的硬件适配器，
# 按这个个数核对每个适配器一行的读数。测试的条数不写死：以探针自己的 RESULT 行为准。
# 管线库写进探针的缓存文件：同一个驱动包上第二次运行会命中第一次写下的条目，读数以装包后的第一次运行为准。
# 不设任何环境变量：D3D12 缺省打开、功能级缺省 11_0。判据都读探针输出与内核日志，不取用户态驱动日志
# （取日志要打开详细日志并多传一份文件）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-CACH-PLIB'
  Title   = 'd3d12probe -cache, a pipeline library loaded with a different stage composition'
  Minutes = 1
  # 离屏渲染，不出画面。
  Visible = 'none'
  Slices  = @(
    # d3d12probe -cache 一次运行：整组的结论与段组成不符的载入。
    @{
      Name    = 'cache'
      # 按 20261204-1815 的实测：本切片 33.4 秒，其中探针 8 秒、取回用户态驱动日志 6 秒、取内核日志 8 秒；
      # 不再取用户态驱动日志，按 30 秒计。
      Seconds = 30
      Steps   = @(
        # 只运行 ARM64 的一份。超时沿用改前的 230 秒。
        @{ Name = 'plib'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-cache'); TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'plib'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'plib'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'nofail'; From = 'plib'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        # 段组成不符的载入：每个适配器一行 TEST，全部通过。
        @{ Id = 'mismatch.test'; From = 'plib'; Kind = 'match'; Count = '{#adapter}'; Pattern = '^TEST cache_lib_stage_mismatch +PASS' }
        # 每个适配器一行读数，两种结局都符合文档：不带几何段的载入被拒（E_INVALIDARG）而带几何段的载入成功，
        # 或运行时去掉几何段后编译成功。带几何段的载入必须是 S_OK。
        @{ Id = 'mismatch.reading'; From = 'plib'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'test=cache_lib_stage_mismatch .*(load_without_gs=0x80070057 .*load_with_gs=0x00000000 .*outcome=rejected_as_documented|load_without_gs=0x00000000 .*load_with_gs=0x00000000 .*outcome=compiled_without_gs)' }
        @{ Id = 'klog'; From = 'plib:klog'; Kind = 'klog-clean' }
        @{ Id = 'count'; From = 'plib'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
  )
}
