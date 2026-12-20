# H.264 编码寄存器的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“非 IDR 帧内帧的片头”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENC-H264'
  Title   = 'H.264 encode registers: the slice header the hardware writes for non-IDR intra frames, read back and decoded on the board'
  Minutes = 4
  # 编码一步在会话 0 运行、不出画面；复核一步在控制台会话里运行，转会话的计划任务起一个控制台窗口，探针结束时消失。
  Visible = 'static'
  Screen  = 'A console window (dark background, light title bar, no text) appears once for the verify step and closes when the probe ends; the probe draws nothing.'
  # 改动到模块的对应：写表与片头相关的库文件在 mesa 树的 src\rockchip\venc\，探针在本仓库的 mesa\tests\vencprobe\。
  Paths   = @(
    'src/rockchip/venc/venc_h264.c'
    'src/rockchip/venc/venc_h264.h'
    'src/rockchip/venc/venc_h264_frame.c'
    'src/rockchip/venc/venc_h264_ps.c'
    'src/rockchip/venc/venc_h264_tune.c'
    'mesa/tests/vencprobe/'
  )
  Slices  = @(
    # intra-header：testing.md“非 IDR 帧内帧的片头”三步。
    # 1. encode（会话 0）：vencprobe -h264e -save <目录> 编七段，最后一段 intra_352x288 是 IDR、I、I、P；
    #    三项 TEST（片头逐项的语法核对、平均 QP、两遍逐字节相同）与存盘一项 PASS，末行 RESULT fail=0、exit=0。
    #    会话 0 没有 Media Foundation 的 H.264 解码器，-decode 与 -drift 两类记 SKIP（probe-result 不把 SKIP 算失败）。
    #    四行 INFO 片头读数按第 2 步的表核对：nal_unit_type、slice_type、frame_num、idr_pic_id、pic_order_cnt_lsb、
    #    参考标记的写法、slice qp 与 cabac_alignment_one_bit。期望值都由这一段的帧类型表与 QP 30 推出（design.md 的段表）。
    # 2. verify（控制台会话）：同一目录交 vencprobe -verify <目录> -hw：会话 1 有 Media Foundation 的软件解码器，
    #    -hw 另用本驱动适配器的 D3D11 H.264 解码器各解一遍。intra_352x288 一段在软件与本驱动的硬件解码器上都解出四帧、
    #    PSNR 不低于下限（第 3 步原在电脑上做，这里在开发板上用两个独立的解码器做）。其余六段的复核只记录。
    # 前提：编码节点与 H.264 解码按驱动缺省上电（Parameters\VideoEnable、VideoEnc 没写或 1），适配器类键的
    # VideoDecodeH264 为 1（-hw 一步要它）；控制台用户已登录由 Needs 判。本切片不写开关、不重启 GPU 设备。
    @{
      Name      = 'intra-header'
      Seconds   = 180
      Why       = 'Not measured on the board as one slice. vencprobe -h264e encodes seven segments with two passes each plus the syntax check (the video regression enc-kmt step runs -reject, -h264e and -h265e together); the console verify step decodes the seven saved segments twice (software and this driver''s hardware decoder) and adds the scheduled-task start; with the kernel logs of both steps about 90 to 120 s, budget 180 s.'
      Needs     = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the Media Foundation H.264 decoder of the verify step exists only there)' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) };',
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable''); ''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc''); ''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'vdec0.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec0.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'h264.on'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=1$' }
        )
      }
      Steps     = @(
        @{ Name = 'encode'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$d = ''C:\rock5t\tmp\venc-intra''; Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue; $null = New-Item -ItemType Directory -Force $d; & ''{probe}\vencprobe.exe'' -h264e -save $d 2>&1 | ForEach-Object { "$_" }; ''VENC-EXIT rc='' + $LASTEXITCODE; Get-ChildItem -LiteralPath $d -Filter ''intra_352x288.*'' | ForEach-Object { ''SAVED '' + $_.Name + '' '' + $_.Length }') }
        @{ Name = 'verify'; Session = 'console'; Exe = '{probe}\vencprobe.exe'; Args = @('-verify', 'C:\rock5t\tmp\venc-intra', '-hw'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks    = @(
        # 第 1 步：末行 RESULT、进程退出码与本段的四项。
        @{ Id = 'encode.result'; From = 'encode'; Kind = 'probe-result' }
        @{ Id = 'encode.exit'; From = 'encode'; Kind = 'match'; Count = 1; Pattern = '^VENC-EXIT rc=0$' }
        @{ Id = 'intra.syntax'; From = 'encode'; Kind = 'match'; Count = 1; Pattern = '^TEST h264e-intra_352x288 PASS' }
        @{ Id = 'intra.qp'; From = 'encode'; Kind = 'match'; Count = 1; Pattern = '^TEST h264e-intra_352x288-qp PASS' }
        @{ Id = 'intra.determinism'; From = 'encode'; Kind = 'match'; Count = 1; Pattern = '^TEST h264e-intra_352x288-determinism PASS' }
        # 存盘成功时 vencprobe 只写一行 INFO  save:，失败才写 TEST h264e-<段>-save FAIL（vencprobe 的 reference.md 第 9 节）。
        @{ Id = 'intra.save'; From = 'encode'; Kind = 'match'; Count = 1
           Pattern = '^INFO  save: \S+\\intra_352x288\.264, \S+\\intra_352x288\.yuv, \S+\\intra_352x288\.md5 \([1-9][0-9]* byte\(s\) of stream, 4 frame\(s\)\)$' }
        @{ Id = 'intra.save.fail'; From = 'encode'; Kind = 'absent'; Pattern = '^TEST h264e-intra_352x288-save FAIL' }
        # 第 2 步：四帧的片头读数（IDR、I、I、P）。slice_type 取 0～4 或 5～9 两种写法都合规（H.264 7.4.3）。
        @{ Id = 'hdr.f0'; From = 'encode'; Kind = 'match'; Count = 1
           Pattern = '^INFO  h264e intra_352x288 frame 0 \(IDR\): nal_unit_type 5, slice_type [27], frame_num 0, idr_pic_id 0, pic_order_cnt_lsb 0, dec_ref_pic_marking idr, slice qp 30, header [0-9]+ bit\(s\), cabac_alignment_one_bit ok$' }
        @{ Id = 'hdr.f1'; From = 'encode'; Kind = 'match'; Count = 1
           Pattern = '^INFO  h264e intra_352x288 frame 1 \(I\): nal_unit_type 1, slice_type [27], frame_num 1, idr_pic_id absent, pic_order_cnt_lsb 2, dec_ref_pic_marking adaptive_ref_pic_marking_mode_flag, slice qp 30, header [0-9]+ bit\(s\), cabac_alignment_one_bit ok$' }
        @{ Id = 'hdr.f2'; From = 'encode'; Kind = 'match'; Count = 1
           Pattern = '^INFO  h264e intra_352x288 frame 2 \(I\): nal_unit_type 1, slice_type [27], frame_num 2, idr_pic_id absent, pic_order_cnt_lsb 4, dec_ref_pic_marking adaptive_ref_pic_marking_mode_flag, slice qp 30, header [0-9]+ bit\(s\), cabac_alignment_one_bit ok$' }
        @{ Id = 'hdr.f3'; From = 'encode'; Kind = 'match'; Count = 1
           Pattern = '^INFO  h264e intra_352x288 frame 3 \(P\): nal_unit_type 1, slice_type [05], frame_num 3, idr_pic_id absent, pic_order_cnt_lsb 6, dec_ref_pic_marking adaptive_ref_pic_marking_mode_flag, slice qp 30, header [0-9]+ bit\(s\), cabac_alignment_one_bit ok$' }
        @{ Id = 'hdr.lines'; From = 'encode'; Kind = 'info'; Pattern = '^INFO  h264e intra_352x288 frame ' }
        @{ Id = 'saved'; From = 'encode'; Kind = 'info'; Pattern = '^SAVED ' }
        @{ Id = 'encode.klog'; From = 'encode:klog'; Kind = 'klog-clean' }
        # 第 3 步：Media Foundation 起得来，本段在软件解码器与本驱动的硬件解码器上都解出四帧并不低于 PSNR 下限。
        @{ Id = 'verify.mf'; From = 'verify'; Kind = 'match'; Count = 1; Pattern = '^TEST verify-mf PASS' }
        @{ Id = 'verify.hw'; From = 'verify'; Kind = 'match'; Count = 1; Pattern = '^TEST verify-hw PASS' }
        @{ Id = 'verify.sw'; From = 'verify'; Kind = 'match'; Count = 1; Pattern = '^TEST verify-intra_352x288-sw PASS' }
        @{ Id = 'verify.hw-intra'; From = 'verify'; Kind = 'match'; Min = 1; Pattern = '^TEST verify-intra_352x288-hw[0-9]+ PASS' }
        @{ Id = 'verify.frames'; From = 'verify'; Kind = 'info'; Pattern = '^INFO  verify intra_352x288 frame ' }
        @{ Id = 'verify.others'; From = 'verify'; Kind = 'info'; Pattern = '^(TEST verify-|RESULT )' }
        @{ Id = 'verify.klog'; From = 'verify:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
