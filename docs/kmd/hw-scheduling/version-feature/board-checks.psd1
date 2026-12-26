# 接口版本与特性握手的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板测试"一节的"缺省状态"一段，判据汇总表也在那里。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'KMD-HWS-VER'
  Title   = 'Hardware scheduling is reported from the default state and the OS decides enablement'
  Minutes = 1
  Visible = 'none'
  # 只列本模块自己实现开关读取、握手判定与节点三个位的文件，两份 INF 的缺省值是本模块的输入。
  Paths   = @('driver/ddi.c', 'driver/ddi_ctx.c', 'driver/ddi_misc.c', 'driver/hwq.h', 'driver/hwq_calc.c', 'driver/rk3588gpu.inf', 'driver/rk3588gpu-mcdm.inf')
  Slices  = @(
    # 从缺省状态验证：不写开关、不重启 GPU 设备。
    # state 步（服务会话，只读）：读 Parameters\HwSch 与持久状态键里的同名值、读本次驱动加载的内核日志
    #   （从最后一个 'rk3588gpu <ver> loaded (WDDM ' 行起），并运行 kmtprobe -wddm27caps。打印的 HWSCH-REG 是
    #   两个键的取值，HWSCH-BIND 是推出的结论：声明了就该 HwSchEnabled=1、节点 0 报 sched 1/1/0；系统不允许就该
    #   HwSchEnabled=0、节点 0 报 0/0/0（HwSchEnabledByDefault 只记录，那是系统的缺省策略）。
    # 板上被手工写成 0（显式关）、2（一次性）或 3（只询问）时本片判 SKIP：那不是缺省状态。
    # 预算：读两个键不到 1 s、读日志文件不到 5 s、kmtprobe -wddm27caps 不到 5 s，45 s 留给慢启动（板上尚未实测整片用时）。
    @{
      Name    = 'default-on'
      Seconds = 45
      Why     = 'budget: two registry reads under 1 s, the kernel log file read under 5 s and one kmtprobe -wddm27caps run under 5 s; 45 s leaves margin for slow starts (not measured as a whole on the board yet)'
      Steps   = @(
        @{ Name = 'state'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 40
           Args = @('-NoProfile', '-Command',
             '$root = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu''; $pk = $root + ''\Parameters'';',
             '$pki = Get-Item -LiteralPath $pk -ErrorAction SilentlyContinue; $pv = ''absent'';',
             'if ($null -ne $pki -and @($pki.GetValueNames()) -contains ''HwSch'') { $pv = $(if ($pki.GetValueKind(''HwSch'') -eq [Microsoft.Win32.RegistryValueKind]::DWord) { "$([uint32]$pki.GetValue(''HwSch''))" } else { ''invalid'' }) };',
             '$ps = ''absent'';',
             'foreach ($k in @(Get-ChildItem -LiteralPath $root -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.PSPath -ne $pki.PSPath })) { if (@($k.GetValueNames()) -contains ''HwSch'') { $ps = $(if ($k.GetValueKind(''HwSch'') -eq [Microsoft.Win32.RegistryValueKind]::DWord) { "$([uint32]$k.GetValue(''HwSch''))" } else { ''invalid'' }); break } };',
             '"HWSCH-REG params=$pv pers=$ps";',
             '$f = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log''; $t = '''';',
             'if (Test-Path -LiteralPath $f) { $s = [IO.File]::Open($f, ''Open'', ''Read'', ''ReadWrite''); try { $t = (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } };',
             '"HWSCH-LOG present=$([int]($t.Length -gt 0))";',
             '$lines = $t -split "`r?`n"; $from = 0; for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match ''rk3588gpu .* loaded \(WDDM '') { $from = $i } };',
             '$tt = @($lines[$from..($lines.Count-1)]) -join "`n";',
             '@($tt -split "`n" | Where-Object { $_ -match ''hwsch: |feature: HWSCH |ddi: GetNodeMetadata node 0 '' }) | Select-Object -Last 12;',
             '$os = ''none''; $mf = @([regex]::Matches($tt, ''feature: HWSCH os enabled (?<v>[01])'')); if ($mf.Count -gt 0) { $os = $mf[$mf.Count-1].Groups[''v''].Value };',
             '$decl = [int]($tt -match ''hwsch: hardware scheduling declared on node 0 '');',
             '$m0 = @([regex]::Matches($tt, ''ddi: GetNodeMetadata node 0 adapter 0 -> 0x[0-9a-f]+ \(engine type 1, name "GPU CSF", sched (?<a>\d)/(?<b>\d)/(?<c>\d)\)''));',
             '$n0 = ''none''; if ($m0.Count -gt 0) { $g = $m0[$m0.Count-1].Groups; $n0 = $g[''a''].Value + ''/'' + $g[''b''].Value + ''/'' + $g[''c''].Value };',
             '$caps = @(& ''{pkg}\kmtprobe-arm64.exe'' -wddm27caps *>&1 | Out-String -Stream); $caps;',
             '$ct = $caps -join "`n"; $sup = -1; $ena = -1; $bydef = -1;',
             'if ($ct -match ''HwSchSupported=(\d)'') { $sup = [int]$Matches[1] }; if ($ct -match ''HwSchEnabled=(\d)'') { $ena = [int]$Matches[1] }; if ($ct -match ''HwSchEnabledByDefault=(\d)'') { $bydef = [int]$Matches[1] };',
             '$want = ''0/0/0''; if ($decl -eq 1) { $want = ''1/1/0'' };',
             '$all = [int]($sup -eq 1 -and $os -ne ''none'' -and ([int]$os -eq $decl) -and $m0.Count -gt 0 -and $n0 -ceq $want -and $ena -eq $decl);',
             '"HWSCH-BIND params=$pv os=$os declared=$decl node0=$n0 supported=$sup enabled=$ena bydefault=$bydef all=$all"')
           Capture = @(
             @{ Name = 'os'; Pattern = 'feature: HWSCH os enabled (?<value>[01])'; Premise = 'the driver under test asks the OS about hardware scheduling in StartDevice (new driver) and the kernel log covers the current driver load (Parameters\LiveLog = 1)' }
           ) }
      )
      SkipWhen = @(
        @{ Id = 'override'; From = 'state'; Present = @('(?m)^HWSCH-REG params=(?:0|2|3|invalid)')
           Text = 'Parameters\HwSch is explicitly 0 (off), 2 (one-shot) or 3 (query only) on the board, or its type is not REG_DWORD; the default-on state was not tested' }
        @{ Id = 'no-log'; From = 'state'; Present = @('(?m)^HWSCH-LOG present=0')
           Text = 'the kernel log file is missing on the board: set Parameters\LiveLog = 1 and restart the GPU device, then run this slice again' }
      )
      Checks  = @(
        @{ Id = 'reg'; From = 'state'; Kind = 'info'; Pattern = '^HWSCH-REG ' }
        @{ Id = 'handshake'; From = 'state'; Kind = 'info'; Pattern = 'feature: HWSCH ' }
        @{ Id = 'declared'; From = 'state'; Kind = 'info'; Pattern = 'hwsch: hardware scheduling (declared|not declared)' }
        @{ Id = 'caps'; From = 'state'; Kind = 'info'; Pattern = 'HwSchSupported=' }
        @{ Id = 'bind'; From = 'state'; Kind = 'match'
           Pattern = '^HWSCH-BIND params=(?:absent|1) os=[01] declared=[01] node0=(?:0/0/0|1/1/0) supported=1 enabled=[01] bydefault=[01] all=1$' }
      )
    }
  )
}
