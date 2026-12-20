# 休眠平台前提的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明与数值出处写在同目录 testing.md 的“开发板判据”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 三个切片都不出画面：state 只读系统设置与事件日志；两个真休眠切片运行时板子已断电、画面由固件与恢复程序控制。
# 三个切片都从驱动包根运行 hiber-diag.ps1（{pkg}\hiber-diag.ps1；tools\build.ps1 出包时把 tools\board\hiber-diag.ps1
#   复制到包根）。不从板上的 C:\rock5t\gpu\tools\board\ 取：驱动包与 install-gpu.ps1 都不写那个目录，那里的脚本
#   不随包更新，可能缺失或是旧版。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# state 只读：在 Windows 上运行 hiber-diag.ps1，核对本板睡眠方式的现状（S1～S3 与 S0 低电量待机不可用、休眠与快速
#   启动关着）。不需要人在场，不改设置，不重启。数值出处是 README.md 的“现在能不能用”“休眠的现状”（开发板实测
#   powercfg /a）。powercfg 不列出某个状态时脚本写 unknown，与“不可用”不矛盾，两种都收。
#
# hibernate-default 与 hibernate-resumecapable 读一次真休眠之后、恢复失败重启进 Windows 的系统日志。默认转储设置下
#   休眠结束断电、按电源键先尝试恢复，恢复失败后重启，下次进 Windows 记 volmgr 161、BugCheckProgress 0x00040049，
#   末行 resume-dump-failed；ResumeCapable = 0 时恢复走到内核后蓝屏 0x133 并写出完整转储（volmgr 162），没有 161。
#
# 两个真休眠切片之前的人工循环不在切片里：运行器没有“休眠断电、按电源键、从 Armbian 切回 Windows”这一步。
#   循环按 testing.md 的“上板步骤”（默认）与“实验 3”（ResumeCapable = 0）：开休眠并关快速启动；在 Armbian
#   里备份 /etc/fstab 并给 Windows 分区那一行加 noauto；设一次性从 Windows 启动；在 Windows 里把 shutdown /h 之前的
#   时刻写进 C:\rock5t\tmp\hib\since.txt，然后 shutdown /h。板子自己断电（蓝绿灯闪烁后转绿灯常亮），按电源键，
#   开机进 Armbian；在 Armbian 里只读看 hiberfil.sys 的文件头（HIBR 或 WAKE），再重启开发板进入 Windows。
#   切片只做恢复后的读数与清理（关休眠；ResumeCapable 取值那一组另删除该值）。文件头、硬盘计数与蓝屏画面在 Armbian
#   里的读数按“上板步骤”记录，不在这里判定。
# 会断电，需要人在场（两个切片的 Attended 写明）。整板动作失败后的处理照 docs/install/setup/recovery/README.md：
#   蓝屏后进不去 Windows 时在 Armbian 下按该节恢复；恢复不了的先取 live 内核转储，再按需用 recover.sh。
# 不改 ResumeCapable 的缺省：hibernate-resumecapable 只读恢复后的日志并删除运行前自设的值，不写缺省值。
@{
  Schema  = 2
  Module  = 'KMD-HIB-PLAT'
  Title   = 'Platform sleep limits, and the system logs after a real hibernation with the default dump setup and with ResumeCapable = 0'
  Minutes = 1
  Visible = 'none'
  # 本模块的代码是退出固件前静默 NVMe 控制器的实验程序；诊断脚本归开发板辅助脚本（TST-HLP-SCRPT），按改动选判据
  # 文件时只看实验程序。
  Paths   = @('tools/board/efi/nvmequiesce/')
  Slices  = @(
    # 只读：hiber-diag 的末行判读随板上历史事件变化（没有 -Since 时看全部事件），只记录；要判的是 README 里已上板
    # 确认的四条平台结论与两个开关。
    @{
      Name    = 'state'
      Minutes = 1
      # 开发板实测 9.2 s（PASS，20261207-0750）。
      Seconds = 30
      Steps   = @(
        @{ Name = 'diag'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\hiber-diag.ps1') }
      )
      Checks  = @(
        @{ Id = 'exit'; From = 'diag'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 's1'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER powercfg_s1=(no|unknown)$' }
        @{ Id = 's2'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER powercfg_s2=(no|unknown)$' }
        @{ Id = 's3'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER powercfg_s3=(no|unknown)$' }
        @{ Id = 's0'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER powercfg_s0_low_power_idle=(no|unknown)$' }
        @{ Id = 'hibernate'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER hibernate_enabled=(0|missing)$' }
        @{ Id = 'faststartup'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER hiberboot_enabled=(0|missing)$' }
        @{ Id = 'verdict'; From = 'diag'; Kind = 'info'; Pattern = '^HIBER verdict=' }
      )
    }
    # 默认转储设置下的一次真休眠：恢复失败落在转储栈第二次初始化，161 的 progress 是本板实测的 0x00040049，
    # 切回 Windows 是冷启动。切片在人工循环之后运行，读取 -Since 窗口内的 161、27 与末行判读。
    @{
      Name     = 'hibernate-default'
      Minutes  = 10
      Attended = 'Do the real hibernation in testing.md first (hibernate on, fast startup off, fstab noauto, one-time boot, shutdown /h, power key, boot back); save the shutdown time to C:\rock5t\tmp\hib\since.txt.'
      # 开始之前核对两样：人工循环写下的时刻在 since.txt 里、包根的诊断脚本在（不写开关、不重启）。
      Preflight = @{
        Steps  = @(
          @{ Name = 'pf'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
             Args = @('-NoProfile', '-Command',
               '$p = ''C:\rock5t\tmp\hib\since.txt''; $s = if (Test-Path -LiteralPath $p) { (Get-Content -LiteralPath $p -Raw) } else { $null }; if ($null -eq $s) { ''PF since=missing'' } elseif ($s.Trim() -eq '''') { ''PF since=empty'' } else { ''PF since='' + $s.Trim() }; if (Test-Path -LiteralPath ''{pkg}\hiber-diag.ps1'') { ''PF script=ok'' } else { ''PF script=missing'' }') }
        )
        Checks = @(
          @{ Id = 'since'; From = 'pf'; Kind = 'match'; Pattern = '^PF since=\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}$' }
          @{ Id = 'script'; From = 'pf'; Kind = 'match'; Pattern = '^PF script=ok$' }
        )
      }
      Steps    = @(
        # 子进程运行诊断脚本（脚本以 exit 结束，放在子进程里才不会带走本步的输出）；-Since 取人工循环写下的时刻。
        @{ Name = 'diag'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$s = (Get-Content -LiteralPath ''C:\rock5t\tmp\hib\since.txt'' -Raw).Trim(); if (-not $s) { throw ''since.txt is empty'' }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\hiber-diag.ps1'' -Since $s *>&1 | ForEach-Object { [string]$_ }; exit $LASTEXITCODE') }
        # 测完关休眠并读回；快速启动随休眠关闭。powercfg 返回时两个值可能还没改完，这一步用 WaitFor 重复到
        # 读回 0，不写固定 sleep。
        @{ Name = 'off'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          WaitFor = @{ Pattern = '^HIBR-OFF hibernate_enabled=(0|missing) hiberboot_enabled=(0|missing)$'; TimeoutSec = 90; IntervalSec = 2 }
          Args = @('-NoProfile', '-Command',
            'powercfg /h off; $h = Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Control\Power'' -Name HibernateEnabled -ErrorAction SilentlyContinue; $f = Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Session Manager\Power'' -Name HiberbootEnabled -ErrorAction SilentlyContinue; ''HIBR-OFF hibernate_enabled={0} hiberboot_enabled={1}'' -f $(if ($null -eq $h) { ''missing'' } else { $h.HibernateEnabled }), $(if ($null -eq $f) { ''missing'' } else { $f.HiberbootEnabled })') }
      )
      Checks   = @(
        @{ Id = 'exit'; From = 'diag'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'since'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER since=\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}$' }
        @{ Id = 'dump-stack'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER volmgr_161=count=[1-9]\d* last=\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} progress=0x00040049$' }
        @{ Id = 'verdict'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER verdict=resume-dump-failed progress=0x00040049$' }
        @{ Id = 'cold'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER kernel_boot_27=count=[1-9]\d* last=\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} boot_type=0$' }
        @{ Id = 'off'; From = 'off'; Kind = 'match'; Pattern = '^HIBR-OFF hibernate_enabled=(0|missing) hiberboot_enabled=(0|missing)$' }
      )
    }
    # ResumeCapable = 0 的同一次真休眠（实验 3）：恢复走到内核后蓝屏 DPC_WATCHDOG_VIOLATION (0x133)，完整转储写成功，
    # 开机没有 161。切片核对恢复后的日志，删除运行前自设的值并关休眠；缺省值不动。
    @{
      Name     = 'hibernate-resumecapable'
      Minutes  = 15
      Attended = 'With approval, do experiment 3 in testing.md first (set ResumeCapable to 0, reboot, hibernate, press the power key, boot back) and write the shutdown time to C:\rock5t\tmp\hib\since.txt.'
      # 同 hibernate-default：开始之前核对 since.txt 里的时刻与包根的诊断脚本（不写开关、不重启）。
      Preflight = @{
        Steps  = @(
          @{ Name = 'pf'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
             Args = @('-NoProfile', '-Command',
               '$p = ''C:\rock5t\tmp\hib\since.txt''; $s = if (Test-Path -LiteralPath $p) { (Get-Content -LiteralPath $p -Raw) } else { $null }; if ($null -eq $s) { ''PF since=missing'' } elseif ($s.Trim() -eq '''') { ''PF since=empty'' } else { ''PF since='' + $s.Trim() }; if (Test-Path -LiteralPath ''{pkg}\hiber-diag.ps1'') { ''PF script=ok'' } else { ''PF script=missing'' }') }
        )
        Checks = @(
          @{ Id = 'since'; From = 'pf'; Kind = 'match'; Pattern = '^PF since=\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}$' }
          @{ Id = 'script'; From = 'pf'; Kind = 'match'; Pattern = '^PF script=ok$' }
        )
      }
      Steps    = @(
        @{ Name = 'diag'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$s = (Get-Content -LiteralPath ''C:\rock5t\tmp\hib\since.txt'' -Raw).Trim(); if (-not $s) { throw ''since.txt is empty'' }; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File ''{pkg}\hiber-diag.ps1'' -Since $s *>&1 | ForEach-Object { [string]$_ }; exit $LASTEXITCODE') }
        # 先记下循环期间生效的取值，再删除这个值并读回（关休眠在下一步）。
        @{ Name = 'cleanup'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$k = ''HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl''; $v = Get-ItemProperty -LiteralPath $k -Name ResumeCapable -ErrorAction SilentlyContinue; ''HIBR-RCAP before={0}'' -f $(if ($null -eq $v) { ''absent'' } else { $v.ResumeCapable }); Remove-ItemProperty -LiteralPath $k -Name ResumeCapable -ErrorAction SilentlyContinue; $still = Get-ItemProperty -LiteralPath $k -Name ResumeCapable -ErrorAction SilentlyContinue; ''HIBR-RCAP after={0}'' -f $(if ($null -eq $still) { ''absent'' } else { ''present'' })') }
        # 关休眠并读回；powercfg 返回时两个值可能还没改完，WaitFor 重复到读回 0，不写固定 sleep。
        @{ Name = 'off'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          WaitFor = @{ Pattern = '^HIBR-OFF hibernate_enabled=(0|missing) hiberboot_enabled=(0|missing)$'; TimeoutSec = 90; IntervalSec = 2 }
          Args = @('-NoProfile', '-Command',
            'powercfg /h off; $h = Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Control\Power'' -Name HibernateEnabled -ErrorAction SilentlyContinue; $f = Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Session Manager\Power'' -Name HiberbootEnabled -ErrorAction SilentlyContinue; ''HIBR-OFF hibernate_enabled={0} hiberboot_enabled={1}'' -f $(if ($null -eq $h) { ''missing'' } else { $h.HibernateEnabled }), $(if ($null -eq $f) { ''missing'' } else { $f.HiberbootEnabled })') }
      )
      Checks   = @(
        @{ Id = 'exit'; From = 'diag'; Kind = 'match'; Pattern = '^exit=0$' }
        @{ Id = 'since'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER since=\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}$' }
        # 没有恢复失败时的 161；恢复时的蓝屏转储写成功（162）；蓝屏代码来自验证记录里的实验 3。
        @{ Id = 'no-161'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER volmgr_161=count=0 last=none progress=none$' }
        @{ Id = 'dump-written'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER volmgr_162=count=[1-9]\d* last=\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}$' }
        @{ Id = 'bugcheck'; From = 'diag'; Kind = 'match'; Pattern = '^HIBER kernel_power_41=count=[1-9]\d* .*bugcheck=(0x00000133|0x133)$' }
        @{ Id = 'rcap-before'; From = 'cleanup'; Kind = 'match'; Pattern = '^HIBR-RCAP before=0$' }
        @{ Id = 'rcap-after'; From = 'cleanup'; Kind = 'match'; Pattern = '^HIBR-RCAP after=absent$' }
        @{ Id = 'off'; From = 'off'; Kind = 'match'; Pattern = '^HIBR-OFF hibernate_enabled=(0|missing) hiberboot_enabled=(0|missing)$' }
        @{ Id = 'verdict'; From = 'diag'; Kind = 'info'; Pattern = '^HIBER verdict=' }
      )
    }
  )
}
