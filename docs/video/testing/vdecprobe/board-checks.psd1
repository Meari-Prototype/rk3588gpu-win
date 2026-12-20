# 解码探针 vdecprobe 自身功能的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 design.md 的“-frame-gap”一段与 reference.md 的第 30 节；rga3reject 一片见 testing.md 的
# “-rga3reject”一节与 reference.md 第 26 节。系统复位视频节点的 -enginetdr 一组由
# 视频引擎复位的切片 VID-ENG-RST:enginetdr 运行，本文件不重复。
# 前提与其他视频切片相同：VideoEnable = 1、以管理员运行，这些是开发板上的常设设置，本切片不改；硬件调度
# （Parameters\HwSch，INF 缺省 1）下视频节点照报、走驱动的软件调度，不列为前提。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-TEST-VDEC'
  Title   = 'vdecprobe on the board: -frame-gap spacing and the -rga3reject bad write tables with their kernel reject lines'
  Minutes = 2
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  Paths   = @('mesa/tests/vdecprobe/')
  Slices  = @(
    # frame-gap：-pcm 与 -h264 两组每两帧之间等 150 ms，大于运行时电源的空闲时长 100 ms（同目录 design.md
    # 的 -frame-gap 一段）；本切片不打开驱动自管的运行时电源，只核对探针按间隔提交、逐帧判定与不带间隔时相同（末行 fail=0）。
    # 两组共 17 帧，间隔合计约 2.4 秒。
    @{
      Name     = 'frame-gap'
      # 开发板实测 7.7 s（三次 PASS：包 30.0.1207.238 起 8.5、30.0.1208.413 起 7.7、
      # 30.0.1209.1931 起 7.3 s）。一次 vdecprobe -pcm -h264 -frame-gap 150 共 17 帧，
      # 间隔合计约 2.4 s 是探针按参数自己等的，不是空等；预算 15 s。
      Seconds  = 15
      Why      = 'measured 7.7 s median over three passing runs (packages 30.0.1207.238 to 30.0.1209.1931: 8.5, 7.7 and 7.3 s); one vdecprobe -pcm -h264 -frame-gap 150 run of 17 frames, whose 150 ms gaps add about 2.4 s because the probe submits each frame that long after the previous one completed; budget 15 s'
      Minutes  = 1
      Steps    = @(
        @{ Name = 'gap'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-pcm', '-h264', '-frame-gap', '150'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks   = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip= 一项，probe-result 读不了，按原文匹配。
        @{ Id = 'result'; From = 'gap'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'pcm-gap'; From = 'gap'; Kind = 'match'; Pattern = '^INFO +pcm: each frame after the first is submitted 150 ms after the previous one completed \(-frame-gap\)$' }
        @{ Id = 'h264-gap'; From = 'gap'; Kind = 'match'; Pattern = '^INFO +h264: each frame after the first is submitted 150 ms after the previous one completed \(-frame-gap\)$' }
        @{ Id = 'klog'; From = 'gap:klog'; Kind = 'klog-clean' }
      )
    }
    # rga3reject：-rga3reject 的五张坏表（同目录 testing.md 的"-rga3reject"一节）。探针自己核对每张坏表被拒：提交返回
    # 成功、栅栏照常推进、目的块没有写出、0xE08 两核 Reject 的合计增量为 1，随后的好表照常拷贝；五张合计 Reject 增量 5。
    # 内核日志的条目级拒绝行由本切片核：删去 0x1BC 一条与 0x1BC 改 1 两张表各写一行 W 级的
    # 'vdec: submit <n> refused: pid … ctx … entry <i> reg 0x<r> <字段>, value 0x<v>'，字段名是 entry.cmd_regs 与
    # entry.reserved_1bc（driver/vdec.c 的 vidJobReject 与 driver/video_wtab.h 的字段名），同一进程、单元与字段只写一次。
    # 本进程没有内核预留区时 iova-resv 一项按设计记 SKIP（探针写出 reservation 的读数），算通过。
    # 缺省状态验证：RGA3 按需上电（Parameters\VideoRga 缺省开），本切片不写开关、不重启 GPU 设备；前提同 VID-D11V-RGA:hw-route
    # （VideoRga 由 Preflight 读）。
    # 没有本切片的实测：五张坏表各一张好表，每张表 128x64 的拷贝，按 frame-gap 一片的同量级估计 60 s。
    @{
      Name      = 'rga3reject'
      Minutes   = 1
      Seconds   = 60
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoRga='' + (Read-Sw $p ''VideoRga'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'rga.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoRga=' }
          @{ Id = 'rga.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoRga=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'reject'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-rga3reject'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks    = @(
        # 末行 RESULT pass=<n> fail=<n> skip=<n> exit=<n>：fail 与 exit 为 0。
        @{ Id = 'result'; From = 'reject'; Kind = 'probe-result' }
        @{ Id = 'drop-1bc'; From = 'reject'; Kind = 'match'; Pattern = '^ITEM rga3reject drop-1bc: PASS$' }
        @{ Id = 'rsvd-1bc'; From = 'reject'; Kind = 'match'; Pattern = '^ITEM rga3reject rsvd-1bc: PASS$' }
        @{ Id = 'fmt-0x501'; From = 'reject'; Kind = 'match'; Pattern = '^ITEM rga3reject fmt-0x501: PASS$' }
        @{ Id = 'unit-6'; From = 'reject'; Kind = 'match'; Pattern = '^ITEM rga3reject unit-6: PASS$' }
        @{ Id = 'iova-resv'; From = 'reject'; Kind = 'match'; Pattern = '^(ITEM rga3reject iova-resv: PASS|SKIP rga3reject iova-resv: the process has no kernel reservation)' }
        @{ Id = 'reservation'; From = 'reject'; Kind = 'info'; Pattern = '^INFO +rga3reject: node ' }
        # 条目级拒绝行：两个字段名各一行。
        @{ Id = 'klog.cmd_regs'; From = 'reject:klog'; Kind = 'match'
          Pattern = 'vdec: submit [0-9]+ refused: pid \S+ ctx \S+ entry -?[0-9]+ reg 0x[0-9a-f]+ entry\.cmd_regs, value 0x[0-9a-f]+' }
        @{ Id = 'klog.reserved_1bc'; From = 'reject:klog'; Kind = 'match'
          Pattern = 'vdec: submit [0-9]+ refused: pid \S+ ctx \S+ entry -?[0-9]+ reg 0x[0-9a-f]+ entry\.reserved_1bc, value 0x[0-9a-f]+' }
        @{ Id = 'klog.refused'; From = 'reject:klog'; Kind = 'info'; Pattern = 'vdec: submit [0-9]+ refused: ' }
        # 拒绝行是 W 级；内核日志没有 E 级的行、页错误与超时恢复。
        @{ Id = 'klog'; From = 'reject:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
