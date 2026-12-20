# VP9 解码寄存器库的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”“容错帧变分辨率码流的离线核对”与“判据汇总”三节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-REG-VP9'
  Title   = 'VP9 register library: the direct submit path, the four D3D11 decode items, and libvpx resize_inter, keyframe resize and two segmented streams against their per-frame MD5 lists'
  Minutes = 4
  # 探针离屏解码、比 MD5，屏幕上不绘制任何内容。
  Visible = 'none'
  # 探针的源文件在本仓库的 mesa\tests\vdecprobe\；码流包的板上运行脚本与生成脚本在 tools\board\。改动它们时这些切片要重跑。
  Paths   = @('mesa/tests/vdecprobe/', 'tools/board/vconf-md5.ps1', 'tools/board/vconf-vp9-resize.py')
  Slices  = @(
    # 直接提交路径：内置三段共 54 个提交帧逐帧通过（profile 0 两段 32 帧与 11 帧，共 43 帧；profile 2 一段 11 帧），
    # 末行 RESULT pass=60 fail=0，即前提 6 项加这 54 帧；作业都是 done (done)，内核日志没有超时、页错误与引擎复位。
    # 前提见 testing.md：以管理员运行，是开发板上的常设设置，本切片不改；硬件调度（HwSch，INF 缺省 1）下视频节点
    # 照报，不列为前提。
    # 视频单元按驱动缺省上电（Parameters\VideoEnable 不设即开），不再列为前提。
    @{
      Name     = 'direct'
      # 开发板实测 3.9 s（四次 PASS 的中位数：包 30.0.1209.1931 起 3.6、3.8、4.0 s；更早的
      # 30.0.1205.820 为 9.5 s）。一次 vdecprobe -vp9 解内置三段共 54 个提交帧、逐帧比 CRC 并查内核日志。
      Seconds  = 10
      Why      = 'measured 3.9 s median over four passing runs (packages 30.0.1209.1931 to 30.26.1210.1245: 3.6, 3.8 and 4.0 s, and 9.5 s on 30.0.1205.820); one vdecprobe -vp9 run decoding the three built-in streams of 54 submitted frames with a per-frame CRC comparison and the kernel log check; budget 10 s'
      Minutes  = 1
      Steps    = @(
        @{ Name = 'vp9'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-vp9'); TimeoutSec = 600; KernelLog = $true }
      )
      Checks   = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip=；这里按原文匹配，同时核对 fail=0 与 exit=0（probe-result 把缺省的 skip= 按 0 算，口径更宽）。
        @{ Id = 'result'; From = 'vp9'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'klog'; From = 'vp9:klog'; Kind = 'klog-clean' }
      )
    }
    # D3D11 视频接口一侧：探针 -d3d11dec 的十九项里 VP9 的四项（数组与单层两种输出排法、计数，
    # 以及 profile 2 的解码器与 P010 输出视图建得成）。四种格式共用同批里的这一次探针运行（Share = 'vdec-d3d11dec'），
    # 各片只按本格式的行判；开发板实测 16.4 s（包 30.26.1210.1631），单跑预算 30 s（四片同批合计不足 1 分钟）。
    # 开发板上这四项全部 PASS（`dec_vp9p2_build` 也在其中），逐帧 CRC 与期望相同，见 testing.md 的验证记录。
    @{
      Name     = 'd3d11dec'
      Minutes  = 1
      Seconds  = 30
      Why      = 'measured 16.4 s on the board (package 30.26.1210.1631); shares vdec-d3d11dec across AV1, H264, HEVC and VP9 so the four slices judge one vdecprobe -d3d11dec run'
      Steps    = @(
        @{ Name = 'd11dec'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11dec'); TimeoutSec = 600; KernelLog = $true; Share = 'vdec-d3d11dec' }
      )
      Checks   = @(
        @{ Id = 'array'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_vp9_array PASS' }
        @{ Id = 'separate'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_vp9_separate PASS' }
        @{ Id = 'counters'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_vp9_counters PASS' }
        @{ Id = 'p2-build'; From = 'd11dec'; Kind = 'match'; Pattern = '^TEST dec_vp9p2_build PASS' }
        @{ Id = 'klog'; From = 'd11dec:klog'; Kind = 'klog-clean' }
      )
    }
    # 码流包由电脑上的 tools\board\vconf-vp9-resize.py 生成，写到 mesa\tests\out\vconf\vp9-resize.zip（上板前在电脑上
    # 运行一次）。stage 一步把它展开到 C:\rock5t\tmp\vconf-vp9-resize\，打印各文件的 SHA-256 与包里的清单。
    # 后三步各用 vconf-md5.ps1 跑一组：驱动包根目录的 ARM64 vdecprobe.exe 逐份 -vp9 -file <码流> -md5 <清单>，原样打印
    # CONF 行，末行给出份数与通过数。门槛是 libvpx 随码流发布的逐帧 MD5，没有估算的门槛。
    # resize 一组：24 份全部帧是容错帧、第 1～9 帧开段并预测段号、第 10 帧起帧间缩放。要判定的是 testing.md 验证记录
    # 里 320×180 一份第 8 帧起输出不同的原因：全组逐帧通过，说明那一处出错的原因已经不在；仍有失败的份，CONF 行的
    # first_bad 与尺寸用来区分底边夹取与运动矢量两类原因（同一节的"开发板证据"第 2 条）。
    # keyresize 一份是关键帧降分辨率超过 2 倍；regress 两份不是容错帧，确认分段的常规路径仍逐帧通过。
    # builtin 一步是解码探针内置的 VP9 段，与此前各包的读数相同即可。
    # 开发板实测：vdecprobe -file 每帧约 1 秒（帧本身几毫秒，其余是探针每帧查内核日志的作业完成行），
    # 30 帧的一份约 38～58 秒、24 份约 18 分钟，150 帧的 segkey_adpq 超过 120 秒。下面的时限按这个读数留余量。
    @{
      Name     = 'resize-inter'
      # 开发板实测：vdecprobe -file 每帧约 1.6 秒（帧本身不到 1 毫秒），差的是每帧一次 0x801 GET_LOG 与两次
      # 0xE08 的内核往返；1280×720 的 30 帧一份约 47 秒与 48 秒，24 份约 18 分钟，150 帧的 segkey_adpq 超过
      # 120 秒。下面的时限按这个读数留余量。
      # 整片按 12-10 两批实测（按各步输出文件的写入时刻分步）：20261210-1201（包 30.26.1210.1154）1385.3 s，
      # 20261210-1252（包 30.26.1210.1245）1411.0 s。resize 一步 1060.0 / 1078.8 s（24 份共 720 帧），regress
      # 292.7 / 299.3 s（两份共 250 帧），keyresize 19.4 / 19.7 s，上传与 stage 5.6 s，builtin 3.9 s，device 3.8 / 3.7 s。
      # 时间都在探针逐帧解码与比对上（每帧 1.2～1.5 秒），每份码流只解一遍，没有重复或空等的步骤。此前没写 Seconds，
      # 按缺省 60 s 计，与 Minutes = 30 不符。预算取较长一次加约一成，Minutes 随之取 26。
      Seconds  = 1550
      Why      = 'measured 1385.3 s (board run 20261210-1201, 30.26.1210.1154) and 1411.0 s (20261210-1252, 30.26.1210.1245), step times from the output file times: vdecprobe -file decodes each frame and checks its MD5 at 1.2 to 1.5 s per frame; the 24 resize_inter streams (720 frames) 1060.0 / 1078.8 s, the two regress streams (250 frames) 292.7 / 299.3 s, keyresize (10 frames) 19.4 / 19.7 s, upload and stage 5.6 s, builtin 3.9 s, device check 3.8 / 3.7 s; budget is the longer run plus about a tenth'
      Minutes  = 26
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vconf/vp9-resize.zip'; Make = 'python -I tools/board/vconf-vp9-resize.py (in the packaging tree; streams from ..\ext-src, see docs/video/decode-regs/vp9/testing.md)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vp9-resize.zip''; $d = ''C:\rock5t\tmp\vconf-vp9-resize''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'resize'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 2100; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-vp9-resize\vconf-md5.ps1', '-Probe', '{pkg}\vdecprobe.exe', '-Dir', 'C:\rock5t\tmp\vconf-vp9-resize\resize', '-Codec', 'vp9', '-Tag', 'VP9-RESIZE', '-TimeoutSec', '180') }
        @{ Name = 'keyresize'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-vp9-resize\vconf-md5.ps1', '-Probe', '{pkg}\vdecprobe.exe', '-Dir', 'C:\rock5t\tmp\vconf-vp9-resize\keyresize', '-Codec', 'vp9', '-Tag', 'VP9-KEYRESIZE') }
        @{ Name = 'regress'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-vp9-resize\vconf-md5.ps1', '-Probe', '{pkg}\vdecprobe.exe', '-Dir', 'C:\rock5t\tmp\vconf-vp9-resize\regress', '-Codec', 'vp9', '-Tag', 'VP9-REGRESS', '-TimeoutSec', '400') }
        @{ Name = 'builtin'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-vp9'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'resize'; From = 'resize'; Kind = 'match'; Pattern = '^VP9-RESIZE streams=24 pass=24 fail=0$' }
        @{ Id = 'resize.conf'; From = 'resize'; Kind = 'info'; Pattern = '^CONF ' }
        @{ Id = 'resize.klog'; From = 'resize:klog'; Kind = 'klog-clean' }
        @{ Id = 'keyresize'; From = 'keyresize'; Kind = 'match'; Pattern = '^VP9-KEYRESIZE streams=1 pass=1 fail=0$' }
        @{ Id = 'keyresize.conf'; From = 'keyresize'; Kind = 'info'; Pattern = '^CONF ' }
        @{ Id = 'regress'; From = 'regress'; Kind = 'match'; Pattern = '^VP9-REGRESS streams=2 pass=2 fail=0$' }
        @{ Id = 'regress.klog'; From = 'regress:klog'; Kind = 'klog-clean' }
        @{ Id = 'builtin'; From = 'builtin'; Kind = 'match'; Pattern = '^RESULT pass=[0-9]+ fail=0 exit=0' }
        @{ Id = 'builtin.klog'; From = 'builtin:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
