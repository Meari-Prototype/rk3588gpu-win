# 影子页表的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板测试"与"判据汇总"两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-MMU-SHAD'
  Title   = 'Video shadow page tables: both first-fill paths occur, skipped for a direct-submit process and filled for a D3D11 video process'
  Minutes = 2
  # 只离屏运行 vdecprobe，不出画面。
  Visible = 'none'
  # 影子的建立与首次填充（vmmu.c），根表的来源（paging.c 的钩子）与同步引擎（video_shad_calc.h，经 video_calc.h 包含）。
  Paths   = @('driver/vmmu.c', 'driver/paging.c', 'driver/video_calc.h', 'driver/video_shad_calc.h', 'driver/rk_iommu_v2.h')
  Slices  = @(
    # first-fill：testing.md"开发板测试"一节的第 5 条，从缺省状态验证（不写开关、不重启 GPU 设备）。
    # 前提（Preflight）：GPU 设备正常，Parameters\VideoEnable 为缺省（absent 或 1）。
    # 两条路径各由一种进程走到，期望由进程的类型推出：
    #   empty：vdecprobe -empty 直接用 D3DKMT 建视频上下文提交，进程里没有别的上下文，建影子时系统还没有给过根表
    #     （SetRootPageTable）也没有级 3 的 UPDATE：内核日志有一行"跳过"（vdec: shadow table for pid … (process …):
    #     root page table unknown …, first fill skipped）。
    #   d11dec：vdecprobe -d3d11dec 经 D3D11 视频接口解码，先建 D3D11 设备，系统已给过根表：内核日志有一行"填充完成"
    #     （vdec: shadow table for pid …: dir …, N page tables, M pages filled …，AV1 一份写 vdec: av1 shadow table …）。
    #     这一步与 VID-REG-AV1、-H264、-HEVC、-VP9 的 d3d11dec 切片同批时共用一次运行（Share = 'vdec-d3d11dec'），
    #     本切片只按内核日志判，D3D11 各项的通过与否归那四个切片。
    @{
      Name      = 'first-fill'
      Seconds   = 60
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'empty'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-empty'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'd11dec'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11dec'); TimeoutSec = 600; KernelLog = $true; Share = 'vdec-d3d11dec' }
      )
      Checks    = @(
        @{ Id = 'empty.result'; From = 'empty'; Kind = 'probe-result' }
        # 跳过一路：直接提交的进程。
        @{ Id = 'skipped'; From = 'empty:klog'; Kind = 'match'
          Pattern = 'vdec: shadow table for pid [0-9A-Fa-f]+ \(process [0-9A-Fa-f]+\): root page table unknown \(no SetRootPageTable and no lvl-3 UPDATE seen yet\), first fill skipped' }
        # 填充完成一路：D3D11 视频进程（第 2 版或 VSI 的一份都算）。
        @{ Id = 'filled'; From = 'd11dec:klog'; Kind = 'match'
          Pattern = 'vdec: (av1 )?shadow table for pid [0-9A-Fa-f]+: (pta [0-9a-f]+, )?dir [0-9a-f]+, [0-9]+ page tables, [0-9]+ pages filled \([0-9]+ pages walked, [0-9]+ read failures\)' }
        @{ Id = 'info.empty'; From = 'empty:klog'; Kind = 'info'; Pattern = 'vdec: (av1 )?shadow table for pid ' }
        @{ Id = 'info.d11dec'; From = 'd11dec:klog'; Kind = 'info'; Pattern = 'vdec: (av1 )?shadow table for pid ' }
      )
    }
  )
}
