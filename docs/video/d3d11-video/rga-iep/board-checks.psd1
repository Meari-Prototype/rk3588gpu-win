# RGA 与 IEP 视频处理的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板验证”一节；D3D12 一侧的读数与期望值取自 D3D12 视频处理的测试文档
# （docs\video\d3d12-video\video-processor\testing.md 的“开发板硬件对照（离屏）”一节）。
# 缺省状态验证：RGA3 与 IEP2 按驱动缺省按需上电（INF 写入 Parameters\VideoRga = 1、VideoIep = 1，缺项同样按缺省开），
# 分流开关 ClassKey\VideoVpHw 缺省不设（开）；硬件调度（Parameters\HwSch，INF 缺省 1）不影响 RGA3、IEP2 的节点与上电。
# 本切片不写开关、不重启 GPU 设备。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-D11V-RGA'
  Title   = 'Video processing on RGA3 and IEP2: D3D12 -vproc and D3D11 -d3d11vp from default state'
  Minutes = 2
  # 两个探针都离屏处理，屏幕上不绘制任何内容。
  Visible = 'none'
  Paths   = @('driver/video_rga3_calc.h', 'driver/video_iep2_calc.h', 'mesa/tests/d3d12probe/', 'mesa/tests/vdecprobe/')
  Slices  = @(
    # hw-route：按缺省状态验证，不写开关、不重启 GPU 设备——Parameters\VideoRga 与 VideoIep 按驱动缺省按需上电，
    # 适配器键 VideoVpHw 不设（或 1）即开；前提由切片的 Preflight 读这三项与 GPU 设备状态判（任一项被显式关成 0、
    # 读不出或键不在时判 INVALID）。
    #   vproc：d3d12probe -vproc。末行 fail=0；两项自定义去隔行（IEP2）判 PASS；队列拆除时的合计行里 RGA3 段数与 IEP2
    #          运行次数都不为 0、退回 GPU 的次数为 0；没有 RGA3 执行被拒的行。
    #   d3d11vp：vdecprobe -d3d11vp，D3D11 一侧的同一组处理，末行 fail=0。
    @{
      Name      = 'hw-route'
      # 开发板实测 38.3 s（30.26.1210.1154）与 36.3 s（30.26.1210.1245；30.0.1207.238 为 48.2 s）；删去开关与重启后取 60 s 预算。
      Seconds   = 60
      Why       = 'measured 38.3 s on 30.26.1210.1154 and 36.3 s on 30.26.1210.1245 (48.2 s on 30.0.1207.238): d3d12probe -vproc and vdecprobe -d3d11vp with kernel logs; RGA3 and IEP2 power on on demand by default, so the slice writes no switch and restarts nothing'
      Minutes   = 2
      # 前提（Preflight）：按缺省状态验证，先读一次 Parameters\VideoRga、VideoIep、适配器键 VideoVpHw 与 GPU 设备状态，不改注册表。
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' }; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoRga='' + (Read-Sw $p ''VideoRga''); ''SWITCH VideoIep='' + (Read-Sw $p ''VideoIep''); ''SWITCH VideoVpHw='' + (Read-Sw $c ''VideoVpHw'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'rga.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRga=' }
          @{ Id = 'rga.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRga=(?!(absent|1)$)' }
          @{ Id = 'iep.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoIep=' }
          @{ Id = 'iep.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoIep=(?!(absent|1)$)' }
          @{ Id = 'vphw.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoVpHw=' }
          @{ Id = 'vphw.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoVpHw=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'vproc'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-vproc')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 230; KernelLog = $true }
        @{ Name = 'd3d11vp'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11vp'); TimeoutSec = 230; KernelLog = $true }
      )
      Checks   = @(
        # d3d12probe 的 RESULT 行不带 skip= 一项，probe-result 读不了，按原文匹配。
        @{ Id = 'vproc.result'; From = 'vproc'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0' }
        @{ Id = 'vproc.deint'; From = 'vproc'; Kind = 'match'; Pattern = '^TEST vproc_deint_custom +PASS' }
        @{ Id = 'vproc.order'; From = 'vproc'; Kind = 'match'; Pattern = '^TEST vproc_deint_custom_order +PASS' }
        @{ Id = 'vproc.rga3'; From = 'vproc-umd12'; Kind = 'match'; Pattern = 'd3d12: video-hw totals queue=\S+ rga3-segs=[1-9]\d* ' }
        @{ Id = 'vproc.iep2'; From = 'vproc-umd12'; Kind = 'match'; Pattern = 'd3d12: video-hw totals queue=\S+ rga3-segs=\d+ iep2-runs=[1-9]\d* ' }
        @{ Id = 'vproc.fallback'; From = 'vproc-umd12'; Kind = 'absent'; Pattern = 'd3d12: video-hw totals .* fallback=[1-9]' }
        @{ Id = 'vproc.rejected'; From = 'vproc-umd12'; Kind = 'absent'; Pattern = 'd3d12: video-hw rga3 run rejected' }
        @{ Id = 'vproc.totals'; From = 'vproc-umd12'; Kind = 'info'; Pattern = 'd3d12: video-hw totals ' }
        @{ Id = 'vproc.queue'; From = 'vproc-umd12'; Kind = 'info'; Pattern = 'd3d12: video-hw process queue ' }
        @{ Id = 'vproc.tests'; From = 'vproc'; Kind = 'info'; Pattern = '^TEST vproc_' }
        @{ Id = 'vproc.klog'; From = 'vproc:klog'; Kind = 'klog-clean' }
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip= 一项，probe-result 读不了，按原文匹配。
        @{ Id = 'd3d11vp.result'; From = 'd3d11vp'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'd3d11vp.klog'; From = 'd3d11vp:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
