# 细分与几何着色器、流输出组合的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板测试”一节：fl11probe 的 -tess 组，与本模块直接相关的是 tess_gs、tess_so、
# tess_domain_so 三组；细分因子读回与剪空批的两处修复都在这一组的补丁绘制路径上。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D11-TESS-TGSO'
  Title   = 'fl11probe -tess: tessellation with a geometry shader and stream output, on every probe architecture'
  Minutes = 3
  # 离屏渲染与流输出，不开窗口，屏幕上不绘制。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # tess：每个架构的 fl11probe 运行 -tess 一次。进程里设 RK_UMD_ALLOW=fl11probe.exe（testing.md 的写法），不设功能等级
    # 的测试开关：缺省档已报到 11_1。末行 fail=0、skip=0；三组相关项各自 PASS；内核日志没有错误行与页错误。
    @{
      Name    = 'tess'
      Steps   = @(
        @{ Name = 'tess'; Session = 'service'; PerArch = $true; Exe = '{probe}\fl11probe.exe'; Args = @('-tess')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 300; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'probe-result' }
        @{ Id = '{arch}.noskip'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 skip=0 ' }
        @{ Id = '{arch}.gs'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'match'; Pattern = '^TEST tess_gs +PASS' }
        @{ Id = '{arch}.so'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'match'; Pattern = '^TEST tess_so +PASS' }
        @{ Id = '{arch}.domain_so'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'match'; Pattern = '^TEST tess_domain_so +PASS' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'tess-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.tests'; ForEach = 'arch'; From = 'tess-{arch}'; Kind = 'info'; Pattern = '^TEST ' }
      )
    }
  )
}
