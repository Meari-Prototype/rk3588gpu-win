# H.264 解码寄存器库的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-REG-H264'
  Title   = 'H.264 register library: the direct submit path and the seven D3D11 decode items pass'
  Minutes = 3
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  # 探针的源文件在本仓库的 mesa\tests\vdecprobe\；改动它时这些切片要重跑。
  Paths   = @('mesa/tests/vdecprobe/')
  Slices  = @(
    # 直接提交路径：探针把本库算出的写表交给内核的作业入口，四段 13 帧每帧的 CRC32 与电脑上的参照相同，
    # 末行 RESULT pass=19 fail=0（前提 6 项加 13 帧）。前提见 testing.md 的开发板测试：
    # 以管理员运行，是开发板上的常设设置，本切片不改；硬件调度（HwSch，INF 缺省 1）下视频节点照报，不列为前提。
    # 视频单元按驱动缺省上电（Parameters\VideoEnable 不设即开），不再列为前提。
    @{
      Name     = 'direct'
      # 开发板实测 3.1 s（四次 PASS 的中位数：包 30.0.1209.1931 起 2.9、3.1、3.1 s；更早的
      # 30.0.1205.820 为 9.6 s）。一次 vdecprobe -h264 解四段 13 帧、逐帧比 CRC 并查内核日志。
      Seconds  = 10
      Why      = 'measured 3.1 s median over four passing runs (packages 30.0.1209.1931 to 30.26.1210.1245: 2.9, 3.1 and 3.1 s, and 9.6 s on 30.0.1205.820); one vdecprobe -h264 run decoding the four segments of 13 frames with a per-frame CRC comparison and the kernel log check; budget 10 s'
      Minutes  = 1
      Steps    = @(
        @{ Name = 'h264'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-h264'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks   = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip=；这里按原文匹配，同时核对 fail=0 与 exit=0（probe-result 把缺省的 skip= 按 0 算，口径更宽）。
        @{ Id = 'result'; From = 'h264'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'klog'; From = 'h264:klog'; Kind = 'klog-clean' }
      )
    }
    # D3D11 视频接口一侧：探针 -d3d11dec 的十九项里 H.264 的七项（数组与单层两种输出排法、共用打开、计数与拒绝）。
    # 四种格式共用同批里的这一次探针运行（Share = 'vdec-d3d11dec'），各片只按本格式的行判；
    # 开发板实测 16.4 s（包 30.26.1210.1631），单跑预算 30 s（四片同批合计不足 1 分钟）。
    @{
      Name     = 'd3d11dec'
      Minutes  = 1
      Seconds  = 30
      Why      = 'measured 16.4 s on the board (package 30.26.1210.1631); shares vdec-d3d11dec across AV1, H264, HEVC and VP9 so the four slices judge one vdecprobe -d3d11dec run'
      Steps    = @(
        @{ Name = 'd11dec'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11dec'); TimeoutSec = 600; KernelLog = $true; Share = 'vdec-d3d11dec' }
      )
      Checks   = @(
        @{ Id = 'array-baseline'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_array-h264-baseline PASS' }
        @{ Id = 'array-main'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_array-h264-main PASS' }
        @{ Id = 'array-high'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_array-h264-high PASS' }
        @{ Id = 'array-main-b'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_array-h264-main-b PASS' }
        @{ Id = 'separate'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_separate PASS' }
        @{ Id = 'shared-open'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_shared_open PASS' }
        @{ Id = 'counters'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_counters PASS' }
        @{ Id = 'klog'; From = 'd11dec:klog'; Kind = 'klog-clean' }
      )
    }
    # 一致性集里寄存器库接住的两类四段：单色（HPCAMOLQ_BRCM_B、HPCVMOLQ_BRCM_B，CIF 100 帧）与
    # 10 位 4:2:0（FREH10-1 只有 I 切片、FREH10-2 含 B，1920x1088）。码流不内置（10 位的一段近 100 MB），
    # 前提是把 JVT 一致性包解到 C:\rock5t\tmp\h264conf，下面四个子目录各就各位（按段名分子目录；探针也认
    # 平铺的那一份）。探针的 -h264conf 逐段解码，每段写一行 TEST h264conf-<段名>：这两类接住之后是 PASS，
    # 库按能力之外拒绝时是 SKIP 与库里那句原因。判据除四行 PASS 外还核末行与内核日志。
    @{
      Name     = 'conf'
      Minutes  = 5
      Seconds  = 300
      Why      = 'four H.264 conformance segments the library has to take: two monochrome of 100 frames and two 10-bit of 1920x1088 (360 frames in the I-only one); one vdecprobe -h264conf run over C:\rock5t\tmp\h264conf; budget 300 s'
      Steps    = @(
        @{ Name = 'h264conf'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-h264conf', 'C:\rock5t\tmp\h264conf'); TimeoutSec = 900; KernelLog = $true }
      )
      Checks   = @(
        @{ Id = 'mono-a'; From = 'h264conf'; Kind = 'match'; Pattern = '^TEST h264conf-HPCAMOLQ_BRCM_B PASS' }
        @{ Id = 'mono-v'; From = 'h264conf'; Kind = 'match'; Pattern = '^TEST h264conf-HPCVMOLQ_BRCM_B PASS' }
        @{ Id = 'ten-i'; From = 'h264conf'; Kind = 'match'; Pattern = '^TEST h264conf-FREH10-1 PASS' }
        @{ Id = 'ten-b'; From = 'h264conf'; Kind = 'match'; Pattern = '^TEST h264conf-FREH10-2 PASS' }
        @{ Id = 'result'; From = 'h264conf'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'klog'; From = 'h264conf:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
