# 旧格式解码寄存器库（MPEG-1/2、MPEG-4 Part 2、VP8）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；
# 由 tools\ci\board-run.ps1 读取。判据的文字说明写在同目录 testing.md 的“开发板测试”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-REG-LEGCY'
  Title   = 'Legacy decode register library: MPEG-1, MPEG-2, MPEG-4 Part 2 and VP8 decode on VDPU121'
  Minutes = 2
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  # 探针的源文件在本仓库的 mesa\tests\vdecprobe\；改动它时这些切片要重跑。
  Paths   = @('mesa/tests/vdecprobe/')
  Slices  = @(
    # 直接提交路径：四种格式各跑一次，每次的末行 RESULT fail=0、退出码 0；内核日志没有 video: v121 job 的失败行、
    # 超时与页错误。四次分开跑而不合成一次，因为 testing.md 的开发板测试按格式各记一份读数。
    # 条数不写死：以当前向量上的 RESULT 原文为准（fail=0、pass 不为 0），换向量后随生成头重算并更新 testing.md 的读数。
    # VDPU121 按驱动缺省按需上电（INF 写入
    # Parameters\VideoLegacy = 1，没有该值时驱动同样按缺省开；写成 0 才关闭）：本切片不写开关、不重启 GPU 设备，
    # 前提由切片的 Preflight 读 Parameters\VideoLegacy 与 GPU 设备状态判（写成 0、读不出或键不在时判 INVALID）。
    @{
      Name      = 'direct'
      # 开发板实测 16.0 s（30.26.1210.1154）与 16.3 s（30.26.1210.1245；30.0.1205.820 为 42.8 s）；删去开关与重启后取 60 s 预算。
      Seconds   = 60
      Why       = 'measured 16.0 s on 30.26.1210.1154 and 16.3 s on 30.26.1210.1245 (42.8 s on 30.0.1205.820): four sequential vdecprobe runs (-mpeg2, -mpeg1, -mpeg4, -vp8) with kernel logs; VDPU121 powers on on demand by default, so the slice writes no switch and restarts nothing'
      Minutes   = 2
      # 前提（Preflight）：按缺省状态验证，先读一次 Parameters\VideoLegacy 与 GPU 设备状态，不改注册表、不重启。
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoLegacy='' + (Read-Sw $p ''VideoLegacy'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          # 读到了这一项（absent 也算读到：按驱动缺省按需上电）；只有写成 0、读不出或键不在时才拦下本切片。
          @{ Id = 'legacy.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoLegacy=' }
          @{ Id = 'legacy.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoLegacy=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'mpeg2'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-mpeg2'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'mpeg1'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-mpeg1'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'mpeg4'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-mpeg4'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'vp8'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-vp8'); TimeoutSec = 600; KernelLog = $true }
      )
      Checks   = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip=；这里按原文匹配，同时核对 fail=0 与 exit=0（probe-result 把缺省的 skip= 按 0 算，口径更宽）。
        @{ Id = 'mpeg2.result'; From = 'mpeg2'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'mpeg2.klog'; From = 'mpeg2:klog'; Kind = 'klog-clean' }
        @{ Id = 'mpeg1.result'; From = 'mpeg1'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'mpeg1.klog'; From = 'mpeg1:klog'; Kind = 'klog-clean' }
        @{ Id = 'mpeg4.result'; From = 'mpeg4'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'mpeg4.klog'; From = 'mpeg4:klog'; Kind = 'klog-clean' }
        @{ Id = 'vp8.result'; From = 'vp8'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'vp8.klog'; From = 'vp8:klog'; Kind = 'klog-clean' }
        @{ Id = 'v121-node'; From = 'mpeg2'; Kind = 'match'; Pattern = 'VDPU121 node [0-9]+ context ' }
      )
    }
  )
}
