# run-kshim.ps1：编译并运行本机内核垫片 kshim（test\kshim\）的单测：MSVC x64 用户态，/W4 /WX /fsanitize=address，0 警告才算过。
#   1. 编译 test_kshim_self.exe（kshim 与它的单测），运行正向用例：逐条 ok/FAIL，末行 RESULT: PASS。
#   2. 死亡用例：按 test_kshim_self.exe --list-death 的表，每个用例在子进程里运行两次——去掉缺陷（clean）须以 0 退出并
#      写出 "DEATH <名字> clean: survived"；带上缺陷（defect）须以表中的退出码（ASan 为 1，kshim 违例为 70）退出、
#      输出含表中的文字。两次都对才记一条 ok：既证明能抓住缺陷，也证明不是无条件失败。
#   3. 链接探针：test_kshim_link.c 调用 kshim 未实现的 ZwFlushKey，链接须失败，并由本脚本转写出写明函数名的 KSHIM-LINK 行。
#   4. 生产驱动的状态机测试 test_kmd_*.exe：测试源文件、test\kshim\kmd_stub.c 与 driver\ 下全部 .c（Omit 列出的除外，它们
#      由测试源文件里的桩替代）一起链接，正向用例的判定同 1。驱动源文件之间的引用几乎连成一片（任取一个 .c 求链接
#      闭包都是全部源文件），因此整份链接，不逐个函数给桩。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST-KMD
#
# 用法（pwsh 7，电脑上，不碰板子）：
#   pwsh -NoProfile -File test\run-kshim.ps1            缺省开 ASan（tools\ci\host-ci.py 即如此调用，不带参数）
#   pwsh -NoProfile -File test\run-kshim.ps1 -NoAsan    不开 ASan：产物另放 noasan\，靠 ASan 报错判定的死亡用例
#                                                       （表中退出码为 1 的）不运行、计入 skipped；只在排查 ASan 本身时用
#   -IncludeKnownDefects   test_kmd_* 也运行查出生产代码已知缺陷的用例（缺省不运行，各打一行 "SKIP <用例>: known driver
#                          defect <简述>"）。这些用例在缺陷修好之前是失败的，只在核对缺陷或验证修复时用
#   -Only <程序名,...>     只编译、运行列出的程序（例如 -Only test_kmd_mem）；链接探针只在不给 -Only 时运行
# 产物（test\out\kshim\，-NoAsan 时 test\out\kshim\noasan\）：
#   build\<程序>.exe、build\<程序>.cl.log   编译产物与编译输出
#   <程序>.txt                               正向用例的全部输出
#   death\<用例>-clean.txt、-defect.txt      死亡用例两次运行的输出
# 末行：SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)，-NoAsan 时括号内再加 ", no ASan, <k> death case(s) skipped"，
# 有跳过的已知缺陷用例时括号内最后再加 ", <j> known-defect case(s) skipped"（-IncludeKnownDefects 时不跳过，没有这一段）；
# 失败时 SELFTEST-KSHIM: FAIL (<n> ok, <m> FAIL, <w> warnings)。退出码 0 / 1，tools\ci\host-ci.py 与 run-changed.ps1 按退出码判定。
#
# 生产内核源文件接入 kshim（只加包含路径与编译选项，源文件不改）：在下面 $programs 中加一项，Srcs 写测试源文件；
# Driver = $true 时另链接 driver\ 下全部 .c，Omit 写其中改由测试给桩的源文件。编译选项 $kshimFlags 的每一项的用途见
# test\kshim\kshim_wdk.h 开头，驱动程序另加 $driverFlags。链接时缺的内核函数按 KSHIM-LINK 行逐个写出，在 test\kshim
# 中实现，或在 kmd_stub.c、测试源文件中给出桩函数。
[CmdletBinding(PositionalBinding = $false)]
param(
  [switch]$NoAsan,               # 关闭 ASan；缺省开
  [switch]$IncludeKnownDefects,  # test_kmd_* 也运行查出生产代码已知缺陷的用例
  [string[]]$Only                # 只编译、运行这些程序
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run-kshim.ps1'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out\kshim'
if ($NoAsan) { $out = Join-Path $out 'noasan' }   # 两种编译的产物分开放，互不覆盖
$bin = Join-Path $out 'build'
$deathDir = Join-Path $out 'death'
New-Item -ItemType Directory -Force $out, $bin, $deathDir | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
function Save-Lines([string]$Path, [string[]]$Lines) { [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n"), $utf8) }

# ---- 1. 编译环境 ----------------------------------------------------------------------------------------------------
$env:VSLANG = '1033'
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
. (Join-Path $PSScriptRoot 'hostcl.ps1')   # Invoke-HostCl：按源文件缓存目标文件；-Asan 加 /fsanitize=address 并把 ASan 运行库目录加进 PATH
Merge-DuplicateEnvironment
$null = Import-VcVars64 -CacheDir (Join-Path $PSScriptRoot 'out\vcvars')

# WDK 与 SDK 的头取工作区 if_re\packages 下的 NuGet 包（与 test\compile-kernel-one.ps1 同一批包；x64 与 ARM64 两个
# WDK 包的 km\、shared\ 头逐字节相同，哪个在就用哪个）。
# NuGet 包根优先读环境变量 RK3588GPU_NUGET_ROOT，不设时取仓库相邻目录 ..\if_re\packages（写法同 tools\build.ps1）。
$pkgs = if ($env:RK3588GPU_NUGET_ROOT) { [IO.Path]::GetFullPath($env:RK3588GPU_NUGET_ROOT) } else { [IO.Path]::GetFullPath((Join-Path $root '..\if_re\packages')) }
$wdk = @('Microsoft.Windows.WDK.x64.10.0.26100.6584', 'Microsoft.Windows.WDK.ARM64.10.0.26100.6584') |
  ForEach-Object { Join-Path $pkgs "$_\c\Include\10.0.26100.0" } | Where-Object { Test-Path -LiteralPath (Join-Path $_ 'km\ntddk.h') } |
  Select-Object -First 1
$sdkShared = Join-Path $pkgs 'Microsoft.Windows.SDK.CPP.10.0.26100.1\c\Include\10.0.26100.0\shared'
if (-not $wdk -or -not (Test-Path -LiteralPath (Join-Path $sdkShared 'ntdef.h'))) {
  throw "WDK 10.0.26100 headers not found under $pkgs (need Microsoft.Windows.WDK.x64 or .ARM64 10.0.26100.6584 and Microsoft.Windows.SDK.CPP.10.0.26100.1)"
}

# 包含路径的次序：kshim 的同名头最前；WDK 版本根目录供 kshim_wdk.h 以 <km/ntddk.h> 取原件；km、SDK shared、WDK shared
# 同内核构建；driver\ 最后（driver\video.h 与 km\video.h 同名，dispmprt.h 的 <video.h> 要取到后者）。
$kshimInc = @((Join-Path $root 'test\kshim\inc'), $wdk, (Join-Path $wdk 'km'), $sdkShared, (Join-Path $wdk 'shared'), (Join-Path $root 'driver'))
# 宏的用途见 kshim_wdk.h 开头；DXGKDDI_INTERFACE_VERSION、RKG_DDI_LEVEL、RKG_WDDM 取 driver\rk3588gpu.vcxproj 的缺省（接口级别 30）。
$kshimFlags = @('/nologo', '/W4', '/WX', '/utf-8', '/Od', '/Zi', '/Zp8',
  '/D_AMD64_', '/DAMD64', '/D_KERNEL_MODE=1', '/DDECLSPEC_IMPORT=', '/DRELOCATABLE_USER_SHARED_DATA', '/DGPUWIN_HOST_KSHIM=1',
  '/DNTDDI_VERSION=0xA000010', '/D_WIN32_WINNT=0x0A00', '/DWINVER=0x0A00', '/DWINNT=1',
  '/DDXGKDDI_INTERFACE_VERSION=DXGKDDI_INTERFACE_VERSION_WDDM3_0', '/DRKG_DDI_LEVEL=30', '/DRKG_WDDM=1') +
  ($kshimInc | ForEach-Object { "/I$_" })
$kshimSrcs = @('test\kshim\kshim_mem.c', 'test\kshim\kshim_sync.c', 'test\kshim\kshim_mmio.c', 'test\kshim\kshim_sched.c', 'test\kshim\kshim_os.c')

# 驱动源文件的编译另加的选项：dispout_calc.c 是不含内核头的纯函数文件，直接调用 memset；主机编译定义了 _KERNEL_MODE，
# 驱动的纯头因此不包含 <stdint.h> 一类用户态头，这个源文件里也就没有 memset 的声明（C4013）。强制包含 UCRT 的 string.h
# 补上声明，不改生产源文件；其余源文件经 ntddk.h 本来就包含它。
$driverFlags = @('/FIstring.h')
$driverSrcs = @(Get-ChildItem -LiteralPath (Join-Path $root 'driver') -Filter '*.c' -File | Sort-Object Name |
  ForEach-Object { "driver\$($_.Name)" })

# 单测程序：Srcs 与 kshim 一起链接；Death 为 $true 的程序支持 --list-death / --death（见 test_kshim_self.c 开头）。
# Driver 为 $true 的程序另链接 $driverSrcs（去掉 Omit）；Srcs 含 kmd_stub.c（驱动用到、kshim 不实现的内核函数的桩与
# 测试共用的检查函数）。带 -IncludeKnownDefects 时运行加参数 --known-defects。各程序测什么写在测试源文件开头。
$kmdStub = 'test\kshim\kmd_stub.c'
$programs = @(
  @{ Name = 'test_kshim_self'; Srcs = @('test\kshim\test_kshim_self.c'); Death = $true }
  @{ Name = 'test_kmd_mem'; Srcs = @('test\kshim\test_kmd_mem.c', $kmdStub); Driver = $true; Omit = @('driver\gem.c'); Death = $false }
  @{ Name = 'test_kmd_disp'; Srcs = @('test\kshim\test_kmd_disp.c', $kmdStub); Driver = $true; Omit = @(); Death = $false }
  # 测试源文件直接包含 dispout_vidpn.c 以调用其中的 static 函数，整份链接里去掉这一个源文件，免得重复定义
  @{ Name = 'test_kmd_dispback'; Srcs = @('test\kshim\test_kmd_dispback.c', $kmdStub); Driver = $true; Omit = @('driver\dispout_vidpn.c'); Death = $false }
  @{ Name = 'test_kmd_video'; Srcs = @('test\kshim\test_kmd_video.c', $kmdStub); Driver = $true; Omit = @(); Death = $false }
  @{ Name = 'test_kmd_vidpwr'; Srcs = @('test\kshim\test_kmd_vidpwr.c', $kmdStub); Driver = $true; Omit = @(); Death = $false }
  # test_kmd_sched 按主题拆成骨架 test_kmd_sched.c 加 7 份（共用头 test_kmd_sched.h，拆分方案 v2 #18），一起链成一个程序
  @{ Name = 'test_kmd_sched'; Srcs = @('test\kshim\test_kmd_sched.c', 'test\kshim\test_kmd_sched_tdr.c', 'test\kshim\test_kmd_sched_slot.c',
      'test\kshim\test_kmd_sched_oom.c', 'test\kshim\test_kmd_sched_reset.c', 'test\kshim\test_kmd_sched_term.c',
      'test\kshim\test_kmd_sched_state.c', 'test\kshim\test_kmd_sched_csg.c', $kmdStub); Driver = $true; Omit = @(); Death = $false }
  @{ Name = 'test_kmd_reg'; Srcs = @('test\kshim\test_kmd_reg.c', $kmdStub); Driver = $true; Omit = @(); Death = $false }
  @{ Name = 'test_kmd_diag'; Srcs = @('test\kshim\test_kmd_diag.c', $kmdStub); Driver = $true; Omit = @(); Death = $false }
  # 不链接 driver\：读的是两个 INF 的原文，核对 HardwareInformation.* 的落点（软件键）与五个值（名字、类型、内容）。
  # 只包含 driver\dispout_calc.h 的常量（纯头），取"驱动报给系统的那一段光圈段"作 qwMemorySize 的期望值。
  @{ Name = 'test_inf_hardwareinfo'; Srcs = @('test\kshim\test_inf_hardwareinfo.c'); Death = $false }
  @{ Name = 'test_kmd_dispext'; Srcs = @('test\kshim\test_kmd_dispext.c', $kmdStub); Driver = $true; Omit = @(); Death = $false }
)
if ($Only) {
  $want = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
  $programs = @($programs | Where-Object { $want -contains $_.Name })
}

$warnRx = '\b(warning|error) [A-Z]+\d+'
$ok = 0; $bad = 0; $warnTotal = 0; $skipped = 0
$knownSkipped = 0   # test_kmd_* 打 "SKIP <用例>: known driver defect" 的用例数（缺省不运行的已知缺陷用例）

# 编译并链接一个程序；返回 cl 与链接的全部输出，$LASTEXITCODE 为退出码。Extra 是追加的编译选项。
function Build-KshimProgram([string]$Name, [string[]]$Srcs, [string[]]$Extra = @()) {
  $all = @($Srcs + $kshimSrcs | ForEach-Object { Join-Path $root $_ })
  $clArgs = $kshimFlags + $Extra + @("/Fe$bin\$Name.exe", "/Fo$bin\", "/Fd$bin\$Name.pdb") + $all
  $o = @(Invoke-HostCl $clArgs -Asan:(-not $NoAsan))
  $code = $LASTEXITCODE
  Save-Lines (Join-Path $bin "$Name.cl.log") (@("cl.exe $($clArgs -join ' ')", "exit $code") + $o)
  $global:LASTEXITCODE = $code
  $o
}

# 链接缺的外部符号（LNK2019/LNK2001）转写为一行：符号名与引用它的函数取行中的 ASCII 标识符，中英文的 cl 输出都适用。
function Get-MissingApi([string[]]$Lines) {
  $filler = @('unresolved', 'external', 'symbol', 'referenced', 'in', 'function')
  foreach ($l in $Lines) {
    $m = [regex]::Match($l, 'LNK20(19|01)\s*:(.*)$')
    if (-not $m.Success) { continue }
    $ids = @([regex]::Matches($m.Groups[2].Value, '[A-Za-z_][A-Za-z0-9_@$?]*') | ForEach-Object { $_.Value } | Where-Object { $filler -notcontains $_ })
    if ($ids.Count) {
      $where = if ($ids.Count -gt 1) { "referenced in $($ids[1])" } else { 'referenced' }
      "KSHIM-LINK: kernel API $($ids[0]) $where is not implemented by kshim; implement it in test\kshim or define a stub in the test"
    }
  }
}

# 运行子进程，限时；标准输出与标准错误合在一起返回，ASan 的报告在标准错误里。子进程绑定大核 HighQoS。
function Invoke-Child([string]$Exe, [string[]]$ArgList, [int]$TimeoutMs) {
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $p = [Diagnostics.Process]::Start($psi)
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'pcore' $p.Id }
  $so = $p.StandardOutput.ReadToEndAsync()
  $se = $p.StandardError.ReadToEndAsync()
  $timedOut = -not $p.WaitForExit($TimeoutMs)
  if ($timedOut) { $p.Kill($true); $p.WaitForExit() }
  $text = ($so.Result + "`n" + $se.Result) -replace "`e\[[0-9;]*m", ''
  [pscustomobject]@{ Exit = $(if ($timedOut) { -1 } else { $p.ExitCode }); TimedOut = $timedOut; Lines = @($text -split "`r?`n" | Where-Object { $_ -ne '' }) }
}

# 并行执行一批短时子进程（大核 HighQoS），返回按原索引映射的结果表。
function Invoke-ChildBatch([object[]]$Specs, [int]$Limit, [int]$TimeoutMs) {
  $res = @{}
  if (-not $Specs.Count) { return $res }
  $q = [Collections.Generic.Queue[object]]::new()
  foreach ($sp in $Specs) { $q.Enqueue($sp) }
  $running = [Collections.Generic.List[object]]::new()
  $cap = [Math]::Max(1, [Math]::Min($Limit, $Specs.Count))
  try {
    while ($q.Count -gt 0 -or $running.Count -gt 0) {
      while ($q.Count -gt 0 -and $running.Count -lt $cap) {
        $sp = $q.Dequeue()
        $psi = [Diagnostics.ProcessStartInfo]::new($sp.Exe)
        foreach ($a in $sp.Args) { $psi.ArgumentList.Add($a) }
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $p = [Diagnostics.Process]::Start($psi)
        if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'pcore' $p.Id }
        $running.Add([pscustomobject]@{
          Key = $sp.Key; Proc = $p
          Out = $p.StandardOutput.ReadToEndAsync(); Err = $p.StandardError.ReadToEndAsync()
          Start = [Diagnostics.Stopwatch]::StartNew()
        })
      }
      $any = $false
      for ($i = $running.Count - 1; $i -ge 0; $i--) {
        $r = $running[$i]
        $timedOut = $false
        if (-not $r.Proc.HasExited) {
          if ($r.Start.ElapsedMilliseconds -lt $TimeoutMs) { continue }
          $timedOut = $true
          try { $r.Proc.Kill($true) } catch { }
        }
        $r.Proc.WaitForExit()
        $text = ($r.Out.GetAwaiter().GetResult() + "`n" + $r.Err.GetAwaiter().GetResult()) -replace "`e\[[0-9;]*m", ''
        $ec = if ($timedOut) { -1 } else { $r.Proc.ExitCode }
        $r.Proc.Dispose()
        $res[$r.Key] = [pscustomobject]@{ Exit = $ec; TimedOut = $timedOut; Lines = @($text -split "`r?`n" | Where-Object { $_ -ne '' }) }
        $running.RemoveAt($i)
        $any = $true
      }
      if (-not $any -and $running.Count -gt 0) { [Threading.Thread]::Sleep(10) }
    }
  } finally {
    foreach ($r in $running) {
      try { if (-not $r.Proc.HasExited) { $r.Proc.Kill($true) } } catch { }
      try { $r.Proc.Dispose() } catch { }
    }
  }
  $res
}

# ---- 2. 各程序：编译、正向用例、死亡用例 ------------------------------------------------------------------------------
foreach ($prog in $programs) {
  $name = $prog.Name
  $isDriver = $prog.ContainsKey('Driver') -and $prog.Driver
  $srcs = @($prog.Srcs)
  $extra = @()
  $runArgs = @()
  if ($isDriver) {
    $omit = if ($prog.ContainsKey('Omit')) { @($prog.Omit) } else { @() }
    $srcs += @($driverSrcs | Where-Object { $omit -notcontains $_ })
    $extra = $driverFlags
    if ($IncludeKnownDefects) { $runArgs = @('--known-defects') }
  }
  $clOut = Build-KshimProgram $name $srcs $extra
  $clExit = $LASTEXITCODE
  $warn = @($clOut | Where-Object { $_ -match $warnRx })
  $warnTotal += @($clOut | Where-Object { $_ -match '\bwarning [A-Z]+\d+' }).Count
  if ($clExit -ne 0 -or $warn.Count -ne 0) {
    $clOut | Where-Object { $_ -match $warnRx } | Select-Object -First 20 | ForEach-Object { [Console]::WriteLine($_) }
    Get-MissingApi $clOut | Select-Object -Unique | ForEach-Object { [Console]::WriteLine($_) }
    [Console]::WriteLine("$name compile: FAIL (exit $clExit, $($warn.Count) warning/error line(s); log $bin\$name.cl.log)")
    $bad++
    continue
  }
  [Console]::WriteLine("$name compile: ok (0 warnings), $bin\$name.exe")
  $exe = Join-Path $bin "$name.exe"

  $r = Invoke-Child $exe $runArgs 120000
  Save-Lines (Join-Path $out "$name.txt") $r.Lines
  $r.Lines | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
  $pass = @($r.Lines | Where-Object { $_ -match '^\s+ok\s' }).Count
  $fail = @($r.Lines | Where-Object { $_ -match '^\s+FAIL\s' }).Count
  $knownSkipped += @($r.Lines | Where-Object { $_ -match '^SKIP \S+: known driver defect' }).Count
  $ok += $pass
  if ($r.Exit -ne 0 -or $fail -ne 0 -or $r.TimedOut -or -not ($r.Lines -contains 'RESULT: PASS')) {
    [Console]::WriteLine("$name`: FAIL (exit $($r.Exit), timed out $($r.TimedOut); full log $out\$name.txt)")
    $bad += [Math]::Max(1, $fail)
  }

  if (-not $prog.Death) { continue }
  $list = Invoke-Child $exe @('--list-death') 30000
  $cases = @($list.Lines | Where-Object { $_ -match '^([^\t]+)\t(-?\d+)\t(.+)$' } | ForEach-Object {
      [pscustomobject]@{ Name = $Matches[1]; Exit = [int]$Matches[2]; Expect = $Matches[3] } })
  if ($list.Exit -ne 0 -or -not $cases.Count) {
    [Console]::WriteLine("  FAIL death: $name --list-death returned exit $($list.Exit) and $($cases.Count) case(s)")
    $bad++
    continue
  }
  # 死亡用例全部互相独立，按大核物理核数上限并行执行 clean/defect 子进程，再按原表顺序写出日志与汇总。
  $deathSpecs = [Collections.Generic.List[object]]::new()
  foreach ($c in $cases) {
    if ($NoAsan -and $c.Exit -eq 1) { continue }
    $deathSpecs.Add([pscustomobject]@{ Key = "$($c.Name)|clean"; Exe = $exe; Args = @('--death', $c.Name, 'clean') })
    $deathSpecs.Add([pscustomobject]@{ Key = "$($c.Name)|defect"; Exe = $exe; Args = @('--death', $c.Name, 'defect') })
  }
  $deathCap = if (Get-Command Get-GpuWinCpuTopology -ErrorAction SilentlyContinue) {
    [Math]::Max(2, [int](Get-GpuWinCpuTopology).PLogical)
  } else {
    [Math]::Max(2, [Math]::Min(16, [Environment]::ProcessorCount))
  }
  $deathRes = Invoke-ChildBatch $deathSpecs.ToArray() $deathCap 60000
  foreach ($c in $cases) {
    if ($NoAsan -and $c.Exit -eq 1) {
      # 退出码 1 的用例靠 ASan 报错判定，不开 ASan 时不运行：释放后读（uaf）读的是已释放的块，是未定义行为；
      # DISPATCH 下读分页池（paged-at-dispatch）与解除映射后读（mdl-unmapped）读的内存仍然有效，只靠 kshim 的毒化报错，
      # 不开 ASan 时毒化什么也不做，带缺陷的一次照常读完、抓不住。
      $skipped++
      [Console]::WriteLine("  skip death $($c.Name): needs ASan (expects exit 1 with '$($c.Expect)')")
      continue
    }
    $clean = $deathRes["$($c.Name)|clean"]
    $defect = $deathRes["$($c.Name)|defect"]
    Save-Lines (Join-Path $deathDir "$($c.Name)-clean.txt") (@("exit $($clean.Exit)") + $clean.Lines)
    Save-Lines (Join-Path $deathDir "$($c.Name)-defect.txt") (@("exit $($defect.Exit)") + $defect.Lines)
    $survived = $clean.Lines -contains "DEATH $($c.Name) clean: survived"
    $hit = @($defect.Lines | Where-Object { $_.Contains($c.Expect) }) | Select-Object -First 1
    $cleanOk = $clean.Exit -eq 0 -and $survived
    $defectOk = $defect.Exit -eq $c.Exit -and $hit -and -not ($defect.Lines -contains "DEATH $($c.Name) defect: survived")
    if ($cleanOk -and $defectOk) {
      $ok++
      $shown = "$hit".Trim()
      if ($shown.Length -gt 110) { $shown = $shown.Substring(0, 110) + '...' }
      [Console]::WriteLine("  ok   death $($c.Name): clean exit 0; defect exit $($defect.Exit): $shown")
    } else {
      $bad++
      [Console]::WriteLine("  FAIL death $($c.Name): clean exit $($clean.Exit) (survived $survived); defect exit $($defect.Exit), " +
        "expected exit $($c.Exit) with '$($c.Expect)' (found $([bool]$hit)); logs $deathDir\$($c.Name)-*.txt")
    }
  }
}

# ---- 3. 链接探针：kshim 未实现的内核函数在链接时按名字报出 ----------------------------------------------------------------
if (-not $Only) {
  $probeOut = Build-KshimProgram 'test_kshim_link' @('test\kshim\test_kshim_link.c')
  $probeExit = $LASTEXITCODE
  $probeWarn = @($probeOut | Where-Object { $_ -match '\bwarning [A-Z]+\d+' })
  $warnTotal += $probeWarn.Count
  $missing = @(Get-MissingApi $probeOut | Select-Object -Unique)
  $want = 'KSHIM-LINK: kernel API ZwFlushKey referenced in main is not implemented by kshim'
  if ($probeExit -ne 0 -and @($missing | Where-Object { $_.StartsWith($want) }).Count -eq 1 -and $missing.Count -eq 1) {
    $ok++
    [Console]::WriteLine("  ok   link: the probe's call to an unimplemented kernel API fails the link: $want")
  } else {
    $bad++
    [Console]::WriteLine("  FAIL link: probe exit $probeExit, $($missing.Count) missing API line(s): $($missing -join ' | '); log $bin\test_kshim_link.cl.log")
  }
}

[Console]::WriteLine("kshim: $ok ok, $bad FAIL, $warnTotal warning(s) (logs $out)")
if ($bad -or $warnTotal) {
  [Console]::WriteLine("SELFTEST-KSHIM: FAIL ($ok ok, $bad FAIL, $warnTotal warnings)")
  exit 1
}
$mode = if ($NoAsan) { ", no ASan, $skipped death case(s) skipped" } else { '' }
# 跳过的已知缺陷用例写进末行：tools\ci\host-ci.py 与 run-changed.ps1 只转述末行，不写就看不出还有用例没有运行
if ($knownSkipped) { $mode += ", $knownSkipped known-defect case(s) skipped" }
[Console]::WriteLine("SELFTEST-KSHIM: PASS ($ok ok, 0 warnings$mode)")
exit 0
