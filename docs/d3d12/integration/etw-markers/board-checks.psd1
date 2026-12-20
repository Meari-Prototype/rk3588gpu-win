# ETW 与 PIX 标记的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；
# 由 tools\ci\board-run.ps1 读取。判据的文字说明与切片表达不了的步骤（WPR 会话的开与关、
# `markers: … history buffer created` 与提交行的核对）写在本目录 testing.md 的"上板时要核对的项"。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 缺省状态验证：不设 RK_D3D12_MARKERS、不开 WPR，读适配器打开关键行的 markers=，期望值由它推出。
# 前提里先运行一次 -caps，markers=1 才有后面两条切片；markers=0 (kernel caps …) 时本模块的切片都判 INVALID、不运行
# （记作驱动缺口：内核的 RkgIo_VERSION 恒置 RKGPU_CAP_HISTORY_BUFFER，driver/engine.c）。
# 探针用 ARM64 版；D3D12 日志由运行器以 <步骤>-<arch>-umd12 取回。
@{
  Schema  = 2
  Module  = 'D12-INTG-ETW'
  Title   = 'd3d12probe -caps and -etw: markers on by default with 1071 TRUE, then off with RK_D3D12_MARKERS=0'
  Minutes = 3
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Preflight = @{
    Steps  = @(
      @{ Name = 'gpu-device'; Action = 'pnp-check' }
      # 缺省状态运行一次 -caps：适配器打开的关键行在这里读出 markers=。
      # 探针整套通过时是 RESULT pass=6 fail=0 exit=0 skip=0；这里只判关键行。
      @{ Name = 'caps'; Action = 'run'; Session = 'service'; PerArch = $true
        Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'; Args = @('-caps')
        TimeoutSec = 60; KernelLog = $false }
    )
    Checks = @(
      @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      @{ Id = '{arch}.markers'; ForEach = 'arch'; From = 'caps-{arch}-umd12'
        Kind = 'match'; Pattern = 'markers=1$' }
    )
  }
  Slices  = @(
    # 缺省状态：标记判定为开，1071 答真，探针整套通过，没有设备移除。
    @{
      Name     = 'default'
      Seconds  = 30
      Switches = @()
      Steps    = @(
        # 不设 RK_D3D12_MARKERS、不开 WPR，-etw -hold 5000。
        @{ Name = 'etw'; Action = 'run'; Session = 'service'; PerArch = $true
          Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-etw', '-hold', '5000'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks   = @(
        # 期望值取自同一组探针在开发板上的读数。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'etw-{arch}'
          Kind = 'match'; Pattern = '^RESULT pass=6 fail=0 exit=0 skip=0$' }
        # markers=1：开关缺省打开且内核能力位在（判定见 loading/caps/design.md）。
        @{ Id = '{arch}.markers'; ForEach = 'arch'; From = 'etw-{arch}-umd12'
          Kind = 'match'; Pattern = 'markers=1$' }
        # 1071 的输出是 4 字节 BOOL（d3d12umddi.h 的 D3D12DDICAPS_TYPE_0073 一节），
        # 开发板实测 DataSize=4。
        @{ Id = '{arch}.getcaps'; ForEach = 'arch'; From = 'etw-{arch}-umd12'
          Kind = 'match'; Pattern = 'pfnGetCaps: Type=1071 DataSize=4 answer=SupportedBatchedMarkers=TRUE' }
        # 各列表建立行只记读数：没有 WPR 会话时运行时不建带 ENABLE_MARKERS 的列表，
        # flags 按实测记（0x0），不设门槛。
        @{ Id = '{arch}.flags'; ForEach = 'arch'; From = 'etw-{arch}-umd12'
          Kind = 'info'; Pattern = 'pfnCreateCommandList: command list .* created:' }
        # 没有设备移除：内核判错 0x11（驻留次数不足）或提交回 0xC0000001 时这里会出现。
        @{ Id = '{arch}.notremoved'; ForEach = 'arch'; From = 'etw-{arch}-umd12'
          Kind = 'absent'; Pattern = '0x887A0005|device removed' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'etw-{arch}:klog'
          Kind = 'klog-clean' }
      )
    }

    # 回退开关：被测对象就是开关本身（T4 设计第 1 条），只设探针进程的环境变量，
    # 不改注册表、不重启。
    @{
      Name     = 'off'
      Seconds  = 30
      Why      = 'the rollback switch itself: RK_D3D12_MARKERS=0 is set for the probe process only (Env), no registry change and no reboot'
      Switches = @()
      Steps    = @(
        @{ Name = 'etw-off'; Action = 'run'; Session = 'service'; PerArch = $true
          Arches = @('arm64'); Exe = '{probe}\d3d12probe.exe'
          Args = @('-etw', '-hold', '5000')
          Env = @{ RK_D3D12_MARKERS = '0' }; TimeoutSec = 120; KernelLog = $true }
      )
      Checks   = @(
        # 与不设 RK_D3D12_MARKERS 时的读数相同：1071 答假、列表 flags 0x0。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'etw-off-{arch}'
          Kind = 'match'; Pattern = '^RESULT pass=6 fail=0 exit=0 skip=0$' }
        @{ Id = '{arch}.markers'; ForEach = 'arch'; From = 'etw-off-{arch}-umd12'
          Kind = 'match'; Pattern = 'markers=0 \(env RK_D3D12_MARKERS=0\)$' }
        @{ Id = '{arch}.getcaps'; ForEach = 'arch'; From = 'etw-off-{arch}-umd12'
          Kind = 'match'; Pattern = 'pfnGetCaps: Type=1071 DataSize=4 answer=SupportedBatchedMarkers=FALSE' }
        @{ Id = '{arch}.flags'; ForEach = 'arch'; From = 'etw-off-{arch}-umd12'
          Kind = 'match'; Pattern = 'pfnCreateCommandList: command list .* created: type 0, queue flags 0x[0-9a-f]+, flags 0x0,' }
        # 开关关闭时不建资源、不提交标记：没有 markers: 开头的行。
        @{ Id = '{arch}.no_markers'; ForEach = 'arch'; From = 'etw-off-{arch}-umd12'
          Kind = 'absent'; Pattern = '^markers:' }
        @{ Id = '{arch}.notremoved'; ForEach = 'arch'; From = 'etw-off-{arch}-umd12'
          Kind = 'absent'; Pattern = '0x887A0005|device removed' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'etw-off-{arch}:klog'
          Kind = 'klog-clean' }
      )
    }
  )
}
