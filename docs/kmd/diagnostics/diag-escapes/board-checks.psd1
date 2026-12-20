# 诊断类 Escape 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-DIAG-DESC'
  Title   = 'Diagnostic escapes: the admin check at each escape, the physical-address switch and the log directory ACL'
  Minutes = 3
  # 两个切片都不出画面（Menu、桌面与测试程序的绘制都不受这两个切片影响）。
  Visible = 'none'
  Slices  = @(
    # 管理级码在 Escape 现场的复核，以及 0x811 READ_PHYS、0x812 WRITE_PHYS 的开关 Parameters\DiagPhysAccess。
    # 诊断类切片：开关在运行中改，不重启（驱动在每一笔 0x811、0x812 判定之前重读这个值）。组首由切片写成 0（读回核对），
    # 组末写回原值，中途不重启。
    #   1. 已提升的管理员（ssh 会话）经 0x811 读 CRU 窗口的常开地址：开关为 0 时被拒，拒绝行写出值名与取值。
    #   2. 运行中把开关改成 1：同一笔 0x811 不再被拒（不重启 GPU 设备），内核日志另有状态变化的那一行。
    #   3. 同一个码由受限令牌的非提升进程发：设备由它自己建、管理员位为 0，拒绝行仍是 admin rights。gpudiag 开头的
    #      GET_STATE（0x800，管理级）先被拒；gpudiag 遇到这一拒绝只打一行 note，照常发 0x811，所以输出里先是 note 行、
    #      再是 ERROR: rphys 行，内核日志里 GET_STATE 与 READ_PHYS 各有一行 refused at admin rights。
    #   4. 经 ssh 的 gpudiag state 照常通过：开关只管 0x811、0x812 两个码。
    @{
      Name     = 'escape-policy'
      Minutes  = 4
      # 实测：PASS 37.3 s（20261208-0048）；失败的那几次到 146.6 s（20261207-1136），因为受限令牌那一步与各
      # gpudiag 步骤各跑到自己的上限。预算按失败情形给 180 s。
      Seconds  = 200
      Why      = 'platform constraint: the driver logs each escape refusal (step and code) once per driver load and only counts later ones, so one GPU device restart (about 20 s) after the save step makes the refusals of this slice the first ones; measured 37.3 s in the PASS run 20261208-0048 and up to 146.6 s in the failing runs (20261207-1136), where the limited-token step and the gpudiag calls run to their own limits; 200 s covers both and the restart'
      Steps    = @(
        # 组首把开关写成 0 并记下原值；0 是驱动缺省，但安装脚本给板上常设 1（log-acl 判据要求的那个值），而本片要测
        # 开关为 0 时 0x811 被拒，所以写 0 是构造前提、不是写缺省值本身。切片末尾把原值写回，不把 0 留给后面的 log-acl。
        @{ Name = 'save'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command',
             '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $p = ''C:\rock5t\tmp\diagphys-before.txt''; $v = Get-ItemProperty -LiteralPath $k -Name DiagPhysAccess -ErrorAction SilentlyContinue; $raw = if ($null -eq $v) { ''absent'' } else { $v.DiagPhysAccess }; Set-Content -LiteralPath $p -Value $raw -Encoding ascii; New-ItemProperty -LiteralPath $k -Name DiagPhysAccess -PropertyType DWord -Value 0 -Force | Out-Null; $n = (Get-ItemProperty -LiteralPath $k -Name DiagPhysAccess).DiagPhysAccess; ''PCR-PHYS before='' + $raw + '' set='' + $n') }
        # 驱动对同一拒绝步骤、同一个码每次加载只记第一行（escape.c 的 RkgEscRefuseV），之后只计数：同一次加载里更早有过
        # 同样的拒绝时（同一次运行的其他切片、上一次运行本片），phys 与 standard 的日志窗口里等不到那一行（开发板实测
        # 时 standard-klog 一行都没有）。所以存下原值之后先重启一次 GPU 设备，本片的两次拒绝就是这次加载的第一次。
        @{ Name = 'restart'; Action = 'restart-gpu' }
        # gpudiag.ps1 开头是 #Requires -Version 7.0（Windows PowerShell 5.1 下报 ScriptRequiresUnmatchedPSVersion、输出为空），
        # 所以每一步都写明 PowerShell 7 的绝对路径。
        @{ Name = 'phys'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
           Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'rphys', '0xFD7C0000', '1') }
        # 运行中改开关（诊断类）：组首写入的 0 改成 1，不重启 GPU 设备。reg query 的结果与内核的状态变化行分别核对。
        @{ Name = 'enable'; Session = 'service'; Exe = 'reg.exe'; TimeoutSec = 60
           Args = @('add', 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters', '/v', 'DiagPhysAccess', '/t', 'REG_DWORD', '/d', '1', '/f') }
        @{ Name = 'enabled'; Session = 'service'; Exe = 'reg.exe'; TimeoutSec = 60
           Args = @('query', 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters', '/v', 'DiagPhysAccess') }
        @{ Name = 'phys-on'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120; KernelLog = $true
           Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'rphys', '0xFD7C0000', '1') }
        # runas /trustlevel:0x20000 建一个受限令牌的进程，不要口令；它不等子进程结束，所以先把子命令写进一个 .cmd
        # （重定向到临时文件），起 runas（-Wait 只等 runas 自己，不等子进程）。临时目录不用日志目录：日志目录的表只给
        # SYSTEM 与 Administrators，受限令牌写不进去。
        # 驱动的拒绝行在受限进程发 escape 时写，那时 runas 已经返回：内核日志窗口放在这一步，这一步起完 runas 再每 0.5 秒
        # 看一次输出文件，见到拒绝行（或满 100 秒）才结束，窗口因此盖住受限进程发 escape 的时刻。放在下一步 standard 上
        # 时，受限进程在两步之间就做完了，窗口里一行都没有（开发板实测：standard 第一次读就已有输出，窗口 0 字节）。
        @{ Name = 'runas'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 130; KernelLog = $true
           Args = @('-NoProfile', '-Command', '$out = Join-Path $env:TEMP ''rkg-standard-escape.txt''; Remove-Item -LiteralPath $out -ErrorAction SilentlyContinue; $cmd = Join-Path $env:TEMP ''rkg-standard-escape.cmd''; Set-Content -LiteralPath $cmd -Encoding ascii -Value (@(''@"C:\Program Files\PowerShell\7\pwsh.exe" -NoProfile -File "{pkg}\gpudiag.ps1" rphys 0xFD7C0000 1 -LogDir "%TEMP%" > "'', $out, ''" 2>&1'') -join ''''); $p = Start-Process -PassThru -Wait -FilePath runas.exe -ArgumentList ''/trustlevel:0x20000'', (''"'' + $cmd + ''"''); ''RUNAS exit='' + $p.ExitCode; $w = [Diagnostics.Stopwatch]::StartNew(); $seen = $false; while (-not $seen -and $w.Elapsed.TotalSeconds -lt 100) { $seen = (Test-Path -LiteralPath $out) -and [bool](Select-String -LiteralPath $out -SimpleMatch -Pattern ''driver status 0xC0000022'' -Quiet); if (-not $seen) { Start-Sleep -Milliseconds 500 } }; ''RUNAS-WAIT seen='' + $seen + '' ms='' + [int]$w.Elapsed.TotalMilliseconds') }
        # 受限进程把输出写进临时文件；上一步已等到拒绝行，这一步读出来核文字（WaitFor 留作兜底，每 2 秒重读一次）。
        @{ Name = 'standard'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
           WaitFor = @{ Pattern = 'ERROR: rphys: driver status 0xC0000022'; TimeoutSec = 110; IntervalSec = 2 }
           Args = @('-NoProfile', '-Command', '$out = Join-Path $env:TEMP ''rkg-standard-escape.txt''; if (Test-Path -LiteralPath $out) { Get-Content -LiteralPath $out } else { ''no output from the standard-user call yet'' }') }
        @{ Name = 'state'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
           Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'state') }
        # 组末写回原值：原值为 absent 时删掉这个值，否则按原值写回，再读回并删掉临时文件。
        @{ Name = 'restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command',
             '$k = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters''; $p = ''C:\rock5t\tmp\diagphys-before.txt''; $raw = if (Test-Path -LiteralPath $p) { (Get-Content -LiteralPath $p -Raw).Trim() } else { ''missing'' }; if ($raw -eq ''absent'') { Remove-ItemProperty -LiteralPath $k -Name DiagPhysAccess -ErrorAction SilentlyContinue } elseif ($raw -ne ''missing'') { New-ItemProperty -LiteralPath $k -Name DiagPhysAccess -PropertyType DWord -Value ([int]$raw) -Force | Out-Null }; $v = Get-ItemProperty -LiteralPath $k -Name DiagPhysAccess -ErrorAction SilentlyContinue; $now = if ($null -eq $v) { ''absent'' } else { $v.DiagPhysAccess }; Remove-Item -LiteralPath $p -ErrorAction SilentlyContinue; ''PCR-PHYS before='' + $raw + '' restored='' + $now') }
      )
      Checks   = @(
        @{ Id = 'set-off'; From = 'save'; Kind = 'match'; Pattern = '^PCR-PHYS before=(absent|0|1) set=0$' }
        @{ Id = 'restored'; From = 'restore'; Kind = 'info'; Pattern = '^PCR-PHYS before=' }
        @{ Id = 'refused'; From = 'phys'; Kind = 'match'; Pattern = '^ERROR: rphys: driver status 0xC0000022 \(STATUS_ACCESS_DENIED, EACCES\)$' }
        @{ Id = 'hint'; From = 'phys'; Kind = 'match'; Pattern = 'READ_PHYS and WRITE_PHYS are off: set Parameters\\DiagPhysAccess = 1' }
        @{ Id = 'klog-off'; From = 'phys:klog'; Kind = 'match'; Pattern = 'escape READ_PHYS \(0x811\) refused at diag phys access: Parameters\\DiagPhysAccess 0x0 \(want REG_DWORD 1, read again for this escape\)' }
        @{ Id = 'enabled'; From = 'enabled'; Kind = 'match'; Pattern = '^\s+DiagPhysAccess\s+REG_DWORD\s+0x1$' }
        @{ Id = 'klog-change'; From = 'phys-on:klog'; Kind = 'match'; Pattern = 'escape diag phys access: Parameters\\DiagPhysAccess off \(the value is not 1\) -> on \(0x0 -> 0x1\); 0x811 and 0x812 read the switch again for each escape, no GPU device restart needed' }
        @{ Id = 'accepted'; From = 'phys-on'; Kind = 'match'; Pattern = '^rphys: OK$' }
        @{ Id = 'standard-refused'; From = 'standard'; Kind = 'match'; Pattern = '^ERROR: rphys: driver status 0xC0000022 \(STATUS_ACCESS_DENIED, EACCES\)$' }
        # 拒绝行里的设备是 RtlStringCbVPrintfA 按 %p 打的：16 位大写十六进制，没有 0x 前缀（开发板上读作
        # device FFFFDB8E0401F1A0），所以判据按 16 个十六进制字符匹配。
        @{ Id = 'standard-klog'; From = 'runas:klog'; Kind = 'match'; Pattern = 'escape READ_PHYS \(0x811\) refused at admin rights: device [0-9a-fA-F]{16} was not created by an elevated administrator' }
        @{ Id = 'state'; From = 'state'; Kind = 'match'; Pattern = '^state: OK$' }
        @{ Id = 'phys-lines'; From = 'phys'; Kind = 'info'; Pattern = '^(ERROR|  hint|>? ?READ_PHYS)' }
        @{ Id = 'phys-on-lines'; From = 'phys-on'; Kind = 'info'; Pattern = '^(ERROR|  hint|rphys|  0xFD7C0000 = )' }
        # 受限令牌那一步的原文：开头 GET_STATE 被拒的 note 行与 READ_PHYS 的拒绝行，内核日志里两个码各自的拒绝行
        @{ Id = 'standard-lines'; From = 'standard'; Kind = 'info'; Pattern = '^(note|ERROR|  hint|no output)' }
        @{ Id = 'standard-klog-lines'; From = 'runas:klog'; Kind = 'info'; Pattern = 'refused at |admin 0' }
      )
    }
    # GPU 日志目录 C:\rock5t\gpu\logs 的访问控制表：断开继承，只有 SYSTEM（S-1-5-18）与 Administrators（S-1-5-32-544）
    # 两条完全控制的 Allow，属主是 S-1-5-32-544。普通用户（S-1-5-32-545）、所有人（S-1-1-0）与已验证用户（S-1-5-11）
    # 连读也不给：文件里有内核地址。按 SID 与 IsInherited 输出，与系统语言无关；通用权限的继承项显示为数字，按 INFO 行人工核对。
    # 另核两个安装时写下的驱动开关，它们是设备启动之前写、由驱动读一次的值：
    #   Parameters\LiveLog 为 REG_DWORD 0x1（为 0 时开发板读不到内核日志文件）；
    #   Parameters\DiagPhysAccess 为 REG_DWORD 0x1，且 0x811 读 CRU 窗口的常开地址成功（为 0 时所有经 0x811 的读数被拒）。
    # 0xE08 对来宾只交头五项在主机单测里核对（要起一个来宾才能上板），不在本切片。
    @{
      Name   = 'log-acl'
      Minutes = 2
      # 开发板实测 7.9 s（PASS，20261208-0048；此前 13.8 s、30.1 s 的读数更早）。
      Seconds = 30
      Steps  = @(
        @{ Name = 'acl'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', '$a = Get-Acl -LiteralPath C:\rock5t\gpu\logs; ''ACL protected '' + $a.AreAccessRulesProtected; ''ACL owner '' + $a.GetOwner([Security.Principal.SecurityIdentifier]).Value; $a.Access | ForEach-Object { ''ACE '' + $_.IdentityReference.Translate([Security.Principal.SecurityIdentifier]).Value + '' '' + $_.FileSystemRights + '' '' + $_.AccessControlType + '' inherited '' + $_.IsInherited }') }
        @{ Name = 'livelog'; Session = 'service'; Exe = 'reg.exe'; TimeoutSec = 60
          Args = @('query', 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters', '/v', 'LiveLog') }
        @{ Name = 'physaccess'; Session = 'service'; Exe = 'reg.exe'; TimeoutSec = 60
          Args = @('query', 'HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters', '/v', 'DiagPhysAccess') }
        @{ Name = 'rphys'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-File', '{pkg}\gpudiag.ps1', 'rphys', '0xFD7C0000', '1') }
      )
      Checks = @(
        @{ Id = 'system'; From = 'acl'; Kind = 'match'; Pattern = '^ACE S-1-5-18 FullControl Allow inherited False$' }
        @{ Id = 'admin'; From = 'acl'; Kind = 'match'; Pattern = '^ACE S-1-5-32-544 FullControl Allow inherited False$' }
        @{ Id = 'protected'; From = 'acl'; Kind = 'match'; Pattern = '^ACL protected True$' }
        @{ Id = 'owner'; From = 'acl'; Kind = 'match'; Pattern = '^ACL owner S-1-5-32-544$' }
        @{ Id = 'no-user-allow'; From = 'acl'; Kind = 'absent'; Pattern = '^ACE (S-1-5-32-545|S-1-1-0|S-1-5-11) .* Allow' }
        @{ Id = 'no-other-allow'; From = 'acl'; Kind = 'absent'; Pattern = '^ACE (?!S-1-5-18 |S-1-5-32-544 )[^ ]+ .* Allow' }
        @{ Id = 'livelog'; From = 'livelog'; Kind = 'match'; Pattern = '^\s+LiveLog\s+REG_DWORD\s+0x1$' }
        @{ Id = 'physaccess'; From = 'physaccess'; Kind = 'match'; Pattern = '^\s+DiagPhysAccess\s+REG_DWORD\s+0x1$' }
        @{ Id = 'rphys'; From = 'rphys'; Kind = 'match'; Pattern = '^rphys: OK$' }
        @{ Id = 'entries'; From = 'acl'; Kind = 'info'; Pattern = '^(ACE|ACL) ' }
        @{ Id = 'phys-line'; From = 'rphys'; Kind = 'info'; Pattern = '^  0xFD7C0000 = ' }
      )
    }
  )
}
