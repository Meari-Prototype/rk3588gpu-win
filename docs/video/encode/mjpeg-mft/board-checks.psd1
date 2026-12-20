# 硬件 MJPEG 解码 MFT 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENC-MJMFT'
  Title   = 'MJPEG decoder MFT: decoding resumes after a TDR instead of dropping every frame'
  Minutes = 5
  # 探针离屏解码，屏幕上不绘制任何内容；重启 GPU 设备期间屏幕黑一次。
  Visible = 'none'
  # 前提（Preflight）：两个切片都从缺省状态验证，不写视频单元开关、不为开关重启 GPU 设备。rkjpegd 按驱动缺省按需
  # 上电（INF 写入 Parameters\VideoJpeg = 1，没有该值时驱动同样按缺省开；写成 0 才关闭）；硬件调度（Parameters\HwSch，
  # INF 缺省 1）下视频节点照报、走驱动的软件调度，不列为前提。整批开始时先读这一项与 GPU 设备状态：偏离缺省、读不出或键不在时
  # 不是被测功能的错，两个切片都判 INVALID，原文写出读到的值。只读，不写开关、不重启。
  Preflight = @{
    Steps  = @(
      @{ Name = 'gpu-device'; Action = 'pnp-check' }
      @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
        Args = @('-NoProfile', '-Command',
          '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoJpeg='' + (Read-Sw $p ''VideoJpeg'')') }
    )
    Checks = @(
      @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
      @{ Id = 'jpeg.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoJpeg=' }
      @{ Id = 'jpeg.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoJpeg=(?!(absent|1)$)' }
    )
  }
  Slices  = @(
    # 设备丢失的两种情形，各一步：解码进行中把 GPU 设备重启（pnputil /restart-device，整卡；旧设备上的调用此后一律
    # 回 DXGI_ERROR_DEVICE_REMOVED），看之后的帧是否照常解出。
    # 1. 自建设备（-manager none）：MFT 自己重开设备，日志一行 own device reopened，重开之后没有 drop: the decoder
    #    returned 一行，也不报 MEError。重启时正在解的那一帧必然丢（它的提交已经失败），丢帧数与实际收到的 HRESULT
    #    只记录。
    # 2. 客户的设备管理器（-manager d3d11）：MFT 不能替客户换设备，所以探针作为客户自己重建设备；MFT 经 TestDevice
    #    报 the DXGI device changed 并按新设备重建。重启之后本 GPU 的 LUID 会变，探针重新枚举适配器。
    # 两步都带 -tolerate-loss：探针把自己当作客户处理设备丢失（丢帧只记账、客户设备丢了就重建），末尾写
    # TEST tdr-recover 一行。判定第 1 条要求这一次出现过丢失，因此重启没有落在解码中途时判失败。
    # 一步里先起探针，等它取回第一帧再重启设备，探针退出之后把它与 MFT 日志的全部行一起打印到这一步的输出，判据从
    # 这些行判断。第一帧以探针输出里第一行 ': psnr y ' 为准（每取回一帧写一行与参照比对的读数，标准输出不缓冲）：
    # 这时解码已在进行，探针接着送帧，重启必然落在解码中途。每 0.2 秒读一次探针的输出，至多 30 秒，探针先退出时不再
    # 等；RESTART 一行写出等了多少毫秒、等到的是什么。不用固定等待：开发板实测固定等 10 秒时，设备停下之前解码已经
    # 进行了约 6.5 秒（自建设备，第 19 帧丢失）与 7.8 秒（客户设备，第 21 帧丢失），这段等待不产生判据要的读数。
    # MFT 日志按进程号一份：C:\rock5t\tmp\mjpgdec-<探针进程号>.log；其中的原因行重复的只计数，篇幅有限。
    # 帧数的依据：-frames 只是上限，保证重启落在解码中途。带 -tolerate-loss 时探针在第一次丢失之后取回 30 帧
    # （PRB_FPS，一秒的码流）就停止送帧、转去排空。开发板实测每帧约 0.33～0.45 秒，GPU 设备几秒之内回来（开发板实测
    # 自建设备从丢失到重开成功等了 2422 ms，客户设备的重建用了 3062 ms），一步约 35～40 秒。Wait-Process 的 150 秒与
    # 步骤的 240 秒覆盖这一段与探针重建客户设备的 30 秒上限（PRB_LOOP_MS）。到 150 秒探针仍未退出时结束它并打印
    # 一行 PROBE-KILLED：探针与这一步共用标准错误，不结束它时这一步要等到 ssh 超时才返回。Start-Process 之后先取一次
    # Handle，探针退出之后才读得出 ExitCode（不取时开发板实测两步的 PROBE-EXIT 后面都是空的）。
    # 时长预算 Seconds 的出处写在 Why：开发板实测固定等 10 秒的写法整片 99.7 秒，四段用时取自证据文件的写入时间。
    # rkjpegd 按驱动缺省按需上电（INF 写入 Parameters\VideoJpeg = 1，缺项时同样按缺省开）：本切片不再写开关，也不为
    # 开关额外重启 GPU 设备，前提由模块顶层的 Preflight 核对。两步内部的 pnputil /restart-device 是被测的设备丢失注入。
    @{
      Name   = 'tdr-rebuild'
      Minutes = 3
      Seconds = 100
      Why     = 'fault injection: the GPU device restart in the middle of decoding (pnputil /restart-device) is the device loss under test; rkjpegd powers on on demand by default (Parameters\VideoJpeg absent or 1, checked by Preflight), so the slice writes no switch and adds no extra switch restart. 99.7 s measured on the board with the earlier fixed 10 s wait before each restart (times from the evidence files): own step 40.7 s, its kernel log read 10.4 s, client step 36.8 s, its kernel log read 10.6 s, the judging about 1 s (39.7 s measured on 30.0.1209.1931 after waiting for the first decoded frame instead of the fixed 10 s wait).'
      Steps  = @(
        @{ Name = 'own'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp''; $out = Join-Path $env:TEMP ''mjpg-own-out.txt''; $p = Start-Process -FilePath ''{probe}\mjpgprobe.exe'' -ArgumentList ''-enum'',''-manager'',''none'',''-image'',''jpeg-ticket267'',''-frames'',''3000'',''-tolerate-loss'' -RedirectStandardOutput $out -NoNewWindow -PassThru; $null = $p.Handle; $w = [Diagnostics.Stopwatch]::StartNew(); $first = $false; while (-not $p.HasExited -and $w.Elapsed.TotalSeconds -lt 30) { if (@(Get-Content -LiteralPath $out -ErrorAction SilentlyContinue) -match '': psnr y '') { $first = $true; break }; Start-Sleep -Milliseconds 200 }; $at = ''after '' + [int]$w.Elapsed.TotalMilliseconds + '' ms, '' + $(if ($first) { ''the first decoded frame is out'' } elseif ($p.HasExited) { ''the probe exited before its first decoded frame'' } else { ''no decoded frame within 30 s'' }); $r = & pnputil /restart-device ''ACPI\RKCP3005\0'' 2>&1; ''RESTART '' + $at + '': '' + ($r -join '' | ''); Wait-Process -Id $p.Id -Timeout 150 -ErrorAction SilentlyContinue; if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; $null = $p.WaitForExit(10000); ''PROBE-KILLED the probe was still running after 150 s and was stopped'' }; ''PROBE-EXIT '' + $p.ExitCode; Get-Content -LiteralPath $out; $log = ''C:\rock5t\tmp\mjpgdec-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $log) { Get-Content -LiteralPath $log | ForEach-Object { ''MFTLOG '' + $_ } } else { ''MFTLOG missing '' + $log }') }
        @{ Name = 'client'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp''; $out = Join-Path $env:TEMP ''mjpg-client-out.txt''; $p = Start-Process -FilePath ''{probe}\mjpgprobe.exe'' -ArgumentList ''-enum'',''-manager'',''d3d11'',''-image'',''jpeg-ticket267'',''-frames'',''1200'',''-tolerate-loss'' -RedirectStandardOutput $out -NoNewWindow -PassThru; $null = $p.Handle; $w = [Diagnostics.Stopwatch]::StartNew(); $first = $false; while (-not $p.HasExited -and $w.Elapsed.TotalSeconds -lt 30) { if (@(Get-Content -LiteralPath $out -ErrorAction SilentlyContinue) -match '': psnr y '') { $first = $true; break }; Start-Sleep -Milliseconds 200 }; $at = ''after '' + [int]$w.Elapsed.TotalMilliseconds + '' ms, '' + $(if ($first) { ''the first decoded frame is out'' } elseif ($p.HasExited) { ''the probe exited before its first decoded frame'' } else { ''no decoded frame within 30 s'' }); $r = & pnputil /restart-device ''ACPI\RKCP3005\0'' 2>&1; ''RESTART '' + $at + '': '' + ($r -join '' | ''); Wait-Process -Id $p.Id -Timeout 150 -ErrorAction SilentlyContinue; if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; $null = $p.WaitForExit(10000); ''PROBE-KILLED the probe was still running after 150 s and was stopped'' }; ''PROBE-EXIT '' + $p.ExitCode; Get-Content -LiteralPath $out; $log = ''C:\rock5t\tmp\mjpgdec-'' + $p.Id + ''.log''; if (Test-Path -LiteralPath $log) { Get-Content -LiteralPath $log | ForEach-Object { ''MFTLOG '' + $_ } } else { ''MFTLOG missing '' + $log }') }
      )
      Checks = @(
        # 自建设备：探针的丢失判定通过；MFT 选适配器时排除间接显示设备（开发板实测类型值 0x342）、开在能渲染的那一个
        # 上；设备丢了之后等它回来、重开成功一次（重开行写出等了多少毫秒、试了几次，只记录），重开之后没有按普通丢帧
        # 处理的行，也不报 MEError。两步的探针都要自己退出，不能是到时被结束的。
        # MEError 有两种读法，互不误中。判定库按不分大小写匹配，所以事件行的正则以 (?-i) 开头、按大小写认：
        # 1. 事件行（own.meerror）：探针与 MFT 只在真有 MEError 事件时写出大小写为 MEError 的字样——探针收到事件后的
        #    RECOVER ... after MEError、判失败的原因（MEError from the MFT、a second MEError arrived、MEError with a
        #    status ...、the MFT sent <n> MEError event(s)），MFT 发事件时的 MEError ... sent once；另认探针第一次丢失
        #    记作 MEError 的 LOSS ... kind=meerror 一行。探针末尾的汇总行写的是小写的 meerror=<n>，不被这一条认作事件。
        # 2. 汇总行（own.meerror-count）：探针末尾一行 INFO tdr: … meerror=<n> …，按 n 等于 0 判；以 ^INFO tdr: 起头，
        #    不会认到上面的事件行。
        # 判定库的不分大小写曾让 /MEError/ 认到汇总行 meerror=0（开发板实测），那一行本身说明没有 MEError。
        @{ Id = 'own.recover'; From = 'own'; Kind = 'match'; Pattern = '^TEST tdr-recover: PASS'; Count = 1 }
        @{ Id = 'own.lost'; From = 'own'; Kind = 'match'; Pattern = 'MFTLOG .*the own device was lost'; Min = 1 }
        @{ Id = 'own.reopened'; From = 'own'; Kind = 'match'; Pattern = 'MFTLOG .*own device reopened on adapter [0-9]+ \(luid=[0-9]+-[0-9]+, render\)'; Count = 1 }
        @{ Id = 'own.opened'; From = 'own'; Kind = 'match'; Pattern = 'MFTLOG .*own device opened on adapter [0-9]+ \(luid=[0-9]+-[0-9]+, render\)'; Min = 1 }
        @{ Id = 'own.skip-idd'; From = 'own'; Kind = 'match'; Pattern = 'MFTLOG .*is skipped: KMTQAITYPE_ADAPTERTYPE type=0x342'; Min = 1 }
        @{ Id = 'own.no-drop'; From = 'own'; Kind = 'absent'; Pattern = 'drop: the decoder returned' }
        @{ Id = 'own.exited'; From = 'own'; Kind = 'absent'; Pattern = '^PROBE-KILLED' }
        @{ Id = 'own.meerror'; From = 'own'; Kind = 'absent'; Pattern = '(?-i)MEError|^LOSS frame=[0-9]+ kind=meerror ' }
        @{ Id = 'own.meerror-count'; From = 'own'; Kind = 'match'; Pattern = '^INFO tdr: .* meerror=0 '; Count = 1 }
        @{ Id = 'own.tdr'; From = 'own'; Kind = 'info'; Pattern = '^LOSS |^INFO tdr:' }
        @{ Id = 'own.restart'; From = 'own'; Kind = 'info'; Pattern = '^RESTART ' }
        # 客户的设备管理器：探针重建设备，MFT 经 TestDevice 重建。MEError 只记录：本 MFT 在客户设备丢失时发一次，
        # 探针先自己发现丢失并重建设备时不发；多于 1 个时探针的 tdr-recover 已判失败。client.meerror 记事件行（认法同
        # own.meerror）；探针数到的个数写在客户一步输出的 INFO tdr 一行（meerror=<n>）。
        @{ Id = 'client.recover'; From = 'client'; Kind = 'match'; Pattern = '^TEST tdr-recover: PASS'; Count = 1 }
        @{ Id = 'client.rebuilt'; From = 'client'; Kind = 'match'; Pattern = 'MFTLOG .*the DXGI device changed'; Min = 1 }
        @{ Id = 'client.no-drop'; From = 'client'; Kind = 'absent'; Pattern = 'drop: the decoder returned' }
        @{ Id = 'client.exited'; From = 'client'; Kind = 'absent'; Pattern = '^PROBE-KILLED' }
        @{ Id = 'client.meerror'; From = 'client'; Kind = 'info'; Pattern = '(?-i)MEError|^LOSS frame=[0-9]+ kind=meerror ' }
        @{ Id = 'client.tdr'; From = 'client'; Kind = 'info'; Pattern = '^LOSS |^RECOVER |^INFO tdr:' }
        @{ Id = 'client.restart'; From = 'client'; Kind = 'info'; Pattern = '^RESTART ' }
        # 内核日志里不应有页错误行；klog-clean 同时核对 E 级的行与超时恢复事件。
        @{ Id = 'own.klog'; From = 'own:klog'; Kind = 'klog-clean' }
        @{ Id = 'client.klog'; From = 'client:klog'; Kind = 'klog-clean' }
      )
    }
    # 缺省状态下的注册、开关缺省值与硬件解码（不写开关、不重启）：MFT 的四个文件与两节注册随基础包装上，四个专利
    # 开关写进 GPU 适配器软件键、值为 1；Parameters\VideoJpeg 已随基础 INF 缺省为 1、rkjpegd 按需上电（前提由模块顶层
    # Preflight 核对）。三步依次只读注册表、三个进程宽度各跑一次 list -activate（枚举与激活），再用三个进程宽度各跑
    # 一次 -enum（缺省参数 -manager d3d11 -out nv12 -image jpeg-testorig，经系统枚举激活并硬件解码内置图 jpeg-testorig、
    # 比 PSNR、排空与核对帧数，同时核对内核日志干净）。
    @{
      Name    = 'default-reg'
      Minutes = 2
      # reg 加三架构 list -activate 开发板实测 5.2～7.8 s（30.26.1210.1154 为 5.8 s、1245 为 5.2 s、30.0.1209.1931 为 7.3 s）；
      # 补回三架构 -enum（每架构单帧内置图 jpeg-testorig 硬件解码加内核日志）后按 60 s 预算，待上板实测校准。
      Seconds = 60
      Why     = 'not measured with the restored -enum decode step; reg plus 3-arch list -activate measured 5.2 to 7.8 s on the board (5.8 s on 30.26.1210.1154, 5.2 s on 30.26.1210.1245, 7.3 s on 30.0.1209.1931); adding 3-arch mjpgprobe -enum (one built-in 227x149 jpeg-testorig hardware decode plus kernel log per arch, rkjpegd on demand by default) stays within 60 s'
      Steps   = @(
        # 只读：把四个专利开关与 MFT 的注册值原样打印出来，判定在 Checks 里。适配器软件键按 GPU 设备的
        # DEVPKEY_Device_Driver 取，与 board-agent 的 ClassKey 口径相同。
        @{ Name = 'reg'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$gpu = ''ACPI\RKCP3005\0''; $drv = (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; if (-not $drv) { ''REG nokey: DEVPKEY_Device_Driver of '' + $gpu; exit 1 }; $k = ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $drv; ''REG classkey '' + $drv; foreach ($n in ''VideoDecodeH264'', ''VideoDecodeHevc'', ''VideoEncodeH264'', ''VideoEncodeHevc'') { $p = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; ''REG '' + $n + '' = '' + $(if ($null -eq $p) { ''absent'' } else { $p.$n }) }; $mf = Join-Path $k ''MediaFoundation\Transforms\830a10cd-3452-5e08-8d94-ece6b4b9323c''; $t = Get-ItemProperty -LiteralPath $mf -ErrorAction SilentlyContinue; ''REG transform = '' + $(if ($null -eq $t) { ''absent'' } else { $t.''(default)'' }); $cat = Join-Path $k ''MediaFoundation\Transforms\Categories\d6c02d4b-6833-45b4-971a-05a4b04bab91\830a10cd-3452-5e08-8d94-ece6b4b9323c''; ''REG category = '' + $(if (Test-Path -LiteralPath $cat) { ''present'' } else { ''absent'' }); foreach ($c in @(@{ W = ''x64''; P = ''Classes\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}\InprocServer32'' }, @{ W = ''x86''; P = ''Classes\WOW6432Node\CLSID\{830A10CD-3452-5E08-8D94-ECE6B4B9323C}\InprocServer32'' })) { $v = Get-ItemProperty -LiteralPath (Join-Path $k $c.P) -ErrorAction SilentlyContinue; ''REG inproc '' + $c.W + '' = '' + $(if ($null -eq $v) { ''absent'' } else { $v.''(default)'' }); ''REG threading '' + $c.W + '' = '' + $(if ($null -eq $v) { ''absent'' } else { $v.ThreadingModel }) }') }
        # 三个进程宽度各跑一次 list -activate（MFTEnumEx 两组、每个适配器 MFTEnum2 五组，每个结果激活一次，不解码）。
        @{ Name = 'list'; PerArch = $true; Session = 'service'; Exe = '{probe}\mjpgprobe.exe'; Args = @('list', '-activate'); TimeoutSec = 120 }
        # 三个进程宽度各跑一次 -enum：按 CLSID 枚举并激活本 MFT，经 D3D11 与按需上电的 rkjpegd 硬件解码默认内置图 jpeg-testorig。
        @{ Name = 'enum'; PerArch = $true; Session = 'service'; Exe = '{probe}\mjpgprobe.exe'; Args = @('-enum'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks = @(
        @{ Id = 'decode-h264'; From = 'reg'; Kind = 'match'; Pattern = '^REG VideoDecodeH264 = 1$'; Count = 1 }
        @{ Id = 'decode-hevc'; From = 'reg'; Kind = 'match'; Pattern = '^REG VideoDecodeHevc = 1$'; Count = 1 }
        @{ Id = 'encode-h264'; From = 'reg'; Kind = 'match'; Pattern = '^REG VideoEncodeH264 = 1$'; Count = 1 }
        @{ Id = 'encode-hevc'; From = 'reg'; Kind = 'match'; Pattern = '^REG VideoEncodeHevc = 1$'; Count = 1 }
        @{ Id = 'transform'; From = 'reg'; Kind = 'match'; Pattern = '^REG transform = RK3588 Hardware MJPEG Decoder MFT$'; Count = 1 }
        @{ Id = 'category'; From = 'reg'; Kind = 'match'; Pattern = '^REG category = present$'; Count = 1 }
        @{ Id = 'inproc-x64'; From = 'reg'; Kind = 'match'; Pattern = '^REG inproc x64 = .*\\rk3588gpu_mjpgdec\.dll$'; Count = 1 }
        @{ Id = 'inproc-x86'; From = 'reg'; Kind = 'match'; Pattern = '^REG inproc x86 = .*\\rk3588gpu_mjpgdec_x86\.dll$'; Count = 1 }
        @{ Id = 'threading-x64'; From = 'reg'; Kind = 'match'; Pattern = '^REG threading x64 = Both$'; Count = 1 }
        @{ Id = 'threading-x86'; From = 'reg'; Kind = 'match'; Pattern = '^REG threading x86 = Both$'; Count = 1 }
        # 每个进程宽度都列出本 MFT、每次 activate 都成功。
        @{ Id = 'ours'; From = 'list-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = 'name="RK3588 Hardware MJPEG Decoder MFT" clsid=\{830A10CD-3452-5E08-8D94-ECE6B4B9323C\}.* OURS$'; Min = 1 }
        @{ Id = 'activate'; From = 'list-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^  activate hr=0x00000000$'; Min = 1 }
        @{ Id = 'activate-fail'; From = 'list-{arch}'; ForEach = 'arch'; Kind = 'absent'; Pattern = '^  activate hr=(?!0x00000000$)' }
        # 硬件解码项（VideoJpeg 缺省 1，rkjpegd 按需上电）：每个进程宽度都枚举激活本 MFT、解出 jpeg-testorig 且 skip=0、退出码 0、内核日志干净。
        @{ Id = 'enum.activate'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^ACTIVATE mode=enum clsid=\{830A10CD-3452-5E08-8D94-ECE6B4B9323C\} hr=0x00000000$'; Count = 1 }
        @{ Id = 'enum.decode'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^TEST decode-jpeg-testorig: PASS$'; Count = 1 }
        @{ Id = 'enum.pass'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^mjpgprobe: PASS \(tests=[1-9]\d* fail=0 skip=0\)$'; Count = 1 }
        @{ Id = 'enum.exit'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'match'; Pattern = '^exit=0$'; Count = 1 }
        @{ Id = 'enum.psnr'; From = 'enum-{arch}'; ForEach = 'arch'; Kind = 'info'; Pattern = '^INFO decode-jpeg-testorig: psnr y ' }
        @{ Id = 'enum.klog'; From = 'enum-{arch}:klog'; ForEach = 'arch'; Kind = 'klog-clean' }
      )
    }
    # decode-all：testing.md“开发板判据”第 2 步。三个进程宽度各以 -enum -image all 跑两次（客户的设备管理器与 MFT
    # 自建设备各一次）：内置的解码图逐张硬件解码并比 PSNR（不低于 40 dB 由探针判），拒绝图逐张判被拒，另有排空与
    # 帧数两项；末行 mjpgprobe: PASS 且 fail=0、skip=0，没有一项 FAIL 或 SKIP。探针退出之后按它的进程号读 MFT 日志
    # C:\rock5t\tmp\mjpgdec-<pid>.log 的 summary 一行：每张拒绝图之后探针还送一张正常图（testing.md 测试项一节），
    # 所以 decoded 等于解码图与拒绝图张数之和、dropped 等于拒绝图的张数；张数取探针自己的 TEST decode-* 与
    # TEST reject-* 行（不写死图的张数），一行 MJCOUNT 写出两边的读数与 ok。
    # 前提同模块顶层的 Preflight；不写开关、不重启 GPU 设备。
    @{
      Name    = 'decode-all'
      Minutes = 3
      Seconds = 150
      Why     = 'Not measured on the board yet. Six probe runs (three architectures, two device managers), each decoding the built-in images one by one plus the reject images, drain and counts; the single-image -enum step of default-reg takes a few seconds per architecture, the all-image run is about ten times the decode work, so about 15 to 20 s per run with the kernel log, budget 150 s.'
      Steps   = @(
        @{ Name = 'd3d11'; PerArch = $true; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp''; $out = Join-Path $env:TEMP ''mjpg-all-d3d11-{arch}.txt''; $p = Start-Process -FilePath ''{probe}\mjpgprobe.exe'' -ArgumentList ''-enum'',''-manager'',''d3d11'',''-image'',''all'' -RedirectStandardOutput $out -NoNewWindow -PassThru; $null = $p.Handle; if (-not $p.WaitForExit(240000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; $null = $p.WaitForExit(10000); ''PROBE-KILLED the probe was still running after 240 s and was stopped'' }; ''PROBE-EXIT '' + $p.ExitCode; $t = @(Get-Content -LiteralPath $out); $t; $log = ''C:\rock5t\tmp\mjpgdec-'' + $p.Id + ''.log''; $sum = if (Test-Path -LiteralPath $log) { @(Get-Content -LiteralPath $log | Where-Object { $_ -match ''summary: frames_in='' }) | Select-Object -Last 1 } else { $null }; if ($sum) { ''MFTLOG '' + $sum } else { ''MFTLOG no summary line in '' + $log }; $dec = @($t -match ''^TEST decode-\S+: '').Count; $rej = @($t -match ''^TEST reject-\S+: '').Count; $m = [regex]::Match([string]$sum, ''decoded=(\d+) dropped=(\d+)''); $md = if ($m.Success) { [int64]$m.Groups[1].Value } else { -1 }; $mr = if ($m.Success) { [int64]$m.Groups[2].Value } else { -1 }; ''MJCOUNT decode_images='' + $dec + '' reject_images='' + $rej + '' mft_decoded='' + $md + '' mft_dropped='' + $mr + '' ok='' + [int](($dec -ge 1) -and ($rej -ge 1) -and ($md -eq ($dec + $rej)) -and ($mr -eq $rej))') }
        @{ Name = 'none'; PerArch = $true; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp''; $out = Join-Path $env:TEMP ''mjpg-all-none-{arch}.txt''; $p = Start-Process -FilePath ''{probe}\mjpgprobe.exe'' -ArgumentList ''-enum'',''-manager'',''none'',''-image'',''all'' -RedirectStandardOutput $out -NoNewWindow -PassThru; $null = $p.Handle; if (-not $p.WaitForExit(240000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; $null = $p.WaitForExit(10000); ''PROBE-KILLED the probe was still running after 240 s and was stopped'' }; ''PROBE-EXIT '' + $p.ExitCode; $t = @(Get-Content -LiteralPath $out); $t; $log = ''C:\rock5t\tmp\mjpgdec-'' + $p.Id + ''.log''; $sum = if (Test-Path -LiteralPath $log) { @(Get-Content -LiteralPath $log | Where-Object { $_ -match ''summary: frames_in='' }) | Select-Object -Last 1 } else { $null }; if ($sum) { ''MFTLOG '' + $sum } else { ''MFTLOG no summary line in '' + $log }; $dec = @($t -match ''^TEST decode-\S+: '').Count; $rej = @($t -match ''^TEST reject-\S+: '').Count; $m = [regex]::Match([string]$sum, ''decoded=(\d+) dropped=(\d+)''); $md = if ($m.Success) { [int64]$m.Groups[1].Value } else { -1 }; $mr = if ($m.Success) { [int64]$m.Groups[2].Value } else { -1 }; ''MJCOUNT decode_images='' + $dec + '' reject_images='' + $rej + '' mft_decoded='' + $md + '' mft_dropped='' + $mr + '' ok='' + [int](($dec -ge 1) -and ($rej -ge 1) -and ($md -eq ($dec + $rej)) -and ($mr -eq $rej))') }
      )
      Checks  = @(
        @{ Id = '{arch}.d3d11.pass'; ForEach = 'arch'; From = 'd3d11-{arch}'; Kind = 'match'; Count = 1; Pattern = '^mjpgprobe: PASS \(tests=[1-9]\d* fail=0 skip=0\)$' }
        @{ Id = '{arch}.d3d11.items'; ForEach = 'arch'; From = 'd3d11-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+: (FAIL|SKIP) ' }
        @{ Id = '{arch}.d3d11.drain'; ForEach = 'arch'; From = 'd3d11-{arch}'; Kind = 'match'; Count = 1; Pattern = '^TEST drain: PASS$' }
        @{ Id = '{arch}.d3d11.counts'; ForEach = 'arch'; From = 'd3d11-{arch}'; Kind = 'match'; Count = 1; Pattern = '^TEST counts: PASS$' }
        @{ Id = '{arch}.d3d11.exit'; ForEach = 'arch'; From = 'd3d11-{arch}'; Kind = 'match'; Count = 1; Pattern = '^PROBE-EXIT 0$' }
        @{ Id = '{arch}.d3d11.exited'; ForEach = 'arch'; From = 'd3d11-{arch}'; Kind = 'absent'; Pattern = '^PROBE-KILLED' }
        @{ Id = '{arch}.d3d11.mftlog'; ForEach = 'arch'; From = 'd3d11-{arch}'; Kind = 'match'; Count = 1; Pattern = '^MJCOUNT .* ok=1$' }
        @{ Id = '{arch}.d3d11.psnr'; ForEach = 'arch'; From = 'd3d11-{arch}'; Kind = 'info'; Pattern = '^(INFO \S+: psnr y |MJCOUNT |MFTLOG )' }
        @{ Id = '{arch}.d3d11.klog'; ForEach = 'arch'; From = 'd3d11-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.none.pass'; ForEach = 'arch'; From = 'none-{arch}'; Kind = 'match'; Count = 1; Pattern = '^mjpgprobe: PASS \(tests=[1-9]\d* fail=0 skip=0\)$' }
        @{ Id = '{arch}.none.items'; ForEach = 'arch'; From = 'none-{arch}'; Kind = 'absent'; Pattern = '^TEST \S+: (FAIL|SKIP) ' }
        @{ Id = '{arch}.none.drain'; ForEach = 'arch'; From = 'none-{arch}'; Kind = 'match'; Count = 1; Pattern = '^TEST drain: PASS$' }
        @{ Id = '{arch}.none.counts'; ForEach = 'arch'; From = 'none-{arch}'; Kind = 'match'; Count = 1; Pattern = '^TEST counts: PASS$' }
        @{ Id = '{arch}.none.exit'; ForEach = 'arch'; From = 'none-{arch}'; Kind = 'match'; Count = 1; Pattern = '^PROBE-EXIT 0$' }
        @{ Id = '{arch}.none.exited'; ForEach = 'arch'; From = 'none-{arch}'; Kind = 'absent'; Pattern = '^PROBE-KILLED' }
        @{ Id = '{arch}.none.mftlog'; ForEach = 'arch'; From = 'none-{arch}'; Kind = 'match'; Count = 1; Pattern = '^MJCOUNT .* ok=1$' }
        @{ Id = '{arch}.none.psnr'; ForEach = 'arch'; From = 'none-{arch}'; Kind = 'info'; Pattern = '^(INFO \S+: psnr y |MJCOUNT |MFTLOG )' }
        @{ Id = '{arch}.none.klog'; ForEach = 'arch'; From = 'none-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # stream：testing.md“开发板判据”第 3～5 步，ARM64 一种进程（判据写的就是包根的 mjpgprobe.exe）。
    # 第 3 步 YUY2 与格式变化：请求 YUY2 输出解 4:2:2 的 jpeg-ticket267 得到 YUY2；解 4:2:0 的 jpeg-testorig 时 MFT
    # 换回 NV12（FORMATCHANGE 一行，尺寸前后相同）；-sizechange 先后解两张尺寸不同的图，两项 PASS 且 FORMATCHANGE
    # 一行前后尺寸不同。尺寸都取读数，不写死。
    # 第 4 步长一点的流：jpeg-ticket267 连送 600 帧（帧数就是 -frames 的参数），首尾两帧比 PSNR，排空一行 600 进 600 出，
    # 三项 PASS；MFT 日志的 summary 一行 frames_in、decoded 都是 600、dropped 为 0。
    # 第 5 步 Source Reader：客户的设备管理器与不给设备管理器各一次，各读回 30 帧（-frames 的缺省，一秒的片源）且三项
    # PASS、skip=0；系统交给解码 MFT 的输入类型（INPUTTYPE）与选中的解码器（SOURCEREADER decoder=）只记录。
    # 第三次带 -expect-ours：选中的不是本 MFT 时探针判失败，但这一项只是记下系统按排序选了谁（platform.md 的待确认
    # 风险），判据只记录它的 SOURCEREADER 一行，不判它的末行。
    # 前提同模块顶层的 Preflight；不写开关、不重启 GPU 设备。
    @{
      Name    = 'stream'
      Minutes = 3
      Seconds = 150
      Why     = 'Not measured on the board yet. Seven probe runs: three single-image decodes (a few seconds each), the 600-frame stream (about 20 s, testing.md step 4), three Source Reader runs of 30 frames (each frame 0.33 to 0.45 s on the board, about 15 s each) and the kernel logs, about 100 s; budget 150 s.'
      Steps   = @(
        @{ Name = 'yuy2-ticket'; Session = 'service'; Exe = '{probe}\mjpgprobe.exe'; Args = @('-enum', '-manager', 'd3d11', '-out', 'yuy2', '-image', 'jpeg-ticket267'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'yuy2-orig'; Session = 'service'; Exe = '{probe}\mjpgprobe.exe'; Args = @('-enum', '-manager', 'd3d11', '-out', 'yuy2', '-image', 'jpeg-testorig'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'sizechange'; Session = 'service'; Exe = '{probe}\mjpgprobe.exe'; Args = @('-enum', '-manager', 'd3d11', '-sizechange'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'long'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$null = New-Item -ItemType Directory -Force ''C:\rock5t\tmp''; $out = Join-Path $env:TEMP ''mjpg-long.txt''; $p = Start-Process -FilePath ''{probe}\mjpgprobe.exe'' -ArgumentList ''-enum'',''-manager'',''d3d11'',''-image'',''jpeg-ticket267'',''-frames'',''600'' -RedirectStandardOutput $out -NoNewWindow -PassThru; $null = $p.Handle; if (-not $p.WaitForExit(180000)) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue; $null = $p.WaitForExit(10000); ''PROBE-KILLED the probe was still running after 180 s and was stopped'' }; ''PROBE-EXIT '' + $p.ExitCode; Get-Content -LiteralPath $out; $log = ''C:\rock5t\tmp\mjpgdec-'' + $p.Id + ''.log''; $sum = if (Test-Path -LiteralPath $log) { @(Get-Content -LiteralPath $log | Where-Object { $_ -match ''summary: frames_in='' }) | Select-Object -Last 1 } else { $null }; if ($sum) { ''MFTLOG '' + $sum } else { ''MFTLOG no summary line in '' + $log }') }
        @{ Name = 'sr-d3d11'; Session = 'service'; Exe = '{probe}\mjpgprobe.exe'; Args = @('-sourcereader', '-manager', 'd3d11'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'sr-none'; Session = 'service'; Exe = '{probe}\mjpgprobe.exe'; Args = @('-sourcereader', '-manager', 'none'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'sr-ours'; Session = 'service'; Exe = '{probe}\mjpgprobe.exe'; Args = @('-sourcereader', '-manager', 'd3d11', '-expect-ours'); TimeoutSec = 120 }
      )
      Checks  = @(
        # 第 3 步
        @{ Id = 'yuy2-ticket.pass'; From = 'yuy2-ticket'; Kind = 'match'; Count = 1; Pattern = '^mjpgprobe: PASS \(tests=[1-9]\d* fail=0 skip=0\)$' }
        @{ Id = 'yuy2-ticket.decode'; From = 'yuy2-ticket'; Kind = 'match'; Count = 1; Pattern = '^TEST decode-jpeg-ticket267: PASS$' }
        @{ Id = 'yuy2-ticket.type'; From = 'yuy2-ticket'; Kind = 'match'; Pattern = '^INFO output type YUY2 [0-9]+x[0-9]+ ' }
        @{ Id = 'yuy2-ticket.exit'; From = 'yuy2-ticket'; Kind = 'match'; Count = 1; Pattern = '^exit=0$' }
        @{ Id = 'yuy2-orig.pass'; From = 'yuy2-orig'; Kind = 'match'; Count = 1; Pattern = '^mjpgprobe: PASS \(tests=[1-9]\d* fail=0 skip=0\)$' }
        @{ Id = 'yuy2-orig.back-to-nv12'; From = 'yuy2-orig'; Kind = 'match'; Count = 1; Pattern = '^FORMATCHANGE old=YUY2 ([0-9]+x[0-9]+) new=NV12 \1$' }
        @{ Id = 'yuy2-orig.exit'; From = 'yuy2-orig'; Kind = 'match'; Count = 1; Pattern = '^exit=0$' }
        @{ Id = 'sizechange.ticket'; From = 'sizechange'; Kind = 'match'; Count = 1; Pattern = '^TEST sizechange-jpeg-ticket267: PASS$' }
        @{ Id = 'sizechange.orig'; From = 'sizechange'; Kind = 'match'; Count = 1; Pattern = '^TEST sizechange-jpeg-testorig: PASS$' }
        @{ Id = 'sizechange.format'; From = 'sizechange'; Kind = 'match'; Min = 1; Pattern = '^FORMATCHANGE old=NV12 ([0-9]+x[0-9]+) new=NV12 (?!\1$)[0-9]+x[0-9]+$' }
        @{ Id = 'sizechange.pass'; From = 'sizechange'; Kind = 'match'; Count = 1; Pattern = '^mjpgprobe: PASS \(tests=[1-9]\d* fail=0 skip=0\)$' }
        @{ Id = 'yuy2-ticket.info'; From = 'yuy2-ticket'; Kind = 'info'; Pattern = '^(FORMATCHANGE |INFO output type |INFO \S+: psnr y )' }
        @{ Id = 'yuy2-orig.info'; From = 'yuy2-orig'; Kind = 'info'; Pattern = '^(FORMATCHANGE |INFO output type |INFO \S+: psnr y )' }
        @{ Id = 'sizechange.info'; From = 'sizechange'; Kind = 'info'; Pattern = '^(FORMATCHANGE |INFO output type |INFO \S+: psnr y )' }
        @{ Id = 'yuy2-ticket.klog'; From = 'yuy2-ticket:klog'; Kind = 'klog-clean' }
        @{ Id = 'yuy2-orig.klog'; From = 'yuy2-orig:klog'; Kind = 'klog-clean' }
        @{ Id = 'sizechange.klog'; From = 'sizechange:klog'; Kind = 'klog-clean' }
        # 第 4 步：帧数 600 是这一步 -frames 的参数。
        @{ Id = 'long.pass'; From = 'long'; Kind = 'match'; Count = 1; Pattern = '^mjpgprobe: PASS \(tests=3 fail=0 skip=0\)$' }
        @{ Id = 'long.sent'; From = 'long'; Kind = 'match'; Count = 1; Pattern = '^INFO decode-jpeg-ticket267: 600 frame\(s\) sent and taken, the first and the last were compared$' }
        @{ Id = 'long.decode'; From = 'long'; Kind = 'match'; Count = 1; Pattern = '^TEST decode-jpeg-ticket267: PASS$' }
        @{ Id = 'long.drain'; From = 'long'; Kind = 'match'; Count = 1; Pattern = '^TEST drain: PASS$' }
        @{ Id = 'long.counts'; From = 'long'; Kind = 'match'; Count = 1; Pattern = '^TEST counts: PASS$' }
        @{ Id = 'long.drained'; From = 'long'; Kind = 'match'; Count = 1; Pattern = '^INFO the MFT drained after 600 frame\(s\) in and 600 out$' }
        @{ Id = 'long.mftlog'; From = 'long'; Kind = 'match'; Count = 1; Pattern = '^MFTLOG .*summary: frames_in=600 decoded=600 dropped=0 ' }
        @{ Id = 'long.exit'; From = 'long'; Kind = 'match'; Count = 1; Pattern = '^PROBE-EXIT 0$' }
        @{ Id = 'long.exited'; From = 'long'; Kind = 'absent'; Pattern = '^PROBE-KILLED' }
        @{ Id = 'long.psnr'; From = 'long'; Kind = 'info'; Pattern = '^(INFO \S+: psnr y |MFTLOG )' }
        @{ Id = 'long.klog'; From = 'long:klog'; Kind = 'klog-clean' }
        # 第 5 步：30 帧是 -sourcereader 的缺省帧数。
        @{ Id = 'sr-d3d11.pass'; From = 'sr-d3d11'; Kind = 'match'; Count = 1; Pattern = '^mjpgprobe: PASS \(tests=[1-9]\d* fail=0 skip=0\)$' }
        @{ Id = 'sr-d3d11.frames'; From = 'sr-d3d11'; Kind = 'match'; Count = 1; Pattern = '^SOURCEREADER decoder=.* frames=30$' }
        @{ Id = 'sr-d3d11.item'; From = 'sr-d3d11'; Kind = 'match'; Count = 1; Pattern = '^TEST sourcereader-frames: PASS$' }
        @{ Id = 'sr-d3d11.exit'; From = 'sr-d3d11'; Kind = 'match'; Count = 1; Pattern = '^exit=0$' }
        @{ Id = 'sr-none.pass'; From = 'sr-none'; Kind = 'match'; Count = 1; Pattern = '^mjpgprobe: PASS \(tests=[1-9]\d* fail=0 skip=0\)$' }
        @{ Id = 'sr-none.frames'; From = 'sr-none'; Kind = 'match'; Count = 1; Pattern = '^SOURCEREADER decoder=.* frames=30$' }
        @{ Id = 'sr-none.item'; From = 'sr-none'; Kind = 'match'; Count = 1; Pattern = '^TEST sourcereader-frames: PASS$' }
        @{ Id = 'sr-none.exit'; From = 'sr-none'; Kind = 'match'; Count = 1; Pattern = '^exit=0$' }
        @{ Id = 'sr-d3d11.readings'; From = 'sr-d3d11'; Kind = 'info'; Pattern = '^(INPUTTYPE |SOURCEREADER |INFO \S+: psnr y )' }
        @{ Id = 'sr-none.readings'; From = 'sr-none'; Kind = 'info'; Pattern = '^(INPUTTYPE |SOURCEREADER |INFO \S+: psnr y )' }
        @{ Id = 'sr-ours.decoder'; From = 'sr-ours'; Kind = 'info'; Pattern = '^(SOURCEREADER |TEST |mjpgprobe: )' }
        @{ Id = 'sr-d3d11.klog'; From = 'sr-d3d11:klog'; Kind = 'klog-clean' }
        @{ Id = 'sr-none.klog'; From = 'sr-none:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
