# run-sched.ps1：编译并运行挂起门、系统挂起推迟、写环前环空间判定、挂起等确认的槽的判定（driver\suspack.h）与
# 抢占的应答时机（driver\preemptplan.h）、页错误记到哪里与报哪个号（driver\pfplan.h）的主机自测 hosttest_sched.exe
#（MSVC x64，/W4 /WX）。
# 与内核编同一份 driver\hwq_calc.c（两条调度路径共用的环空间判定）与 driver\jobseq.c（回绕写入，以及只作对照的
# 软件调度判定 JsRingSpace）、driver\pwrsave_calc.c（退役表一批的上报顺序，抢占应答报出的完成值），以及
# driver\engreset_calc.c（挂起请求每一轮的判定 RkgErSuspendPlan，与 suspack.h 一起走挂起请求的推进）、
# driver\pfscene_calc.c（页错误归属行的映射变更表查表、CS 致命错误转储的 MOVE48 目标）。
# 产物在 test\out\sched\；编译必须 0 警告，程序输出与脚本输出的末行均为 RESULT: PASS。
# 文档：TST-HOST-KMD
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 源文件：test\hosttest_sched.c 是检查骨架与 main（main 的调用顺序就是输出顺序），各节用例按主题分在
# test\sched\test_*.c，共用声明在 test\sched\hosttest_sched.h。本脚本按文件名取 test\sched\ 下全部 test_*.c，
# 新增一份不用改本脚本。每个源文件单独编成目标文件再链接（test\hostcl.ps1）：只改一份 test_*.c 时只重编这一份；
# 改 hosttest_sched.h 或它包含的驱动头时全部重编。
[CmdletBinding(PositionalBinding = $false)]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run-sched.ps1'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out\sched'
$bin = Join-Path $out 'build'
New-Item -ItemType Directory -Force $out, $bin | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
function Save-Lines([string]$Path, [string[]]$Lines) { [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n"), $utf8) }

$env:VSLANG = '1033'
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
. (Join-Path $PSScriptRoot 'hostcl.ps1')   # Invoke-HostCl：按源文件缓存目标文件，只重编有改动的源文件
Merge-DuplicateEnvironment
# vcvars64.bat 的环境：父脚本已导入时沿用，否则先查 test\out\vcvars\ 下的缓存（tools\env-dedup.ps1 的 Import-VcVars64）。
$null = Import-VcVars64 -CacheDir (Join-Path $PSScriptRoot 'out\vcvars')
$srcs = @('test\hosttest_sched.c') + @(Get-ChildItem -LiteralPath (Join-Path $root 'test\sched') -Filter 'test_*.c' -File |
  Sort-Object Name | ForEach-Object { "test\sched\$($_.Name)" }) + @('driver\hwq_calc.c', 'driver\jobseq.c',
  'driver\pwrsave_calc.c', 'driver\engreset_calc.c', 'driver\pfscene_calc.c') |
  ForEach-Object { Join-Path $root $_ }
$clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_sched.exe", "/Fo$bin\", "/Fd$bin\hosttest_sched.pdb") + $srcs
$clOut = Invoke-HostCl $clArgs
$clExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl.log') (@("cl.exe $($clArgs -join ' ')", "exit $clExit") + $clOut)
$warn = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($clExit -ne 0 -or $warn.Count -ne 0) {
  $clOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_sched compile failed (exit $clExit, $($warn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_sched.exe")

$ht = & "$bin\hosttest_sched.exe" 2>&1 | ForEach-Object { "$_" }
$htExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_sched.txt') $ht
$ht | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$pass = @($ht | Where-Object { $_ -match '^\s+ok\s' }).Count
$fail = @($ht | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_sched: $pass ok, $fail FAIL, exit $htExit (full log $out\hosttest_sched.txt)")
if ($htExit -ne 0 -or $fail -ne 0 -or -not ($ht -contains 'RESULT: PASS')) {
  [Console]::WriteLine('RESULT: FAIL')
  exit 1
}
[Console]::WriteLine('RESULT: PASS')
exit 0
