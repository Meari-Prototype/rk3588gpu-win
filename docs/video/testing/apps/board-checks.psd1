# 回归与应用验证的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”一节；“回归一步的开发板步骤”与“应用验证”两节写每一步的读法与判读。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 回归一步不改开发板：脚本只读开关、作业计数与内核日志，会话 1 的三次调用各起一个控制台窗口。
# 应用验证运行器：浏览器与播放器经会话 1 的计划任务在盖板下启动，判定取页面结果行、作业计数增量与 CDP 的解码器名；
# 只在 Media Player 一项临时写跳过第一次启动向导的注册表值，结束时恢复。
# 各切片都要控制台用户已登录；视频开关（Parameters 的三个与适配器类键的专利开关）均已按驱动缺省与测试板装包时补写的值启用，
# 各片不写开关、不重启 GPU 设备，前提由各自切片的 Preflight 读 gpudiag video units 与注册表核对（apps 与 regress-hmft 另核硬件编码 MFT 已随 -WithHmft 包注册）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-TEST-APPS'
  Title   = 'Video regression on the board, and the application validation playing the generated test clips in Edge, Chrome and Media Player'
  Minutes = 25
  # 两个切片都有画面：回归一步出三个控制台窗口，应用验证出静止的深灰盖板（浏览器与播放器在它下面）。各自的 Visible 与
  # Screen 写在切片里。
  Visible = 'none'
  # 改动它们时本切片要重跑：回归脚本、应用验证运行器、Armbian 侧脚本、测试页、短片生成器与图样公式、AV1 片源与盖板脚本。
  Paths   = @('tools/board/vid-regress.ps1', 'tools/board/vid-apps.ps1', 'tools/board/r-vid-apps.sh',
              'mesa/tests/vidapps/', 'mesa/tests/vdecprobe/vdecvecgen.c', 'mesa/tests/vdecprobe/vdecprobe_gen.h',
              'tools/board/vid-av1web.py', 'tools/board/paint-screen.ps1')
  Slices  = @(
    # 回归一步：驱动包根目录的 vid-regress.ps1 按缺省计划运行（不给 -D3d12Video、-Hmft、-Baseline），实测 300.3 秒，预算 6 分钟。
    # 判据是末行 RESULT: PASS (0 failed step(s)) 与退出码 0（testing.md“回归一步的开发板步骤”第 2 步），
    # 各步的通过数、作业计数增量、内核日志的 E 行种类与收尾核对都在脚本内判，脚本判 PASS 即全部成立。
    # 会话 1 的三次调用（dec-d3d9 与 dec-arch 的两项）各在控制台用户的桌面上起一个控制台窗口（深色背景、浅色标题栏、
    # 没有文字），探针结束时消失；每次出现与消失各一次、相隔数秒以上，符合防闪烁规则。画面静止，按 static 记。
    # 视频开关均已按驱动缺省与测试板装包时补写的值启用：Parameters\VideoEnable、VideoAv1、VideoEnc（解码节点 1、AV1 节点 2、编码节点 3，
    # 没写或为 1 即按需上电）与适配器类键的 VideoDecodeH264、VideoDecodeHevc（测试板装包时补写 1）。本切片不写开关、不重启 GPU 设备，
    # 前提由切片的 Preflight 读 gpudiag video units 与这五项开关核对（有任一项关闭、节点未报或单元不可用时判 INVALID）。
    # 开发板缺前提的项由脚本判 SKIP 并写读数，不判失败：系统没有 MPEG-2 解码许可时 dec-d3d9 的 mf_mpeg2、d9_mf_mpeg2
    # 两项原因末尾是 (hr=0xc004f011)（SL_E_LICENSE_FILE_NOT_INSTALLED），每项另有一行 [SKIP] <登记名> - <项名>: hr=… 的读数，
    # 由 steps 一条记录。同两项换成别的返回值仍判失败（testing.md"回归一步的开发板步骤"）。
    # 时长预算的出处写在 Why：开发板实测整片 300.3 秒，各段取自脚本汇总表的耗时一列与 total 一行。
    @{
      Name      = 'regress'
      Minutes   = 6
      Seconds   = 300
      Why       = 'fault injection: the fault step injects decoder and encoder faults (vdecprobe -fault and -av1fault, vencprobe -fault) after the counters and the kernel log are judged; runs from the default state with no switches or GPU device restart (VideoEnable, VideoAv1, VideoEnc, VideoDecodeH264 and VideoDecodeHevc are on by default, checked by Preflight). 300.3 s measured on the board (the script summary): 15 probe calls run the regression itself, decoding 126.2 s (dec-kmt 13.0, dec-d3d11 18.5, dec-d3d9 21.6, four dec-arch calls 73.1) and encoding 78.6 s (-reject 2.9, the two -rc all 36.4 and 39.3), fault and after 2.3 s; three gpudiag state calls about 25 s (state 11.6 with the switches and the console user, jobs 6.6, the archived one after after); the kernel log 24.3 s (a fixed 15 s wait and the read of the new part) plus about 23 s to read the whole 66 MB log once at the start; the runner 20.7 s outside the script. The budget is 300 s, rounded up from the measured run.'
      Visible   = 'static'
      Screen    = 'A console window (dark background, light title bar, no text) appears once for each of the three console-session probe calls and closes when the probe ends; no other picture.'
      Needs     = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the three console-session probe calls run there)' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              '''UNIT VDPU381='' + (Read-Unit $lines 0 ''VDPU381'');',
              '''UNIT VDPU981='' + (Read-Unit $lines 1 ''VDPU981'');',
              '''UNIT VEPU580='' + (Read-Unit $lines 2 ''VEPU580'');',
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'');',
              '''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'');',
              '''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc'');',
              '''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264'');',
              '''SWITCH VideoDecodeHevc='' + (Read-Sw $c ''VideoDecodeHevc'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'units.nodes'; From = 'units'; Kind = 'match'; Pattern = '^\s*table\s+([2-9]|[1-9][0-9]+) video node\(s\),' }
          @{ Id = 'unit.vdec0.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU381=' }
          @{ Id = 'unit.vdec0.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU381=(?!ok \()' }
          @{ Id = 'unit.av1.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU981=' }
          @{ Id = 'unit.av1.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU981=(?!ok \()' }
          @{ Id = 'unit.enc.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VEPU580=' }
          @{ Id = 'unit.enc.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VEPU580=(?!ok \()' }
          @{ Id = 'vdec.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'av1.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
          @{ Id = 'av1.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!1$)' }
          @{ Id = 'hevc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeHevc=' }
          @{ Id = 'hevc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeHevc=(?!1$)' }
        )
      }
      Steps    = @(
        # 子进程运行包根的回归脚本：它自己起会话 1 的计划任务、读计数与内核日志、写汇总行；原样转出它的屏幕输出，
        # 运行器另在程序结束后写一行 exit=<退出码>。
        @{ Name = 'regress'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200
          Args = @('-NoProfile', '-File', '{pkg}\vid-regress.ps1', '-Package', '{pkg}') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'result'; From = 'regress'; Kind = 'match'; Pattern = '^RESULT: PASS \(0 failed step\(s\)\)$' }
        @{ Id = 'exit'; From = 'regress'; Kind = 'match'; Pattern = '^exit=0$' }
        # 登记行只记录：哪几步判 PASS 与 INFO 取决于开发板上视频节点的状态，判定由汇总行给出。[SKIP] 行是按开发板
        # 缺前提放过的项的读数（项名、返回值与含义、探针的原因），不算一步。
        @{ Id = 'steps'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\[(PASS|INFO|SKIP)\] ' }
      )
    }
    # 回归一步的 D3D12 视频组：同一个回归脚本加 -D3d12Video（testing.md“回归一步的开发板步骤”的 d3d12 一步）。
    # d3d12 一步在会话 0 以子进程环境 RK_D3D12=1、RK_D3D12_LEVEL=11_0 运行包根的 d3d12probe.exe -vcaps -vdec -venc
    # -vproc -vaux 与 probe-x64\d3d12probe.exe -vcaps -vdec，五个 -expect-* 由脚本按专利开关与节点推出；每次调用一行
    # 登记，脚本按 RESULT pass>0 fail=0 exit=0 判 PASS。本切片只判这两行登记：
    #   [PASS] d3d12 arm64 s0 d3d12probe -vcaps -vdec - <说明>，[PASS] d3d12 x64 s0 d3d12probe-x64 -vcaps -vdec - <说明>。
    # 汇总行与退出码只记录：按 VID-ENG-JOB:next-done 的读法，-vaux 的错误帧一段按设计造出失败作业（失败作业的 pid 就是
    # 那一步的 d3d12probe.exe，内核日志里有 vdec: job … failed (fail) 与 (timeout) 两种 E 行，video_jobs fail 增 18 与 16），
    # 脚本的 jobs 一步因此把 video_jobs 段的 fail、timeout 只记读数（reset、fault 与其余各段照旧判 0），klog 一步只放过
    # 这一种 E 行种类，其余种类照旧算新的；其余各步已由 regress 一片判定。
    # 给 -NoFault、-NoMultiArch：不做故障注入，不重复 regress 一片已判的多架构解码，缩短用时。
    # 会话 1 只剩 dec-d3d9 一次调用，它在控制台用户的桌面上起一个控制台窗口，探针结束时消失；画面静止，按 static 记。
    # 视频开关与专利开关均按驱动缺省与测试板装包时补写的值启用，本切片不写开关、不重启 GPU 设备，前提同 regress 一片（Preflight 照抄）。
    # 时长预算的出处写在 Why。
    @{
      Name      = 'regress-d3d12'
      Minutes   = 8
      Seconds   = 420
      Why       = 'Not measured on the board yet. The regress slice measured 300.3 s on the board; without the fault step (2.3 s) and the four dec-arch calls (73.1 s) that leaves about 225 s, and the d3d12 step adds one arm64 d3d12probe -vcaps -vdec -venc -vproc -vaux call and one x64 d3d12probe -vcaps -vdec call, estimated at 90 to 150 s from the d3d12probe -vaux and -vproc slices of the video modules; about 315 to 375 s in total, budget 420 s. Runs from the default state with no switches or GPU device restart (VideoEnable, VideoAv1, VideoEnc, VideoDecodeH264 and VideoDecodeHevc are on by default, checked by Preflight); RK_D3D12=1 and RK_D3D12_LEVEL=11_0 are set by the script for the d3d12probe calls only.'
      Visible   = 'static'
      Screen    = 'A console window (dark background, light title bar, no text) appears once for the console-session probe call and closes when the probe ends; no other picture.'
      Needs     = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the console-session probe call runs there)' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              '''UNIT VDPU381='' + (Read-Unit $lines 0 ''VDPU381'');',
              '''UNIT VDPU981='' + (Read-Unit $lines 1 ''VDPU981'');',
              '''UNIT VEPU580='' + (Read-Unit $lines 2 ''VEPU580'');',
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'');',
              '''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'');',
              '''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc'');',
              '''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264'');',
              '''SWITCH VideoDecodeHevc='' + (Read-Sw $c ''VideoDecodeHevc'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'units.nodes'; From = 'units'; Kind = 'match'; Pattern = '^\s*table\s+([2-9]|[1-9][0-9]+) video node\(s\),' }
          @{ Id = 'unit.vdec0.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU381=' }
          @{ Id = 'unit.vdec0.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU381=(?!ok \()' }
          @{ Id = 'unit.av1.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU981=' }
          @{ Id = 'unit.av1.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU981=(?!ok \()' }
          @{ Id = 'unit.enc.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VEPU580=' }
          @{ Id = 'unit.enc.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VEPU580=(?!ok \()' }
          @{ Id = 'vdec.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'av1.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
          @{ Id = 'av1.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!1$)' }
          @{ Id = 'hevc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeHevc=' }
          @{ Id = 'hevc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeHevc=(?!1$)' }
        )
      }
      Steps    = @(
        @{ Name = 'regress'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200
          Args = @('-NoProfile', '-File', '{pkg}\vid-regress.ps1', '-Package', '{pkg}', '-D3d12Video', '-NoFault', '-NoMultiArch') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        # 登记行里名字与说明之间的分隔符是脚本写的 ASCII 的 ' - '（以前的包写破折号，936 一类双字节代码页的系统上经步骤脚本
        # 转写成 '??' 并吞掉其后的空格，两条判据因此 FAIL）；正则按一个非空白字符写，新包与无损往返的旧包都认。
        @{ Id = 'd3d12.arm64'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] d3d12 arm64 s0 d3d12probe -vcaps -vdec \S ' }
        @{ Id = 'd3d12.x64'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] d3d12 x64 s0 d3d12probe-x64 -vcaps -vdec \S ' }
        @{ Id = 'd3d12.lines'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\[(PASS|FAIL|INFO)\] d3d12 ' }
        @{ Id = 'd3d12.results'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\| RESULT pass=' }
        @{ Id = 'jobs'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\[(PASS|FAIL|INFO)\] (jobs|klog) ' }
        @{ Id = 'result'; From = 'regress'; Kind = 'info'; Pattern = '^RESULT: ' }
        @{ Id = 'exit'; From = 'regress'; Kind = 'info'; Pattern = '^exit=' }
        @{ Id = 'steps'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\[(PASS|INFO|SKIP|FAIL)\] ' }
      )
    }
    # 应用验证：运行器 vid-apps.ps1 在会话 1 逐项启动 Edge、Chrome 或 Windows Media Player，放本项目生成的测试内容，
    # 以内核作业计数增量为主证据，另取页面结果行与 CDP 的解码器名。用例与判据见 testing.md“应用验证”的“清单”“判据”
    # 与“开发板步骤”三节；帧数与门槛都有出处（三份短片 20 秒 450 帧、MSE 10 秒 225 帧、WebRTC 300 帧、片源 300 帧、
    # WMP 270 与录屏 135 是 0.9 倍），没有估算的门槛。
    # 不需要有人在场，下面三件事都由运行器做（testing.md“开发板判据”的 apps 一节）：
    # - 画面：浏览器新窗口的第一帧与 Media Player 的窗口框架、媒体库视图都没有在开发板上核实，运行器因此缺省让每一项
    #   都在盖板下运行（design.md“盖板”）：先在主屏开一块静止的深灰（202020）全屏置顶窗口（paint-screen.ps1，第一次
    #   显示就是深灰），程序整项在它下面，程序结束后撤去；盖板显示不出来时不启动程序、判 fail。屏上每项的大面积变化
    #   只有盖板脚本（与 Media Player 一项的窗口清单）的深色控制台窗口出现、盖板出现、盖板与控制台窗口消失，彼此相隔
    #   1 秒以上，相邻两项之间桌面停 3 秒以上，任意 1 秒内不超过 3 次，按 slow 记；未核实的窗口不出现在屏上。
    # - Media Player 第一次启动的向导：wmp-play-h264 一步带 -WmpFirstRun（改开发板注册表），运行器启动播放器之前写机器策略 GroupPrivacyAcceptance 与控制台用户的
    #   AcceptedPrivacyStatement 为 1，结束后按原值恢复（两行 WMP-FIRSTRUN）；界面是否就绪由会话 1 的窗口清单判
    #   （WMP-UI 一行：WMPlayerApp 主窗口出现、没有对话框或 setup_wm 的窗口），不就绪时这一项记 info。
    # - edge-rec-screen 的空格键：页面写出等按键的一行之后，运行器经 CDP 在页面目标上发 Emulation.setFocusEmulationEnabled
    #   与 Input.dispatchKeyEvent 的按下、抬起（KEY-SENT 一行），浏览器带 --auto-select-screen-capture-source 自动选屏。
    # 上传件 vidapps/vidapps.zip 在电脑上生成（上板前运行一次，命令见 testing.md“开发板判据”）：四个测试页、
    # vid-common.js、vid-apps.ps1、paint-screen.ps1、三份 MP4 短片与 MSE 用的两份 WebM 短片，包根另放 manifest.txt。stage 一步把它展开到
    # C:\rock5t\tmp\vidapps\。
    # 期望 pass 的项（播放、MSE、关 GPU 沙箱的 WebRTC H.264 两项）判 RESULT pass；带沙箱的 WebRTC H.264 两项是已知限制
    # （docs/video/encode/hmft/README.md 的"已知限制"），与 Edge 的 HEVC、其它 WebRTC 编码一样只判
    # RESULT info，WMP 与 edge-rec-h264 判 pass 或 info，edge-rec-screen 只判 info，与 testing.md“判据”表的期望一致。
    # 缺省状态验证：视频单元（Parameters\VideoEnable、VideoAv1、VideoEnc）与专利开关（适配器类键 VideoDecodeH264、
    # VideoDecodeHevc、VideoEncodeH264）均已按驱动缺省与测试板装包时补写的值启用，本切片不写开关、不重启 GPU 设备。
    # 关 GPU 沙箱的 WebRTC H.264 两项（enc-edge-rtc-h264-nosb、enc-chrome-rtc-h264-nosb）依赖硬件编码 MFT
    # （Microsoft AVC DX12 Encoder HMFT），该 MFT 目前未随基础 INF 缺省注册（由 tools\build.ps1 -WithHmft 写入，
    # 无此选项时 [Hmft_Device_DelReg] 删键）；因此 Preflight 除核 gpudiag video units 与六项开关外，还核适配器类键下
    # H.264 编码 MFT 的变换键已注册（未装 -WithHmft 包时判 INVALID）。
    # 时长预算的出处写在 Why：运行器还没有在开发板上运行过，按各段的固定等待与实测过的同类步骤估计。
    @{
      Name      = 'apps'
      Minutes   = 25
      Seconds   = 2100
      Why       = 'runs from the default state with no switches or GPU device restart (VideoEnable, VideoAv1, VideoEnc, VideoDecodeH264, VideoDecodeHevc and VideoEncodeH264 are on by default; requires a -WithHmft package with the AVC DX12 encoder HMFT registered, checked by Preflight). Measured 1724 s on the board in the first run (22 cases, about 78 s each including the page or clip window, the cover, the gpudiag state calls and the fixed waits, plus the stage step).'
      Visible   = 'slow'
      Screen    = 'Browser or Windows Media Player window running each video test case directly on the console desktop (no cover overlay).'
      Needs     = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the browsers and the player run on the console desktop)' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              '$hm = if ($c) { Get-ItemProperty -LiteralPath (Join-Path $c ''MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8'') -ErrorAction SilentlyContinue } else { $null };',
              '''UNIT VDPU381='' + (Read-Unit $lines 0 ''VDPU381'');',
              '''UNIT VDPU981='' + (Read-Unit $lines 1 ''VDPU981'');',
              '''UNIT VEPU580='' + (Read-Unit $lines 2 ''VEPU580'');',
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'');',
              '''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'');',
              '''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc'');',
              '''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264'');',
              '''SWITCH VideoDecodeHevc='' + (Read-Sw $c ''VideoDecodeHevc'');',
              '''SWITCH VideoEncodeH264='' + (Read-Sw $c ''VideoEncodeH264'');',
              '''SWITCH VideoEncodeHevc='' + (Read-Sw $c ''VideoEncodeHevc'');',
              '''HMFT avc='' + $(if (-not $c) { ''nokey'' } elseif ($null -eq $hm) { ''absent'' } else { [string]$hm.''(default)'' })') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'units.nodes'; From = 'units'; Kind = 'match'; Pattern = '^\s*table\s+([2-9]|[1-9][0-9]+) video node\(s\),' }
          @{ Id = 'unit.vdec0.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU381=' }
          @{ Id = 'unit.vdec0.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU381=(?!ok \()' }
          @{ Id = 'unit.av1.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU981=' }
          @{ Id = 'unit.av1.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU981=(?!ok \()' }
          @{ Id = 'unit.enc.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VEPU580=' }
          @{ Id = 'unit.enc.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VEPU580=(?!ok \()' }
          @{ Id = 'vdec.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'av1.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
          @{ Id = 'av1.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!1$)' }
          @{ Id = 'hevc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeHevc=' }
          @{ Id = 'hevc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeHevc=(?!1$)' }
          @{ Id = 'enc-h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeH264=' }
          @{ Id = 'enc-h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeH264=(?!1$)' }
          @{ Id = 'enc-hevc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeHevc=' }
          @{ Id = 'enc-hevc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeHevc=(?!1$)' }
          @{ Id = 'hmft.read'; From = 'units'; Kind = 'match'; Pattern = '^HMFT avc=' }
          @{ Id = 'hmft.registered'; From = 'units'; Kind = 'absent'; Pattern = '^HMFT avc=(?!Microsoft AVC DX12 Encoder HMFT$)' }
        )
      }
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vidapps/vidapps.zip'; Make = 'the PowerShell lines in docs/video/testing/apps/testing.md, section VID-TEST-APPS:apps, run at the root of the packaging tree'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vidapps\vidapps.zip''; $d = ''C:\rock5t\tmp\vidapps''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; foreach ($f in @(Get-ChildItem -LiteralPath $d -File)) { ''STAGED '' + $f.Name + '' '' + $f.Length + '' sha256='' + (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash.ToLower() }; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d') }
        # 解码一组：三份短片与 MSE 的回环，共十一项（MSE 放短片四项、放页面录的内容一项）。窗口约 25～30 秒，运行器每项结束另停 3 秒。
        # MSE 四项经 MediaSource 放电脑上编好的 720p WebM 短片（pattern-720p-vp9.webm、pattern-720p-av1.webm，各 300 帧），
        # 浏览器另带 --allow-file-access-from-files 让页面读同目录的文件（运行器的清单）。以前放页面自己录的 640×360 内容：
        # 驱动包 30.0.1207.653 上帧数 216～295、两项低于门槛 225，且选了 VpxVideoDecoder、Dav1dVideoDecoder。按分辨率排序
        # 不是原因（MSE 的流不排序，testing.md“应用验证”的清单），原因看 edge-mse-vp9-rec 一项的 cdpmsg 行。
        @{ Name = 'dec-edge-play-h264'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-play-h264', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-chrome-play-h264'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-play-h264', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-edge-play-h264-nosb'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-play-h264-nosb', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-chrome-play-hevc'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-play-hevc', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-edge-play-hevc'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-play-hevc', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-chrome-play-av1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-play-av1', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-edge-mse-vp9'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-mse-vp9', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-chrome-mse-vp9'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-mse-vp9', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-edge-mse-av1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-mse-av1', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'dec-chrome-mse-av1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-mse-av1', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        # 页面自己录的内容经 MSE 放一遍（只记读数）：cdpmsg 行写出平台解码器没被选中的原因（"Cannot select …"）。
        @{ Name = 'dec-edge-mse-vp9-rec'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-mse-vp9-rec', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        # Windows Media Player：单独一项，盖板下的播放器窗口放 H.264 短片一遍，窗口 25 秒；只记读数，计数达标且界面就绪记 pass。
        @{ Name = 'wmp-play-h264'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'wmp-play-h264', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1', '-WmpFirstRun') }
        # 编码一组：WebRTC 回环与录屏。关 GPU 沙箱的 H.264 两项期望 pass；带沙箱的 H.264 两项（已知限制）、-3p、其余编码与
        # 录屏只记读数（info）。
        # edge-rec-screen 的页面在挂上按键监听后等一次空格键，由运行器经 CDP 发（KEY-SENT 一行）。
        @{ Name = 'enc-edge-rtc-h264'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rtc-h264', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-chrome-rtc-h264'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-rtc-h264', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        # 撤掉签名策略的对照：关 GPU 沙箱的 Edge 与 Chrome 两项必须通过（证明编码 MFT 本身是好的）；只撤掉"只装载微软签名的
        # 映像"、沙箱其余部分保留的 -3p（--allow-third-party-modules）只记读数。关沙箱的两项由运行器另带
        # --disable-features=D3D12VideoEncodeAccelerator：浏览器先试自己的 D3D12 H.264 编码器，它要求驱动报长期参考帧，
        # 初始化失败后退回 OpenH264、不试 Media Foundation（已知限制：D3D12 视频编码器，-3p 的原因末尾写这一条）。
        @{ Name = 'enc-edge-rtc-h264-nosb'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rtc-h264-nosb', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-chrome-rtc-h264-nosb'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-rtc-h264-nosb', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-edge-rtc-h264-3p'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rtc-h264-3p', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-chrome-rtc-vp9'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-rtc-vp9', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-chrome-rtc-av1'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-rtc-av1', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-chrome-rtc-hevc'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-rtc-hevc', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-edge-rec-h264'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rec-h264', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-edge-rec-screen'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rec-screen', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'stage.files'; From = 'stage'; Kind = 'info'; Pattern = '^STAGED ' }
        # 解码一组：期望 pass 的九项（H.264 三项、Chrome 的 HEVC、AV1 一项、VP9 与 AV1 的 MSE 四项）。
        # Chrome 各项（本切片十项、apps-h264ltr 一项）与 Media Player 一项带 SkipWhen：开发板没有装这个程序时运行器不启动
        # 任何东西、记 'RESULT skip <程序> is not installed (…)'，这一条判 SKIP（开发板实测：SD 卡上的专业版没有装 Chrome）。
        # 缺的是开发板上的被测程序，与缺显示器同类，按 SKIP 记；Edge 随系统安装，各项照常判；
        # 不用 Preflight 判 INVALID：那样整片不判，Edge 与 Media Player 各项的读数也作废。切片里有 PASS 时整片仍判 PASS，
        # SKIP 的各条在结果行里列出。
        @{ Id = 'dec-edge-play-h264'; From = 'dec-edge-play-h264'; Kind = 'match'; Pattern = '^APP edge-play-h264 RESULT pass ' }
        @{ Id = 'dec-chrome-play-h264'; From = 'dec-chrome-play-h264'; Kind = 'match'; Pattern = '^APP chrome-play-h264 RESULT pass '
          SkipWhen = @{ From = 'dec-chrome-play-h264'; Present = @('(?m)^APP chrome-play-h264 RESULT skip chrome is not installed '); Quote = '^APP chrome-play-h264 RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'dec-edge-play-h264-nosb'; From = 'dec-edge-play-h264-nosb'; Kind = 'match'; Pattern = '^APP edge-play-h264-nosb RESULT pass ' }
        @{ Id = 'dec-chrome-play-hevc'; From = 'dec-chrome-play-hevc'; Kind = 'match'; Pattern = '^APP chrome-play-hevc RESULT pass '
          SkipWhen = @{ From = 'dec-chrome-play-hevc'; Present = @('(?m)^APP chrome-play-hevc RESULT skip chrome is not installed '); Quote = '^APP chrome-play-hevc RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'dec-edge-play-hevc'; From = 'dec-edge-play-hevc'; Kind = 'match'; Pattern = '^APP edge-play-hevc RESULT info ' }
        @{ Id = 'dec-chrome-play-av1'; From = 'dec-chrome-play-av1'; Kind = 'match'; Pattern = '^APP chrome-play-av1 RESULT pass '
          SkipWhen = @{ From = 'dec-chrome-play-av1'; Present = @('(?m)^APP chrome-play-av1 RESULT skip chrome is not installed '); Quote = '^APP chrome-play-av1 RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'dec-edge-mse-vp9'; From = 'dec-edge-mse-vp9'; Kind = 'match'; Pattern = '^APP edge-mse-vp9 RESULT pass ' }
        @{ Id = 'dec-chrome-mse-vp9'; From = 'dec-chrome-mse-vp9'; Kind = 'match'; Pattern = '^APP chrome-mse-vp9 RESULT pass '
          SkipWhen = @{ From = 'dec-chrome-mse-vp9'; Present = @('(?m)^APP chrome-mse-vp9 RESULT skip chrome is not installed '); Quote = '^APP chrome-mse-vp9 RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'dec-edge-mse-av1'; From = 'dec-edge-mse-av1'; Kind = 'match'; Pattern = '^APP edge-mse-av1 RESULT pass ' }
        @{ Id = 'dec-chrome-mse-av1'; From = 'dec-chrome-mse-av1'; Kind = 'match'; Pattern = '^APP chrome-mse-av1 RESULT pass '
          SkipWhen = @{ From = 'dec-chrome-mse-av1'; Present = @('(?m)^APP chrome-mse-av1 RESULT skip chrome is not installed '); Quote = '^APP chrome-mse-av1 RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        # 页面录的内容（只记读数）与 MSE 各项的媒体日志文字：平台解码器初始化失败时 "Cannot select <解码器> … status=" 写出
        # 错误码与配置（decoder_selector.cc 的 MEDIA_LOG），这是选到软件解码器的唯一原文。
        @{ Id = 'dec-edge-mse-vp9-rec'; From = 'dec-edge-mse-vp9-rec'; Kind = 'match'; Pattern = '^APP edge-mse-vp9-rec RESULT info ' }
        @{ Id = 'dec-edge-mse-vp9-rec.cdpmsg'; From = 'dec-edge-mse-vp9-rec'; Kind = 'info'; Pattern = '^cdpmsg: ' }
        @{ Id = 'dec-edge-mse-vp9.cdpmsg'; From = 'dec-edge-mse-vp9'; Kind = 'info'; Pattern = '^cdpmsg: ' }
        @{ Id = 'dec-chrome-mse-av1.cdpmsg'; From = 'dec-chrome-mse-av1'; Kind = 'info'; Pattern = '^cdpmsg: ' }
        # WMP：只记读数，计数达标且窗口清单判界面就绪时 pass，否则 info。向导的两个值写过就要恢复：恢复失败判 FAIL；
        # 前提不满足时运行器不写，也就没有这两行。
        @{ Id = 'wmp'; From = 'wmp-play-h264'; Kind = 'match'; Pattern = '^APP wmp-play-h264 RESULT (pass|info) '
          SkipWhen = @{ From = 'wmp-play-h264'; Present = @('(?m)^APP wmp-play-h264 RESULT skip wmp is not installed '); Quote = '^APP wmp-play-h264 RESULT skip '; Text = 'Windows Media Player (wmplayer.exe) is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'wmp.ui'; From = 'wmp-play-h264'; Kind = 'info'; Pattern = '^WMP-UI wmp-play-h264 ' }
        @{ Id = 'wmp.firstrun'; From = 'wmp-play-h264'; Kind = 'info'; Pattern = '^WMP-FIRSTRUN wmp-play-h264 ' }
        @{ Id = 'wmp.restore'; From = 'wmp-play-h264'; Kind = 'absent'; Pattern = '^WMP-FIRSTRUN \S+ restore-failed' }
        # 编码一组：带 GPU 沙箱的 WebRTC H.264 两项的 video_jobs_enc 只记录（info）：已知限制：签名策略。测试签名的驱动包下
        # 浏览器 GPU 进程降权后只装载微软签名的映像，拒装 rk3588gpu_hmft_h264.dll（事件 3033，Status=0xC0000428），编码退回
        # OpenH264（docs/video/encode/hmft/README.md 的"已知限制"，维护者 2026-12-07 定）。运行器的原因末尾写
        # "; known limitation: signature policy …"。
        @{ Id = 'enc-edge-rtc-h264'; From = 'enc-edge-rtc-h264'; Kind = 'match'; Pattern = '^APP edge-rtc-h264 RESULT info ' }
        @{ Id = 'enc-chrome-rtc-h264'; From = 'enc-chrome-rtc-h264'; Kind = 'match'; Pattern = '^APP chrome-rtc-h264 RESULT info '
          SkipWhen = @{ From = 'enc-chrome-rtc-h264'; Present = @('(?m)^APP chrome-rtc-h264 RESULT skip chrome is not installed '); Quote = '^APP chrome-rtc-h264 RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        # 关 GPU 沙箱的两项必须通过：framesencoded 不低于 300、video_jobs_enc 不少于它的 0.9 倍（向上取整）、故障类增量为 0、
        # encimpl 不是 OpenH264；门槛与其它 hw 项同一规则，不放松。这两项也不过时签名之外还有原因，切片判 FAIL。
        @{ Id = 'enc-edge-rtc-h264-nosb'; From = 'enc-edge-rtc-h264-nosb'; Kind = 'match'; Pattern = '^APP edge-rtc-h264-nosb RESULT pass ' }
        @{ Id = 'enc-chrome-rtc-h264-nosb'; From = 'enc-chrome-rtc-h264-nosb'; Kind = 'match'; Pattern = '^APP chrome-rtc-h264-nosb RESULT pass '
          SkipWhen = @{ From = 'enc-chrome-rtc-h264-nosb'; Present = @('(?m)^APP chrome-rtc-h264-nosb RESULT skip chrome is not installed '); Quote = '^APP chrome-rtc-h264-nosb RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        # 另外三项 WebRTC 编码、-3p 与 edge-rec-screen 只判 info，edge-rec-h264 计数达标时 pass、否则 info。
        @{ Id = 'enc-edge-rtc-h264-3p'; From = 'enc-edge-rtc-h264-3p'; Kind = 'match'; Pattern = '^APP edge-rtc-h264-3p RESULT info ' }
        @{ Id = 'enc-chrome-rtc-vp9'; From = 'enc-chrome-rtc-vp9'; Kind = 'match'; Pattern = '^APP chrome-rtc-vp9 RESULT info '
          SkipWhen = @{ From = 'enc-chrome-rtc-vp9'; Present = @('(?m)^APP chrome-rtc-vp9 RESULT skip chrome is not installed '); Quote = '^APP chrome-rtc-vp9 RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'enc-chrome-rtc-av1'; From = 'enc-chrome-rtc-av1'; Kind = 'match'; Pattern = '^APP chrome-rtc-av1 RESULT info '
          SkipWhen = @{ From = 'enc-chrome-rtc-av1'; Present = @('(?m)^APP chrome-rtc-av1 RESULT skip chrome is not installed '); Quote = '^APP chrome-rtc-av1 RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'enc-chrome-rtc-hevc'; From = 'enc-chrome-rtc-hevc'; Kind = 'match'; Pattern = '^APP chrome-rtc-hevc RESULT info '
          SkipWhen = @{ From = 'enc-chrome-rtc-hevc'; Present = @('(?m)^APP chrome-rtc-hevc RESULT skip chrome is not installed '); Quote = '^APP chrome-rtc-hevc RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'enc-edge-rec-h264'; From = 'enc-edge-rec-h264'; Kind = 'match'; Pattern = '^APP edge-rec-h264 RESULT (pass|info) ' }
        @{ Id = 'enc-edge-rec-screen'; From = 'enc-edge-rec-screen'; Kind = 'match'; Pattern = '^APP edge-rec-screen RESULT info ' }
        # WebRTC H.264 两项的 chrome_debug.log 里解码相关源文件的行（只记录）：解码从 D3D11VideoDecoder 换成软件时，
        # 渲染进程写的原因只在这里（驱动包 30.0.1207.251 实测 Edge 一项 decimpl 带 fallback_from、解码计数 +0）。
        @{ Id = 'enc-edge-rtc-h264.declog'; From = 'enc-edge-rtc-h264'; Kind = 'info'; Pattern = '^declog: ' }
        @{ Id = 'enc-chrome-rtc-h264.declog'; From = 'enc-chrome-rtc-h264'; Kind = 'info'; Pattern = '^declog: ' }
        @{ Id = 'enc-edge-rtc-h264-nosb.declog'; From = 'enc-edge-rtc-h264-nosb'; Kind = 'info'; Pattern = '^declog: ' }
        @{ Id = 'enc-chrome-rtc-h264-nosb.declog'; From = 'enc-chrome-rtc-h264-nosb'; Kind = 'info'; Pattern = '^declog: ' }
        @{ Id = 'enc-edge-rtc-h264-3p.declog'; From = 'enc-edge-rtc-h264-3p'; Kind = 'info'; Pattern = '^declog: ' }
        # 代码完整性日志里本程序被拒绝装载的映像（只记录，事件 3033）：带沙箱的两项预期有 rk3588gpu_hmft_h264.dll 与
        # rk3588gpu_umd12.dll（D12-LAYR-WGPU:sigpolicy 实测 msedge.exe 的旧记录），对照各项预期没有。
        @{ Id = 'enc-edge-rtc-h264.cievent'; From = 'enc-edge-rtc-h264'; Kind = 'info'; Pattern = '^cievent: ' }
        @{ Id = 'enc-chrome-rtc-h264.cievent'; From = 'enc-chrome-rtc-h264'; Kind = 'info'; Pattern = '^cievent: ' }
        @{ Id = 'enc-edge-rtc-h264-nosb.cievent'; From = 'enc-edge-rtc-h264-nosb'; Kind = 'info'; Pattern = '^cievent: ' }
        @{ Id = 'enc-chrome-rtc-h264-nosb.cievent'; From = 'enc-chrome-rtc-h264-nosb'; Kind = 'info'; Pattern = '^cievent: ' }
        @{ Id = 'enc-edge-rtc-h264-3p.cievent'; From = 'enc-edge-rtc-h264-3p'; Kind = 'info'; Pattern = '^cievent: ' }
        # D3D12 的两处关闭文件在不在（只记录；浏览器看不到运行器的环境变量，只有文件开关能对它关 D3D12）。
        @{ Id = 'enc-edge-rtc-h264.d3d12off'; From = 'enc-edge-rtc-h264'; Kind = 'info'; Pattern = '^d3d12 off: ' }
        # 运行器代替人按的空格键：发出与三条命令的应答（只记录；页面没有走到等按键时没有这一行）。
        @{ Id = 'enc-edge-rec-screen.key'; From = 'enc-edge-rec-screen'; Kind = 'info'; Pattern = '^KEY-(NOT-)?SENT edge-rec-screen ' }
        # 每项的读数只记录，供判读时取原因与计数增量。
        @{ Id = 'verdicts'; From = 'dec-edge-play-h264'; Kind = 'info'; Pattern = '^jobs: ' }
      )
    }
    # H.264 长期参考与 D3D12VEA（开关 VideoEncodeH264Ltr=1）：在适配器类键临时打开 VideoEncodeH264Ltr，
    # 核对 D3D12 编码能力（H.264 报 dpb=2 ltr=1、HEVC 仍报 dpb=1 ltr=0）、d3d12probe -venc 的
    # venc_h264_ltr（30 帧 L1T1 LTR/MMCO 编码与片头核对）、Edge 缺省特性（保留 D3D12VideoEncodeAccelerator）
    # 下 WebRTC H.264（L1T1 与 L1T2，含像素比对、PLI=0、解码帧数与错误日志判据），并回归 HMFT 两项
    # （edge-rtc-h264-nosb、chrome-rtc-h264-nosb）。VideoEncodeH264Ltr 只由用户态驱动 rk3588gpu_umd12.dll
    # 在每次 OpenAdapter 时读，Restart 取 none；切片结束由运行器恢复开关。
    @{
      Name      = 'apps-h264ltr'
      Minutes   = 9
      Seconds   = 560
      Why       = 'subject under test: enables ClassKey\VideoEncodeH264Ltr=1 (Restart=none, read by rk3588gpu_umd12.dll on OpenAdapter) to verify H.264 LTR/DPB=2 caps (HEVC unchanged at 0/1), d3d12probe venc_h264_ltr, Edge default-feature WebRTC H.264 via D3D12VEA (L1T1, L1T2 with pixel comparison and PLI=0, and a software-encode L1T2 control that only records its readings), and HMFT regression. Estimated ~438 s (stage ~5 s, vcaps ~15 s, venc_h264_ltr ~15 s, five WebRTC cases ~78 s each as measured in apps, pnp-check ~3 s) plus margin = 560 s, not yet measured as a whole on the board.'
      Visible   = 'slow'
      Screen    = 'A static dark grey (202020) cover over the main screen with dark console windows on top; it appears and goes away once per case, cases 3 s apart; the browsers run unseen under it.'
      Needs     = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the browsers and the cover run on the console desktop)' }
      )
      Switches  = @(
        @{ Name = 'VideoEncodeH264Ltr'; Value = 1; Scope = 'ClassKey'; Restart = 'none' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              '$hm = if ($c) { Get-ItemProperty -LiteralPath (Join-Path $c ''MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8'') -ErrorAction SilentlyContinue } else { $null };',
              '''UNIT VDPU381='' + (Read-Unit $lines 0 ''VDPU381'');',
              '''UNIT VEPU580='' + (Read-Unit $lines 2 ''VEPU580'');',
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'');',
              '''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc'');',
              '''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264'');',
              '''SWITCH VideoEncodeH264='' + (Read-Sw $c ''VideoEncodeH264'');',
              '''SWITCH VideoEncodeHevc='' + (Read-Sw $c ''VideoEncodeHevc'');',
              '''HMFT avc='' + $(if (-not $c) { ''nokey'' } elseif ($null -eq $hm) { ''absent'' } else { [string]$hm.''(default)'' })') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'unit.vdec0.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU381=' }
          @{ Id = 'unit.vdec0.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU381=(?!ok \()' }
          @{ Id = 'unit.enc.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VEPU580=' }
          @{ Id = 'unit.enc.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VEPU580=(?!ok \()' }
          @{ Id = 'vdec.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'enc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!1$)' }
          @{ Id = 'enc-h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeH264=' }
          @{ Id = 'enc-h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeH264=(?!1$)' }
          @{ Id = 'hmft.read'; From = 'units'; Kind = 'match'; Pattern = '^HMFT avc=' }
          @{ Id = 'hmft.registered'; From = 'units'; Kind = 'absent'; Pattern = '^HMFT avc=(?!Microsoft AVC DX12 Encoder HMFT$)' }
        )
      }
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vidapps/vidapps.zip'; Make = 'the PowerShell lines in docs/video/testing/apps/testing.md, section VID-TEST-APPS:apps, run at the root of the packaging tree'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vidapps\vidapps.zip''; $d = ''C:\rock5t\tmp\vidapps''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; foreach ($f in @(Get-ChildItem -LiteralPath $d -File)) { ''STAGED '' + $f.Name + '' '' + $f.Length + '' sha256='' + (Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash.ToLower() }; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d') }
        @{ Name = 'vcaps'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-vcaps', '-expect-h264e', 'on', '-expect-hevce', 'on', '-expect-h264ltr', 'on') }
        @{ Name = 'venc-ltr'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; TimeoutSec = 120; KernelLog = $true
          Args = @('-venc', '-only', 'venc_h264_ltr', '-expect-h264e', 'on', '-expect-h264ltr', 'on') }
        @{ Name = 'enc-edge-rtc-h264-d3d12'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rtc-h264-d3d12', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-edge-rtc-h264-d3d12-l1t2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rtc-h264-d3d12-l1t2', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        # 对照步，只记读数（info）：同一页面、同样 L1T2，Edge 关掉加速视频编码（软件编码 OpenH264，接收端仍是本驱动的
        # D3D11 解码器）。与上一项一比就分得清丢帧是 Chromium 在 L1T2 加分辨率爬坡时本来就丢，还是我们的码流让它丢。
        @{ Name = 'enc-edge-rtc-h264-sw-l1t2'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rtc-h264-sw-l1t2', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-edge-rtc-h264-nosb'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'edge-rtc-h264-nosb', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'enc-chrome-rtc-h264-nosb'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 360; KernelLog = $false
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vidapps\vid-apps.ps1', 'run', 'chrome-rtc-h264-nosb', '-AppsDir', 'C:\rock5t\tmp\vidapps', '-Gpudiag', '{pkg}\gpudiag.ps1') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'stage.files'; From = 'stage'; Kind = 'info'; Pattern = '^STAGED ' }
        @{ Id = 'vcaps.result'; From = 'vcaps'; Kind = 'probe-result' }
        @{ Id = 'vcaps.h264'; From = 'vcaps'; Kind = 'match'; Min = 1; Pattern = 'ENCODER_CODEC_PICTURE_CONTROL_SUPPORT codec=H264 .* ltr=1 dpb=2$' }
        @{ Id = 'vcaps.hevc'; From = 'vcaps'; Kind = 'match'; Min = 1; Pattern = 'ENCODER_CODEC_PICTURE_CONTROL_SUPPORT codec=HEVC .* ltr=0 dpb=1$' }
        @{ Id = 'vcaps.klog'; From = 'vcaps:klog'; Kind = 'klog-clean' }
        @{ Id = 'venc-ltr.result'; From = 'venc-ltr'; Kind = 'probe-result' }
        @{ Id = 'venc-ltr.pass'; From = 'venc-ltr'; Kind = 'match'; Pattern = '^TEST venc_h264_ltr\s+PASS' }
        @{ Id = 'venc-ltr.slice'; From = 'venc-ltr'; Kind = 'match'; Pattern = 'ltr_slice frames=30 mismatch=0$' }
        @{ Id = 'venc-ltr.klog'; From = 'venc-ltr:klog'; Kind = 'klog-clean' }
        @{ Id = 'enc-edge-rtc-h264-d3d12'; From = 'enc-edge-rtc-h264-d3d12'; Kind = 'match'; Pattern = '^APP edge-rtc-h264-d3d12 RESULT pass ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12.page'; From = 'enc-edge-rtc-h264-d3d12'; Kind = 'info'; Pattern = '^page: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12.jobs'; From = 'enc-edge-rtc-h264-d3d12'; Kind = 'info'; Pattern = '^jobs: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12.declog'; From = 'enc-edge-rtc-h264-d3d12'; Kind = 'info'; Pattern = '^declog: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12.umd12'; From = 'enc-edge-rtc-h264-d3d12'; Kind = 'info'; Pattern = '^umd12: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12-l1t2'; From = 'enc-edge-rtc-h264-d3d12-l1t2'; Kind = 'match'; Pattern = '^APP edge-rtc-h264-d3d12-l1t2 RESULT pass ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12-l1t2.page'; From = 'enc-edge-rtc-h264-d3d12-l1t2'; Kind = 'info'; Pattern = '^page: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12-l1t2.jobs'; From = 'enc-edge-rtc-h264-d3d12-l1t2'; Kind = 'info'; Pattern = '^jobs: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12-l1t2.declog'; From = 'enc-edge-rtc-h264-d3d12-l1t2'; Kind = 'info'; Pattern = '^declog: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12-l1t2.umd12'; From = 'enc-edge-rtc-h264-d3d12-l1t2'; Kind = 'info'; Pattern = '^umd12: ' }
        # 第 5 轮的三段取证（都只记读数）：每帧的参考标记按 nonref 计数（umd12-refmark）、SESSION 拒绝行原样
        # （umd12-session）、接收端丢帧原因直方图（declog-reasons，要 --vmodule 才有行）。判据仍是整段的 0.9 倍，
        # 分辨率稳定之后那一段只写进原因行（换不换判据等对照步读数，见 testing.md 同名一节）。
        @{ Id = 'enc-edge-rtc-h264-d3d12-l1t2.refmark'; From = 'enc-edge-rtc-h264-d3d12-l1t2'; Kind = 'info'; Pattern = '^umd12-refmark: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12-l1t2.session'; From = 'enc-edge-rtc-h264-d3d12-l1t2'; Kind = 'info'; Pattern = '^umd12-session: ' }
        @{ Id = 'enc-edge-rtc-h264-d3d12-l1t2.reasons'; From = 'enc-edge-rtc-h264-d3d12-l1t2'; Kind = 'info'; Pattern = '^declog-reasons: ' }
        @{ Id = 'enc-edge-rtc-h264-sw-l1t2'; From = 'enc-edge-rtc-h264-sw-l1t2'; Kind = 'info'; Pattern = '^APP edge-rtc-h264-sw-l1t2 RESULT ' }
        @{ Id = 'enc-edge-rtc-h264-sw-l1t2.page'; From = 'enc-edge-rtc-h264-sw-l1t2'; Kind = 'info'; Pattern = '^page: ' }
        @{ Id = 'enc-edge-rtc-h264-sw-l1t2.reasons'; From = 'enc-edge-rtc-h264-sw-l1t2'; Kind = 'info'; Pattern = '^declog-reasons: ' }
        @{ Id = 'enc-edge-rtc-h264-nosb'; From = 'enc-edge-rtc-h264-nosb'; Kind = 'match'; Pattern = '^APP edge-rtc-h264-nosb RESULT pass ' }
        @{ Id = 'enc-chrome-rtc-h264-nosb'; From = 'enc-chrome-rtc-h264-nosb'; Kind = 'match'; Pattern = '^APP chrome-rtc-h264-nosb RESULT pass '
          SkipWhen = @{ From = 'enc-chrome-rtc-h264-nosb'; Present = @('(?m)^APP chrome-rtc-h264-nosb RESULT skip chrome is not installed '); Quote = '^APP chrome-rtc-h264-nosb RESULT skip '; Text = 'Chrome is not installed on the board, the case did not run (a board prerequisite, not a driver result)' } }
        @{ Id = 'device'; From = 'device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      )
    }
    # 回归一步的 mft 一组：同一个回归脚本加 -Hmft（testing.md“回归一步的开发板步骤”的 mft 一步）。mft 一步的
    # hmftprobe list -activate 核两个上游 MFT 的注册与激活，八项 hmftenc 核 D3D12 编码（H.264、HEVC 各四项：
    # ARM64 与 x64 的 -enum，Sink Writer 交 D3D11 与 D3D12 设备管理器各一项）。
    # 八项 hmftenc 按开关判：VideoEnc 与对应编码的专利开关（VideoEncodeH264、VideoEncodeHevc）读作关时这一项记
    # SKIP 并写是哪个开关；读作开时 supported=0 与 0xC00D6D76 判 FAIL（不再按“D3D12 编码还没有做”记 INFO）。
    # Sink Writer 的 d3d12 两项（-sinkwriter -manager d3d12，不带 -expect-ours）由回归脚本一律记 INFO：系统的 Sink Writer
    # 向 D3D12 设备管理器取 IDXGIDevice 得到 E_NOINTERFACE，就跳过按适配器的 MFTEnum2，激活 MFTEnumEx 排序后的第一项，
    # 本项目的 HMFT 没有 merit，选中的总是系统或商店的软件编码器（2026-12-24 开发板实测定因；
    # docs/video/encode/hmft/platform.md）。要求选中我们的是 d3d11 两项（-expect-ours）。d3d12 两项另加 info 判据，
    # 把说明里的 SINKWRITER 行（选中的变换模块与编码器名）引进判定，平台行为变了一眼能看出。
    # 前提：板上实装包由 -WithHmft 出（build-info.txt 有 hmft addreg 一行，照 VID-ENC-REG:hmft-reg 的 HMFT 注册前提；
    # 没有这一行时整片 INVALID，不判 FAIL），包里带 hmftprobe.exe、hmftenc.exe 与 probe-x64\hmftenc.exe；适配器类键的
    # VideoEncodeH264、VideoEncodeHevc 为 1，Parameters 的 VideoEnc 没写或为 1，VEPU580 单元可用（编码节点在），
    # 两个变换键的友好名是上游的两个 MFT。
    # 本切片只判 mft 的七项登记（[PASS] mft … - <说明>；分隔符是 ASCII，见 regress-d3d12 一片的注释）：hmftprobe list 一项与
    # 六项照常判的 hmftenc 各一行（d3d12 的两项只记录）；汇总行与退出码
    # 只记录（其余各步已由 regress 一片判定）。给 -NoFault、-NoMultiArch：不做故障注入，不重复 regress 一片已判的
    # 多架构解码，缩短用时。会话 1 只剩 dec-d3d9 一次调用，它在控制台用户的桌面上起一个控制台窗口，探针结束时消失；
    # 画面静止，按 static 记。时长预算的出处写在 Why。
    @{
      Name      = 'regress-hmft'
      Minutes   = 6
      Seconds   = 360
      Why       = 'Measured on the board with -Hmft on 2026-12-24: the regress script took 222.6 s, of which the mft step took 32.2 s (hmftprobe list 1.5 s, the four -enum calls 2.8 to 15.1 s, the two sink writer calls about 1 s each because they stopped at the -expect-ours check before encoding). The mft step now has four sink writer calls that encode 60 frames each (VID-ENC-HMFT:d3d11-input measured 46.1 s for four hmftenc runs of up to 60 frames, about 11.5 s each), about 270 s for the script plus the Preflight, budget 360 s. Runs from the default board state with no switches or GPU device restart; the eight hmftenc items are skipped, with the switch named, when VideoEnc or the codec patent switch reads off, and this slice Preflight already requires all three on. The two sink writer items with a D3D12 device manager are recorded as INFO by the regress script and never fail: the system sink writer gets no IDXGIDevice from a D3D12 device manager and picks a software encoder (measured on the board on 2026-12-24).'
      Visible   = 'static'
      Screen    = 'A console window (dark background, light title bar, no text) appears once for the console-session probe call and closes when the probe ends; no other picture.'
      Needs     = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the console-session probe call runs there)' }
      )
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          # 包的记录：由 tools\build.ps1 -WithHmft 出的包才有 hmft addreg 一行（VID-ENC-REG:hmft-reg 的同一条前提）；
          # 三个程序也要在包里（mft 一步用它，缺了是包的前提不满足，不是被测功能失败）。
          @{ Name = 'package'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$b = ''{pkg}\build-info.txt''; if (-not (Test-Path -LiteralPath $b)) { ''HMFTPKG missing '' + $b } else { $l = @(Get-Content -LiteralPath $b | Where-Object { $_ -match ''^hmft addreg '' }); if ($l.Count) { ''HMFTPKG addreg=present'' } else { ''HMFTPKG addreg=absent (no line starts with hmft addreg: built without -WithHmft, or the build-info was written by an older tools\build.ps1 that joined these lines into one)'' } };',
              'foreach ($t in @(''hmftprobe.exe'', ''hmftenc.exe'')) { ''TOOL '' + $t + ''='' + [int](Test-Path -LiteralPath (Join-Path ''{pkg}'' $t) -PathType Leaf) };',
              '''TOOL probe-x64/hmftenc.exe='' + [int](Test-Path -LiteralPath (Join-Path ''{pkg}'' ''probe-x64\hmftenc.exe'') -PathType Leaf)') }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' };',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              'function Read-Hmft($k, $t) { if (-not $k) { return ''nokey'' }; $item = Get-ItemProperty -LiteralPath (Join-Path $k (''MediaFoundation\Transforms\'' + $t)) -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''absent'' }; return [string]$item.''(default)'' };',
              '''UNIT VEPU580='' + (Read-Unit $lines 2 ''VEPU580'');',
              '''SWITCH VideoEnc='' + (Read-Sw $p ''VideoEnc'');',
              '''SWITCH VideoEncodeH264='' + (Read-Sw $c ''VideoEncodeH264'');',
              '''SWITCH VideoEncodeHevc='' + (Read-Sw $c ''VideoEncodeHevc'');',
              '''HMFT avc='' + (Read-Hmft $c ''8994db7c-288a-4c62-a136-a3c3c2a208a8'');',
              '''HMFT hevc='' + (Read-Hmft $c ''e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'hmft-package'; From = 'package'; Kind = 'match'; Pattern = '^HMFTPKG addreg=present$' }
          @{ Id = 'tool.hmftprobe'; From = 'package'; Kind = 'match'; Pattern = '^TOOL hmftprobe.exe=1$' }
          @{ Id = 'tool.hmftenc'; From = 'package'; Kind = 'match'; Pattern = '^TOOL hmftenc.exe=1$' }
          @{ Id = 'tool.hmftenc-x64'; From = 'package'; Kind = 'match'; Pattern = '^TOOL probe-x64/hmftenc.exe=1$' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'unit.enc.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VEPU580=' }
          @{ Id = 'unit.enc.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VEPU580=(?!ok \()' }
          @{ Id = 'enc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnc=' }
          @{ Id = 'enc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnc=(?!(absent|1)$)' }
          @{ Id = 'enc-h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeH264=' }
          @{ Id = 'enc-h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeH264=(?!1$)' }
          @{ Id = 'enc-hevc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEncodeHevc=' }
          @{ Id = 'enc-hevc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEncodeHevc=(?!1$)' }
          @{ Id = 'hmft.avc.read'; From = 'units'; Kind = 'match'; Pattern = '^HMFT avc=' }
          @{ Id = 'hmft.avc.registered'; From = 'units'; Kind = 'absent'; Pattern = '^HMFT avc=(?!Microsoft AVC DX12 Encoder HMFT$)' }
          @{ Id = 'hmft.hevc.read'; From = 'units'; Kind = 'match'; Pattern = '^HMFT hevc=' }
          @{ Id = 'hmft.hevc.registered'; From = 'units'; Kind = 'absent'; Pattern = '^HMFT hevc=(?!Microsoft HEVC DX12 Encoder HMFT$)' }
        )
      }
      Steps    = @(
        @{ Name = 'regress'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900
          Args = @('-NoProfile', '-File', '{pkg}\vid-regress.ps1', '-Package', '{pkg}', '-Hmft', '-NoFault', '-NoMultiArch') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        # 七项登记：每一项都要 [PASS]（开关读作关时那项记 SKIP，Preflight 已要求三个开关都在，所以这里不放 SKIP）。
        # Sink Writer 只判 d3d11 两项：登记名带 -manager d3d11，与只记录的 d3d12 两项分开。
        @{ Id = 'mft.list'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] mft arm64 s0 hmftprobe list -activate \S ' }
        @{ Id = 'mft.arm64-h264-enum'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] mft arm64 s0 hmftenc -codec h264 -enum \S ' }
        @{ Id = 'mft.arm64-hevc-enum'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] mft arm64 s0 hmftenc -codec hevc -enum \S ' }
        @{ Id = 'mft.x64-h264-enum'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] mft x64 s0 hmftenc-x64 -codec h264 -enum \S ' }
        @{ Id = 'mft.x64-hevc-enum'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] mft x64 s0 hmftenc-x64 -codec hevc -enum \S ' }
        @{ Id = 'mft.arm64-h264-sinkwriter'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] mft arm64 s0 hmftenc -codec h264 -sinkwriter -manager d3d11 \S ' }
        @{ Id = 'mft.arm64-hevc-sinkwriter'; From = 'regress'; Kind = 'match'; Pattern = '^\s+\[PASS\] mft arm64 s0 hmftenc -codec hevc -sinkwriter -manager d3d11 \S ' }
        # d3d12 两项只记录：回归脚本按平台行为记 INFO，说明里是 SINKWRITER transform 行（板上是 mfh264enc.dll、mfH265Enc.dll）。
        @{ Id = 'mft.arm64-h264-sinkwriter-d3d12'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\[(INFO|PASS|FAIL|SKIP)\] mft arm64 s0 hmftenc -codec h264 -sinkwriter -manager d3d12 \S ' }
        @{ Id = 'mft.arm64-hevc-sinkwriter-d3d12'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\[(INFO|PASS|FAIL|SKIP)\] mft arm64 s0 hmftenc -codec hevc -sinkwriter -manager d3d12 \S ' }
        # 登记行只记录：哪几步判 PASS 与 INFO 取决于开发板上视频节点的状态，判定由上面七条给出。
        @{ Id = 'mft.lines'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\[(PASS|FAIL|INFO|SKIP)\] mft ' }
        @{ Id = 'result'; From = 'regress'; Kind = 'info'; Pattern = '^RESULT: ' }
        @{ Id = 'exit'; From = 'regress'; Kind = 'info'; Pattern = '^exit=' }
        @{ Id = 'steps'; From = 'regress'; Kind = 'info'; Pattern = '^\s+\[(PASS|INFO|SKIP|FAIL)\] ' }
        @{ Id = 'device'; From = 'device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      )
    }
  )
}
