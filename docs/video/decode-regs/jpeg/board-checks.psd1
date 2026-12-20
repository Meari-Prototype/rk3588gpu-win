# JPEG 解码寄存器库（rkjpegd）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-REG-JPEG'
  Title   = 'JPEG register library: the built-in images decode with PSNR above 40 dB and the rejection images are reported'
  Minutes = 1
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  # 探针的源文件在本仓库的 mesa\tests\vdecprobe\；改动它时这些切片要重跑。
  Paths   = @('mesa/tests/vdecprobe/')
  Slices  = @(
    # 直接提交路径：`-jpeg -jpegreject` 一次跑完两组，末行 RESULT 的 fail=0、exit=0，条数以原文为准（pass 不为 0），
    # 换向量后随生成头重算并更新 testing.md 的读数（前提 6 项、四项拒绝与各项 jpeg-*，见 testing.md 的开发板测试）。
    # rkjpegd 按驱动缺省按需上电（INF 写入 Parameters\VideoJpeg = 1，
    # 没有该值时驱动同样按缺省开；写成 0 才关闭）：本切片不写开关、不重启 GPU 设备，前提由切片的 Preflight 读
    # Parameters\VideoJpeg 与 GPU 设备状态判（写成 0、读不出或键不在时判 INVALID）。
    @{
      Name      = 'direct'
      # 开发板实测 3.2 s（30.26.1210.1154 与 30.26.1210.1245；30.0.1205.820 为 10.1 s）；删去开关与重启后按 30 s 留足余量。
      Seconds   = 30
      Why       = 'measured 3.2 s on 30.26.1210.1154 and 30.26.1210.1245 (10.1 s on 30.0.1205.820): single vdecprobe -jpeg -jpegreject run with kernel log; rkjpegd powers on on demand by default, so the slice writes no switch and restarts nothing'
      Minutes   = 1
      # 前提（Preflight）：按缺省状态验证，先读一次 Parameters\VideoJpeg 与 GPU 设备状态，不改注册表、不重启。
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoJpeg='' + (Read-Sw $p ''VideoJpeg'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          # 读到了这一项（absent 也算读到：按驱动缺省按需上电）；只有写成 0、读不出或键不在时才拦下本切片。
          @{ Id = 'jpeg.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoJpeg=' }
          @{ Id = 'jpeg.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoJpeg=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'jpeg'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-jpeg', '-jpegreject'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks   = @(
        # vdecprobe 的 RESULT 行是 RESULT pass=<n> fail=<n> exit=<n>，不带 skip=；这里按原文匹配，同时核对 fail=0 与 exit=0（probe-result 把缺省的 skip= 按 0 算，口径更宽）。
        @{ Id = 'result'; From = 'jpeg'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'klog'; From = 'jpeg:klog'; Kind = 'klog-clean' }
        # 每张的 psnr 读数：亮度低于 40 dB 时探针本身记一项 FAIL（pass 数因此不符，由上面的末行核对），
        # 这里只记读数，供 4:2:2 与 4:4:4 两个色度读数写进 testing.md 的验证记录。
        @{ Id = 'psnr'; From = 'jpeg'; Kind = 'info'; Pattern = ': psnr y [0-9.]+ dB' }
      )
    }
  )
}
