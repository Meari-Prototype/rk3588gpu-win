# 查询的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”一节。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 只运行 d3d11probe -query：八项查询与谓词在同一个进程里运行，画在离屏目标上再读回，不建窗口，屏幕上不画任何内容。
# 重点是 query_occl_stats：遮挡与管线统计同时进行时按段计数（遮挡覆盖自己的两段，统计的 PS 覆盖中间一段）；
# 改前遮挡只剩第一段，这一项判失败。其余七项与 testing.md 第 1 步的表相同，全部 PASS。
@{
  Schema  = 2
  Module  = 'D3D-PIPE-QRY'
  Title   = 'D3D10/11 queries on the board: the eight items of d3d11probe -query, with occlusion and pipeline statistics counted per segment'
  Minutes = 2
  Visible = 'none'
  Paths   = @(
    'mesa/tests/d3d11probe/'
    'src/gallium/frontends/d3d10umd/Query.cpp'
  )
  Slices  = @(
    # 一步：ARM64 包里的 d3d11probe（计数在 GPU 上，与进程架构无关，只运行一个架构）。
    # 用时：八项各约 1 秒，加建设备与退出；探针自己的看门狗 60 秒。
    @{
      Name    = 'query'
      Seconds = 40
      Steps   = @(
        @{ Name = 'query'; Session = 'service'; Exe = '{pkg}\d3d11probe.exe'; Args = @('-query', '-t', '60000'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'query'; Kind = 'probe-result' }
        # 查询各项的 TEST 行前面有探针的计时前缀（[   271.351 ms] query_occl  TEST query_occl  PASS …），
        # 所以按行首或空白之后的 TEST 认，不锚在行首：锚在行首时 absent 一条看不见带前缀的 FAIL，反判 PASS。
        @{ Id = 'nofail'; From = 'query'; Kind = 'absent'; Pattern = '(^|\s)TEST \S+\s+(FAIL|SKIP)' }
        @{ Id = 'occl'; From = 'query'; Kind = 'match'; Pattern = '(^|\s)TEST query_occl +PASS' }
        @{ Id = 'pipeline'; From = 'query'; Kind = 'match'; Pattern = '(^|\s)TEST query_pipeline +PASS' }
        @{ Id = 'occl-stats'; From = 'query'; Kind = 'match'; Pattern = '(^|\s)TEST query_occl_stats +PASS' }
        @{ Id = 'readings'; From = 'query'; Kind = 'info'; Pattern = '(^|\s)TEST query_' }
        @{ Id = 'klog'; From = 'query:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
