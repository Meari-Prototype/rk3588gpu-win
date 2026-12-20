# 解码寄存器公共层的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-REG-COM'
  Title   = 'Common write-table layer: the I_PCM frames built by this layer decode byte-exactly'
  Minutes = 2
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  # 探针的源文件在本仓库的 mesa\tests\vdecprobe\；改动它时这些切片要重跑。
  Paths   = @('mesa/tests/vdecprobe/')
  Slices  = @(
    # 直接提交路径：本层不含格式，能单独判的是写表在单元上解出正确的输出。探针 -pcm 的 I_PCM 关键帧与全跳过 P 帧
    # 在 176×144 与 1920×1080 两种尺寸上逐字节与参照相同（4 项），末行 RESULT fail=0；内核日志有作业完成行、
    # 没有超时、页错误与引擎复位。前提见 testing.md：以管理员运行，是开发板上的常设设置，本切片不改；硬件调度
    # （Parameters\HwSch，INF 缺省 1）下视频节点照报、走驱动的软件调度，不列为前提。
    # 视频单元按驱动缺省上电（Parameters\VideoEnable 不设即开），不再列为前提。
    @{
      Name     = 'direct'
      # 开发板实测 5 s（四次 PASS 的中位数：包 30.0.1209.1931 起 4.6、5.1、4.9 s；更早的
      # 30.0.1205.820 为 9.6 s）。一次 vdecprobe -pcm 在两种尺寸上逐字节比对并查内核日志。
      Seconds  = 10
      Why      = 'measured 5 s median over four passing runs (packages 30.0.1209.1931 to 30.26.1210.1245: 4.6, 5.1 and 4.9 s, and 9.6 s on 30.0.1205.820); one vdecprobe -pcm run on the 176x144 and 1920x1080 sizes comparing the frames byte for byte with the reference and checking the kernel log; budget 10 s'
      Minutes  = 1
      Steps    = @(
        @{ Name = 'pcm'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-pcm'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks   = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip=；这里按原文匹配，同时核对 fail=0 与 exit=0（probe-result 把缺省的 skip= 按 0 算，口径更宽）。
        @{ Id = 'result'; From = 'pcm'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'klog'; From = 'pcm:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
