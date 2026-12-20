# 启动、停止与撤销的开发板判据。格式与键见 tools\ci\lib\board-checks.ps1 的文件头，由 tools\ci\board-run.ps1 读取。
# 判据的文字说明、门槛出处与判据汇总表写在同目录 testing.md；本文件两块切片：start-timing 与 broken-recover。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-LC-START'
  Title   = 'StartDevice does only hardware initialization: the whole call within 200 ms and the GPU engine ready within 80 ms of it'
  Minutes = 5
  Visible = 'none'
  # 本模块自己的代码：启动次序、第二个口的后台接上与描述符等待、逐步落盘的开关、Vop2Wait 的等待。
  # startfail.ps1 是 broken-recover 一片的注入脚本。
  Paths   = @('driver/device.c', 'driver/dispout_core.c', 'driver/dispout_mode.c', 'driver/dispout_hpd.c',
              'driver/dispout_child.c', 'driver/dispout_vop2.c', 'driver/vopmmu.c', 'driver/video_hw.c', 'driver/log.c',
              'tools/board/startfail.ps1')
  Slices  = @(
    # 整板重启一次，取这一次开机的内核日志，按行首的 [秒.微秒] 判两段：StartDevice 自身（start device 的首行到
    # "start device: OK"）与 GPU 引擎就绪（同一首行到 "engine: READY"）。门槛取自启动路径的性能目标，
    # 现状读数见 testing.md：StartDevice 515 ms、引擎就绪在开始后 286 ms（普查 2.1 节的同一份开机日志）。
    @{
      Name    = 'start-timing'
      Minutes = 5
      Seconds = 300
      Why     = 'subject under test: the boot itself is what this slice times (StartDevice and the GPU engine ready within it), so it reboots the board once and judges this boot''s kernel log'
      Steps   = @(
        @{ Name = 'boot'; Action = 'reboot'; TimeoutSec = 420 }
      )
      Checks  = @(
        # StartDevice 的首行与收尾行都带驱动版本；用版本号作配对键。
        @{ Id = 'duration'; From = 'boot:klog'; Kind = 'latency'
          Start = 'I start device: rk3588gpu (?<ver>[\d.]+) \(WDDM'
          End   = 'I start device: OK \(rk3588gpu (?<ver>[\d.]+)'
          Key = 'ver'; MaxMs = 200
          Source = '产品指标：StartDevice 不超过 200 ms' }
        # 引擎就绪行不带版本号：两边各写一个零长命名组作配对键（同一行里恒为空串）。
        @{ Id = 'engine'; From = 'boot:klog'; Kind = 'latency'
          Start = 'I start device: rk3588gpu [\d.]+ \(WDDM(?<k>)'
          End   = 'I engine: READY \(gen 1\)(?<k>)'
          Key = 'k'; MaxMs = 80
          Source = '产品指标：GPU 引擎就绪不晚于 StartDevice 开始后 80 ms' }
      )
    }
    # 撤销进 BROKEN 再恢复（testing.md "残留状态恢复"第 2 条，也是压力与启动注入 TST-BRD-STRES 的 -Broken 一项）。
    # 包根的 startfail.ps1 只跑注入点 6 加 0x100：撤销里 MCU 按 GLB_HALT 正常停下，只有 L2 下电被报成超时，进
    # BROKEN 时电源域开着；随后脚本删掉开关、恢复设备、跑一次 kmtsmoke。
    # StartFailAt 由脚本自己写、自己删（含异常退出的 finally），不走 Switches：开关段的重启要求固件重新启动，而这一片
    # 要的正是启动失败。-Broken 让撤销永久占用 4 MB 连续内存到重启，所以脚本之后整板重启一次，再跑一次 kmtsmoke；
    # clear 一步在切片结束时（含失败、超时）删掉可能残留的 StartFailAt，开发板回到缺省状态。
    # 期间 GPU 设备启动失败一次、恢复一次、整板重启一次，桌面各黑一次（P0 允许的设备重启与开机）；不需要人在场。
    @{
      Name    = 'broken-recover'
      Minutes = 8
      Seconds = 480
      Why     = 'fault injection: StartFailAt 0x106 (point 6 plus the simulated teardown timeout) makes the start fail and the unwind enter BROKEN, which leaks 4 MB of contiguous memory until the board reboots; startfail.ps1 takes about 60 s (failed start up to 60 s, recovery up to 20 s, kmtsmoke, two log reads), the reboot about 150 s with the wait for Windows, then one kmtsmoke; budget 480 s.'
      Steps   = @(
        @{ Name = 'broken'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
           Args = @('-NoProfile', '-File', '{pkg}\startfail.ps1', '-Smoke', '{pkg}\kmtsmoke-arm64.exe', '-Points', '6', '-Broken',
                    '-Out', 'C:\rock5t\tmp\startfail-broken6') }
        @{ Name = 'boot'; Action = 'reboot'; TimeoutSec = 420 }
        @{ Name = 'after'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Timeout', '10000'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'clear'; Finally = $true; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command',
             '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; Remove-ItemProperty -LiteralPath $k -Name StartFailAt -ErrorAction SilentlyContinue; $v = (Get-ItemProperty -LiteralPath $k -Name StartFailAt -ErrorAction SilentlyContinue).StartFailAt; ''CLEAR StartFailAt='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
      )
      Checks  = @(
        # 脚本的判定：启动按预期失败（问题码 43）、撤销错误 0、恢复成功、kmtsmoke 通过，收尾时开关已删、设备 OK。
        # 两条只核行尾的字段（脚本的点结论行与汇总行以 RESULT 开头，字段次序与同一点的 CYCLE 行不同）。
        @{ Id = 'point'; From = 'broken'; Kind = 'match'; Pattern = ' point=6 failed_as_expected=1 problem=43 unwind_errors=0 recovered=1 smoke=PASS cycles=1/1 pass=1$' }
        @{ Id = 'total'; From = 'broken'; Kind = 'match'; Pattern = ' points=1 pass=1 fail=0$' }
        @{ Id = 'cleanup'; From = 'broken'; Kind = 'match'; Pattern = '^cleanup: StartFailAt present 0, device status OK ' }
        # 注入与 BROKEN（inject.log 的两行），恢复一段的残留状态核对与固件启动（recover.log 的各行）。
        @{ Id = 'inject'; From = 'broken:klog'; Kind = 'match'; Pattern = 'W start device: fault injection StartFailAt 6 \(after fw start\)' }
        @{ Id = 'enter'; From = 'broken:klog'; Kind = 'match'; Pattern = 'E BROKEN: .*reboot required' }
        @{ Id = 'poweron'; From = 'broken:klog'; Kind = 'match'; Pattern = 'start device: GPU power domain already on before power-on' }
        @{ Id = 'clean'; From = 'broken:klog'; Kind = 'match'; Pattern = 'I start device: leftover GPU state cleared: CLEAN after the ' }
        @{ Id = 'order'; From = 'broken:klog'; Kind = 'order'; Before = 'E BROKEN: '; After = 'I start device: leftover GPU state cleared: CLEAN after the ' }
        @{ Id = 'booted'; From = 'broken:klog'; Kind = 'match'; Pattern = 'I fw: MCU booted after \d+ us' }
        @{ Id = 'startok'; From = 'broken:klog'; Kind = 'match'; Pattern = 'I start device: OK \(rk3588gpu ' }
        @{ Id = 'domain'; From = 'broken:klog'; Kind = 'info'; Pattern = 'power P3: GPU domain already on' }
        # 整板重启之后：开关没有留到这一次开机，GPU 可用。
        @{ Id = 'noleft'; From = 'boot:klog'; Kind = 'absent'; Pattern = 'left over from the previous boot' }
        @{ Id = 'usable'; From = 'after'; Kind = 'match'; Pattern = '^RESULT PASS' }
        @{ Id = 'clear'; From = 'clear'; Kind = 'match'; Pattern = '^CLEAR StartFailAt=absent$' }
      )
    }
    # leftover：开关残留到下一次开机时照常启动（testing.md "残留状态恢复"一节；驱动 device.c 读 StartFailAt 的一段）。
    # 只写参数键 StartFailAt=6、不重启 GPU 设备，随即整板重启：这一次开机的第一次 StartDevice 看持久状态键里的
    # StartFailAtBoot 与本次开机号不同，把参数键里的值当作上次开机留下的、按 0 处理并写一行 W，GPU 照常启动；
    # 之后跑一次 kmtsmoke。clear 一步在切片结束时（含失败、超时）删掉 StartFailAt，开发板回到缺省状态。
    # 期间整板重启一次，桌面黑一次（P0 允许的开机）；不需要人在场。
    @{
      Name    = 'leftover'
      Minutes = 6
      Seconds = 420
      Why     = 'subject under test: the leftover StartFailAt must be ignored on the first start of the next boot, so the slice reboots the board once (up to 420 s with the GPU start) after one registry write and runs kmtsmoke once'
      Steps   = @(
        @{ Name = 'set'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command',
             '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; Set-ItemProperty -LiteralPath $k -Name StartFailAt -Type DWord -Value 6; ''SET StartFailAt='' + (Get-ItemProperty -LiteralPath $k -Name StartFailAt).StartFailAt') }
        @{ Name = 'boot'; Action = 'reboot'; TimeoutSec = 420 }
        @{ Name = 'after'; Session = 'service'; Exe = '{pkg}\kmtsmoke-arm64.exe'; Args = @('-Timeout', '10000'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'clear'; Finally = $true; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command',
             '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; Remove-ItemProperty -LiteralPath $k -Name StartFailAt -ErrorAction SilentlyContinue; $v = (Get-ItemProperty -LiteralPath $k -Name StartFailAt -ErrorAction SilentlyContinue).StartFailAt; ''CLEAR StartFailAt='' + $(if ($null -eq $v) { ''absent'' } else { $v })') }
      )
      Checks  = @(
        @{ Id = 'set'; From = 'set'; Kind = 'match'; Pattern = '^SET StartFailAt=6$' }
        # 这一次开机的第一次启动把残留值当 0：W 行写出值 0x6，随后启动成功、固件起来。
        @{ Id = 'ignored'; From = 'boot:klog'; Kind = 'match'; Pattern = 'W start device: StartFailAt 0x6 left over from the previous boot: ignored on this boot''s first start' }
        @{ Id = 'noinject'; From = 'boot:klog'; Kind = 'absent'; Pattern = 'start device: fault injection StartFailAt' }
        @{ Id = 'booted'; From = 'boot:klog'; Kind = 'match'; Pattern = 'I fw: MCU booted after \d+ us' }
        @{ Id = 'startok'; From = 'boot:klog'; Kind = 'match'; Pattern = 'I start device: OK \(rk3588gpu ' }
        @{ Id = 'marker'; From = 'boot:klog'; Kind = 'absent'; Pattern = 'start device: StartFailAt boot marker \d+ (not written|written but not flushed)' }
        @{ Id = 'usable'; From = 'after'; Kind = 'match'; Pattern = '^RESULT PASS' }
        @{ Id = 'clear'; From = 'clear'; Kind = 'match'; Pattern = '^CLEAR StartFailAt=absent$' }
      )
    }
  )
}
