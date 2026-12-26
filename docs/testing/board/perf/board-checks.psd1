# 图形性能基准（TST-BRD-PERF）的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 运行参数、输出行、判据原文与验证记录写在同目录 testing.md。
# 按切片组织：引用写 'TST-BRD-PERF:<切片名>'，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 每个切片自带一次 staging 步骤：把基准套件（四个基准程序、vkperf、板上运行器、组表与两个库）传到开发板
# C:\rock5t\tests\perf\kit-slice\。套件由 tools\perf\pack-perf-kit.ps1 在电脑上打出（testing.md 第 2 步），
# 与 pack-perf-kit.ps1 同一目录的 tools\perf\compare-perf.ps1 也一起打进 zip（判据 3 用）。
# 全部离屏：四个程序都不出可见画面，Visible 为 none，不需要人在场。
@{
  Schema  = 2
  Module  = 'TST-BRD-PERF'
  Title   = 'graphics performance bench on the board: plan, four APIs, compare, fixed clock, spread and the restore after an interrupt'
  Minutes = 60
  Visible = 'none'
  Paths   = @(
    'tools/board/perf-bench.ps1'
    'tools/board/perf-bench-groups.psd1'
    'tools/perf/'
    'tools/lib/test-select.ps1'
    'tools/lib/kernel-faults.ps1'
  )
  Slices  = @(
    # 判据 1（testing.md "判据" 第 1 条）：-Changed 选组只打印计划、不运行程序，一行 PATH 与 18 行 PLAN
    # （d3d12.* 5、vk.* 8、gl.* 5，出处 testing.md 第 5 步的读数），退出码 0。改动的路径取 mesa 源码树里的相对
    # 路径，与 git diff --name-only 的输出同形。预算 120 s：一次 ssh 往返加读组表，不跑程序。
    @{
      Name    = 'plan'
      Seconds = 120
      Why     = 'one ssh round trip, the upload of the 10-file kit zip and the group table read; -Plan runs no program'
      Steps   = @(
        @{
          Name = 'stage'; Session = 'service'; TimeoutSec = 180; KernelLog = $false
          Upload = 'perf/perf-kit.zip'
          Make   = 'pwsh -NoProfile -File tools/perf/pack-perf-kit.ps1 -Out out/perf-kit/kit-slice, then Copy-Item tools/perf/compare-perf.ps1 out/perf-kit/kit-slice/, then Compress-Archive -Force -DestinationPath mesa/tests/out/perf/perf-kit.zip -Path out/perf-kit/kit-slice/* (testing.md steps 2 and 4)'
          Exe    = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args   = @('-NoProfile', '-Command',
            '$z = ''{stage}\perf\perf-kit.zip''; $d = ''C:\rock5t\tests\perf\kit-slice''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; ''STAGED '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d; Get-Content -LiteralPath (Join-Path $d ''KIT.txt'') | Select-Object -First 1')
        }
        @{
          Name = 'plan'; Session = 'service'; TimeoutSec = 180; KernelLog = $false
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-Plan', '-Changed', 'src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c')
        }
      )
      Checks  = @(
        @{ Id = 'staged'; From = 'stage'; Kind = 'match'; Pattern = '^STAGED \d+ file\(s\) in ' }
        @{ Id = 'kit'; From = 'stage'; Kind = 'match'; Pattern = '^KIT\.txt: ' }
        # -Plan 的 PATH、PLAN 行在这一步的输出里没有行首缩进（跑组时的计划段有），行首按任意空白匹配。
        @{ Id = 'path'; From = 'plan'; Kind = 'match'; Pattern = '^\s*PATH src/panfrost/vulkan/csf/panvk_vX_cmd_draw\.c -> .* \(Vulkan driver' }
        @{ Id = 'groups'; From = 'plan'; Kind = 'match'; Count = 18; Pattern = '^\s*PLAN ' }
        @{ Id = 'd3d12'; From = 'plan'; Kind = 'match'; Count = 5; Pattern = '^\s*PLAN d3d12\.' }
        @{ Id = 'vk'; From = 'plan'; Kind = 'match'; Count = 8; Pattern = '^\s*PLAN vk\.' }
        @{ Id = 'gl'; From = 'plan'; Kind = 'match'; Count = 5; Pattern = '^\s*PLAN gl\.' }
        @{ Id = 'exit'; From = 'plan'; Kind = 'match'; Pattern = '^exit=0$' }
      )
    }

    # 判据 2（testing.md "判据" 第 2 条）：四个 API 各一组，各组一行 [PASS] 带读数与 check=pass，末行
    # PERF-BENCH: done groups=4 pass=4 fail=0，内核日志段没有超时恢复与页错误行。读数本身不判门槛（各包比，见判据 3），
    # 只判这一次运行有没有失败。预算 840 s：预热 10 s 加四组各若干次正式测量，每组上限 120 s（TimeoutSec 缺省）。
    @{
      Name    = 'apis'
      Seconds = 840
      Why     = 'warmup 10 s then four groups, each capped at 120 s by the runner TimeoutSec default: 10 + 4 x 120 rounded up, plus the staging step'
      Steps   = @(
        @{
          Name = 'stage'; Session = 'service'; TimeoutSec = 180; KernelLog = $false
          Upload = 'perf/perf-kit.zip'
          Make   = 'pwsh -NoProfile -File tools/perf/pack-perf-kit.ps1 -Out out/perf-kit/kit-slice, then Copy-Item tools/perf/compare-perf.ps1 out/perf-kit/kit-slice/, then Compress-Archive -Force -DestinationPath mesa/tests/out/perf/perf-kit.zip -Path out/perf-kit/kit-slice/* (testing.md steps 2 and 4)'
          Exe    = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args   = @('-NoProfile', '-Command',
            '$z = ''{stage}\perf\perf-kit.zip''; $d = ''C:\rock5t\tests\perf\kit-slice''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; ''STAGED '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d; Get-Content -LiteralPath (Join-Path $d ''KIT.txt'') | Select-Object -First 1')
        }
        @{
          Name = 'bench'; Session = 'service'; TimeoutSec = 900; KernelLog = $true
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-Groups', 'd3d11.fill,d3d12.fill,vk.fill,gl.fill')
        }
      )
      Checks  = @(
        # 结果行组名之后的分隔符按 \S{1,3} 加一个空格写，新旧两种套件都认（理由见 spread 一片判据前的注释）。
        @{ Id = 'put'; From = 'bench'; Kind = 'match'; Count = 4; Pattern = '^  \[PASS\] (d3d11|d3d12|vk|gl)\.fill \S{1,3} .*check=pass, freq=' }
        @{ Id = 'fail'; From = 'bench'; Kind = 'absent'; Pattern = '^  \[FAIL\] ' }
        @{ Id = 'done'; From = 'bench'; Kind = 'match'; Pattern = '^PERF-BENCH: done groups=4 pass=4 fail=0 workdir=' }
        @{ Id = 'readings'; From = 'bench'; Kind = 'info'; Pattern = '^  \[(PASS|FAIL)\] (d3d11|d3d12|vk|gl)\.fill \S{1,3} ' }
        @{ Id = 'notes'; From = 'bench'; Kind = 'info'; Pattern = '^  note: ' }
        @{ Id = 'klog'; From = 'bench:klog'; Kind = 'klog-clean' }
      )
    }

    # 判据 3（testing.md "判据" 第 3 条）：同一次开机连运行两遍同一组四组，取回两个工作目录，按 testing.md 第 8 步比对。
    # 四组各有结论行、末段 COMPARE-PERF 存在，四组都应为 same（同一次开机、同一份套件下的 slower 说明读数噪声超过阈值）。
    # 两个工作目录由两次运行的末行 workdir= 取出，比对在开发板上跑（compare-perf.ps1 只读那两个目录与组表）。
    # 预算 1500 s：两次四组的运行加一次比对。
    @{
      Name    = 'compare'
      Seconds = 1500
      Why     = 'two runs of the same four groups on one boot, each run 10 s of warmup plus 4 x 120 s at the runner default cap, then one compare'
      Steps   = @(
        @{
          Name = 'stage'; Session = 'service'; TimeoutSec = 180; KernelLog = $false
          Upload = 'perf/perf-kit.zip'
          Make   = 'pwsh -NoProfile -File tools/perf/pack-perf-kit.ps1 -Out out/perf-kit/kit-slice, then Copy-Item tools/perf/compare-perf.ps1 out/perf-kit/kit-slice/, then Compress-Archive -Force -DestinationPath mesa/tests/out/perf/perf-kit.zip -Path out/perf-kit/kit-slice/* (testing.md steps 2 and 4)'
          Exe    = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args   = @('-NoProfile', '-Command',
            '$z = ''{stage}\perf\perf-kit.zip''; $d = ''C:\rock5t\tests\perf\kit-slice''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; ''STAGED '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d; Get-Content -LiteralPath (Join-Path $d ''KIT.txt'') | Select-Object -First 1')
        }
        @{
          Name    = 'old'; Session = 'service'; TimeoutSec = 900; KernelLog = $true
          Exe     = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args    = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-Groups', 'd3d11.fill,d3d12.fill,vk.fill,gl.fill')
          Capture = @{ Name = 'old'; Pattern = '^PERF-BENCH: done groups=\d+ pass=\d+ fail=\d+ workdir=(?<value>[^\r\n]+)$' }
        }
        @{
          Name    = 'new'; Session = 'service'; TimeoutSec = 900; KernelLog = $true
          Exe     = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args    = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-Groups', 'd3d11.fill,d3d12.fill,vk.fill,gl.fill')
          Capture = @{ Name = 'new'; Pattern = '^PERF-BENCH: done groups=\d+ pass=\d+ fail=\d+ workdir=(?<value>[^\r\n]+)$' }
        }
        @{
          Name = 'compare'; Session = 'service'; TimeoutSec = 300; KernelLog = $false
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\compare-perf.ps1', '-New', '{new}', '-Old', '{old}',
            '-Groups', 'C:\rock5t\tests\perf\kit-slice\perf-bench-groups.psd1')
        }
      )
      Checks  = @(
        @{ Id = 'runs'; From = 'new'; Kind = 'match'; Count = 1; Pattern = '^PERF-BENCH: done groups=4 pass=4 fail=0 workdir=' }
        @{ Id = 'same'; From = 'compare'; Kind = 'match'; Pattern = '^COMPARE-PERF: slower=0 broken=0 faster=0 same=4 unstable=0 incomparable=0 missing=0$' }
        # compare-perf.ps1 的结论行以结论词结尾：<组> <场景> <旧> -> <新> <单位> r=<比值> thr=<阈值> same。
        @{ Id = 'conclusions'; From = 'compare'; Kind = 'match'; Count = 4; Pattern = ' r=\d+\.\d{4} thr=\d+\.\d{4} same$' }
        @{ Id = 'exit'; From = 'compare'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'verdicts'; From = 'compare'; Kind = 'info'; Pattern = '^(d3d11|d3d12|vk|gl)\.fill ' }
        @{ Id = 'klog'; From = 'new:klog'; Kind = 'klog-clean' }
      )
    }

    # 判据 4（testing.md "判据" 第 4 条）：固定时钟。运行器在测量期间打开稳定功耗状态，读数在最大频率档取。
    # 判据原文的读数出处：testing.md 第 4 条与"输出行"一节（stable power 两行的格式），频率 594 MHz 是这块板的
    # 最大频率（同一节）。判据只读运行输出与内核日志，不读 run-info.txt：稳定功耗状态的两行与 ddi 的两行同源。
    # 预算 240 s：预热 10 s 加一组。
    @{
      Name    = 'clock'
      Seconds = 240
      Why     = 'warmup 10 s plus one group capped at 120 s, plus the staging step and the kernel log read'
      Steps   = @(
        @{
          Name = 'stage'; Session = 'service'; TimeoutSec = 180; KernelLog = $false
          Upload = 'perf/perf-kit.zip'
          Make   = 'pwsh -NoProfile -File tools/perf/pack-perf-kit.ps1 -Out out/perf-kit/kit-slice, then Copy-Item tools/perf/compare-perf.ps1 out/perf-kit/kit-slice/, then Compress-Archive -Force -DestinationPath mesa/tests/out/perf/perf-kit.zip -Path out/perf-kit/kit-slice/* (testing.md steps 2 and 4)'
          Exe    = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args   = @('-NoProfile', '-Command',
            '$z = ''{stage}\perf\perf-kit.zip''; $d = ''C:\rock5t\tests\perf\kit-slice''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; ''STAGED '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d; Get-Content -LiteralPath (Join-Path $d ''KIT.txt'') | Select-Object -First 1')
        }
        @{
          Name = 'bench'; Session = 'service'; TimeoutSec = 300; KernelLog = $true
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-Groups', 'vk.fill')
        }
      )
      Checks  = @(
        @{ Id = 'enabled'; From = 'bench'; Kind = 'match'; Pattern = '^  stable power: enabled \(.*\); node 0 at \d+ of \d+ MHz after \d+ ms$' }
        @{ Id = 'disabled'; From = 'bench'; Kind = 'match'; Pattern = '^  stable power: disabled$' }
        @{ Id = 'notenabled'; From = 'bench'; Kind = 'absent'; Pattern = '^  (note: )?stable power: (off|not enabled)' }
        @{ Id = 'atmax'; From = 'bench'; Kind = 'absent'; Pattern = 'freq not at max' }
        @{ Id = 'ddi-on'; From = 'bench:klog'; Kind = 'match'; Pattern = '\bddi: SetStablePowerState: enabled \(fixed at \d+ MHz, GpuDvfs \d+\)' }
        @{ Id = 'ddi-off'; From = 'bench:klog'; Kind = 'match'; Pattern = '\bddi: SetStablePowerState: disabled \(fixed at \d+ MHz, GpuDvfs \d+\)' }
        # 结果行组名之后的分隔符按 \S{1,3} 加一个空格写，新旧两种套件都认（理由见 spread 一片判据前的注释）。
        @{ Id = 'pass'; From = 'bench'; Kind = 'match'; Pattern = '^  \[PASS\] vk\.fill \S{1,3} .*check=pass, freq=' }
        @{ Id = 'klog'; From = 'bench:klog'; Kind = 'klog-clean' }
      )
    }

    # 判据 5（testing.md "判据" 第 5 条）：离散度标定。同一次开机连运行三遍同一组，记下各遍的离散度，作为组表
    # MaxSpread（缺省 0.15）的标定读数。这一片只记录、不判门槛（判据原文就是"记下…作为标定读数"）：
    # 三行 [PASS] 的 spread= 取到即记一行 INFO，读数落在 0.15 以内还是以外，据此改组表。
    # 预算 840 s：预热 10 s 加三遍。
    @{
      Name    = 'spread'
      Seconds = 840
      Why     = 'three runs of one group on one boot, each run 10 s of warmup plus 120 s at the runner default cap: 3 x 130 rounded up'
      Steps   = @(
        @{
          Name = 'stage'; Session = 'service'; TimeoutSec = 180; KernelLog = $false
          Upload = 'perf/perf-kit.zip'
          Make   = 'pwsh -NoProfile -File tools/perf/pack-perf-kit.ps1 -Out out/perf-kit/kit-slice, then Copy-Item tools/perf/compare-perf.ps1 out/perf-kit/kit-slice/, then Compress-Archive -Force -DestinationPath mesa/tests/out/perf/perf-kit.zip -Path out/perf-kit/kit-slice/* (testing.md steps 2 and 4)'
          Exe    = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args   = @('-NoProfile', '-Command',
            '$z = ''{stage}\perf\perf-kit.zip''; $d = ''C:\rock5t\tests\perf\kit-slice''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; ''STAGED '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d; Get-Content -LiteralPath (Join-Path $d ''KIT.txt'') | Select-Object -First 1')
        }
        @{
          Name = 'run1'; Session = 'service'; TimeoutSec = 300; KernelLog = $false
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-Groups', 'd3d12.fill')
        }
        @{
          Name = 'run2'; Session = 'service'; TimeoutSec = 300; KernelLog = $false
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-Groups', 'd3d12.fill')
        }
        @{
          Name = 'run3'; Session = 'service'; TimeoutSec = 300; KernelLog = $false
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-Groups', 'd3d12.fill')
        }
      )
      Checks  = @(
        # 结果行里组名与读数之间的分隔符：perf-bench.ps1 写 ASCII 的 ' - '（apis、clock 两片的判据同样按这条写）。以前的套件写
        # 破折号，在这三步的输出里按 OEM 代码页读成三个字符（ΓÇö），936 一类双字节代码页上变成 '??' 并吞掉其后的空格。
        # 套件 zip 由电脑上事先打出，可能是改动之前打的，所以按一到三个非空白字符再接一个空格匹配：新套件的 '-'、旧套件
        # 无损的 '—' 与 OEM 代码页下的 'ΓÇö' 都认；936 下旧套件的 '??' 不认，重打套件即可。
        @{ Id = 'run1'; From = 'run1'; Kind = 'match'; Pattern = '^  \[PASS\] d3d12\.fill \S{1,3} .*spread=\d\.\d{4} check=pass, freq=' }
        @{ Id = 'run2'; From = 'run2'; Kind = 'match'; Pattern = '^  \[PASS\] d3d12\.fill \S{1,3} .*spread=\d\.\d{4} check=pass, freq=' }
        @{ Id = 'run3'; From = 'run3'; Kind = 'match'; Pattern = '^  \[PASS\] d3d12\.fill \S{1,3} .*spread=\d\.\d{4} check=pass, freq=' }
        @{ Id = 'spreads'; From = 'run1'; Kind = 'info'; Pattern = '^  \[PASS\] d3d12\.fill \S{1,3} ' }
        @{ Id = 'spread2'; From = 'run2'; Kind = 'info'; Pattern = '^  \[PASS\] d3d12\.fill \S{1,3} ' }
        @{ Id = 'spread3'; From = 'run3'; Kind = 'info'; Pattern = '^  \[PASS\] d3d12\.fill \S{1,3} ' }
      )
    }

    # 判据 6 的后一半（testing.md "判据" 第 6 条的第二条：强制结束进程，脚本里的 finally 与 trap 都不执行）。
    # 运行器前半段打开稳定功耗状态并开始第一组，这一片在组运行期间强制结束整个进程树（join 的 Kill），随后读内核日志
    # 里 ddi: SetStablePowerState: enabled 之后的原文：有没有 disabled 一行取决于系统在进程退出时是否撤销该进程打开的
    # 稳定功耗状态，判据原文要求只记下原文，所以 disabled 的一行只作 INFO，判的是 enabled 一行在、进程确实被强制结束。
    # 判据 6 的前一半（对 pwsh 发 Ctrl+C）要一个交互控制台，切片经 ssh 运行，没有控制台可发信号，仍按 testing.md
    # 第 6 条在开发板上手工做，那一条不在这片里判。
    # 预算 240 s：预热 10 s 加一组的一部分。
    @{
      Name    = 'power-kill'
      Seconds = 240
      Why     = 'the fixed 40 s hold is the subject under test (the kill has to land while a group runs; -All keeps the runner busy well past 40 s), plus staging, the forced kill and one kernel log read'
      Steps   = @(
        @{
          Name = 'stage'; Session = 'service'; TimeoutSec = 180; KernelLog = $false
          Upload = 'perf/perf-kit.zip'
          Make   = 'pwsh -NoProfile -File tools/perf/pack-perf-kit.ps1 -Out out/perf-kit/kit-slice, then Copy-Item tools/perf/compare-perf.ps1 out/perf-kit/kit-slice/, then Compress-Archive -Force -DestinationPath mesa/tests/out/perf/perf-kit.zip -Path out/perf-kit/kit-slice/* (testing.md steps 2 and 4)'
          Exe    = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args   = @('-NoProfile', '-Command',
            '$z = ''{stage}\perf\perf-kit.zip''; $d = ''C:\rock5t\tests\perf\kit-slice''; if (-not (Test-Path -LiteralPath $z)) { ''STAGE FAIL no '' + $z; exit 2 }; if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }; New-Item -ItemType Directory -Force $d | Out-Null; Expand-Archive -LiteralPath $z -DestinationPath $d -Force; ''STAGED '' + @(Get-ChildItem -LiteralPath $d -File).Count + '' file(s) in '' + $d; Get-Content -LiteralPath (Join-Path $d ''KIT.txt'') | Select-Object -First 1')
        }
        @{
          Name       = 'bench'; Session = 'service'; TimeoutSec = 180; KernelLog = $true; Background = $true
          Exe        = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args       = @('-NoProfile', '-File', 'C:\rock5t\tests\perf\kit-slice\perf-bench.ps1', '-Kit', 'C:\rock5t\tests\perf\kit-slice',
            '-All')
        }
        # 等到稳定功耗状态已打开、组已经在跑再结束它。运行器跑全部 18 组（-All）：只跑 gl.fill 一组时预热 3.4 s 加一次
        # 正式测量，40 s 之前进程已正常退出、join 没有可杀的进程（包 30.26.1214.715 上 killed=0、stable power: disabled 已写出）。
        @{
          Name = 'hold'; Session = 'service'; TimeoutSec = 120; KernelLog = $false
          Why  = 'the kill has to land while the first group is measuring: the runner opens the stable power state before the 10 s warmup, so 40 s puts the kill inside the group; no state says that the readings have started'
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 40; ''HOLD 40 s''')
        }
        @{ Name = 'kill'; Action = 'join'; Target = 'bench'; TimeoutSec = 60; Kill = $true }
        @{
          Name = 'klog'; Session = 'service'; TimeoutSec = 60; KernelLog = $true
          Exe  = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Args = @('-NoProfile', '-Command', '''KLOG after the forced kill''')
        }
      )
      Checks  = @(
        @{ Id = 'hold'; From = 'hold'; Kind = 'match'; Pattern = '^HOLD 40 s$' }
        @{ Id = 'killed'; From = 'kill'; Kind = 'match'; Pattern = '^BG-JOIN target=bench .*\bkilled=[1-9]\d* ended=yes ' }
        @{ Id = 'enabled'; From = 'bench:klog'; Kind = 'match'; Pattern = '\bddi: SetStablePowerState: enabled \(fixed at \d+ MHz, GpuDvfs \d+\)' }
        @{ Id = 'disabled'; From = 'klog:klog'; Kind = 'info'; Pattern = '\bddi: SetStablePowerState: disabled \(fixed at \d+ MHz, GpuDvfs \d+\)' }
        @{ Id = 'started'; From = 'bench'; Kind = 'match'; Pattern = '^  stable power: enabled \(' }
        @{ Id = 'readings'; From = 'klog:klog'; Kind = 'info'; Pattern = '\bddi: SetStablePowerState: ' }
      )
    }
  )
}
