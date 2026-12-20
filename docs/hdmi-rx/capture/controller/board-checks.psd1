# HDMI 接收控制器的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 README.md 的“验证”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 开关相同的切片由运行器归为一组连续运行，组内只重启一次 GPU 设备，组末统一恢复开关并读回核对。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 各切片都只读驱动自己给出的结论与计数：包根的 hrx-check.ps1 调 hrxdiag.ps1 ready（驱动的就绪结论一行、最近一秒的
#   交帧读数一行与结论的数值一行 readycode）与采集驱动日志 C:\rock5t\hdmirx\logs\hdmirx-kernel.log。不写注册表、
#   不重启整板。hrx-check 的输出见它的文件头：不通过的每一项一行 ERR（驱动或工具的问题）、ENV（前提不满足，例如
#   没有信号源）或 SKIP（信号源的时序超出能力），非 PASS 时附一段只读转储，末三行是 ERRSUM、HRXCHECK <mode>
#   PASS|INVALID|SKIP|STOP 与 RESULT pass= fail= skip= exit=。
# 每个 hrx-check 步骤两条判据：probe-result 读 RESULT 行（fail 0、exit 0、pass 不少于 1），absent 核对没有 ERR 行
#   （不通过时结果行带出那一行的对象、字段、期望与实际值）。末行为 INVALID 或 SKIP 时切片级 SkipWhen 成立，切片判
#   INVALID（skipped），结论按 readycode 的数值分，不解析英文：没有 5V、TMDS 时钟为 0 判 INVALID，时序超出能力判
#   SKIP，开关为 0、上电失败、有 TMDS 时钟却锁不上判 STOP（切片 FAIL）。
#   restart 的 SkipWhen 另认 hrx-check 分四类之前的末行 "STOP ready: not ready: no source on HDMI IN (no 5V)"：那时
#   没有 5V 也写 STOP，旧证据回放时按 INVALID 判。
# 不接信号源也能判的切片：bringup、restart、disable 没有信号源时照样 PASS；lock 与 plug 要信号源。debug 只在 lock 不通过时
#   运行（OnlyIfFail），没有信号源时照样 PASS。
# 次序按"先核对前提、快速失败，再跑长项"：bringup（设备、开关、上电与 EDID、HPD、5V 中断、日志）在最前，lock 判就绪，
#   restart 与 disable 重启或停用再启用采集设备后判结论回到动作之前的类别，plug 要有人在场、最长。就绪预算 3000 ms 是
#   项目维护者定的（controller\design.md 的"启动到就绪"）。
@{
  Schema  = 2
  Module  = 'HRX-CAP-CTRL'
  Title   = 'HDMI input is plug and play: no switch or reboot, any source and timing at any time, ready within seconds.'
  Minutes = 1
  # none 表示不出画面。出画面时改为 static 或 slow，并在 README.md 写明画面内容。
  Visible = 'none'
  # 两个可选的键，写在顶层时是各切片的缺省，写在切片里只对它有效：
  #   Screen   屏幕上画的是什么，一句英文。切片的有效 Visible 为 static 或 slow 时必写，Visible 为 none 时不许写。
  #   Attended 要有人在场做的那件事（插拔线缆、看屏、断电重启），一句英文。有这个键的切片不进入无人值守批次，
  #            需由操作者在场配合并单独运行，开批先核对前提。
  #            本模块不需要有人在场时不写。两个键都是不超过 200 字符的非空字符串。
  # 两个键写驱动包的组成与档位，不写时按缺省（parts 不带、base 档）：
  #   Package 切片要哪一种驱动包：取 tools\build.ps1 的 $PackageVariants 的名字（base、wddm32），或 any 表示两种包上
  #           都能运行；不写时为 base。写在顶层时是各切片的缺省。板上的包不是这一档时该切片判 INVALID（不运行）。
  #   Parts   切片要的包部分：取 tools\build.ps1 的 $ProfileParts 的名字（opencl、linux、mcdm）。只写在切片里，写在
  #           顶层读入即报错。板上的包缺其中任何一项时该切片判 INVALID（不运行）。
  Slices  = @(
    # bringup：与信号源无关的项，没有信号源也全判：设备 ACPI\RKCP3008\0 与 ACPI\RKCP3009\0 为 OK，开关 HdmiRxEnable 不为 0
    # （只读），驱动已上电并写好 EDID（readycode 不是 1～4，最多等 3000 ms），本次加载以来的采集驱动日志有 EDID 写入核对
    # 一行与 bring-up done 一行（不超过 3000 ms），没有 5V 时 HPD 已撤销，5V 的 GPIO 中断已连接（不在轮询），日志没有 E 行。
    # 没有 INVALID 与 SKIP：任何一项不通过即 FAIL。
    @{
      Name     = 'bringup'
      Minutes  = 1
      Seconds  = 40
      Steps    = @(
        @{ Name = 'bringup'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'bringup') }
      )
      Checks   = @(
        @{ Id = 'pass'; From = 'bringup'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'bringup'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'bringup'; Kind = 'info'; Pattern = '^HRXCHECK bringup ' }
        @{ Id = 'verdict'; From = 'bringup'; Kind = 'info'; Pattern = '^(verdict: |readycode )' }
        @{ Id = 'class'; From = 'bringup'; Kind = 'info'; Pattern = '^BRINGUP verdict class ' }
        @{ Id = 'log'; From = 'bringup'; Kind = 'info'; Pattern = '^BRINGUP (log|edid|bring-up|E line): ' }
        @{ Id = 'fivev'; From = 'bringup'; Kind = 'info'; Pattern = '^BRINGUP (5v|hpd|polling reason): ' }
      )
    }
    # lock：要信号源。驱动的结论为就绪（不就绪时最多等 3000 ms），本次加载以来的采集驱动日志有 signal: first lock。没有
    # 信号源时末行 INVALID，ENV 行带 readycode、5V 的十个采样、GPIO 中断计数、HPD、TMDS 时钟与三个锁定条件。
    @{
      Name     = 'lock'
      Minutes  = 1
      Seconds  = 40
      Steps    = @(
        @{ Name = 'lock'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'lock') }
      )
      SkipWhen = @(
        @{ Id = 'invalid'; From = 'lock'; Present = @('(?m)^HRXCHECK lock INVALID ')
          Text = 'lock: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN)' }
        @{ Id = 'skip'; From = 'lock'; Present = @('(?m)^HRXCHECK lock SKIP ')
          Text = 'lock: the source timing is beyond the capture limits (the SKIP line gives the readings)' }
      )
      Checks   = @(
        @{ Id = 'pass'; From = 'lock'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'lock'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'lock'; Kind = 'info'; Pattern = '^HRXCHECK lock ' }
        @{ Id = 'issues'; From = 'lock'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'verdict'; From = 'lock'; Kind = 'info'; Pattern = '^(verdict: |readycode )' }
        @{ Id = 'perf'; From = 'lock'; Kind = 'info'; Pattern = '^perf: ' }
        @{ Id = 'wait'; From = 'lock'; Kind = 'info'; Pattern = '^LOCK (ready after|first lock)' }
      )
    }
    # debug：只在同批的 lock 判 FAIL 或 INVALID 之后运行，取锁不上时定位要的读数，并判调试与转储这条路本身：hrxdiag debug on 10
    # 读回开着（运行时调试开关：诊断属性，不写注册表、不重启设备，10 秒后驱动自己关掉）→ 重跑一次 lock 的各项（输出行首加
    # "DEBUG lock: "，只记录，不计入本切片）→ hrxdiag events 项数等于 min(总数, 32) → hrxdiag dump 九段齐全、ready 一段有驱动
    # 计数一行（各段写成 DUMP 块）→ 日志在 debug: on 之后有原始读数、AVI 字节与音频电平的转储（线程没有读到原始读数的轮次时
    # 判 INVALID）→ 打开后满 10 秒读回关着，日志有 debug: off (expired after 10 s)。没有信号源时照样 PASS。用假 hrxdiag 在电脑上
    # 试跑约 11 秒（其中等到期 10 秒）。Seconds 与 lock 相同：运行器按 Seconds 稳定排序，相同时保持本文件的次序，本片才排在
    # lock 之后（OnlyIfFail 的切片在被依赖的切片之前运行时照常运行）。
    @{
      Name       = 'debug'
      Minutes    = 1
      Seconds    = 40
      OnlyIfFail = 'lock'
      Steps      = @(
        @{ Name = 'debug'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'debug') }
      )
      SkipWhen   = @(
        @{ Id = 'invalid'; From = 'debug'; Present = @('(?m)^HRXCHECK debug INVALID ')
          Text = 'debug: the signal thread has no round with a raw reading (the ENV line gives the readycode, for example the signal thread is not running)' }
      )
      Checks     = @(
        @{ Id = 'pass'; From = 'debug'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'debug'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'debug'; Kind = 'info'; Pattern = '^HRXCHECK debug ' }
        @{ Id = 'issues'; From = 'debug'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'verdict'; From = 'debug'; Kind = 'info'; Pattern = '^(verdict: |readycode )' }
        @{ Id = 'readings'; From = 'debug'; Kind = 'info'; Pattern = '^DEBUG (debugstate|counters|events:|dump:|log |queried|lock outcome)' }
        @{ Id = 'stat'; From = 'debug'; Kind = 'info'; Pattern = '^STAT hrx-check ' }
      )
    }
    # replug：要信号源（驱动就绪）。驱动在信号线程上执行一次 HPD 脉冲（低 200 ms、写回缺省 EDID），
    # 读数取 REPLUG 行：结果、低电平（assert_ms - revoke_ms >= 143；revoke_ms 为 0 只记录，按
    # assert_ms >= 143 判）、两块校验和与解析、置位、失锁、重锁、置位到就绪
    # 不超过 3000 ms、代号前进；有 ffmpeg 时起约 12 秒采集，脉冲落在采集中，日志要有 pin: generation
    # 动作行、采集退出 0（黑帧在采集期间持续交出）。信号源对 HPD 无反应或失锁后不重锁时判 SKIP 并写
    # source ignored <项>；驱动在重锁后没有就绪或代号没前进判 FAIL。没有信号源时末行 INVALID。
    @{
      Name     = 'replug'
      Minutes  = 1
      Seconds  = 40
      Steps    = @(
        @{ Name = 'replug'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 90
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'replug') }
      )
      SkipWhen = @(
        @{ Id = 'invalid'; From = 'replug'; Present = @('(?m)^HRXCHECK replug INVALID ')
          Text = 'replug: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN)' }
        @{ Id = 'skip'; From = 'replug'; Present = @('(?m)^HRXCHECK replug SKIP ')
          Text = 'replug: the source ignored the HPD pulse (the SKIP line gives source ignored <item>)' }
      )
      Checks   = @(
        @{ Id = 'pass'; From = 'replug'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'replug'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'replug'; Kind = 'info'; Pattern = '^HRXCHECK replug ' }
        @{ Id = 'issues'; From = 'replug'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'reading'; From = 'replug'; Kind = 'info'; Pattern = '^REPLUG ' }
        @{ Id = 'stat'; From = 'replug'; Kind = 'info'; Pattern = '^STAT hrx-check case=replug ' }
      )
    }
    # edid-matrix：要信号源，约 2 分钟。逐个写入 v1～v3（720p、不声明 YCbCr、没有 CTA），每个都
    # 同时看 before 与 after：源侧证据取 hrxdiag signal 的 source info（AVI VIC/Y/音频 InfoFrame），
    # 驱动结论取 ready。源已处于目标态判 SKIP（不可观测）；source info 解析不到（没有 source info
    # 行或 VIC/AVI Y/总线全无效）判 SKIP source ignored unreadable，不假 PASS；v3 只认源侧总线 DVI
    # （不把音频 absent/kind none 当 DVI）；源仍没换判 SKIP 并写 source ignored <项>；
    # 源换了而驱动没跟上（v1 源已 720p 而驱动仍报旧时序、v2 源改 RGB 而驱动仍报 YCbCr、v3 源转
    # DVI/无音频而驱动仍报 HDMI 音频）判 FAIL。v4（SAD 44.1 kHz）与 v5（QS 0）从本片移出，只写
    # SKIP "audio variant is judged in the recording slice"，留到录音（HRX-CAP-AUD）里做。结束写回
    # 缺省 EDID 并核对回到原时序。
    @{
      Name     = 'edid-matrix'
      Minutes  = 2
      Seconds  = 150
      Why      = 'five EDID variants, each with a replug and up to 3000 ms of waiting for the source to relock, plus the restore: 5 x (200 ms low + write + 3 s) is about 20 s, the rest is the per-variant readings and the source renegotiation'
      Steps    = @(
        @{ Name = 'edid-matrix'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'edid-matrix') }
      )
      SkipWhen = @(
        @{ Id = 'invalid'; From = 'edid-matrix'; Present = @('(?m)^HRXCHECK edid-matrix INVALID ')
          Text = 'edid-matrix: a premise is not met (the ENV line gives the readings, for example no 5V on HDMI IN)' }
        @{ Id = 'skip'; From = 'edid-matrix'; Present = @('(?m)^HRXCHECK edid-matrix SKIP ')
          Text = 'edid-matrix: the source ignored a variant (the SKIP lines give source ignored <item>)' }
      )
      Checks   = @(
        @{ Id = 'pass'; From = 'edid-matrix'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'edid-matrix'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'edid-matrix'; Kind = 'info'; Pattern = '^HRXCHECK edid-matrix ' }
        @{ Id = 'issues'; From = 'edid-matrix'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'variants'; From = 'edid-matrix'; Kind = 'info'; Pattern = '^EDID-MATRIX ' }
        @{ Id = 'stat'; From = 'edid-matrix'; Kind = 'info'; Pattern = '^STAT hrx-check case=edid-matrix ' }
      )
    }
    # restart：按重启前后结论的类别判（就绪、没有信号源、时序超出能力是确定类别）。先等到一个确定类别（最多 3000 ms），
    # pnputil /restart-device 采集设备之后每 100 ms 读一次结论，3000 ms 之内回到同一类别；日志里有 remove device 或
    # driver unload 与随后的 start device；重启前就绪的，时序与重启前相同、日志另有 signal: first lock；设备为 OK。没有信号源
    # 时前后都是"没有信号源"，照样判 PASS。重启前就判了 INVALID（有 5V 而 TMDS 时钟为 0）时末行 INVALID。
    # SkipWhen 另认分四类之前的末行（旧证据回放用）。
    @{
      Name     = 'restart'
      Minutes  = 1
      Seconds  = 40
      Steps    = @(
        @{ Name = 'restart'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'restart', '-TimeoutMs', '5000') }
      )
      SkipWhen = @(
        @{ Id = 'invalid'; From = 'restart'; Present = @('(?m)^HRXCHECK restart (INVALID |STOP ready: not ready: no source on HDMI IN \(no 5V\))')
          Text = 'restart: a premise is not met (the ENV line gives the readings, for example 5V present and no TMDS clock before the restart)' }
        @{ Id = 'skip'; From = 'restart'; Present = @('(?m)^HRXCHECK restart SKIP ')
          Text = 'restart: the source timing is beyond the capture limits (the SKIP line gives the readings)' }
      )
      Checks   = @(
        @{ Id = 'pass'; From = 'restart'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'restart'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'restart'; Kind = 'info'; Pattern = '^HRXCHECK restart ' }
        @{ Id = 'issues'; From = 'restart'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'class'; From = 'restart'; Kind = 'info'; Pattern = '^RESTART (before|back to|not back to) ' }
        @{ Id = 'pnputil'; From = 'restart'; Kind = 'info'; Pattern = '^RESTART pnputil returned after ' }
        @{ Id = 'log'; From = 'restart'; Kind = 'info'; Pattern = '^RESTART log: ' }
        @{ Id = 'verdict'; From = 'restart'; Kind = 'info'; Pattern = '^(verdict: |readycode )' }
        @{ Id = 'stat'; From = 'restart'; Kind = 'info'; Pattern = '^STAT hrx-check ' }
      )
    }
    # disable：同 restart，动作换成 pnputil /disable-device 再 /enable-device（两个退出码都为 0），用时从启用算；启用后设备
    # 为 OK（代替运行器的 disable-enable 动作与其后的 smoke 一步）。与运行器的 disable-enable 一样，停用失败或出错也启用
    # 一次，设备不留在停用状态；两个退出码都写在读数行里，任一不为 0 即 FAIL。
    @{
      Name     = 'disable'
      Minutes  = 1
      Seconds  = 40
      Steps    = @(
        @{ Name = 'disable'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'disable', '-TimeoutMs', '5000') }
      )
      SkipWhen = @(
        @{ Id = 'invalid'; From = 'disable'; Present = @('(?m)^HRXCHECK disable INVALID ')
          Text = 'disable: a premise is not met (the ENV line gives the readings, for example 5V present and no TMDS clock before the disable)' }
        @{ Id = 'skip'; From = 'disable'; Present = @('(?m)^HRXCHECK disable SKIP ')
          Text = 'disable: the source timing is beyond the capture limits (the SKIP line gives the readings)' }
      )
      Checks   = @(
        @{ Id = 'pass'; From = 'disable'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'disable'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'disable'; Kind = 'info'; Pattern = '^HRXCHECK disable ' }
        @{ Id = 'issues'; From = 'disable'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'class'; From = 'disable'; Kind = 'info'; Pattern = '^DISABLE (before|back to|not back to) ' }
        @{ Id = 'pnputil'; From = 'disable'; Kind = 'info'; Pattern = '^DISABLE pnputil (disable|enable)(: Device| returned after )' }
        @{ Id = 'log'; From = 'disable'; Kind = 'info'; Pattern = '^DISABLE log: ' }
        @{ Id = 'device'; From = 'disable'; Kind = 'info'; Pattern = '^DISABLE device ' }
        @{ Id = 'stat'; From = 'disable'; Kind = 'info'; Pattern = '^STAT hrx-check ' }
      )
    }
    # plug：分步做法。每 250 ms 读一次结论，结论变化记一个 EVENT；测试者逐步拔线、插回、改分辨率与刷新率，
    # 每步做完核对读数再做下一步，最后在开发板上建停止文件 C:\rock5t\tmp\hrx-plug.stop，窗口在下一次读数时结束
    # （600 秒只是上限，不用等满）。每次变化（从离开就绪或从 5V 回来起，到下一次就绪）不超过 3000 ms，窗口结束时就绪。
    # 拔着线停在"没有信号源"的时间不计。窗口里没有看到拔线判 INVALID（空窗口不算测过）。窗口结束时没有信号源判
    # INVALID，时序超出能力判 SKIP。用时按逐步操作与核对的来回：开发板实测四步（拔线、插回、改分辨率、改刷新率）
    # 加每步核对读数共 389 秒。
    @{
      Name     = 'plug'
      Minutes  = 7
      Seconds  = 420
      Why      = 'the staged window: the tester unplugs, replugs and changes the timing step by step, the readings are checked after each step and then the stop file is created; measured 389 s for the four steps (-WindowSec 600 is only the upper limit)'
      Attended = 'Staged: unplug the HDMI cable, replug it, then change the source resolution and refresh rate, one step at a time when told; leave the source connected at the end.'
      # 前提（Preflight）：开始拔插之前，两个采集设备要在场且 OK，没有上次遗留的停止文件，
      # 包里的 hrx-check.ps1 在，信号源已就绪（readycode 0）。不满足时不开始拔插。
      Preflight = @{
        Steps  = @(
          @{ Name = 'device'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command', '$ids = ''ACPI\RKCP3008\0'', ''ACPI\RKCP3009\0''; foreach ($id in $ids) { $d = Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue; ''PLUG-PRE device '' + $id + '' '' + $(if ($d) { $d.Status } else { ''absent'' }) }; ''PLUG-PRE stopfile '' + (Test-Path -LiteralPath ''C:\rock5t\tmp\hrx-plug.stop''); ''PLUG-PRE script '' + (Test-Path -LiteralPath (Join-Path ''{pkg}'' ''hrx-check.ps1''))') }
          @{ Name = 'ready'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command', '$o = @(& ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\hrxdiag.ps1'' ready *>&1 | ForEach-Object { [string]$_ }); $c = $LASTEXITCODE; $o | ForEach-Object { ''PLUG-PRE '' + $_ }; ''PLUG-PRE ready-exit '' + $c; exit 0') }
        )
        Checks = @(
          @{ Id = 'device.cap'; From = 'device'; Kind = 'match'; Pattern = '^PLUG-PRE device ACPI\\RKCP3008\\0 OK$' }
          @{ Id = 'device.aud'; From = 'device'; Kind = 'match'; Pattern = '^PLUG-PRE device ACPI\\RKCP3009\\0 OK$' }
          @{ Id = 'stopfile'; From = 'device'; Kind = 'match'; Pattern = '^PLUG-PRE stopfile False$' }
          @{ Id = 'script'; From = 'device'; Kind = 'match'; Pattern = '^PLUG-PRE script True$' }
          @{ Id = 'ready'; From = 'ready'; Kind = 'match'; Pattern = '^PLUG-PRE readycode code=0 ' }
          @{ Id = 'ready.exit'; From = 'ready'; Kind = 'match'; Pattern = '^PLUG-PRE ready-exit 0$' }
        )
      }
      Steps    = @(
        @{ Name = 'plug'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 660
          Args = @('-NoProfile', '-File', '{pkg}\hrx-check.ps1', '-Mode', 'plug', '-WindowSec', '600', '-StopFile', 'C:\rock5t\tmp\hrx-plug.stop') }
      )
      SkipWhen = @(
        @{ Id = 'invalid'; From = 'plug'; Present = @('(?m)^HRXCHECK plug INVALID ')
          Text = 'plug: a premise is not met (the ENV line gives the readings, for example the source left unplugged at the end or no unplug seen in the staged window)' }
        @{ Id = 'skip'; From = 'plug'; Present = @('(?m)^HRXCHECK plug SKIP ')
          Text = 'plug: the source timing at the end of the window is beyond the capture limits (the SKIP line gives the readings)' }
      )
      Checks   = @(
        @{ Id = 'pass'; From = 'plug'; Kind = 'probe-result' }
        @{ Id = 'errors'; From = 'plug'; Kind = 'absent'; Pattern = '^ERR hrx-check ' }
        @{ Id = 'end'; From = 'plug'; Kind = 'info'; Pattern = '^HRXCHECK plug ' }
        @{ Id = 'issues'; From = 'plug'; Kind = 'info'; Pattern = '^(ENV|SKIP) hrx-check ' }
        @{ Id = 'summary'; From = 'plug'; Kind = 'info'; Pattern = '^PLUG ' }
        @{ Id = 'actions'; From = 'plug'; Kind = 'info'; Pattern = '^PLUG actions: ' }
        @{ Id = 'event'; From = 'plug'; Kind = 'info'; Pattern = '^EVENT \+' }
      )
    }
  )
}
