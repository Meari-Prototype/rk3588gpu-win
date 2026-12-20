# 完整卸载的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”与“开发板切片”两节。
# dryrun 不改开发板上的驱动、设备与注册表，不重启：运行包里的卸载脚本 -DryRun，核对输出的次序与末行，再读一次驱动库、
#   虚拟显示器的设备节点与 ACPI 表，判定没有删除。卸载脚本只在 <GpuRoot>\logs\ 下写自己的日志。
# full 改动整块开发板：完整卸载、整板重启、再演练一次；然后用同一个驱动包按首次安装的顺序重新安装（install-gpu.ps1 放表
#   并把驱动放进驱动库，重启；install-resident.ps1 两轮，每轮之后重启一次），最后核对 GPU 设备与虚拟显示器的组件设备。
#   它删掉本项目的全部驱动包与 ACPI 表，带 Attended：不进入无人值守批次，运行前需确认操作影响。
# 两个切片都不出画面：卸载之后与重启期间屏幕由系统的基本显示输出，不是本切片画的。
# 卸载与重新安装不区分驱动包的档位，写 Package = 'any'。
# 会改动开发板的三步（卸载与两种安装）以控制台用户的计划任务运行，与判据执行器的装包动作运行 install-resident.ps1 的做法
#   相同；只读的步骤与演练经 ssh 直接运行。
# 运行器在每一步之前读内核日志的长度。卸载保留 C:\rock5t\ 下的文件，GPU 驱动不在时日志文件仍在、长度不变。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'INS-SET-UNINS'
  Title   = 'Full uninstall: dry run, and the full run with a reinstall of the same package'
  Minutes = 3
  Visible = 'none'
  Package = 'any'
  # 两个切片都运行驱动包里的卸载脚本；按改动选判据文件时只看它。
  Paths   = @('tools/uninstall-gpu.ps1')
  Slices  = @(
    @{
      Name    = 'dryrun'
      Minutes = 5
      Seconds = 300
      Why     = 'install tooling: uninstall-gpu.ps1 -DryRun walks every driver package from pnputil /enum-drivers, every device node of the GPU, display and virtual display classes, and the registry and file lists twice (before and after the plan), then the after and pnp-check steps; 164.8 s measured on the board (30.0.1207.147), 237.1 s on 30.26.1212.1321 (20261212-1328)'
      Steps   = @(
        # 子进程运行包里的卸载脚本 -DryRun（脚本用 [Console]::Out 直接写输出，只有子进程的标准输出取得到），原样转出它的
        # 输出，再写一行次序：残留报告的标题在第一条 plan: 或 keep: 行之前，最后一个非空行是 DRYRUN 总数。退出码沿用卸载脚本的。
        @{ Name = 'dryrun'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600
          Args = @('-NoProfile', '-Command', '$o = @(& ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\uninstall-gpu.ps1'' -DryRun 2>&1 | ForEach-Object { [string]$_ }); $code = $LASTEXITCODE; $o; $res = [Array]::IndexOf($o, ''=== residual report''); $plan = @(for ($i = 0; $i -lt $o.Count; $i++) { if ($o[$i] -match ''^(plan|keep): '') { $i } }); $last = @($o | Where-Object { $_.Trim() }) | Select-Object -Last 1; ''UNINS-ORDER residual-first={0} dryrun-last={1}'' -f ($res -ge 0 -and $plan.Count -gt 0 -and $res -lt $plan[0]), ([string]$last -match ''^DRYRUN: ''); exit $code') }
        # 演练之后再读一次：驱动库的包数（pnputil 的 Published Name 行数）、虚拟显示器的设备节点数（实例路径的判法同卸载脚本的
        # Test-IddDeviceNode，在场与不在场都算）、System32\ACPITABL.DAT 在不在。
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '''UNINS-AFTER packages={0}'' -f @(pnputil.exe /enum-drivers | Where-Object { $_ -match ''^Published Name\s*:'' }).Count; ''UNINS-AFTER idd-nodes={0}'' -f @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match ''^(ROOT|SWD)\\.*RK3588IDD'' }).Count; ''UNINS-AFTER acpitabl={0}'' -f (Test-Path -LiteralPath (Join-Path $env:windir ''System32\ACPITABL.DAT''))') }
        @{ Name = 'gpu'; Action = 'pnp-check' }
      )
      Extract = @(
        # 卸载脚本在 === state 一段写出的包数与设备节点数，与 after 一步的读数比较。
        @{ Name = 'pkgs'; From = 'dryrun'; Pattern = '^  pnputil /enum-drivers: (?<pkgs>\d+) package\(s\);' }
        @{ Name = 'nodes'; From = 'dryrun'; Pattern = '^  (?<nodes>\d+) virtual-display device node\(s\), ' }
      )
      Checks  = @(
        @{ Id = 'dryrun.exit'; From = 'dryrun'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'dryrun.order'; From = 'dryrun'; Kind = 'match'; Pattern = '^UNINS-ORDER residual-first=True dryrun-last=True$' }
        @{ Id = 'dryrun.total'; From = 'dryrun'; Kind = 'match'; Pattern = '^DRYRUN: [1-9]\d* object\(s\) would be removed$' }
        # 演练不删除：没有真实运行才有的 remove: 行，没有删除失败的 LEFT 与 FAILED 行。
        @{ Id = 'dryrun.noremove'; From = 'dryrun'; Kind = 'absent'; Pattern = '^remove: ' }
        @{ Id = 'dryrun.noleft'; From = 'dryrun'; Kind = 'absent'; Pattern = '^LEFT ' }
        @{ Id = 'dryrun.nofailed'; From = 'dryrun'; Kind = 'absent'; Pattern = '^FAILED: ' }
        # 计划各类的行数只记录：取决于开发板上装过哪些包，没有可依据的期望。
        @{ Id = 'dryrun.packages'; From = 'dryrun'; Kind = 'info'; Pattern = '^plan: pnputil /delete-driver ' }
        @{ Id = 'dryrun.devices'; From = 'dryrun'; Kind = 'info'; Pattern = '^plan: pnputil /remove-device ' }
        @{ Id = 'dryrun.services'; From = 'dryrun'; Kind = 'info'; Pattern = '^plan: sc\.exe delete ' }
        @{ Id = 'dryrun.registry'; From = 'dryrun'; Kind = 'info'; Pattern = '^plan: remove HKLM\\' }
        @{ Id = 'dryrun.files'; From = 'dryrun'; Kind = 'info'; Pattern = '^plan: remove [A-Za-z]:\\' }
        @{ Id = 'dryrun.ssdt'; From = 'dryrun'; Kind = 'info'; Pattern = '^plan: move ' }
        @{ Id = 'dryrun.keep'; From = 'dryrun'; Kind = 'info'; Pattern = '^keep: ' }
        @{ Id = 'dryrun.foreign'; From = 'dryrun'; Kind = 'info'; Pattern = '^FOREIGN ' }
        @{ Id = 'dryrun.kept'; From = 'dryrun'; Kind = 'info'; Pattern = '^KEPT ' }
        @{ Id = 'after.packages'; ForEach = 'pkgs'; From = 'after'; Kind = 'match'; Pattern = '^UNINS-AFTER packages={pkgs}$' }
        @{ Id = 'after.idd'; ForEach = 'nodes'; From = 'after'; Kind = 'match'; Pattern = '^UNINS-AFTER idd-nodes={nodes}$' }
        @{ Id = 'after.acpitabl'; From = 'after'; Kind = 'match'; Pattern = '^UNINS-AFTER acpitabl=True$' }
      )
    }
    @{
      Name     = 'full'
      Minutes  = 60
      Seconds  = 1800
      Why      = 'subject under test: testing.md full, the uninstall and reinstall tooling under test performs the three whole-board reboots (about 60 s each to come back, then about 63 s to pull the kernel log), the console uninstall of every package (523 s), the table install (106 s), two resident installs (184 s and 142 s) and the dry runs before, after and at the end (156 s, 142 s with the gone check, 52 s); 1683.3 s measured on the board (30.0.1208.1934)'
      Attended = 'Run only after confirming that this board may be wiped: it removes every driver package of this project and the ACPI table, then reinstalls the same package over three reboots.'
      Needs    = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (the uninstall and the installs run as the console user''s task)' }
      )
      # 前提（Preflight）：有人到场之前先核 GPU 设备正常、包里的四个入口都在；不满足时不必叫人到场。
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu'; Action = 'pnp-check' }
          @{ Name = 'pkg'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command', 'foreach ($f in ''uninstall-gpu.ps1'', ''install-gpu.ps1'', ''install-resident.ps1'', ''display-topo.ps1'') { ''UNINS-PRE '' + $f + ''='' + (Test-Path -LiteralPath (Join-Path ''{pkg}'' $f)) }') }
        )
        Checks = @(
          @{ Id = 'gpu'; From = 'gpu'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'pkg.uninstall'; From = 'pkg'; Kind = 'match'; Pattern = '^UNINS-PRE uninstall-gpu\.ps1=True$' }
          @{ Id = 'pkg.table'; From = 'pkg'; Kind = 'match'; Pattern = '^UNINS-PRE install-gpu\.ps1=True$' }
          @{ Id = 'pkg.resident'; From = 'pkg'; Kind = 'match'; Pattern = '^UNINS-PRE install-resident\.ps1=True$' }
          @{ Id = 'pkg.topo'; From = 'pkg'; Kind = 'match'; Pattern = '^UNINS-PRE display-topo\.ps1=True$' }
        )
      }
      Steps    = @(
        # 卸载之前演练一次：留下这次要删的计划。残留报告里 FOREIGN 的行数（末尾另写一行 UNINS-FOREIGN）是“别的厂商的值
        # 保持原样”的基线，卸载之后的演练写同样一行，两者比较。
        @{ Name = 'predry'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600
          Args = @('-NoProfile', '-Command', '$o = @(& ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\uninstall-gpu.ps1'' -DryRun 2>&1 | ForEach-Object { [string]$_ }); $code = $LASTEXITCODE; $o; ''UNINS-FOREIGN {0}'' -f @($o | Where-Object { $_ -match ''^FOREIGN '' }).Count; exit $code') }
        @{ Name = 'uninstall'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\uninstall-gpu.ps1'); TimeoutSec = 1800 }
        @{ Name = 'reboot-gone'; Action = 'reboot' }
        # 重启之后逐类读：本项目的驱动包（Provider 为 ROCK5T local）、pl330dma 各包的签名者、三个 DMA 设备、GPU 设备与
        # 测试表的其余设备、虚拟显示器的设备节点、ACPI 表与它的备份、五把全局注册键。pnputil 的分块按 Published Name 起头。
        @{ Name = 'gone'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
          Args = @('-NoProfile', '-Command', '$pk = [Collections.Generic.List[hashtable]]::new(); foreach ($l in @(pnputil.exe /enum-drivers)) { if ($l -match ''^Published Name\s*:\s*(.*)$'') { $pk.Add(@{ Published = $Matches[1].Trim(); Original = ''''; Provider = ''''; Signer = '''' }) } elseif ($pk.Count -and $l -match ''^(Original|Provider|Signer) Name\s*:\s*(.*)$'') { $pk[$pk.Count - 1][$Matches[1]] = $Matches[2].Trim() } }; ''UNINS-GONE packages={0} rock5t-local={1}'' -f $pk.Count, @($pk | Where-Object { $_.Provider -eq ''ROCK5T local'' }).Count; foreach ($p in @($pk | Where-Object { $_.Original -eq ''pl330dma.inf'' })) { ''UNINS-PL330 {0} signer={1}'' -f $p.Published, $p.Signer }; $plOurs = @($pk | Where-Object { $_.Original -eq ''pl330dma.inf'' -and $_.Signer -eq ''ROCK5T local driver test'' }).Count; $plOther = @($pk | Where-Object { $_.Original -eq ''pl330dma.inf'' -and $_.Signer -ne ''ROCK5T local driver test'' }).Count; ''UNINS-PL330-RULE ours={0} others={1} ok={2}'' -f $plOurs, $plOther, ((($plOther -ge 1) -and ($plOurs -eq 0)) -or (($plOther -eq 0) -and ($plOurs -eq 1)));foreach ($d in @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -like ''ACPI\ARMH0330\*'' })) { ''UNINS-DMA {0} status={1} problem={2}'' -f $d.InstanceId, $d.Status, [int]$d.ConfigManagerErrorCode }; ''UNINS-GONE gpu-present={0}'' -f [bool](Get-PnpDevice -PresentOnly -InstanceId ''ACPI\RKCP3005\0'' -ErrorAction SilentlyContinue); foreach ($d in @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match ''^ACPI\\RKCP300[789]\\'' })) { ''UNINS-ACPI {0} status={1}'' -f $d.InstanceId, $d.Status }; ''UNINS-GONE idd-nodes={0}'' -f @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match ''^(ROOT|SWD)\\.*RK3588IDD'' }).Count; ''UNINS-GONE acpitabl={0}'' -f (Test-Path -LiteralPath (Join-Path $env:windir ''System32\ACPITABL.DAT'')); foreach ($f in @(Get-ChildItem -LiteralPath ''C:\rock5t\gpu\backup'' -Filter ''ACPITABL.DAT.removed-*'' -File -ErrorAction SilentlyContinue)) { ''UNINS-BACKUP {0}'' -f $f.FullName }; foreach ($k in ''SOFTWARE\Khronos\Vulkan\Drivers'', ''SOFTWARE\WOW6432Node\Khronos\Vulkan\Drivers'', ''SOFTWARE\Khronos\OpenCL'', ''SOFTWARE\WOW6432Node\Khronos\OpenCL'', ''SOFTWARE\RK3588'') { ''UNINS-KEY HKLM\{0} present={1}'' -f $k, (Test-Path -LiteralPath (''HKLM:\'' + $k)) }') }
        # 卸载之后再演练一次：清单内各类没有 plan: 行。只计算变体的 OpenCL 一行总在计划里并计入 DRYRUN 的总数，总数因此不判。
        @{ Name = 'redry'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600
          Args = @('-NoProfile', '-Command', '$o = @(& ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\uninstall-gpu.ps1'' -DryRun 2>&1 | ForEach-Object { [string]$_ }); $code = $LASTEXITCODE; $o; ''UNINS-FOREIGN {0}'' -f @($o | Where-Object { $_ -match ''^FOREIGN '' }).Count; exit $code') }
        # 重新安装按首次安装的顺序：install-resident.ps1 不放 ACPI 表（系统里没有表时它只写一行说明），先由 install-gpu.ps1
        # 放表并把驱动放进驱动库，重启后 GPU 设备出现、从驱动库绑定驱动。
        @{ Name = 'table'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\install-gpu.ps1'); TimeoutSec = 900 }
        @{ Name = 'reboot-table'; Action = 'reboot' }
        # 常驻安装运行两次。resident1 通常要求重启（install-gpu.ps1 把 DisableAutoAcpiPostDeivce 写成 1，常驻安装写回 0，
        # 这个值只在开机时读），它的 OK 与 REBOOT PENDING 都算通过，之后总是重启一次；resident2 要求 OK。
        @{ Name = 'resident1'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\install-resident.ps1'); TimeoutSec = 1500 }
        @{ Name = 'reboot-resident'; Action = 'reboot' }
        @{ Name = 'resident2'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\install-resident.ps1'); TimeoutSec = 1500 }
        # 常驻安装装后核对：同一条命令加 -DryRun，各组件都是 skipped 或 same。
        @{ Name = 'verify'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; Args = @('-NoProfile', '-File', '{pkg}\install-resident.ps1', '-DryRun'); TimeoutSec = 600 }
        @{ Name = 'gpu'; Action = 'pnp-check' }
        # 虚拟显示器的设备节点：组件设备的实例路径是 SWD\DRIVERENUM\{<扩展 ID>}#RK3588IDD&…；旧的根设备以 ROOT\ 开头。
        @{ Name = 'idd'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', 'foreach ($d in @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match ''RK3588IDD'' })) { ''UNINS-IDD {0} present={1} status={2} problem={3}'' -f $d.InstanceId, $d.Present, $d.Status, [int]$d.ConfigManagerErrorCode }') }
      )
      Extract  = @(
        # 卸载之前残留报告的 FOREIGN 行数。
        @{ Name = 'foreign'; From = 'predry'; Pattern = '^UNINS-FOREIGN (?<n>\d+)$' }
        # 卸载挪走 ACPI 表时写在计划里的备份路径。
        @{ Name = 'backup'; From = 'uninstall'; Pattern = '^plan: move \S+\\ACPITABL\.DAT to (?<bak>\S+)   \(' }
      )
      Checks   = @(
        @{ Id = 'predry.exit'; From = 'predry'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'predry.total'; From = 'predry'; Kind = 'info'; Pattern = '^DRYRUN: ' }
        # ---- 完整卸载 ----
        @{ Id = 'uninstall.exit'; From = 'uninstall'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'uninstall.nofailed'; From = 'uninstall'; Kind = 'absent'; Pattern = '^FAILED: ' }
        @{ Id = 'uninstall.noleft'; From = 'uninstall'; Kind = 'absent'; Pattern = '^LEFT ' }
        # 挪走 ACPI 表之后表要重启才卸下，脚本写 REBOOT REQUIRED。
        @{ Id = 'uninstall.reboot'; From = 'uninstall'; Kind = 'match'; Pattern = '^REBOOT REQUIRED' }
        @{ Id = 'uninstall.summary'; From = 'uninstall'; Kind = 'info'; Pattern = '^(drivers|devices|registry|services|files|ssdt) +: ' }
        @{ Id = 'uninstall.warn'; From = 'uninstall'; Kind = 'info'; Pattern = '^\s*WARNING: ' }
        # ---- 重启之后 ----
        @{ Id = 'gone.rock5t'; From = 'gone'; Kind = 'match'; Pattern = '^UNINS-GONE packages=\d+ rock5t-local=0$' }
        # pl330dma 的去留：驱动库里有别的签名者的包（社区版）时，本项目签名的补丁版一个不留；没有社区版时恰好留一个
        # 补丁版（卸载脚本留下版本最高的那个），三个 DMA 控制器不至于没有驱动。两种情形由步骤算成一行 ok=True。
        @{ Id = 'gone.pl330'; From = 'gone'; Kind = 'match'; Pattern = '^UNINS-PL330-RULE ours=\d+ others=\d+ ok=True$' }
        @{ Id = 'gone.dma'; From = 'gone'; Kind = 'match'; Pattern = '^UNINS-DMA \S+ status=OK problem=0$'; Count = 3 }
        @{ Id = 'gone.gpu'; From = 'gone'; Kind = 'match'; Pattern = '^UNINS-GONE gpu-present=False$' }
        # 测试表的其余设备只记录：判定它们是否消失，要先知道固件自己的表里有没有同名的设备，没有出处。
        @{ Id = 'gone.acpi'; From = 'gone'; Kind = 'info'; Pattern = '^UNINS-ACPI ' }
        @{ Id = 'gone.idd'; From = 'gone'; Kind = 'match'; Pattern = '^UNINS-GONE idd-nodes=0$' }
        @{ Id = 'gone.acpitabl'; From = 'gone'; Kind = 'match'; Pattern = '^UNINS-GONE acpitabl=False$' }
        @{ Id = 'gone.backup'; ForEach = 'backup'; From = 'gone'; Kind = 'match'; Pattern = '^UNINS-BACKUP {bak}$' }
        @{ Id = 'gone.keys'; From = 'gone'; Kind = 'match'; Pattern = '^UNINS-KEY HKLM\\\S+ present=False$'; Count = 5 }
        # ---- 卸载之后的演练 ----
        @{ Id = 'redry.exit'; From = 'redry'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'redry.packages'; From = 'redry'; Kind = 'absent'; Pattern = '^plan: pnputil /delete-driver ' }
        @{ Id = 'redry.devices'; From = 'redry'; Kind = 'absent'; Pattern = '^plan: pnputil /remove-device ' }
        @{ Id = 'redry.services'; From = 'redry'; Kind = 'absent'; Pattern = '^plan: sc\.exe delete ' }
        # plan: remove 一类覆盖旧文件、注册键与测试证书。
        @{ Id = 'redry.remove'; From = 'redry'; Kind = 'absent'; Pattern = '^plan: remove ' }
        @{ Id = 'redry.ssdt'; From = 'redry'; Kind = 'absent'; Pattern = '^plan: move ' }
        @{ Id = 'redry.vulkan'; From = 'redry'; Kind = 'absent'; Pattern = '^plan: .*delete HKLM\\SOFTWARE\\(WOW6432Node\\)?Khronos\\Vulkan\\Drivers ''' }
        @{ Id = 'redry.noleft'; From = 'redry'; Kind = 'absent'; Pattern = '^LEFT ' }
        # 别的厂商的值保持原样：残留报告的 FOREIGN 行数与卸载之前相同。
        @{ Id = 'redry.foreign'; ForEach = 'foreign'; From = 'redry'; Kind = 'match'; Pattern = '^UNINS-FOREIGN {n}$' }
        @{ Id = 'redry.kept'; From = 'redry'; Kind = 'match'; Pattern = '^KEPT ' }
        @{ Id = 'redry.total'; From = 'redry'; Kind = 'info'; Pattern = '^DRYRUN: ' }
        # ---- 重新安装 ----
        @{ Id = 'table.result'; From = 'table'; Kind = 'match'; Pattern = '^RESULT: (OK$|REBOOT PENDING \(exit 3010\))' }
        @{ Id = 'table.exit'; From = 'table'; Kind = 'match'; Pattern = '^exit=(0|3010)$' }
        @{ Id = 'table.reboot'; From = 'table'; Kind = 'info'; Pattern = '^REBOOT REQUIRED' }
        @{ Id = 'resident1.result'; From = 'resident1'; Kind = 'match'; Pattern = '^RESULT: (OK|REBOOT PENDING \(exit 3010\))$' }
        @{ Id = 'resident1.exit'; From = 'resident1'; Kind = 'match'; Pattern = '^exit=(0|3010)$' }
        @{ Id = 'resident1.hotupdate'; From = 'resident1'; Kind = 'info'; Pattern = '^  hotupdate ' }
        @{ Id = 'resident2.result'; From = 'resident2'; Kind = 'match'; Pattern = '^RESULT: OK$' }
        @{ Id = 'resident2.exit'; From = 'resident2'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'verify.result'; From = 'verify'; Kind = 'match'; Pattern = '^RESULT: DRYRUN ' }
        @{ Id = 'verify.exit'; From = 'verify'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'verify.kmd'; From = 'verify'; Kind = 'match'; Pattern = '^  kmd +(skipped|same) ' }
        @{ Id = 'verify.acpi'; From = 'verify'; Kind = 'match'; Pattern = '^  acpi +(skipped|same) ' }
        @{ Id = 'verify.vmon'; From = 'verify'; Kind = 'match'; Pattern = '^  vmon +(skipped|same) ' }
        # 四个附属驱动：包里没有的写 not in the package，同样通过。
        @{ Id = 'verify.hdmirx'; From = 'verify'; Kind = 'match'; Pattern = '^  hdmirx +(skipped |same |not in the package)' }
        @{ Id = 'verify.hdmirxaud'; From = 'verify'; Kind = 'match'; Pattern = '^  hdmirxaud +(skipped |same |not in the package)' }
        @{ Id = 'verify.pl330dma'; From = 'verify'; Kind = 'match'; Pattern = '^  pl330dma +(skipped |same |not in the package)' }
        @{ Id = 'verify.rk3xi2c'; From = 'verify'; Kind = 'match'; Pattern = '^  rk3xi2c +(skipped |same |not in the package)' }
        # 虚拟显示器以组件设备装上，启用；没有旧的根设备。
        @{ Id = 'idd.component'; From = 'idd'; Kind = 'match'; Pattern = '^UNINS-IDD SWD\\DRIVERENUM\\\{[0-9A-Fa-f-]+\}#RK3588IDD&\S+ present=True status=OK problem=0$' }
        @{ Id = 'idd.noroot'; From = 'idd'; Kind = 'absent'; Pattern = '^UNINS-IDD ROOT\\' }
      )
    }
  )
}
