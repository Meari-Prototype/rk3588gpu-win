# Vulkan 视频解码探针的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-TEST-VKV'
  Title   = 'Vulkan video decode probe: -all, -p010 and -bad pass on the board'
  Minutes = 12
  # 探针离屏解码，屏幕上不绘制任何内容。
  Visible = 'none'
  Slices  = @(
    # 探针四处读法的修改之后（AV1 全局运动下标、10 位摘要、show_existing_frame 的读法、缺参考的查询范围），
    # -all、-p010、-bad 三次运行都是 fail=0、退出码 0，输出里没有 Assertion failed。
    # vkvdec 只编 x64 与 ARM64：取电脑上探针产物目录的 ARM64 一份传到板上运行，经系统的 Vulkan 装载器找到驱动。
    # 三种解码按缺省都是开的：包的 INF 把适配器键 VideoDecodeH264 与 VideoDecodeHevc 写成 1，AV1 由驱动按缺省上电
    # （Parameters\VideoAv1 没写时即上电）。本切片因此不写开关、不重启 GPU 设备；前提写在切片的 Preflight 里——
    # 读这三项，有一项不是 absent 或 1、读不出或键不在时判 INVALID，不判 FAIL。驱动报不出某项时探针记 SKIP，
    # 那一组仍按 fail=0 判（跳过规则见 testing.md）。
    @{
      Name      = 'probe-fixes'
      # 开发板实测 29.6 s（五次 PASS 的中位数：包 30.0.1202.2241 起 58.0 s、30.0.1207.238 起
      # 41.6 s，30.26.1210.1154/30.26.1210.1338/30.26.1210.1631 为 28.4、28.8、29.6 s）。
      # 时间在 -all、-p010、-bad 三次 ARM64 探针运行与各自的内核日志；预算取最长一次 58.0 s 加约两成。
      Seconds   = 70
      Why       = 'measured 29.6 s median over five passing runs (packages 30.0.1202.2241 to 30.26.1210.1631: 58.0 and 41.6 s in the two earliest, 28.4, 28.8 and 29.6 s in the three latest); the ARM64 vkvdec -all, -p010 and -bad runs of the same uploaded probe with their kernel logs; budget 70 s, about a fifth over the longest measured run'
      Minutes   = 2
      # 前提（Preflight）：按缺省状态验证，先读一次这三项与 GPU 设备状态，不改注册表。
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' }; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264''); ''SWITCH VideoDecodeHevc='' + (Read-Sw $c ''VideoDecodeHevc''); ''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'h264.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!(absent|1)$)' }
          @{ Id = 'hevc.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeHevc=' }
          @{ Id = 'hevc.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeHevc=(?!(absent|1)$)' }
          @{ Id = 'av1.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
          @{ Id = 'av1.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'all'; Session = 'service'; Upload = 'arm64/vkvdec.exe'; Exe = '{stage}\arm64\vkvdec.exe'; Args = @('-all'); TimeoutSec = 600; KernelLog = $true }
        @{ Name = 'p010'; Session = 'service'; Upload = 'arm64/vkvdec.exe'; Exe = '{stage}\arm64\vkvdec.exe'; Args = @('-p010'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'bad'; Session = 'service'; Upload = 'arm64/vkvdec.exe'; Exe = '{stage}\arm64\vkvdec.exe'; Args = @('-bad'); TimeoutSec = 300; KernelLog = $true }
      )
      Checks    = @(
        @{ Id = 'all.result'; From = 'all'; Kind = 'probe-result' }
        @{ Id = 'all.assert'; From = 'all'; Kind = 'absent'; Pattern = 'Assertion failed' }
        @{ Id = 'p010.result'; From = 'p010'; Kind = 'probe-result' }
        @{ Id = 'p010.assert'; From = 'p010'; Kind = 'absent'; Pattern = 'Assertion failed' }
        @{ Id = 'bad.result'; From = 'bad'; Kind = 'probe-result' }
        @{ Id = 'bad.assert'; From = 'bad'; Kind = 'absent'; Pattern = 'Assertion failed' }
        @{ Id = 'bad.fail'; From = 'bad'; Kind = 'info'; Pattern = '^TEST \S+ FAIL' }
      )
    }
  )
}
