# 视频单元的电源域与时钟：开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板测试"一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-PLAT-PWR'
  Title   = 'Video power: the units stay off at start, report caps while off, power on out of order and off again when idle'
  Minutes = 5
  Visible = 'none'
  Slices  = @(
    # 按需上电：十一个单元开关都按缺省（值不存在即开）时，启动设备一个单元都不上电——节点表与组件表照常建好，上电留到
    # 第一次用到那个单元时，空闲之后由驱动自己下电。步骤：
    # 1. 删开关之前先读一次 gpudiag video units 与板上当前 Parameters\VideoJpege、VideoJpegeCores、VideoRga、VideoRgaCores
    #    （以及服务键非 Parameters 子键即持久状态键的同名覆盖值），按驱动同样的换算规则（取值 2 先看本次启动内核日志里
    #    最近一条该开关的决定行，区分本次消费并刷盘的开、此前已消费写回 0 或刷盘失败的关；仅在取不到本次启动日志时跳过该核；
    #    VideoRgaCores 未选核 0 时核 1 也按关）动态推出四颗副核（VEPU121-1..3 与 RGA3-1）的期望开关状态，核对逐核是否带
    #    switch off 一致（验证真实开关与掩码读数）。
    # 2. 在服务键及其各子键（参数键与持久状态键）里找 VideoEnable、VideoAv1、VideoEnc、VideoJpege、VideoRga、VideoIep，
    #    把找到的值记进板上的还原文件后删掉（保留 VideoLegacy、VideoJpeg、VideoJpegeCores、VideoRgaCores 等板上原值），
    #    核对这六个值一个都不剩；重启 GPU 设备，内核日志要有六行"值不存在、按缺省上电"与动态推导出的 vdec: nodes <N> (
    #    （含节点 0），没有 E 级的 video 行。
    # 3. 读 gpudiag video units 判 0 powered、0 ready（没有单元上电、也没有上电结论），核对删开关后四颗副核的状态，并按
    #    板上当前全部影响节点数的开关与核掩码（VideoEnable、VideoAv1、VideoEnc、VideoLegacy、VideoJpeg、VideoJpege、
    #    VideoJpegeCores、VideoRga、VideoRgaCores、VideoIep；第二引擎 VideoDec1、VideoEnc1 与 RGA3-1 不占节点号）算出期望
    #    节点数 BOOT-NODES-EXPECT n=<N>，捕获为 {boot_nodes} 核对 restart-a:klog 的 vdec: nodes {boot_nodes} ( 与本步
    #    table {boot_nodes} video node(s)；紧接着在任何单元上电前跑 vdecprobe.exe -d3d11caps，判 D3D11 解码能力在 0 powered
    #    下仍报出 H.264（caps_profiles PASS 且 RESULT fail=0），内核日志无拒绝、未就绪与 E 级 video 行。-d3d11caps 的
    #    caps_limits 子项会建解码器触发一次 vdec0 上电，随后等 2 s（超过 RKG_VID_RTPM_IDLE_MS = 100 ms）再读 gpudiag
    #    video units，判回到 0 powered。
    # 4. 乱序上电（确定性占位）：先在脚本进程内预热 gpudiag.ps1，再后台启动 vdecprobe.exe -rga3 -load 30（每 5 ms 提交
    #    RGA3 拷贝持续 30 s，占住 RGA3-0、RGA3-1 与共享父域 PD_VDPU），等到 active 行并由 gpudiag video units 实读到
    #    11 RGA3-0 为 powered（OOO-RGA-HOLD powered=True）之后立即顺序运行 vdecprobe.exe -h264 与 -iep2，并等待占位负载自然
    #    跑满以完成末次护栏与逐字节读回并输出 RESULT（同时记录 OOO-TIMING 各阶段耗时）；判三路探针都 RESULT fail=0、
    #    内核日志命中 vdec0 复用段表行且 refs 含 RGA3-0 位（0x800）、无各单元 power-on refused / could not be powered on /
    #    video unit N: not ready / E 级 video 行；读 gpudiag video units 判 0 VDPU381 ready 且 up >= 2（caps 一次加乱序一次），
    #    11 RGA3-0、12 RGA3-1 与 13 IEP2 各自 ready 且 up >= 1。
    # 5. 等 2 s 空闲后再读一次 gpudiag video units，判全部回到 0 powered，0 VDPU381、11 RGA3-0、12 RGA3-1 与 13 IEP2
    #    都回到 not powered 且 down >= 1。
    # 6. 按还原文件写回原值（上一次中途退出留下的还原文件不覆盖），重启 GPU 设备。
    # 硬件调度开关不影响本片：HwSch 为 1 时节点 0 走硬件调度，视频节点照常报出、走软件调度并按需上电。
    @{
      Name    = 'on-demand'
      Seconds = 270
      Why     = 'measured with these steps on the board: 107.8 s (run 20261210-1857, package 30.26.1210.1844) and 108.9 s (20261211-0107, 30.26.1211.100), plus 91.1 s (20261210-1658) at a 240 s budget; the 51.1 s reading of 20261210-1252 came from the older steps. The two GPU device restarts are a platform constraint: the driver reads the video unit switches only while the GPU device starts, so the boot state after the switches are deleted can only be judged through a restart, and the restore needs another one. The time goes to two GPU device restarts (~17 s), five gpudiag video units reads (~45 s), one vdecprobe -d3d11caps (~15 s) with its kernel log, one deterministic out-of-order step (~40 s: ~8 s gpudiag warm-up + ~1 s rga3 startup + 30 s -rga3 -load 30 overlapping the gpudiag confirmation, -h264 and -iep2, waiting for clean load completion so the final readback and RESULT run) with its kernel log, two 2 s idle waits, and reg save/restore and kernel log fetches; budget 270 s is about two and a half times the measured run'
      Steps   = @(
        @{ Name = 'units-pre'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
            '$svcPath = ''SYSTEM\CurrentControlSet\Services\rk3588gpu'';',
            '$pKey = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($svcPath + ''\Parameters'');',
            'function Read-Dw($k, $n) { if ($null -eq $k) { return @{ K = ''absent''; V = $null } }; $v = $k.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return @{ K = ''absent''; V = $null } }; if ($k.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return @{ K = ''badtype''; V = $v } }; return @{ K = ''dword''; V = [uint32]([int64]$v -band 0xFFFFFFFFL) } };',
            'function Read-StateDw($n) { $sk = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($svcPath); if ($null -eq $sk) { return @{ K = ''absent''; V = $null } }; try { foreach ($sn in $sk.GetSubKeyNames()) { if ($sn -ieq ''Parameters'') { continue }; $sub = $null; try { $sub = $sk.OpenSubKey($sn) } catch { continue }; if ($null -eq $sub) { continue }; try { $r = Read-Dw $sub $n; if ($r.K -ne ''absent'') { return $r } } finally { $sub.Close() } } } finally { $sk.Close() }; return @{ K = ''absent''; V = $null } };',
            '$script:klogCur = $null; $script:klogLoaded = $false;',
            'function Get-BootKlog { if ($script:klogLoaded) { return $script:klogCur }; $script:klogLoaded = $true; $rl = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' log -Tail 100000 *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $idx = -1; for ($i = $rl.Count - 1; $i -ge 0; $i--) { if ($rl[$i] -match ''\] I start device: rk3588gpu '') { $idx = $i; break } }; if ($idx -ge 0) { $script:klogCur = @($rl[$idx..($rl.Count - 1)]); return $script:klogCur }; $lf = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log''; if (Test-Path -LiteralPath $lf) { try { $fs = [IO.FileStream]::new($lf, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)); try { $max = 16L * 1024 * 1024; if ($fs.Length -gt $max) { [void]$fs.Seek($fs.Length - $max, [IO.SeekOrigin]::Begin) }; $sr = [IO.StreamReader]::new($fs, [Text.UTF8Encoding]::new($false)); $fl = @($sr.ReadToEnd() -split ''\r?\n'') } finally { $fs.Dispose() }; $fi = -1; for ($i = $fl.Count - 1; $i -ge 0; $i--) { if ($fl[$i] -match ''\] I start device: rk3588gpu '') { $fi = $i; break } }; if ($fi -ge 0) { $script:klogCur = @($fl[$fi..($fl.Count - 1)]); return $script:klogCur } } catch { } }; $script:klogCur = $rl; return $script:klogCur };',
            'function Eff-Sw($n) { $st = Read-StateDw $n; if ($st.K -eq ''badtype'') { return @{ Eff = 0; Src = ''state-badtype''; Raw = ''state-badtype'' } }; $pr = Read-Dw $pKey $n; if ($pr.K -eq ''absent'') { return @{ Eff = 1; Src = ''default''; Raw = ''absent'' } }; if ($pr.K -eq ''badtype'') { if ($st.K -eq ''dword'') { if ($st.V -eq 1) { return @{ Eff = 1; Src = ''state''; Raw = ''badtype'' } }; if ($st.V -ne 2) { return @{ Eff = 0; Src = ''state''; Raw = ''badtype'' } } } else { return @{ Eff = 0; Src = ''param-badtype''; Raw = ''badtype'' } } } elseif ($pr.V -eq 0) { return @{ Eff = 0; Src = ''param''; Raw = ''0'' } } elseif ($pr.V -eq 1) { return @{ Eff = 1; Src = ''param''; Raw = ''1'' } } elseif ($pr.V -ne 2) { return @{ Eff = 0; Src = ''param-bad''; Raw = ('''' + $pr.V) } }; $kl = Get-BootKlog; $patAll = ''video: switch .*Parameters\\'' + [regex]::Escape($n) + ''(?::| refused:| is not\b)''; $last = $null; for ($i = $kl.Count - 1; $i -ge 0; $i--) { if ($kl[$i] -match $patAll) { $last = $kl[$i]; break } }; if ($null -ne $last) { $patOn = ''video: switch (?:1|absent) from Parameters\\'' + [regex]::Escape($n) + '':|video: switch 2 from Parameters\\'' + [regex]::Escape($n) + '': value written back to 0 and flushed\b''; if ($last -match $patOn) { return @{ Eff = 1; Src = ''klog-on''; Raw = ''2'' } }; return @{ Eff = 0; Src = ''klog-off''; Raw = ''2'' } }; if ($st.K -eq ''dword'' -and $st.V -eq 1) { return @{ Eff = 1; Src = ''state''; Raw = ''2'' } }; if ($st.K -eq ''dword'' -and $st.V -ge 3) { return @{ Eff = 0; Src = ''state-bad''; Raw = ''2'' } }; return @{ Eff = $null; Src = ''unknown-2''; Raw = ''2'' } };',
            '$jpe = Eff-Sw ''VideoJpege''; $jpeMaskD = Read-Dw $pKey ''VideoJpegeCores''; $jpeMask = if ($jpeMaskD.K -ne ''dword'') { 0xF } else { $jpeMaskD.V -band 0xF };',
            '$rga = Eff-Sw ''VideoRga''; $rgaMaskD = Read-Dw $pKey ''VideoRgaCores''; $rgaMask = if ($rgaMaskD.K -ne ''dword'') { 0x3 } else { $m = $rgaMaskD.V -band 0x3; if ($m -eq 0) { 0x3 } else { $m } };',
            'if ($null -ne $pKey) { $pKey.Close() };',
            'function Core-Want($en, $sel) { if (-not $sel) { return $false }; if ($null -eq $en) { return $null }; return ($en -ne 0) };',
            '''CORE-PRE-READ VideoJpege='' + $jpe.Raw + '' eff='' + $(if ($null -eq $jpe.Eff) { ''unknown'' } else { $jpe.Eff }) + '' src='' + $jpe.Src + '' VideoJpegeCores='' + $(if ($jpeMaskD.K -eq ''absent'') { ''absent'' } elseif ($jpeMaskD.K -eq ''badtype'') { ''badtype'' } else { $jpeMaskD.V }) + '' mask=0x'' + (''{0:x}'' -f $jpeMask) + '' VideoRga='' + $rga.Raw + '' eff='' + $(if ($null -eq $rga.Eff) { ''unknown'' } else { $rga.Eff }) + '' src='' + $rga.Src + '' VideoRgaCores='' + $(if ($rgaMaskD.K -eq ''absent'') { ''absent'' } elseif ($rgaMaskD.K -eq ''badtype'') { ''badtype'' } else { $rgaMaskD.V }) + '' mask=0x'' + (''{0:x}'' -f $rgaMask);',
            '$spec = @(@(8,''VEPU121-1'',(Core-Want $jpe.Eff (($jpeMask -band 2) -ne 0))), @(9,''VEPU121-2'',(Core-Want $jpe.Eff (($jpeMask -band 4) -ne 0))), @(10,''VEPU121-3'',(Core-Want $jpe.Eff (($jpeMask -band 8) -ne 0))), @(12,''RGA3-1'',(Core-Want $rga.Eff ((($rgaMask -band 1) -ne 0) -and (($rgaMask -band 2) -ne 0)))));',
            '$ok = 0; $skip = 0; $bad = 0;',
            'foreach ($sp in $spec) { if ($null -eq $sp[2]) { $skip++; ''CORE-PRE-SKIP '' + $sp[0] + '' '' + $sp[1] + '' reason=switch-2-klog-unavailable''; continue }; $ln = ($lines | Where-Object { $_ -match (''^\s*'' + $sp[0] + '' '' + [regex]::Escape($sp[1]) + ''\b'') } | Select-Object -First 1); if ($null -eq $ln) { $bad++; ''CORE-PRE-MISMATCH '' + $sp[0] + '' '' + $sp[1] + '' wantOn='' + $sp[2] + '' actualOn=missing'' } else { $act = -not ($ln -match '',\s*switch off\b''); if ($act -eq $sp[2]) { $ok++ } else { $bad++; ''CORE-PRE-MISMATCH '' + $sp[0] + '' '' + $sp[1] + '' wantOn='' + $sp[2] + '' actualOn='' + $act + '' line='' + $ln.Trim() } } };',
            '''CORE-PRE-CHECK total='' + ($ok + $skip) + '' ok='' + $ok + '' skip='' + $skip + '' mismatch='' + $bad') }
        @{ Name = 'reg-absent'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$root = ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu''; $names = ''VideoEnable'', ''VideoAv1'', ''VideoEnc'', ''VideoJpege'', ''VideoRga'', ''VideoIep''; $f = ''C:\rock5t\tmp\vid-on-demand-restore.txt'';',
            '$keys = @(Get-Item -LiteralPath $root) + @(Get-ChildItem -LiteralPath $root -Recurse -ErrorAction SilentlyContinue); $found = @();',
            'foreach ($k in $keys) { foreach ($n in $names) { $v = $k.GetValue($n, $null); if ($null -ne $v) { $found += ($k.PSPath + ''|'' + $n + ''|'' + $v); ''VDEF found '' + $k.Name + ''\'' + $n + '' = '' + $v } } };',
            'if ($found.Count -gt 0) { Set-Content -LiteralPath $f -Value $found -Encoding utf8 } elseif (Test-Path -LiteralPath $f) { ''VDEF keeping the restore file of an earlier run'' };',
            'foreach ($e in $found) { $p = $e.Split(''|''); Remove-ItemProperty -LiteralPath $p[0] -Name $p[1] };',
            '$left = 0; foreach ($k in $keys) { foreach ($n in $names) { if ($null -ne (Get-Item -LiteralPath $k.PSPath).GetValue($n, $null)) { $left++ } } };',
            '''VDEF saved '' + $found.Count; ''VDEF left '' + $left') }
        @{ Name = 'restart-a'; Action = 'restart-gpu' }
        @{ Name = 'units-boot'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Capture = @{ Name = 'boot_nodes'; Pattern = '^BOOT-NODES-EXPECT n=(?<value>[1-9]\d*)\b' }
          Args = @('-NoProfile', '-Command',
            '$lines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $lines;',
            '$svcPath = ''SYSTEM\CurrentControlSet\Services\rk3588gpu'';',
            '$pKey = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($svcPath + ''\Parameters'');',
            'function Read-Dw($k, $n) { if ($null -eq $k) { return @{ K = ''absent''; V = $null } }; $v = $k.GetValue($n, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames); if ($null -eq $v) { return @{ K = ''absent''; V = $null } }; if ($k.GetValueKind($n) -ne [Microsoft.Win32.RegistryValueKind]::DWord) { return @{ K = ''badtype''; V = $v } }; return @{ K = ''dword''; V = [uint32]([int64]$v -band 0xFFFFFFFFL) } };',
            'function Read-StateDw($n) { $sk = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($svcPath); if ($null -eq $sk) { return @{ K = ''absent''; V = $null } }; try { foreach ($sn in $sk.GetSubKeyNames()) { if ($sn -ieq ''Parameters'') { continue }; $sub = $null; try { $sub = $sk.OpenSubKey($sn) } catch { continue }; if ($null -eq $sub) { continue }; try { $r = Read-Dw $sub $n; if ($r.K -ne ''absent'') { return $r } } finally { $sub.Close() } } } finally { $sk.Close() }; return @{ K = ''absent''; V = $null } };',
            '$script:klogCur = $null; $script:klogLoaded = $false;',
            'function Get-BootKlog { if ($script:klogLoaded) { return $script:klogCur }; $script:klogLoaded = $true; $rl = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' log -Tail 100000 *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $idx = -1; for ($i = $rl.Count - 1; $i -ge 0; $i--) { if ($rl[$i] -match ''\] I start device: rk3588gpu '') { $idx = $i; break } }; if ($idx -ge 0) { $script:klogCur = @($rl[$idx..($rl.Count - 1)]); return $script:klogCur }; $lf = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log''; if (Test-Path -LiteralPath $lf) { try { $fs = [IO.FileStream]::new($lf, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)); try { $max = 16L * 1024 * 1024; if ($fs.Length -gt $max) { [void]$fs.Seek($fs.Length - $max, [IO.SeekOrigin]::Begin) }; $sr = [IO.StreamReader]::new($fs, [Text.UTF8Encoding]::new($false)); $fl = @($sr.ReadToEnd() -split ''\r?\n'') } finally { $fs.Dispose() }; $fi = -1; for ($i = $fl.Count - 1; $i -ge 0; $i--) { if ($fl[$i] -match ''\] I start device: rk3588gpu '') { $fi = $i; break } }; if ($fi -ge 0) { $script:klogCur = @($fl[$fi..($fl.Count - 1)]); return $script:klogCur } } catch { } }; $script:klogCur = $rl; return $script:klogCur };',
            'function Eff-Sw($n) { $st = Read-StateDw $n; if ($st.K -eq ''badtype'') { return @{ Eff = 0; Src = ''state-badtype''; Raw = ''state-badtype'' } }; $pr = Read-Dw $pKey $n; if ($pr.K -eq ''absent'') { return @{ Eff = 1; Src = ''default''; Raw = ''absent'' } }; if ($pr.K -eq ''badtype'') { if ($st.K -eq ''dword'') { if ($st.V -eq 1) { return @{ Eff = 1; Src = ''state''; Raw = ''badtype'' } }; if ($st.V -ne 2) { return @{ Eff = 0; Src = ''state''; Raw = ''badtype'' } } } else { return @{ Eff = 0; Src = ''param-badtype''; Raw = ''badtype'' } } } elseif ($pr.V -eq 0) { return @{ Eff = 0; Src = ''param''; Raw = ''0'' } } elseif ($pr.V -eq 1) { return @{ Eff = 1; Src = ''param''; Raw = ''1'' } } elseif ($pr.V -ne 2) { return @{ Eff = 0; Src = ''param-bad''; Raw = ('''' + $pr.V) } }; $kl = Get-BootKlog; $patAll = ''video: switch .*Parameters\\'' + [regex]::Escape($n) + ''(?::| refused:| is not\b)''; $last = $null; for ($i = $kl.Count - 1; $i -ge 0; $i--) { if ($kl[$i] -match $patAll) { $last = $kl[$i]; break } }; if ($null -ne $last) { $patOn = ''video: switch (?:1|absent) from Parameters\\'' + [regex]::Escape($n) + '':|video: switch 2 from Parameters\\'' + [regex]::Escape($n) + '': value written back to 0 and flushed\b''; if ($last -match $patOn) { return @{ Eff = 1; Src = ''klog-on''; Raw = ''2'' } }; return @{ Eff = 0; Src = ''klog-off''; Raw = ''2'' } }; if ($st.K -eq ''dword'' -and $st.V -eq 1) { return @{ Eff = 1; Src = ''state''; Raw = ''2'' } }; if ($st.K -eq ''dword'' -and $st.V -ge 3) { return @{ Eff = 0; Src = ''state-bad''; Raw = ''2'' } }; return @{ Eff = $null; Src = ''unknown-2''; Raw = ''2'' } };',
            '$hwD = Read-Dw $pKey ''HwSch''; $hwOn = ($hwD.K -eq ''dword'' -and $hwD.V -eq 1);',
            '$swEn = Eff-Sw ''VideoEnable''; $swAv1 = Eff-Sw ''VideoAv1''; $swEnc = Eff-Sw ''VideoEnc''; $swLeg = Eff-Sw ''VideoLegacy''; $swJpg = Eff-Sw ''VideoJpeg'';',
            '$jpe = Eff-Sw ''VideoJpege''; $jpeMaskD = Read-Dw $pKey ''VideoJpegeCores''; $jpeMask = if ($jpeMaskD.K -ne ''dword'') { 0xF } else { $jpeMaskD.V -band 0xF };',
            '$rga = Eff-Sw ''VideoRga''; $rgaMaskD = Read-Dw $pKey ''VideoRgaCores''; $rgaMask = if ($rgaMaskD.K -ne ''dword'') { 0x3 } else { $m = $rgaMaskD.V -band 0x3; if ($m -eq 0) { 0x3 } else { $m } };',
            '$swIep = Eff-Sw ''VideoIep'';',
            'if ($null -ne $pKey) { $pKey.Close() };',
            '$jpeEn = $jpe.Eff; $rgaEn = $rga.Eff;',
            '''CORE-READ VideoJpege='' + $jpe.Raw + '' eff='' + $(if ($null -eq $jpeEn) { ''unknown'' } else { $jpeEn }) + '' src='' + $jpe.Src + '' VideoJpegeCores='' + $(if ($jpeMaskD.K -eq ''absent'') { ''absent'' } elseif ($jpeMaskD.K -eq ''badtype'') { ''badtype'' } else { $jpeMaskD.V }) + '' mask=0x'' + (''{0:x}'' -f $jpeMask) + '' VideoRga='' + $rga.Raw + '' eff='' + $(if ($null -eq $rgaEn) { ''unknown'' } else { $rgaEn }) + '' src='' + $rga.Src + '' VideoRgaCores='' + $(if ($rgaMaskD.K -eq ''absent'') { ''absent'' } elseif ($rgaMaskD.K -eq ''badtype'') { ''badtype'' } else { $rgaMaskD.V }) + '' mask=0x'' + (''{0:x}'' -f $rgaMask);',
            '$spec = @(@(8,''VEPU121-1'',(($jpeEn -eq 1) -and (($jpeMask -band 2) -ne 0))), @(9,''VEPU121-2'',(($jpeEn -eq 1) -and (($jpeMask -band 4) -ne 0))), @(10,''VEPU121-3'',(($jpeEn -eq 1) -and (($jpeMask -band 8) -ne 0))), @(12,''RGA3-1'',(($rgaEn -eq 1) -and (($rgaMask -band 1) -ne 0) -and (($rgaMask -band 2) -ne 0))));',
            '$ok = 0; $bad = 0;',
            'foreach ($sp in $spec) { $ln = ($lines | Where-Object { $_ -match (''^\s*'' + $sp[0] + '' '' + [regex]::Escape($sp[1]) + ''\b'') } | Select-Object -First 1); if ($null -eq $ln) { $bad++; ''CORE-MISMATCH '' + $sp[0] + '' '' + $sp[1] + '' wantOn='' + $sp[2] + '' actualOn=missing'' } else { $act = -not ($ln -match '',\s*switch off\b''); if ($act -eq $sp[2]) { $ok++ } else { $bad++; ''CORE-MISMATCH '' + $sp[0] + '' '' + $sp[1] + '' wantOn='' + $sp[2] + '' actualOn='' + $act + '' line='' + $ln.Trim() } } };',
            '''CORE-SUB-CHECK ok='' + $ok + '' mismatch='' + $bad;',
            '$swAll = @($swEn, $swAv1, $swEnc, $swLeg, $swJpg, $jpe, $rga, $swIep);',
            'if (@($swAll | Where-Object { $null -eq $_.Eff }).Count -gt 0) { $expN = ''unknown''; $nV = ''?''; $nA = ''?''; $nE = ''?''; $nL = ''?''; $nJ = ''?''; $nJe = ''?''; $nR = ''?''; $nI = ''?'' } else { $nV = $swEn.Eff; $nA = if ($nV -ne 0 -and $swAv1.Eff -ne 0) { 1 } else { 0 }; $nE = $swEnc.Eff; $nL = $swLeg.Eff; $nJ = $swJpg.Eff; $nJe = 0; if ($jpeEn -ne 0) { foreach ($b in 1, 2, 4, 8) { if (($jpeMask -band $b) -ne 0) { $nJe++ } } }; $nR = if ($rgaEn -ne 0 -and (($rgaMask -band 1) -ne 0)) { 1 } else { 0 }; $nI = $swIep.Eff; $expN = 1 + $nV + $nA + $nE + $nL + $nJ + $nJe + $nR + $nI };',
            '''BOOT-NODES-EXPECT n='' + $expN + '' hwsch='' + $(if ($hwOn) { 1 } else { 0 }) + '' vdec0='' + $nV + '' av1='' + $nA + '' venc0='' + $nE + '' legacy='' + $nL + ''('' + $swLeg.Raw + ''/'' + $swLeg.Src + '') jpeg='' + $nJ + ''('' + $swJpg.Raw + ''/'' + $swJpg.Src + '') jpege='' + $nJe + ''(mask=0x'' + (''{0:x}'' -f $jpeMask) + '') rga='' + $nR + ''(mask=0x'' + (''{0:x}'' -f $rgaMask) + '') iep='' + $nI') }
        @{ Name = 'd3d11caps'; Session = 'service'; Exe = '{pkg}\vdecprobe.exe'; Args = @('-d3d11caps'); TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'idle-caps'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; ''IDLE-CAPS waited 2 s''') }
        @{ Name = 'units-pre-ooo'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream') }
        @{ Name = 'out-of-order'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 210; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '& ''{pkg}\gpudiag.ps1'' video units | Out-Null;',
            '$rPsi = [Diagnostics.ProcessStartInfo]::new(''{pkg}\vdecprobe.exe'', ''-rga3 -load 30''); $rPsi.UseShellExecute = $false; $rPsi.RedirectStandardOutput = $true; $rPsi.RedirectStandardError = $true;',
            '$rga = [Diagnostics.Process]::Start($rPsi); $rgaErrTask = $rga.StandardError.ReadToEndAsync();',
            '$rgaHead = [Collections.Generic.List[string]]::new(); $active = $false;',
            'while ($null -ne ($ln = $rga.StandardOutput.ReadLine())) { $rgaHead.Add($ln); if ($ln -match ''^INFO load: rga3 active\b'') { $active = $true; break } };',
            'if (-not $active) { $rga.WaitForExit(); $rgaErr = $rgaErrTask.GetAwaiter().GetResult(); ''OOO-RGA-HOLD powered=False reason=no-active-line''; $rgaHead | ForEach-Object { ''RGA-OUT '' + $_ }; if ($rgaErr) { ''RGA-ERR '' + $rgaErr }; exit 1 };',
            '$swLoad = [Diagnostics.Stopwatch]::StartNew();',
            '$rgaTailTask = $rga.StandardOutput.ReadToEndAsync();',
            '$rgaPowered = $false; $rgaLine = '''';',
            'for ($try = 0; $try -lt 15 -and -not $rga.HasExited; $try++) { $uLines = @(& { $sw = [IO.StringWriter]::new(); $co = [Console]::Out; [Console]::SetOut($sw); try { $so = @(& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream) } finally { [Console]::SetOut($co) }; $sw.ToString() -split ''\r?\n''; $so }); $hit = ($uLines | Where-Object { $_ -match ''^\s*11 RGA3-0\b.*,\s*powered;'' } | Select-Object -First 1); if ($null -ne $hit) { $rgaPowered = $true; $rgaLine = $hit.Trim(); break }; Start-Sleep -Milliseconds 100 };',
            '$holdMs = [int]$swLoad.ElapsedMilliseconds;',
            '''OOO-RGA-HOLD powered='' + $rgaPowered + '' hold_ms='' + $holdMs + $(if ($rgaLine) { '' line='' + $rgaLine } else { '''' });',
            'if (-not $rgaPowered) { $rga.WaitForExit(); $rgaTail = $rgaTailTask.GetAwaiter().GetResult(); $rgaErr = $rgaErrTask.GetAwaiter().GetResult(); $rgaHead | ForEach-Object { ''RGA-OUT '' + $_ }; ($rgaTail -split "`r?`n") | ForEach-Object { ''RGA-OUT '' + $_ }; if ($rgaErr) { ''RGA-ERR '' + $rgaErr }; exit 1 };',
            '$hOut = @(& ''{pkg}\vdecprobe.exe'' -h264 *>&1 | Out-String -Stream); $hExit = $LASTEXITCODE; $h264Ms = [int]$swLoad.ElapsedMilliseconds; $h264Alive = -not $rga.HasExited;',
            '$iOut = @(& ''{pkg}\vdecprobe.exe'' -iep2 *>&1 | Out-String -Stream); $iExit = $LASTEXITCODE; $iep2Ms = [int]$swLoad.ElapsedMilliseconds; $iep2Alive = -not $rga.HasExited;',
            '$rgaTail = $rgaTailTask.GetAwaiter().GetResult(); $rgaErr = $rgaErrTask.GetAwaiter().GetResult(); $rga.WaitForExit(); $rgaMs = [int]$swLoad.ElapsedMilliseconds;',
            '''OOO-TIMING hold_ms='' + $holdMs + '' h264_done_ms='' + $h264Ms + '' h264_rga_alive='' + $h264Alive + '' iep2_done_ms='' + $iep2Ms + '' iep2_rga_alive='' + $iep2Alive + '' rga_done_ms='' + $rgaMs;',
            '$rgaAll = @($rgaHead) + @($rgaTail -split "`r?`n");',
            '$rRes = ($rgaAll | Where-Object { $_ -match ''^RESULT '' } | Select-Object -Last 1);',
            '$hRes = ($hOut | Where-Object { $_ -match ''^RESULT '' } | Select-Object -Last 1);',
            '$iRes = ($iOut | Where-Object { $_ -match ''^RESULT '' } | Select-Object -Last 1);',
            '''OOO-RGA '' + $rRes; ''OOO-H264 '' + $hRes; ''OOO-IEP2 '' + $iRes;',
            'if ($rga.ExitCode -ne 0) { $rgaAll | ForEach-Object { ''RGA-OUT '' + $_ }; if ($rgaErr) { ''RGA-ERR '' + $rgaErr } };',
            'if ($hExit -ne 0) { $hOut | ForEach-Object { ''H264-OUT '' + $_ } };',
            'if ($iExit -ne 0) { $iOut | ForEach-Object { ''IEP2-OUT '' + $_ } }') }
        @{ Name = 'units-after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream') }
        @{ Name = 'idle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', 'Start-Sleep -Seconds 2; ''IDLE waited 2 s''') }
        @{ Name = 'units-idle'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '& ''{pkg}\gpudiag.ps1'' video units *>&1 | Out-String -Stream') }
        @{ Name = 'reg-restore'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command',
            '$f = ''C:\rock5t\tmp\vid-on-demand-restore.txt''; $n = 0;',
            'if (Test-Path -LiteralPath $f) { foreach ($e in @(Get-Content -LiteralPath $f)) { $p = $e.Split(''|''); New-ItemProperty -LiteralPath $p[0] -Name $p[1] -PropertyType DWord -Value ([uint32]$p[2]) -Force | Out-Null; $n++ }; Remove-Item -LiteralPath $f };',
            '$q = Get-ItemProperty -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters'' -ErrorAction SilentlyContinue;',
            '''VDEF restored '' + $n;',
            '''VDEF now VideoEnable='' + $(if ($null -eq $q.VideoEnable) { ''absent'' } else { $q.VideoEnable }) + '' VideoAv1='' + $(if ($null -eq $q.VideoAv1) { ''absent'' } else { $q.VideoAv1 }) + '' VideoEnc='' + $(if ($null -eq $q.VideoEnc) { ''absent'' } else { $q.VideoEnc }) + '' VideoJpege='' + $(if ($null -eq $q.VideoJpege) { ''absent'' } else { $q.VideoJpege }) + '' VideoRga='' + $(if ($null -eq $q.VideoRga) { ''absent'' } else { $q.VideoRga }) + '' VideoIep='' + $(if ($null -eq $q.VideoIep) { ''absent'' } else { $q.VideoIep })') }
        @{ Name = 'restart-end'; Action = 'restart-gpu' }
      )
      Checks  = @(
        @{ Id = 'pre-core-read'; From = 'units-pre'; Kind = 'info'; Pattern = '^CORE-PRE-READ ' }
        @{ Id = 'pre-core-sub-ok'; From = 'units-pre'; Kind = 'match'; Pattern = '^CORE-PRE-CHECK total=4 ok=[0-4] skip=[0-4] mismatch=0$' }
        @{ Id = 'pre-core-sub-mismatch'; From = 'units-pre'; Kind = 'absent'; Pattern = '^CORE-PRE-MISMATCH ' }
        @{ Id = 'saved'; From = 'reg-absent'; Kind = 'info'; Pattern = '^VDEF (saved|found|keeping) ' }
        @{ Id = 'left'; From = 'reg-absent'; Kind = 'match'; Pattern = '^VDEF left 0$' }
        @{ Id = 'vdec0-default'; From = 'restart-a:klog'; Kind = 'match'; Pattern = 'video: switch absent from Parameters\\VideoEnable: powering the video unit ' }
        @{ Id = 'av1-default'; From = 'restart-a:klog'; Kind = 'match'; Pattern = 'video: switch absent from Parameters\\VideoAv1: powering the av1 unit ' }
        @{ Id = 'enc-default'; From = 'restart-a:klog'; Kind = 'match'; Pattern = 'video: switch absent from Parameters\\VideoEnc: powering encoder core 0 ' }
        @{ Id = 'jpe-default'; From = 'restart-a:klog'; Kind = 'match'; Pattern = 'video: switch absent from Parameters\\VideoJpege: powering the jpege core 0 ' }
        @{ Id = 'rga-default'; From = 'restart-a:klog'; Kind = 'match'; Pattern = 'video: switch absent from Parameters\\VideoRga: powering the rga3 core 0 ' }
        @{ Id = 'iep-default'; From = 'restart-a:klog'; Kind = 'match'; Pattern = 'video: switch absent from Parameters\\VideoIep: powering the iep2 unit ' }
        @{ Id = 'boot-nodes-expect'; From = 'units-boot'; Kind = 'info'; Pattern = '^BOOT-NODES-EXPECT ' }
        @{ Id = 'boot-nodes'; From = 'restart-a:klog'; Kind = 'match'; Pattern = 'vdec: nodes {boot_nodes} \(' }
        @{ Id = 'boot-table-nodes'; From = 'units-boot'; Kind = 'match'; Pattern = '^\s*table\s+{boot_nodes} video node\(s\),' }
        @{ Id = 'boot-err'; From = 'restart-a:klog'; Kind = 'absent'; Pattern = '\] E video' }
        @{ Id = 'boot-none'; From = 'units-boot'; Kind = 'match'; Pattern = 'unit\(s\), 0 powered, 0 ready$' }
        @{ Id = 'boot-vdec0'; From = 'units-boot'; Kind = 'match'; Pattern = '0 VDPU381 +no conclusion yet' }
        @{ Id = 'boot-core-read'; From = 'units-boot'; Kind = 'info'; Pattern = '^CORE-READ ' }
        @{ Id = 'boot-core-sub-ok'; From = 'units-boot'; Kind = 'match'; Pattern = '^CORE-SUB-CHECK ok=4 mismatch=0$' }
        @{ Id = 'boot-core-sub-mismatch'; From = 'units-boot'; Kind = 'absent'; Pattern = '^CORE-MISMATCH ' }
        @{ Id = 'caps-h264'; From = 'd3d11caps'; Kind = 'match'; Pattern = '^INFO  caps_profiles: profile\[[0-9]+\] H\.264 ' }
        @{ Id = 'caps-profiles'; From = 'd3d11caps'; Kind = 'match'; Pattern = '^TEST caps_profiles +PASS' }
        @{ Id = 'caps-result'; From = 'd3d11caps'; Kind = 'match'; Pattern = '^RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'caps-refused'; From = 'd3d11caps:klog'; Kind = 'absent'; Pattern = 'video: (([a-z0-9 ]+ )?power-on|vdpu get) refused:|could not be powered on|video unit [0-9]+: not ready:' }
        @{ Id = 'caps-err'; From = 'd3d11caps:klog'; Kind = 'absent'; Pattern = '\] E video' }
        @{ Id = 'pre-ooo-none'; From = 'units-pre-ooo'; Kind = 'match'; Pattern = 'unit\(s\), 0 powered, ' }
        @{ Id = 'ooo-rga-hold'; From = 'out-of-order'; Kind = 'match'; Pattern = '^OOO-RGA-HOLD powered=True\b' }
        @{ Id = 'ooo-timing'; From = 'out-of-order'; Kind = 'info'; Pattern = '^OOO-TIMING ' }
        @{ Id = 'ooo-rga-result'; From = 'out-of-order'; Kind = 'match'; Pattern = '^OOO-RGA RESULT pass=[1-9]\d* fail=0 skip=0 exit=0( |$)' }
        @{ Id = 'ooo-h264-result'; From = 'out-of-order'; Kind = 'match'; Pattern = '^OOO-H264 RESULT pass=[1-9]\d* fail=0 exit=0( |$)' }
        @{ Id = 'ooo-iep2-result'; From = 'out-of-order'; Kind = 'match'; Pattern = '^OOO-IEP2 RESULT pass=[1-9]\d* fail=0 skip=0 exit=0( |$)' }
        @{ Id = 'ooo-vdec0-seg'; From = 'out-of-order:klog'; Kind = 'match'; Pattern = 'video: vdec0 power-on: common segment held \(refs 0x[0-9a-f]*[89a-f][0-9a-f]{2}\), segment table' }
        @{ Id = 'ooo-log'; From = 'out-of-order:klog'; Kind = 'info'; Pattern = 'video: rtpm: mode ' }
        @{ Id = 'ooo-refused'; From = 'out-of-order:klog'; Kind = 'absent'; Pattern = 'video: (([a-z0-9 ]+ )?power-on|vdpu get) refused:|could not be powered on|video unit [0-9]+: not ready:' }
        @{ Id = 'video-err'; From = 'out-of-order:klog'; Kind = 'absent'; Pattern = '\] E video' }
        @{ Id = 'after-ready'; From = 'units-after'; Kind = 'match'; Pattern = '0 VDPU381 +ready in [0-9]+ ms' }
        @{ Id = 'after-up'; From = 'units-after'; Kind = 'match'; Pattern = '0 VDPU381 .*up ([2-9]|[1-9][0-9]+),' }
        @{ Id = 'after-rga-ready'; From = 'units-after'; Kind = 'match'; Pattern = '11 RGA3-0 +ready in [0-9]+ ms' }
        @{ Id = 'after-rga-up'; From = 'units-after'; Kind = 'match'; Pattern = '11 RGA3-0 .*up [1-9][0-9]*,' }
        @{ Id = 'after-rga1-ready'; From = 'units-after'; Kind = 'match'; Pattern = '12 RGA3-1 +ready in [0-9]+ ms' }
        @{ Id = 'after-rga1-up'; From = 'units-after'; Kind = 'match'; Pattern = '12 RGA3-1 .*up [1-9][0-9]*,' }
        @{ Id = 'after-iep-ready'; From = 'units-after'; Kind = 'match'; Pattern = '13 IEP2 +ready in [0-9]+ ms' }
        @{ Id = 'after-iep-up'; From = 'units-after'; Kind = 'match'; Pattern = '13 IEP2 .*up [1-9][0-9]*,' }
        @{ Id = 'idle-none'; From = 'units-idle'; Kind = 'match'; Pattern = 'unit\(s\), 0 powered, ' }
        @{ Id = 'idle-vdec0'; From = 'units-idle'; Kind = 'match'; Pattern = '0 VDPU381 .*ready in [0-9]+ ms; .*not powered' }
        @{ Id = 'idle-down'; From = 'units-idle'; Kind = 'match'; Pattern = '0 VDPU381 .*down [1-9][0-9]*,' }
        @{ Id = 'idle-rga0'; From = 'units-idle'; Kind = 'match'; Pattern = '11 RGA3-0 .*ready in [0-9]+ ms; .*not powered' }
        @{ Id = 'idle-rga-down'; From = 'units-idle'; Kind = 'match'; Pattern = '11 RGA3-0 .*down [1-9][0-9]*,' }
        @{ Id = 'idle-rga1'; From = 'units-idle'; Kind = 'match'; Pattern = '12 RGA3-1 .*ready in [0-9]+ ms; .*not powered' }
        @{ Id = 'idle-rga1-down'; From = 'units-idle'; Kind = 'match'; Pattern = '12 RGA3-1 .*down [1-9][0-9]*,' }
        @{ Id = 'idle-iep2'; From = 'units-idle'; Kind = 'match'; Pattern = '13 IEP2 .*ready in [0-9]+ ms; .*not powered' }
        @{ Id = 'idle-iep-down'; From = 'units-idle'; Kind = 'match'; Pattern = '13 IEP2 .*down [1-9][0-9]*,' }
        @{ Id = 'restored'; From = 'reg-restore'; Kind = 'info'; Pattern = '^VDEF (restored|now) ' }
      )
    }
  )
}
