# 有类型 UAV 读写的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 只运行 fl11probe -uav：UAV 组各项画在离屏资源上再读回，不建窗口，屏幕上不画任何内容。
# 重点是 uav_typed 的九个变体：只写五个格式，加三种 R32 与 R8G8B8A8_UINT 的先读后写。四分量整数的读改写
# 曾只写第一个分量（读格式改为四分量纯整数后修好），这一变体的行写在 uav_typed 的细节里。
# 探针进程设 RK_UMD_ALLOW=fl11probe.exe 与 RK_UMD_FL11=1（功能等级 11 的 UAV 组要开这个开关）。
@{
  Schema  = 2
  Module  = 'D11-OPT-TUAV'
  Title   = 'Typed UAV load and store on the board: the UAV group of fl11probe, including the four-component integer read-modify-write'
  Minutes = 2
  Visible = 'none'
  Paths   = @(
    'mesa/tests/fl11probe/'
    'src/gallium/frontends/d3d10umd/'
  )
  Slices  = @(
    # 一步：ARM64 包里的 fl11probe；探针自己的看门狗是整次运行 60 秒。
    @{
      Name    = 'uav'
      Seconds = 60
      Steps   = @(
        @{ Name = 'uav'; Session = 'service'; Exe = '{pkg}\fl11probe.exe'; Args = @('-uav')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe'; RK_UMD_FL11 = '1' }; TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'uav'; Kind = 'probe-result' }
        @{ Id = 'nofail'; From = 'uav'; Kind = 'absent'; Pattern = '^TEST \S+\s+FAIL' }
        @{ Id = 'typed'; From = 'uav'; Kind = 'match'; Pattern = '^TEST uav_typed +PASS' }
        @{ Id = 'rgba8u'; From = 'uav'; Kind = 'info'; Pattern = 'rmw R8G8B8A8_UINT' }
        @{ Id = 'items'; From = 'uav'; Kind = 'info'; Pattern = '^TEST uav_' }
        @{ Id = 'klog'; From = 'uav:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
