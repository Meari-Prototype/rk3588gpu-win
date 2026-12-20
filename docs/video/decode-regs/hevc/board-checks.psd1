# HEVC 解码寄存器库的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-REG-HEVC'
  Title   = 'HEVC register library: the direct submit path and the four D3D11 decode items pass'
  Minutes = 3
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  # 探针的源文件在本仓库的 mesa\tests\vdecprobe\；改动它时这些切片要重跑。
  Paths   = @('mesa/tests/vdecprobe/')
  Slices  = @(
    # 直接提交路径：三段 22 帧（Main 320×240 与 1280×720 各 8 帧、Main10 320×240 6 帧）每帧显示帧的 CRC32
    # 与电脑上的参照相同，10 位按 P010 的排法比；末行 RESULT pass=28 fail=0。前提见 testing.md 的开发板一节：
    # 以管理员运行，是开发板上的常设设置，本切片不改；硬件调度（HwSch，INF 缺省 1）下视频节点照报，不列为前提。
    # 视频单元按驱动缺省上电（Parameters\VideoEnable 不设即开），不再列为前提。
    @{
      Name     = 'direct'
      # 开发板实测 4.45 s（四次 PASS 的中位数：包 30.0.1209.1931 起 3.8、4.4、4.5 s；更早的
      # 30.0.1205.820 为 12.1 s）。一次 vdecprobe -hevc 解三段 22 帧、逐帧比 CRC 并查内核日志。
      Seconds  = 10
      Why      = 'measured 4.45 s median over four passing runs (packages 30.0.1209.1931 to 30.26.1210.1245: 3.8, 4.4 and 4.5 s, and 12.1 s on 30.0.1205.820); one vdecprobe -hevc run decoding the three segments of 22 frames with a per-frame CRC comparison and the kernel log check; budget 10 s'
      Minutes  = 1
      Steps    = @(
        @{ Name = 'hevc'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-hevc'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks   = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip=；这里按原文匹配，同时核对 fail=0 与 exit=0（probe-result 把缺省的 skip= 按 0 算，口径更宽）。
        @{ Id = 'result'; From = 'hevc'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'klog'; From = 'hevc:klog'; Kind = 'klog-clean' }
      )
    }
    # D3D11 视频接口一侧：探针 -d3d11dec 的十九项里 HEVC 的四项（Main 与 Main10 两种输出排法与计数）。
    # 四种格式共用同批里的这一次探针运行（Share = 'vdec-d3d11dec'），各片只按本格式的行判；
    # 开发板实测 16.3 s（包 30.26.1210.1631），单跑预算 30 s（四片同批合计不足 1 分钟）。
    @{
      Name     = 'd3d11dec'
      Minutes  = 1
      Seconds  = 30
      Why      = 'measured 16.3 s on the board (package 30.26.1210.1631); shares vdec-d3d11dec across AV1, H264, HEVC and VP9 so the four slices judge one vdecprobe -d3d11dec run'
      Steps    = @(
        @{ Name = 'd11dec'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11dec'); TimeoutSec = 600; KernelLog = $true; Share = 'vdec-d3d11dec' }
      )
      Checks   = @(
        @{ Id = 'array'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_hevc_array PASS' }
        @{ Id = 'separate'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_hevc_separate PASS' }
        @{ Id = 'main10'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_hevc_main10 PASS' }
        @{ Id = 'counters'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_hevc_counters PASS' }
        @{ Id = 'klog'; From = 'd11dec:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
