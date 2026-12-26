# 一致性码流测试的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据：解析修复（parse-fix 切片）”一节，argon-smoke 切片写在“开发板短判据（Argon）”一节，
# legacy-smoke 切片写在“开发板短判据（旧格式与 JPEG）”一节，rerun 切片写在“开发板短判据（Argon）”一节。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-TEST-CONF'
  Title   = 'Conformance streams on the board: the HEVC DPB/POC and VP9 WebM multi-cluster fixes with their regressions, the AV1 Argon short list, and the MPEG-1/2, MPEG-4 Part 2, VP8 and JPEG short list, against whole-stream and per-frame MD5 or the reference frames'
  Minutes = 30
  # 探针离屏解码、比 MD5，屏幕上不绘制任何内容。
  Visible = 'none'
  # 探针源码、码流包的板上运行脚本、打包脚本与码流表。改动它们时本切片要重跑。
  Paths   = @('mesa/tests/vdecprobe/', 'tools/board/vconf-md5.ps1', 'tools/board/vconf-pack.py', 'tools/board/vconf-parse-fix.txt', 'tools/vconf/')
  Slices  = @(
    # 码流包由电脑上的 tools\board\vconf-pack.py 按码流表 tools\board\vconf-parse-fix.txt 生成，写到
    # mesa\tests\out\vconf\vconf-parse-fix.zip（上板前在电脑上运行一次）。stage 一步把它展开到
    # C:\rock5t\tmp\vconf-parse-fix\，打印各文件的 SHA-256 与包里的清单。
    # 其后四步各用 vconf-md5.ps1 跑一组：驱动包根目录的 ARM64 vdecprobe.exe 逐份 -<格式> -file <码流>，有逐帧清单时
    # 加 -md5，有整段摘要时加 -md5all；探针判 pass 之后再核输出帧数等于码流表的期望帧数。门槛是上游随码流发布的
    # 逐帧 MD5 与 fluster 套件定义的整段摘要，没有估算的门槛。
    # hevc 一组：DPB 与 POC 修复覆盖的四段（16 种 NAL 类型与 BLA、时间层的子层非参考图、两个 VPS、prevTid0Pic）。
    # vp9 一组：WebM 多簇拆包修复覆盖的五段（6 个簇的分辨率交替、超帧含隐藏帧、帧并行、400 帧的 SVC）。
    # regress 两组：共用同一条 HEVC 的 DPB 与 WebM 拆包、此前已通过的四段（WPP、CRA 与 EOS、单簇 WebM、IVF）。
    # fail 是解码问题的发现：CONF 行的 first_bad 与原因用来分清寄存器库与硬件（testing.md 同一节的判读）。
    # 用时（Seconds）：驱动包 30.0.1208.50 上整片 1016.8 秒（开发板实测），取 1100。
    @{
      Name     = 'parse-fix'
      Minutes  = 20
      Seconds  = 1100
      Why      = 'conformance: the HEVC DPB/POC and VP9 WebM multi-cluster fix segments with their regressions, decoded by vdecprobe -file at about 1 s per frame (the 400-frame SVC segment alone about 400 s); board run 1016.8 s'
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vconf/vconf-parse-fix.zip'; Make = 'python -I tools/board/vconf-pack.py --list tools/board/vconf-parse-fix.txt --out mesa/tests/out/vconf/vconf-parse-fix.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-parse-fix.zip''; $d = ''C:\rock5t\tmp\vconf-parse-fix''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'hevc'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-parse-fix\vconf-md5.ps1', '-Probe', '{pkg}\vdecprobe.exe', '-Dir', 'C:\rock5t\tmp\vconf-parse-fix\hevc', '-Codec', 'hevc', '-Tag', 'VCONF-HEVC', '-TimeoutSec', '180') }
        @{ Name = 'vp9'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1800; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-parse-fix\vconf-md5.ps1', '-Probe', '{pkg}\vdecprobe.exe', '-Dir', 'C:\rock5t\tmp\vconf-parse-fix\vp9', '-Codec', 'vp9', '-Tag', 'VCONF-VP9', '-TimeoutSec', '900') }
        @{ Name = 'regress-hevc'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-parse-fix\vconf-md5.ps1', '-Probe', '{pkg}\vdecprobe.exe', '-Dir', 'C:\rock5t\tmp\vconf-parse-fix\regress-hevc', '-Codec', 'hevc', '-Tag', 'VCONF-REGRESS-HEVC', '-TimeoutSec', '300') }
        @{ Name = 'regress-vp9'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-parse-fix\vconf-md5.ps1', '-Probe', '{pkg}\vdecprobe.exe', '-Dir', 'C:\rock5t\tmp\vconf-parse-fix\regress-vp9', '-Codec', 'vp9', '-Tag', 'VCONF-REGRESS-VP9', '-TimeoutSec', '180') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'hevc'; From = 'hevc'; Kind = 'match'; Pattern = '^VCONF-HEVC streams=4 pass=4 fail=0$' }
        @{ Id = 'hevc.conf'; From = 'hevc'; Kind = 'info'; Pattern = '^CONF ' }
        @{ Id = 'hevc.klog'; From = 'hevc:klog'; Kind = 'klog-clean' }
        @{ Id = 'vp9'; From = 'vp9'; Kind = 'match'; Pattern = '^VCONF-VP9 streams=5 pass=5 fail=0$' }
        @{ Id = 'vp9.conf'; From = 'vp9'; Kind = 'info'; Pattern = '^CONF ' }
        @{ Id = 'vp9.klog'; From = 'vp9:klog'; Kind = 'klog-clean' }
        @{ Id = 'regress-hevc'; From = 'regress-hevc'; Kind = 'match'; Pattern = '^VCONF-REGRESS-HEVC streams=2 pass=2 fail=0$' }
        @{ Id = 'regress-hevc.klog'; From = 'regress-hevc:klog'; Kind = 'klog-clean' }
        @{ Id = 'regress-vp9'; From = 'regress-vp9'; Kind = 'match'; Pattern = '^VCONF-REGRESS-VP9 streams=2 pass=2 fail=0$' }
        @{ Id = 'regress-vp9.klog'; From = 'regress-vp9:klog'; Kind = 'klog-clean' }
      )
    }
    # argon-smoke：testing.md"开发板短判据（Argon）"一节的十五段（十一段 Argon、四段 libaom 向量），名单
    # tools\vconf\vconf-smoke-argon.txt。上传件 vconf\vconf-smoke-argon.zip 在电脑上生成（上板前运行一次，命令见同一节）：
    # tools\vconf\zip-vconf-suite.py 把 new-vconf-suite.ps1 -PackTo 的套件目录放进 suite\，包根另放 run-vconf.ps1、
    # compare-vconf.ps1、vconf-expect.txt 与 manifest.txt。stage 一步把它展开到 C:\rock5t\tmp\vconf-smoke-argon\（先删旧目录，所以每次 ran=15）。
    # run 一步用驱动包根目录的 ARM64 vdecprobe.exe 按 suite.tsv 逐段解码，-md5all 给上游套件定义的整段摘要：
    #   五段 pass、八段 fail、两段 unsupported（单色序列与帧宽 22，都在序列头或库的尺寸检查处拒绝，不提交作业）。
    #   八段 fail 是 VDPU981 解 AV1 时与规范不同的硬件行为（testing.md 同一节的"已知偏差"），在预期清单
    #   tools\vconf\vconf-expect.txt 里登记为 fail；deviation 表逐段要求帧数与整段摘要都与开发板上的记录相同，
    #   摘要一变（变好或变坏）即判失败，重新判读之后再改表。
    # compare 一步先逐行打印 results.tsv，再按包根的预期清单比对，末行 OK 即没有意外结论。
    # frames 一步只取读数不判：把 run\logs\<套件>\<段名>.txt 里每个输出帧的"diag: output frame <n> <宽>x<高> planes md5
    #   y=… u=… v=…"与"conf:"行加前缀"FRAME <套件>/<段名>"打印出来。results.tsv 只有整段 MD5，逐帧与分平面的摘要
    #   只在这些日志里，留在开发板上取不回；整段不符时靠它在电脑上与参考帧逐平面比对，找首个不符的帧与平面。
    # lib 一步核包里的 vdecprobe.exe 编进的寄存器库是否按 MPP 写颗粒从亮度缩放的乘数：-scan -regs 只走分帧与
    #   寄存器库、不建设备，test8625 第 0 帧（chroma_scaling_from_luma = 1）的寄存器 0x070 要写 0x00008000（色度
    #   乘数 0、亮度乘数 64、偏移 0，与 MPP 相同）；写 0x00000000 的是更早的库。探针把寄存器库编进自身，出包时
    #   只按切片列出的程序判要不要重编；这一步把 vdecprobe 列为本切片取自包的程序，探针过旧时直接判 FAIL，
    #   不必从整段 MD5 倒推。
    # 全部离屏解码，屏幕上不绘制任何内容。AV1 在视频节点 2 上按需上电解码，驱动与 INF 缺省均为开（Parameters\VideoAv1
    # 没写或为 1 即启用，写成 0 才关闭）：本切片不写开关、不重启 GPU 设备，前提由切片的 Preflight 读 gpudiag video units
    # 与 Parameters\VideoAv1 核对（写成 0、节点未报或单元不可用时判 INVALID）。用时：一段的超时取运行脚本缺省的 300 秒；
    # 驱动包 30.0.1208.221 上 run 一步约 238 秒，其中 test24115 一段 228.0 秒、其余十四段各 0.1～1.1 秒（开发板实测）；
    # 删去原先包含在 300 秒内的两次重启 GPU 设备之后，连同 stage、lib、compare、frames 与内核日志，Seconds 取 270。
    @{
      Name      = 'argon-smoke'
      Minutes   = 5
      Seconds   = 270
      Why       = 'fifteen Argon segments decoded once (five pass, eight known hardware deviations judged by their recorded whole-stream digests, two unsupported) from the default state with no switch or GPU device restart (VideoAv1 is on by default, checked by Preflight); the run step took about 238 s on the board, plus staging, lib, compare, frames and kernel log'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              '''UNIT VDPU981='' + (Read-Unit $lines 1 ''VDPU981'');',
              '''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'units.nodes'; From = 'units'; Kind = 'match'; Pattern = '^\s*table\s+([2-9]|[1-9][0-9]+) video node\(s\),' }
          @{ Id = 'unit.av1.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU981=' }
          @{ Id = 'unit.av1.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU981=(?!ok \()' }
          @{ Id = 'av1.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
          @{ Id = 'av1.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
        )
      }
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vconf/vconf-smoke-argon.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/vconf/vconf-smoke-argon.txt -PackTo tmp/vconf/vconf-smoke-argon, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-smoke-argon --out mesa/tests/out/vconf/vconf-smoke-argon.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-smoke-argon.zip''; $d = ''C:\rock5t\tmp\vconf-smoke-argon''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'lib'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; TimeoutSec = 60
          Args = @('-scan', '-av1', '-file', 'C:\rock5t\tmp\vconf-smoke-argon\suite\streams\AV1-ARGON-PROFILE0-CORE-ANNEX-B\test8625.obu', '-obu', 'annexb', '-regs') }
        @{ Name = 'run'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1500; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-smoke-argon\run-vconf.ps1', '-Mode', 'decode', '-Exe', '{pkg}\vdecprobe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-smoke-argon\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-smoke-argon\run') }
        @{ Name = 'compare'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$r = ''C:\rock5t\tmp\vconf-smoke-argon\run\results.tsv''; if (-not (Test-Path -LiteralPath $r)) { ''COMPARE FAIL no '' + $r; exit 2 }; Get-Content -LiteralPath $r | ForEach-Object { ''ROW '' + $_ }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''C:\rock5t\tmp\vconf-smoke-argon\compare-vconf.ps1'' -Results $r; exit $LASTEXITCODE') }
        @{ Name = 'frames'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$l = ''C:\rock5t\tmp\vconf-smoke-argon\run\logs''; if (-not (Test-Path -LiteralPath $l)) { ''FRAMES FAIL no '' + $l; exit 2 }; $n = 0; Get-ChildItem -LiteralPath $l -Recurse -File -Filter ''*.txt'' | Sort-Object FullName | ForEach-Object { $s = $_.Directory.Name + ''/'' + $_.BaseName; Select-String -LiteralPath $_.FullName -SimpleMatch -Pattern '': diag: output frame '', '': conf: '' | ForEach-Object { $n++; ''FRAME '' + $s + '' '' + $_.Line.Trim() } }; ''FRAMES DONE '' + $n + '' line(s)''') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Extract  = @(
        # 已知硬件偏差的八段：<套件> <段名> <frames 列> <开发板整段 MD5>。驱动包 30.0.1207.1233、30.0.1207.1630、
        # 30.0.1208.135 与 30.0.1208.221 上四次读数逐字相同（开发板实测）。
        @{ Name = 'deviation'; Pattern = '^(?<suite>\S+) (?<name>\S+) (?<frames>\S+) (?<md5>[0-9a-f]{32})$'
          Rows = @(
            'AV1-ARGON-PROFILE0-CORE-ANNEX-B test7573 5/- e7eb1516d513024a99ce2894d42067d2'
            'AV1-ARGON-PROFILE0-CORE-ANNEX-B test2759_3214 13/- eca639cae4bea2858d9a389f825a11ec'
            'AV1-ARGON-PROFILE0-CORE-ANNEX-B test9228 10/- 348d3531329fa6760c6610baab116c0e'
            'AV1-ARGON-PROFILE0-CORE-ANNEX-B test1056 7/- 473b5508eb3497addb42868d14cac5d8'
            'AV1-ARGON-PROFILE0-CORE-ANNEX-B test10803 4/- 7eb4267570078d9eb9d778f17139f656'
            'AV1-ARGON-PROFILE0-CORE-ANNEX-B test8625 7/- 06cf073db5ef3375f6fc6c8a60677df2'
            'AV1-ARGON-PROFILE0-NON-ANNEX-B test33 8/- 56e82a58123d6269db1e0fa99e3bafd1'
            'AV1-ARGON-PROFILE0-STRESS-ANNEX-B test24115 30/- 2465b2545fad5334771d124dc7376e1c'
          ) }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'lib'; From = 'lib'; Kind = 'match'; Pattern = '^DUMP test8625 frame 0: entry [0-9]+ reg=0x070 flags=0x0000 value=0x00008000$' }
        @{ Id = 'lib.scan'; From = 'lib'; Kind = 'match'; Pattern = '^CONF-SCAN test8625 codec=av1 result=ok ' }
        @{ Id = 'run'; From = 'run'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran=15 skipped=0 total=15 pass=5 fail=8 unsupported=2 parser=0 other=0' }
        @{ Id = 'run.klog'; From = 'run:klog'; Kind = 'klog-clean' }
        @{ Id = 'compare'; From = 'compare'; Kind = 'match'; Pattern = '^COMPARE-VCONF: OK \(no unexpected results\)' }
        @{ Id = 'compare.rows'; From = 'compare'; Kind = 'info'; Pattern = '^ROW ' }
        # 已知偏差八段：仍是 fail，帧数与整段摘要与 deviation 表相同；摘要变了即不判通过。
        @{ Id = 'deviation.{name}'; From = 'compare'; Kind = 'match'; ForEach = 'deviation'; Pattern = '^ROW {suite}\s+{name}\s+decode\s+fail\s+{frames}\s+-\s+{md5}/' }
        @{ Id = 'frames'; From = 'frames'; Kind = 'info'; Pattern = '^FRAME ' }
      )
    }
    # legacy-smoke：testing.md"开发板短判据（旧格式与 JPEG）"一节的十九段（MPEG-1/2 六段、MPEG-4 Part 2 四段、VP8 四段、
    # JPEG 五段），名单 tools\vconf\vconf-smoke-legacy.txt。同一节原先的手工步骤（改开关并重启 GPU 设备、拷套件包、基线
    # 五组、十九段逐段运行、比对、查日志）逐项写成下面的步骤与判据。上传件 vconf\vconf-smoke-legacy.zip 在电脑上生成
    # （上板前运行一次，命令见同一节），
    # 包的组织与 argon-smoke 相同；stage 一步把它展开到 C:\rock5t\tmp\vconf-smoke-legacy\（先删旧目录，所以每次 ran=19）。
    # 开关：VDPU121（MPEG-1/2、MPEG-4 Part 2、VP8）与 rkjpegd 现已按驱动与 INF 缺省启用（Parameters\VideoLegacy、
    #   VideoJpeg 没写或为 1 时报出节点、第一次用到时按需上电；写成 0 才关闭），因此本切片不写开关、不重启 GPU 设备。
    #   前提由切片的 Preflight 读 gpudiag video units 与 Parameters\VideoLegacy、VideoJpeg 核对（写成 0、节点未报或
    #   单元不可用时判 INVALID）。
    # state-before 与 state-after 各运行一次 gpudiag state：单元有节点时 video_jobs_inflight 一行写
    #   "vdpu121 node <n> max <m>"、"rkjpegd node <n> max <m>"，m 是启动设备以来在途作业数的最大值。前一次核两个单元都有
    #   节点（开关已生效），后一次核两个单元的 m 不为 0（作业确实经过这两个节点）。
    # base-* 五步核内置向量的基线不变：-mpeg2、-mpeg1、-mpeg4、-vp8、-jpeg -jpegreject 各运行一次。已有的记录是
    #   docs\video\testing\vdecprobe\testing.md 第 95～101 行（每组一条上板读数），总包换过之后条数可能不同，
    #   以当前总包上的读数为准，所以判据不写死条数，只要 fail=0、exit=0、pass 不为 0；条数随 PASS 原文记下，与记录对照。
    #   没有节点时探针把整组记 SKIP，RESULT 仍是 fail=0，所以每组另核开头的节点行。
    # run 一步用驱动包根目录的 ARM64 vdecprobe.exe 按 suite.tsv 逐段解码。期望末行由电脑扫描的十九段结论算出（testing.md
    #   同一节的表：十三段 ok、六段 unsupported，六段同时登记在预期清单 tools\vconf\vconf-expect.txt）：
    #   RUN-VCONF: DONE mode=decode ran=19 skipped=0 total=19 pass=13 fail=0 unsupported=6 parser=0 other=0
    #   vcon_ge_1_asp_l4 的参照已从 FFmpeg 换成 14496-5 的参考软件（vconf-sources.psd1 的 YuvRef，testing.md 同一节的
    #   「场 direct 的参照」）：开发板与参考软件在输出帧 1 的 52 个超差块上逐块相同、整段对 FFmpeg 只差 3 块（2899 对
    #   2902），所以这一段按 pass 期望；开发板实测已是 pass（41/41，见下面的 asp-l4.pass）。run 一行目前仍同时接收
    #   pass 12 或 13、fail 0 或 1。
    # compare 一步先逐行打印 results.tsv，再按包根的预期清单比对；六段 unsupported 在清单里记 known，末行 OK。
    # legacy 一步只读数（判据 info）：打印各段日志里 MPEG 两类的 "legacy:" 行，即段末合计与第一张超差帧的超差块清单
    #   （"bad blocks of output frame <n> (<块数>): <平面><块列>,<块行>:<样本和之差> …"），电脑上对照参照解码器的宏块类型。
    # 逐段判据按下面两张表：decoded 的十二段要 pass，frames 等于表里的期望（出处 ffref-list.tsv 与 vp8-expect.tsv，见
    #   testing.md 同一节的表）；refused 的六段要 unsupported，原因含表里的字段与取值。除 att 外原因与电脑扫描相同（建段
    #   时报出）；att 在解码方式下由布局核对报出（conformance\design.md 的"结果分类"）。
    # 日志：五组基线与 run 的内核日志没有 E 级的行、页错误与超时恢复（klog-clean），也没有视频单元的复位行
    #   "engine reset ("（W 级，klog-clean 不认）。两个单元的 fail、timeout 计数不增：gpudiag 的 video_jobs 一行只是
    #   vdec0 的计数，不打印 VDPU121 与 rkjpegd 的 fail、timeout；探针在每个作业前后经 0xE08 读这两个单元的计数
    #   （VpuStateOk、VlkStateVerdict），不变才判这一帧通过，已含在各组与各段的结论里。
    # 画面：全部离屏解码，不写开关、不重启 GPU 设备，屏幕上不绘制任何内容。
    # 用时（Seconds）：驱动包 30.0.1208.135 与 30.0.1208.221 上整片（切片步骤自身，不含组开关重启）实测 105.8 秒与
    #   109.5 秒，其中 vcon_ge_1_asp_l4 的 41 个 VOP 约 52 秒；Seconds 保持 120。各步 TimeoutSec 仍按建切片时的估计
    #   （作业每个 1.5 秒、1920×1088 的 VOP 每个 4.1 秒、一份内核日志约 10 秒）的 1.5 倍、不少于 120 秒（gpudiag 两步
    #   60 秒），没有收紧。
    @{
      Name      = 'legacy-smoke'
      Minutes   = 5
      Seconds   = 120
      Why       = 'the explicit-file paths for MPEG-1/2, MPEG-4 Part 2, VP8 and JPEG on the board (docs/video/testing/conformance/testing.md, the short board criteria for the legacy formats and JPEG) from the default state with no switch or GPU device restart (VideoLegacy and VideoJpeg are on by default, checked by Preflight). Budget: board runs of 105.8 s and 109.5 s (five baseline groups and 19 file segments; vcon_ge_1_asp_l4 alone about 52 s)'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'units'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
              'function Read-Unit($ls, $idx, $name) { $ln = ($ls | Where-Object { $_ -match (''^\s*'' + $idx + '' '' + [regex]::Escape($name) + ''\s+'') } | Select-Object -First 1); if ($null -eq $ln) { return ''missing'' }; if ($ln -match '',\s*broken\b'') { return ''broken ('' + $ln.Trim() + '')'' }; if ($ln -match '',\s*switch off\b'') { return ''switch-off ('' + $ln.Trim() + '')'' }; return ''ok ('' + $ln.Trim() + '')'' };',
              '$p = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'';',
              'function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $item = Get-Item -LiteralPath $k -ErrorAction SilentlyContinue; if ($null -eq $item) { return ''nokey'' }; $v = $item.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return ''absent'' }; if ($item.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return ''notdword'' }; return [string]$v };',
              '''UNIT VDPU121='' + (Read-Unit $lines 5 ''VDPU121'');',
              '''UNIT RKJPEGD='' + (Read-Unit $lines 6 ''RKJPEGD'');',
              '''SWITCH VideoLegacy='' + (Read-Sw $p ''VideoLegacy'');',
              '''SWITCH VideoJpeg='' + (Read-Sw $p ''VideoJpeg'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'units.ok'; From = 'units'; Kind = 'match'; Pattern = '^video units: OK$' }
          @{ Id = 'units.nodes'; From = 'units'; Kind = 'match'; Pattern = '^\s*table\s+([2-9]|[1-9][0-9]+) video node\(s\),' }
          @{ Id = 'unit.v121.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT VDPU121=' }
          @{ Id = 'unit.v121.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT VDPU121=(?!ok \()' }
          @{ Id = 'unit.jpgd.read'; From = 'units'; Kind = 'match'; Pattern = '^UNIT RKJPEGD=' }
          @{ Id = 'unit.jpgd.ok'; From = 'units'; Kind = 'absent'; Pattern = '^UNIT RKJPEGD=(?!ok \()' }
          @{ Id = 'legacy.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoLegacy=' }
          @{ Id = 'legacy.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoLegacy=(?!(absent|1)$)' }
          @{ Id = 'jpeg.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoJpeg=' }
          @{ Id = 'jpeg.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoJpeg=(?!(absent|1)$)' }
        )
      }
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vconf/vconf-smoke-legacy.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/vconf/vconf-smoke-legacy.txt -PackTo tmp/vconf/vconf-smoke-legacy, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-smoke-legacy --out mesa/tests/out/vconf/vconf-smoke-legacy.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-smoke-legacy.zip''; $d = ''C:\rock5t\tmp\vconf-smoke-legacy''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'state-before'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'state') }
        @{ Name = 'base-mpeg2'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-mpeg2'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'base-mpeg1'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-mpeg1'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'base-mpeg4'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-mpeg4'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'base-vp8'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-vp8'); TimeoutSec = 420; KernelLog = $true }
        @{ Name = 'base-jpeg'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-jpeg', '-jpegreject'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'run'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 840; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-smoke-legacy\run-vconf.ps1', '-Mode', 'decode', '-Exe', '{pkg}\vdecprobe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-smoke-legacy\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-smoke-legacy\run') }
        @{ Name = 'compare'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$r = ''C:\rock5t\tmp\vconf-smoke-legacy\run\results.tsv''; if (-not (Test-Path -LiteralPath $r)) { ''COMPARE FAIL no '' + $r; exit 2 }; Get-Content -LiteralPath $r | ForEach-Object { ''ROW '' + $_ }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''C:\rock5t\tmp\vconf-smoke-legacy\compare-vconf.ps1'' -Results $r; exit $LASTEXITCODE') }
        @{ Name = 'legacy'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$l = ''C:\rock5t\tmp\vconf-smoke-legacy\run\logs''; if (-not (Test-Path -LiteralPath $l)) { ''LEGACY FAIL no '' + $l; exit 2 }; $n = 0; Get-ChildItem -LiteralPath $l -Recurse -File -Filter ''*.txt'' | Sort-Object FullName | ForEach-Object { $s = $_.Directory.Name + ''/'' + $_.BaseName; Select-String -LiteralPath $_.FullName -SimpleMatch -Pattern '': legacy: '' | ForEach-Object { $n++; ''LEGACY '' + $s + '' '' + $_.Line.Trim() } }; ''LEGACY DONE '' + $n + '' line(s)''') }
        @{ Name = 'state-after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'state') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Extract  = @(
        # 期望 pass 的十二段：<套件> <段名> <frames 列>，出处见上。
        @{ Name = 'decoded'; Pattern = '^(?<suite>\S+) (?<name>\S+) (?<frames>\S+)$'
          Rows = @(
            'MPEG2_VIDEO-MAIN tcela-6 4/4'
            'MPEG2_VIDEO-MAIN sony-ct3 7/7'
            'MPEG2_VIDEO-MAIN tcela-8 4/4'
            'MPEG2_VIDEO-MAIN MEI 4/4'
            'MPEG4_VIDEO-AdvancedSimpleProfile a1ge12_asp_L1 101/101'
            'VP8-TEST-VECTORS vp80-00-comprehensive-001 29/29'
            'VP8-TEST-VECTORS vp80-00-comprehensive-018 28/28'
            'VP8-TEST-VECTORS vp80-00-comprehensive-006 48/48'
            'VP8-TEST-VECTORS vp80-05-sharpness-1443 8/8'
            'JPEG-LOCAL ticket267 1/1'
            'JPEG-LOCAL pixel-1280x720-yuv444 1/1'
            'JPEG-LOCAL truncated_exif_dpi 1/1'
          ) }
        # 期望 unsupported 的六段：<套件> <段名> <原因里应有的字段与取值>。除 att 外取自预期清单
        # tools\vconf\vconf-expect.txt 的原因（电脑扫描）；att 取解码方式的布局核对一句。
        @{ Name = 'refused'; Pattern = '^(?<suite>\S+) (?<name>\S+) (?<field>.+)$'
          Rows = @(
            'MPEG2_VIDEO-MAIN tcela-18 picture_coding_type=4'
            'MPEG2_VIDEO-MAIN att vcodec_vdpu121_layout refused 32x32'
            'MPEG4_VIDEO-AdvancedSimpleProfile vcon-asp5L0 sprite_enable=2'
            'MPEG4_VIDEO-SimpleProfile ti_vga data_partitioned=1'
            'JPEG-T83 A1 num_components = 4'
            'JPEG-LOCAL black-6000x6000 width = 6000'
          ) }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'units.v121'; From = 'state-before'; Kind = 'match'; Pattern = 'vdpu121 node [1-9][0-9]* max ' }
        @{ Id = 'units.jpgd'; From = 'state-before'; Kind = 'match'; Pattern = 'rkjpegd node [1-9][0-9]* max ' }
        # vdecprobe 的 RESULT 行不带 skip= 一项，probe-result 读不了，按原文匹配（同 VID-REG-LEGCY:direct）。
        @{ Id = 'mpeg2.result'; From = 'base-mpeg2'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'mpeg2.node'; From = 'base-mpeg2'; Kind = 'match'; Pattern = 'VDPU121 node [0-9]+ context ' }
        @{ Id = 'mpeg2.klog'; From = 'base-mpeg2:klog'; Kind = 'klog-clean' }
        @{ Id = 'mpeg2.reset'; From = 'base-mpeg2:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'mpeg1.result'; From = 'base-mpeg1'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'mpeg1.node'; From = 'base-mpeg1'; Kind = 'match'; Pattern = 'VDPU121 node [0-9]+ context ' }
        @{ Id = 'mpeg1.klog'; From = 'base-mpeg1:klog'; Kind = 'klog-clean' }
        @{ Id = 'mpeg1.reset'; From = 'base-mpeg1:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'mpeg4.result'; From = 'base-mpeg4'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'mpeg4.node'; From = 'base-mpeg4'; Kind = 'match'; Pattern = 'VDPU121 node [0-9]+ context ' }
        @{ Id = 'mpeg4.klog'; From = 'base-mpeg4:klog'; Kind = 'klog-clean' }
        @{ Id = 'mpeg4.reset'; From = 'base-mpeg4:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'vp8.result'; From = 'base-vp8'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'vp8.node'; From = 'base-vp8'; Kind = 'match'; Pattern = 'VDPU121: node [0-9]+ context ' }
        @{ Id = 'vp8.klog'; From = 'base-vp8:klog'; Kind = 'klog-clean' }
        @{ Id = 'vp8.reset'; From = 'base-vp8:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'jpeg.result'; From = 'base-jpeg'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'jpeg.node'; From = 'base-jpeg'; Kind = 'match'; Pattern = 'RKJPEGD: node [0-9]+ context ' }
        @{ Id = 'jpeg.klog'; From = 'base-jpeg:klog'; Kind = 'klog-clean' }
        @{ Id = 'jpeg.reset'; From = 'base-jpeg:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        # run 一行仍同时接收 pass=13 fail=0 与 pass=12 fail=1（见上面的注释）；这一段是否全部解出、逐帧比对是否通过由下面的 asp-l4.pass 判
        @{ Id = 'run'; From = 'run'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran=19 skipped=0 total=19 pass=1[23] fail=[01] unsupported=6 parser=0 other=0' }
        @{ Id = 'run.klog'; From = 'run:klog'; Kind = 'klog-clean' }
        @{ Id = 'run.reset'; From = 'run:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'compare'; From = 'compare'; Kind = 'match'; Pattern = '^COMPARE-VCONF: OK \(no unexpected results\)' }
        @{ Id = 'decoded.{name}'; From = 'compare'; Kind = 'match'; ForEach = 'decoded'; Pattern = '^ROW {suite}\s+{name}\s+decode\s+pass\s+{frames}\s' }
        @{ Id = 'refused.{name}'; From = 'compare'; Kind = 'match'; ForEach = 'refused'; Pattern = '^ROW {suite}\s+{name}\s+decode\s+unsupported\s.*{field}' }
        # vcon_ge_1_asp_l4 按 14496-5 参考软件的参照判：41 个 VOP 全部解出且判 pass（包
        #   30.26.1215.1630：最大每样本差 2，超差块 0 / 1003680）。
        @{ Id = 'asp-l4.pass'; From = 'compare'; Kind = 'match'; Pattern = '^ROW MPEG4_VIDEO-AdvancedSimpleProfile\s+vcon_ge_1_asp_l4\s+decode\s+pass\s+41/41\s' }
        @{ Id = 'jobs.v121'; From = 'state-after'; Kind = 'match'; Pattern = 'vdpu121 node [1-9][0-9]* max [1-9]' }
        @{ Id = 'jobs.jpgd'; From = 'state-after'; Kind = 'match'; Pattern = 'rkjpegd node [1-9][0-9]* max [1-9]' }
        @{ Id = 'state'; From = 'state-after'; Kind = 'info'; Pattern = '^\s*video_jobs' }
        @{ Id = 'legacy'; From = 'legacy'; Kind = 'info'; Pattern = '^LEGACY ' }
      )
    }
    # d3d11-smoke：testing.md"开发板短判据（D3D11 后端）"一节。两个套件包（tools\vconf\vconf-smoke.txt 的十二段与
    # tools\vconf\vconf-smoke-via.txt 的八段）各以直通方式（decode）与经 D3D11 视频接口（d3d11，vdecprobe -via d3d11）
    # 运行一遍，逐段比 result、frames、md5 三列（conformance\design.md 的"直通方式与后端方式的对照"）。上传件
    # vconf\vconf-smoke.zip 与 vconf\vconf-via.zip 在电脑上生成（上板前运行一次，命令见各 stage 的 Make），包的组织与
    # argon-smoke 相同；两个 stage 各展开到自己的目录（先删旧目录，所以每次 ran 等于段数）。
    # base-* 两步核 D3D11 各组不变：-d3d11dec 与 -d3d11caps 各运行一次，总包换过之后条数可能不同，判据只要 fail=0、
    #   exit=0、pass 不为 0（条数随 PASS 原文记下）。
    # 四个 run：smoke 十二段里 PICSIZE_B_Bossen_1（宽 8440）与 av1-1-b10-24-monochrome 是 unsupported，其余十段 pass；
    #   via 八段两种方式都是 pass。两份 d3d11 结果各过一遍比对（同一份预期清单），末行 OK。
    # pair 一步逐段比同一个包的 decode 与 d3d11 两份 results.tsv：decode 一方 pass 的段要 result、frames、md5 三列都
    #   相同，decode 一方不是 pass 的段只要 result 相同（conformance\design.md 的对照表：接口只给 hr，原因与摘要栏可以
    #   不同，例如 PICSIZE_B_Bossen_1 两边都是 unsupported、没有输出帧，直通方式的摘要栏写空串的 MD5，后端写 -）；
    #   相同记 same，否则记 diff 并写两边的读数与 d3d11 一方的原因；二十段都 same 才通过。decode 一方 pass 而 d3d11
    #   一方 fail 或 error 是经 D3D11 解码的问题（VID-D11V），不是运行脚本或帧循环的缺陷。
    # 全部离屏解码，屏幕上不绘制任何内容。vdec0 与 AV1（Parameters\VideoEnable、VideoAv1）以及适配器软件键的
    #   VideoDecodeH264、VideoDecodeHevc 已由测试板装包时补写 1：本切片不写开关、不重启 GPU 设备，前提由切片的
    #   Preflight 读 gpudiag video units 与这四项开关核对（有任一项关闭、节点未报或单元不可用时判 INVALID）。
    #   用时：驱动包 30.0.1208.413 上整片（切片步骤自身，不含组开关重启）实测 93.6 秒，Seconds 保持 120；
    #   各步 TimeoutSec 仍按建切片时的估计（二十段约 330 帧、各解两遍，每帧约 1 秒）的 1.5 倍，没有收紧。
    @{
      Name      = 'd3d11-smoke'
      Minutes   = 3
      Seconds   = 120
      Why       = 'twenty conformance segments decoded through the direct path and through the D3D11 video decoder (vdecprobe -via d3d11) and compared segment by segment, plus the -d3d11dec and -d3d11caps baselines, from the default state with no switch or GPU device restart (VideoEnable, VideoAv1, VideoDecodeH264 and VideoDecodeHevc are on by default, checked by Preflight); board run 93.6 s'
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
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'');',
              '''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'');',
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
          @{ Id = 'vdec.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'av1.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
          @{ Id = 'av1.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
          @{ Id = 'h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!1$)' }
          @{ Id = 'hevc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeHevc=' }
          @{ Id = 'hevc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeHevc=(?!1$)' }
        )
      }
      Steps    = @(
        @{ Name = 'stage-smoke'; Session = 'service'; Upload = 'vconf/vconf-smoke.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/vconf/vconf-smoke.txt -PackTo tmp/vconf/vconf-smoke, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-smoke --out mesa/tests/out/vconf/vconf-smoke.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-smoke.zip''; $d = ''C:\rock5t\tmp\vconf-d3d11-smoke''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'stage-via'; Session = 'service'; Upload = 'vconf/vconf-via.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/vconf/vconf-smoke-via.txt -PackTo tmp/vconf/vconf-via, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-via --out mesa/tests/out/vconf/vconf-via.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-via.zip''; $d = ''C:\rock5t\tmp\vconf-d3d11-via''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'base-d3d11dec'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11dec'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'base-d3d11caps'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11caps'); TimeoutSec = 120 }
        @{ Name = 'smoke-decode'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-d3d11-smoke\run-vconf.ps1', '-Mode', 'decode', '-Exe', '{pkg}\vdecprobe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-d3d11-smoke\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-d3d11-smoke\run-decode') }
        @{ Name = 'smoke-d3d11'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-d3d11-smoke\run-vconf.ps1', '-Mode', 'd3d11', '-Exe', '{pkg}\vdecprobe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-d3d11-smoke\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-d3d11-smoke\run-d3d11') }
        @{ Name = 'via-decode'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-d3d11-via\run-vconf.ps1', '-Mode', 'decode', '-Exe', '{pkg}\vdecprobe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-d3d11-via\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-d3d11-via\run-decode') }
        @{ Name = 'via-d3d11'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-d3d11-via\run-vconf.ps1', '-Mode', 'd3d11', '-Exe', '{pkg}\vdecprobe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-d3d11-via\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-d3d11-via\run-d3d11') }
        @{ Name = 'compare-smoke'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$r = ''C:\rock5t\tmp\vconf-d3d11-smoke\run-d3d11\results.tsv''; if (-not (Test-Path -LiteralPath $r)) { ''COMPARE FAIL no '' + $r; exit 2 }; Get-Content -LiteralPath $r | ForEach-Object { ''ROW '' + $_ }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''C:\rock5t\tmp\vconf-d3d11-smoke\compare-vconf.ps1'' -Results $r; exit $LASTEXITCODE') }
        @{ Name = 'compare-via'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$r = ''C:\rock5t\tmp\vconf-d3d11-via\run-d3d11\results.tsv''; if (-not (Test-Path -LiteralPath $r)) { ''COMPARE FAIL no '' + $r; exit 2 }; Get-Content -LiteralPath $r | ForEach-Object { ''ROW '' + $_ }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''C:\rock5t\tmp\vconf-d3d11-via\compare-vconf.ps1'' -Results $r; exit $LASTEXITCODE') }
        @{ Name = 'pair'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$n = 0; $x = 0; foreach ($p in @(''C:\rock5t\tmp\vconf-d3d11-smoke'', ''C:\rock5t\tmp\vconf-d3d11-via'')) { $a = Join-Path $p ''run-decode\results.tsv''; $b = Join-Path $p ''run-d3d11\results.tsv''; if (-not (Test-Path -LiteralPath $a) -or -not (Test-Path -LiteralPath $b)) { ''PAIR FAIL no '' + $a + '' or '' + $b; exit 2 }; $m = @{}; foreach ($l in @(Get-Content -LiteralPath $a | Select-Object -Skip 1)) { $f = $l -split [char]9; $m[$f[0] + ''/'' + $f[1]] = $f }; foreach ($l in @(Get-Content -LiteralPath $b | Select-Object -Skip 1)) { $f = $l -split [char]9; $k = $f[0] + ''/'' + $f[1]; $g = $m[$k]; if (-not $g) { $x++; ''PAIR diff '' + $k + '' no decode row''; continue }; if ($g[3] -eq ''pass'') { $ok = ($g[3] -eq $f[3] -and $g[4] -eq $f[4] -and $g[6] -eq $f[6]) } else { $ok = ($g[3] -eq $f[3]) }; if ($ok) { $n++; ''PAIR same '' + $k + '' '' + $f[3] + '' '' + $f[4] } else { $x++; ''PAIR diff '' + $k + '' decode='' + $g[3] + '','' + $g[4] + '','' + $g[6] + '' d3d11='' + $f[3] + '','' + $f[4] + '','' + $f[6] + '' reason='' + $f[9] } } }; ''PAIR DONE same='' + $n + '' diff='' + $x') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage-smoke'; From = 'stage-smoke'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'stage-via'; From = 'stage-via'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        # vdecprobe 的 RESULT 行不带 skip= 一项，probe-result 读不了，按原文匹配（同 legacy-smoke）。
        @{ Id = 'd3d11dec.result'; From = 'base-d3d11dec'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'd3d11dec.klog'; From = 'base-d3d11dec:klog'; Kind = 'klog-clean' }
        @{ Id = 'd3d11caps.result'; From = 'base-d3d11caps'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'smoke-decode'; From = 'smoke-decode'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran=12 skipped=0 total=12 pass=10 fail=0 unsupported=2 parser=0 other=0' }
        @{ Id = 'smoke-decode.klog'; From = 'smoke-decode:klog'; Kind = 'klog-clean' }
        @{ Id = 'smoke-d3d11'; From = 'smoke-d3d11'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=d3d11 ran=12 skipped=0 total=12 pass=10 fail=0 unsupported=2 parser=0 other=0' }
        @{ Id = 'smoke-d3d11.klog'; From = 'smoke-d3d11:klog'; Kind = 'klog-clean' }
        @{ Id = 'smoke-d3d11.reset'; From = 'smoke-d3d11:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'via-decode'; From = 'via-decode'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran=8 skipped=0 total=8 pass=8 fail=0 unsupported=0 parser=0 other=0' }
        @{ Id = 'via-decode.klog'; From = 'via-decode:klog'; Kind = 'klog-clean' }
        @{ Id = 'via-d3d11'; From = 'via-d3d11'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=d3d11 ran=8 skipped=0 total=8 pass=8 fail=0 unsupported=0 parser=0 other=0' }
        @{ Id = 'via-d3d11.klog'; From = 'via-d3d11:klog'; Kind = 'klog-clean' }
        @{ Id = 'via-d3d11.reset'; From = 'via-d3d11:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'compare-smoke'; From = 'compare-smoke'; Kind = 'match'; Pattern = '^COMPARE-VCONF: OK \(no unexpected results\)' }
        @{ Id = 'compare-smoke.rows'; From = 'compare-smoke'; Kind = 'info'; Pattern = '^ROW ' }
        @{ Id = 'compare-via'; From = 'compare-via'; Kind = 'match'; Pattern = '^COMPARE-VCONF: OK \(no unexpected results\)' }
        @{ Id = 'compare-via.rows'; From = 'compare-via'; Kind = 'info'; Pattern = '^ROW ' }
        @{ Id = 'pair'; From = 'pair'; Kind = 'match'; Pattern = '^PAIR DONE same=20 diff=0$' }
        @{ Id = 'pair.rows'; From = 'pair'; Kind = 'info'; Pattern = '^PAIR ' }
      )
    }
    # 一致性码流经 D3D12 视频解码的短判据（d3d12probe -via d3d12；conformance\testing.md 的"开发板短判据（D3D12 后端）"）：
    # 与 d3d11-smoke 用同两个上传件（十二段与八段），各展开到自己的目录（先删旧目录，所以每次 ran 等于段数）；同一个
    # 包上先以 decode（vdecprobe 直通）再以 d3d12（d3d12probe）运行，两份结果逐段对照。
    # base-* 三步核 D3D12 视频各组不变：-vcaps 与 -vdec 只要 fail=0、exit=0、pass 不为 0（条数随 PASS 原文记下），
    #   -vpure 是 22 项（原 19 项加 vpure_vconf_readback、vpure_vconf_guard、vpure_vconf_profile 三项）。
    # adapter 一步数各段日志里的 "via d3d12 adapter" 行：二十段都要 this-driver=1（取的是本驱动的适配器，不是虚拟
    #   显示器的那一个；开发板上两个适配器说明相同，只按类型位分）。
    # pair 的规则与 d3d11-smoke 相同：decode 一方 pass 的段 result、frames、md5 三列相同，不是 pass 的段只比 result；
    #   decode 一方 pass 而 d3d12 一方 fail 或 error 是经 D3D12 解码的问题（VID-D12V-DEC），不是帧循环或运行脚本的缺陷。
    # D3D12 用户态驱动缺省打开，不设 RK_D3D12。全部离屏解码，屏幕上不绘制任何内容。vdec0 与 AV1
    #   （Parameters\VideoEnable、VideoAv1）以及适配器软件键的 VideoDecodeH264、VideoDecodeHevc 现已按驱动缺省与测试板装包时补写的值
    #   启用：本切片不写开关、不重启 GPU 设备，前提由切片的 Preflight 读 gpudiag video units 与这四项开关核对。
    #   用时：驱动包 30.0.1208.532 上整片（切片步骤自身，不含组开关重启）实测 97.5 秒，按实测加余量 Seconds 由 180 调到 120。
    @{
      Name      = 'd3d12-smoke'
      Minutes   = 3
      Seconds   = 120
      Why       = 'twenty conformance segments decoded through the direct path and through the D3D12 video decoder (d3d12probe -via d3d12) and compared segment by segment, plus the -vcaps, -vdec and -vpure baselines, from the default state with no switch or GPU device restart (VideoEnable, VideoAv1, VideoDecodeH264 and VideoDecodeHevc are on by default, checked by Preflight); board run 97.5 s'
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
              '''SWITCH VideoEnable='' + (Read-Sw $p ''VideoEnable'');',
              '''SWITCH VideoAv1='' + (Read-Sw $p ''VideoAv1'');',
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
          @{ Id = 'vdec.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoEnable=' }
          @{ Id = 'vdec.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoEnable=(?!(absent|1)$)' }
          @{ Id = 'av1.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoAv1=' }
          @{ Id = 'av1.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoAv1=(?!(absent|1)$)' }
          @{ Id = 'h264.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!1$)' }
          @{ Id = 'hevc.read'; From = 'units'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeHevc=' }
          @{ Id = 'hevc.default'; From = 'units'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeHevc=(?!1$)' }
        )
      }
      Steps    = @(
        @{ Name = 'stage-smoke'; Session = 'service'; Upload = 'vconf/vconf-smoke.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/vconf/vconf-smoke.txt -PackTo tmp/vconf/vconf-smoke, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-smoke --out mesa/tests/out/vconf/vconf-smoke.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-smoke.zip''; $d = ''C:\rock5t\tmp\vconf-d3d12-smoke''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'stage-via'; Session = 'service'; Upload = 'vconf/vconf-via.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/vconf/vconf-smoke-via.txt -PackTo tmp/vconf/vconf-via, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-via --out mesa/tests/out/vconf/vconf-via.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-via.zip''; $d = ''C:\rock5t\tmp\vconf-d3d12-via''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; Get-Content -LiteralPath (Join-Path $d ''manifest.txt''); ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'base-vcaps'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-vcaps'); TimeoutSec = 120 }
        @{ Name = 'base-vdec'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-vdec'); TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'base-vpure'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-vpure'); TimeoutSec = 60 }
        @{ Name = 'smoke-decode'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-d3d12-smoke\run-vconf.ps1', '-Mode', 'decode', '-Exe', '{pkg}\vdecprobe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-d3d12-smoke\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-d3d12-smoke\run-decode') }
        @{ Name = 'smoke-d3d12'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-d3d12-smoke\run-vconf.ps1', '-Mode', 'd3d12', '-Exe', '{pkg}\d3d12probe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-d3d12-smoke\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-d3d12-smoke\run-d3d12') }
        @{ Name = 'via-decode'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-d3d12-via\run-vconf.ps1', '-Mode', 'decode', '-Exe', '{pkg}\vdecprobe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-d3d12-via\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-d3d12-via\run-decode') }
        @{ Name = 'via-d3d12'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Args = @('-NoProfile', '-File', 'C:\rock5t\tmp\vconf-d3d12-via\run-vconf.ps1', '-Mode', 'd3d12', '-Exe', '{pkg}\d3d12probe.exe', '-SuiteDir', 'C:\rock5t\tmp\vconf-d3d12-via\suite', '-WorkDir', 'C:\rock5t\tmp\vconf-d3d12-via\run-d3d12') }
        @{ Name = 'compare-smoke'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$r = ''C:\rock5t\tmp\vconf-d3d12-smoke\run-d3d12\results.tsv''; if (-not (Test-Path -LiteralPath $r)) { ''COMPARE FAIL no '' + $r; exit 2 }; Get-Content -LiteralPath $r | ForEach-Object { ''ROW '' + $_ }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''C:\rock5t\tmp\vconf-d3d12-smoke\compare-vconf.ps1'' -Results $r; exit $LASTEXITCODE') }
        @{ Name = 'compare-via'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$r = ''C:\rock5t\tmp\vconf-d3d12-via\run-d3d12\results.tsv''; if (-not (Test-Path -LiteralPath $r)) { ''COMPARE FAIL no '' + $r; exit 2 }; Get-Content -LiteralPath $r | ForEach-Object { ''ROW '' + $_ }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''C:\rock5t\tmp\vconf-d3d12-via\compare-vconf.ps1'' -Results $r; exit $LASTEXITCODE') }
        @{ Name = 'adapter'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$own = 0; $other = 0; foreach ($p in @(''C:\rock5t\tmp\vconf-d3d12-smoke\run-d3d12\logs'', ''C:\rock5t\tmp\vconf-d3d12-via\run-d3d12\logs'')) { if (-not (Test-Path -LiteralPath $p)) { ''ADAPTER FAIL no '' + $p; exit 2 }; foreach ($m in @(Get-ChildItem -LiteralPath $p -Recurse -File -Filter *.txt | Select-String -Pattern ''via d3d12 adapter'')) { $l = $m.Line.Trim(); ''ADAPTER '' + $l; if ($l -match ''this-driver=1$'') { $own++ } else { $other++ } } }; ''ADAPTER DONE own='' + $own + '' other='' + $other') }
        @{ Name = 'pair'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$n = 0; $x = 0; foreach ($p in @(''C:\rock5t\tmp\vconf-d3d12-smoke'', ''C:\rock5t\tmp\vconf-d3d12-via'')) { $a = Join-Path $p ''run-decode\results.tsv''; $b = Join-Path $p ''run-d3d12\results.tsv''; if (-not (Test-Path -LiteralPath $a) -or -not (Test-Path -LiteralPath $b)) { ''PAIR FAIL no '' + $a + '' or '' + $b; exit 2 }; $m = @{}; foreach ($l in @(Get-Content -LiteralPath $a | Select-Object -Skip 1)) { $f = $l -split [char]9; $m[$f[0] + ''/'' + $f[1]] = $f }; foreach ($l in @(Get-Content -LiteralPath $b | Select-Object -Skip 1)) { $f = $l -split [char]9; $k = $f[0] + ''/'' + $f[1]; $g = $m[$k]; if (-not $g) { $x++; ''PAIR diff '' + $k + '' no decode row''; continue }; if ($g[3] -eq ''pass'') { $ok = ($g[3] -eq $f[3] -and $g[4] -eq $f[4] -and $g[6] -eq $f[6]) } else { $ok = ($g[3] -eq $f[3]) }; if ($ok) { $n++; ''PAIR same '' + $k + '' '' + $f[3] + '' '' + $f[4] } else { $x++; ''PAIR diff '' + $k + '' decode='' + $g[3] + '','' + $g[4] + '','' + $g[6] + '' d3d12='' + $f[3] + '','' + $f[4] + '','' + $f[6] + '' reason='' + $f[9] } } }; ''PAIR DONE same='' + $n + '' diff='' + $x') }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage-smoke'; From = 'stage-smoke'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'stage-via'; From = 'stage-via'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'vcaps.result'; From = 'base-vcaps'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'vdec.result'; From = 'base-vdec'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'vdec.klog'; From = 'base-vdec:klog'; Kind = 'klog-clean' }
        # vpure 的用例数按名单钉死（少一项即失败）：12-13 bb5f82408 加了 vpure_h264_ltr、vpure_vp_alpha，22 → 24。
        @{ Id = 'vpure.result'; From = 'base-vpure'; Kind = 'match'; Pattern = '^RESULT pass=24 fail=0 exit=0( |$)' }
        @{ Id = 'smoke-decode'; From = 'smoke-decode'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran=12 skipped=0 total=12 pass=10 fail=0 unsupported=2 parser=0 other=0' }
        @{ Id = 'smoke-decode.klog'; From = 'smoke-decode:klog'; Kind = 'klog-clean' }
        @{ Id = 'smoke-d3d12'; From = 'smoke-d3d12'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=d3d12 ran=12 skipped=0 total=12 pass=10 fail=0 unsupported=2 parser=0 other=0' }
        @{ Id = 'smoke-d3d12.klog'; From = 'smoke-d3d12:klog'; Kind = 'klog-clean' }
        @{ Id = 'smoke-d3d12.reset'; From = 'smoke-d3d12:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'via-decode'; From = 'via-decode'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran=8 skipped=0 total=8 pass=8 fail=0 unsupported=0 parser=0 other=0' }
        @{ Id = 'via-decode.klog'; From = 'via-decode:klog'; Kind = 'klog-clean' }
        @{ Id = 'via-d3d12'; From = 'via-d3d12'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=d3d12 ran=8 skipped=0 total=8 pass=8 fail=0 unsupported=0 parser=0 other=0' }
        @{ Id = 'via-d3d12.klog'; From = 'via-d3d12:klog'; Kind = 'klog-clean' }
        @{ Id = 'via-d3d12.reset'; From = 'via-d3d12:klog'; Kind = 'absent'; Pattern = 'engine reset \(' }
        @{ Id = 'compare-smoke'; From = 'compare-smoke'; Kind = 'match'; Pattern = '^COMPARE-VCONF: OK \(no unexpected results\)' }
        @{ Id = 'compare-smoke.rows'; From = 'compare-smoke'; Kind = 'info'; Pattern = '^ROW ' }
        @{ Id = 'compare-via'; From = 'compare-via'; Kind = 'match'; Pattern = '^COMPARE-VCONF: OK \(no unexpected results\)' }
        @{ Id = 'compare-via.rows'; From = 'compare-via'; Kind = 'info'; Pattern = '^ROW ' }
        @{ Id = 'adapter'; From = 'adapter'; Kind = 'match'; Pattern = '^ADAPTER DONE own=20 other=0$' }
        @{ Id = 'adapter.rows'; From = 'adapter'; Kind = 'info'; Pattern = '^ADAPTER ' }
        @{ Id = 'pair'; From = 'pair'; Kind = 'match'; Pattern = '^PAIR DONE same=20 diff=0$' }
        @{ Id = 'pair.rows'; From = 'pair'; Kind = 'info'; Pattern = '^PAIR ' }
      )
    }
    # rerun：运行脚本原样再运行一次时不重跑已有结论的段、不改结果文件（testing.md"开发板短判据"与"开发板短判据（Argon）"
    # 两节里"原样再运行一次"的一条；argon-smoke 每次先删旧目录、只运行一次，不判这一条）。上传件与 argon-smoke 相同
    # （vconf\vconf-smoke-argon.zip），stage 一步展开到自己的目录 C:\rock5t\tmp\vconf-rerun\（先删旧目录），两片同批时
    # 互不影响。first 与 second 两步运行同一条命令：驱动包根目录的 ARM64 vdecprobe.exe，run-vconf.ps1 解码方式，
    # -Suite AV1-ARGON-PROFILE0-CORE-ANNEX-B -Filter 'test1*'，即名单里段名以 test1 起头的四段（test1115、test1056、
    # test10803、test1228：一段 pass、两段已知偏差 fail、一段 unsupported，四种结论里的三种；开发板上每段 0.1～1.1 秒），
    # 不取 228 秒的 test24115。每步之后打印 results.tsv 的 SHA-256 与行数。
    # 期望由第一次的读数推出：第一次 ran 等于 total、skipped=0、parser=0、other=0（没有 timeout、crash、noline、missing），
    # 结果文件的行数是 total 加表头一行；第二次 ran=0、skipped 等于第一次的 total、各结论计数都是 0，结果文件的 SHA-256 与
    # 行数与第一次相同。各段的结论本身由 argon-smoke 判，这里不判；AV1 的开关关着时两段会记 fail（原因写节点 2 的上下文），
    # 两次读数照样成立，所以本片不要前提。离屏解码，屏幕上不绘制任何内容；不写开关、不重启 GPU 设备。
    @{
      Name     = 'rerun'
      Minutes  = 2
      Seconds  = 60
      Steps    = @(
        @{ Name = 'stage'; Session = 'service'; Upload = 'vconf/vconf-smoke-argon.zip'; Make = 'pwsh -NoProfile -File tools/vconf/new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools/vconf/vconf-smoke-argon.txt -PackTo tmp/vconf/vconf-smoke-argon, then python -I tools/vconf/zip-vconf-suite.py --suite tmp/vconf/vconf-smoke-argon --out mesa/tests/out/vconf/vconf-smoke-argon.zip (in the packaging tree)'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$z = ''{stage}\vconf\vconf-smoke-argon.zip''; $d = ''C:\rock5t\tmp\vconf-rerun''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; ''STAGE DONE '' + @(Get-ChildItem -LiteralPath $d -File -Recurse).Count + '' file(s) in '' + $d') }
        @{ Name = 'first'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\vconf-rerun'
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$d\run-vconf.ps1" -Mode decode -Exe '{pkg}\vdecprobe.exe' -SuiteDir "$d\suite" -WorkDir "$d\run" -Suite 'AV1-ARGON-PROFILE0-CORE-ANNEX-B' -Filter 'test1*'
$rc = $LASTEXITCODE
'RUN-EXIT rc=' + $rc
$r = "$d\run\results.tsv"
if (Test-Path -LiteralPath $r) { 'RESULTS-SHA ' + (Get-FileHash -Algorithm SHA256 -LiteralPath $r).Hash + ' lines=' + @(Get-Content -LiteralPath $r).Count } else { 'RESULTS-SHA none: no ' + $r }
exit $rc
'@)
          Capture = @(
            @{ Name = 'total_first'; Pattern = '^RUN-VCONF: DONE mode=decode ran=[0-9]+ skipped=[0-9]+ total=(?<value>[0-9]+) ' }
            @{ Name = 'sha_first'; Pattern = '^RESULTS-SHA (?<value>[0-9A-F]{64}) lines=[0-9]+$' }
            @{ Name = 'lines_first'; Pattern = '^RESULTS-SHA [0-9A-F]{64} lines=(?<value>[0-9]+)$' }
          ) }
        @{ Name = 'second'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Args = @('-NoProfile', '-Command', @'
$d = 'C:\rock5t\tmp\vconf-rerun'
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File "$d\run-vconf.ps1" -Mode decode -Exe '{pkg}\vdecprobe.exe' -SuiteDir "$d\suite" -WorkDir "$d\run" -Suite 'AV1-ARGON-PROFILE0-CORE-ANNEX-B' -Filter 'test1*'
$rc = $LASTEXITCODE
'RUN-EXIT rc=' + $rc
$r = "$d\run\results.tsv"
if (Test-Path -LiteralPath $r) { 'RESULTS-SHA ' + (Get-FileHash -Algorithm SHA256 -LiteralPath $r).Hash + ' lines=' + @(Get-Content -LiteralPath $r).Count } else { 'RESULTS-SHA none: no ' + $r }
exit $rc
'@) }
        @{ Name = 'device'; Action = 'pnp-check' }
      )
      Checks   = @(
        @{ Id = 'stage'; From = 'stage'; Kind = 'match'; Pattern = '^STAGE DONE [0-9]+ file\(s\) in ' }
        @{ Id = 'first.run'; From = 'first'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran={total_first} skipped=0 total={total_first} pass=[0-9]+ fail=[0-9]+ unsupported=[0-9]+ parser=0 other=0$' }
        @{ Id = 'first.total'; Kind = 'value'; Value = '{total_first}'; Min = 1 }
        @{ Id = 'first.lines'; Kind = 'value'; Value = '{lines_first}-{total_first}'; Equals = 1 }
        @{ Id = 'first.exit'; From = 'first'; Kind = 'match'; Pattern = '^RUN-EXIT rc=0$' }
        @{ Id = 'first.segments'; From = 'first'; Kind = 'info'; Pattern = '^\[[0-9]+/[0-9]+\] ' }
        @{ Id = 'first.klog'; From = 'first:klog'; Kind = 'klog-clean' }
        @{ Id = 'second.run'; From = 'second'; Kind = 'match'; Pattern = '^RUN-VCONF: DONE mode=decode ran=0 skipped={total_first} total={total_first} pass=0 fail=0 unsupported=0 parser=0 other=0$' }
        @{ Id = 'second.exit'; From = 'second'; Kind = 'match'; Pattern = '^RUN-EXIT rc=0$' }
        @{ Id = 'second.same'; From = 'second'; Kind = 'match'; Pattern = '^RESULTS-SHA {sha_first} lines={lines_first}$' }
      )
    }
  )
}
