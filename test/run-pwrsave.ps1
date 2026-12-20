# run-pwrsave.ps1：编译并运行断电前挂起全部在槽组的挂起门主机自测 hosttest_pwrsave.exe（MSVC x64 用户态，/W4 /WX）——
# 组 KMD-HIB-GSUSP-SLOT gate（resvlink.h 的 RkgResvGroupDecide，断电前挂起原因只看预留区可不可达）与
# KMD-HIB-GSUSP-SLOT plan（pwrsave_calc.c 的 RkgPsSlotRequestResv 与 RkgPsPlan：可达挂起、不可达改发终止）。
# 逐槽判定的其余用例仍在 test\run-core.ps1。
# 文档：TST-HOST-KMD
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（pwsh 7，电脑上，不访问开发板）：
#   pwsh -NoProfile -File test\run-pwrsave.ps1
# 产物（test\out\pwrsave\）：
#   build\hosttest_pwrsave.exe、build\cl.log   编译产物与编译输出（0 警告才算过）
#   hosttest_pwrsave.txt                        全部标准输出（逐条 ok/FAIL、每节小计、最后一行 RESULT）
[CmdletBinding(PositionalBinding = $false)]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run-pwrsave.ps1'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out\pwrsave'
$bin = Join-Path $out 'build'
New-Item -ItemType Directory -Force $out, $bin | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
function Save-Lines([string]$Path, [string[]]$Lines) { [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n"), $utf8) }

# ---- 1. 编译：导入 vcvars64.bat 的环境，再直接调 cl.exe（同 test\run-core.ps1） ---------------------------------------
$env:VSLANG = '1033'
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
. (Join-Path $PSScriptRoot 'hostcl.ps1')   # Invoke-HostCl：按源文件缓存目标文件，只重编有改动的源文件
Merge-DuplicateEnvironment
# vcvars64.bat 的环境：父脚本已导入时沿用，否则先查 test\out\vcvars\ 下的缓存（tools\env-dedup.ps1 的 Import-VcVars64）。
$null = Import-VcVars64 -CacheDir (Join-Path $PSScriptRoot 'out\vcvars')
# resvlink.h 只有头文件；pwrsave_calc.c 与驱动编同一份。
$srcs = @('test\hosttest_pwrsave.c', 'driver\pwrsave_calc.c') | ForEach-Object { Join-Path $root $_ }
$clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_pwrsave.exe", "/Fo$bin\", "/Fd$bin\hosttest_pwrsave.pdb") + $srcs
$clOut = Invoke-HostCl $clArgs
$clExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl.log') (@("cl.exe $($clArgs -join ' ')", "exit $clExit") + $clOut)
$warn = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($clExit -ne 0 -or $warn.Count -ne 0) {
  $clOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_pwrsave compile failed (exit $clExit, $($warn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_pwrsave.exe")

# ---- 2. 运行 ----------------------------------------------------------------------------------------------------------
$ht = & "$bin\hosttest_pwrsave.exe" 2>&1 | ForEach-Object { "$_" }
$htExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_pwrsave.txt') $ht
$ht | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$pass = @($ht | Where-Object { $_ -match '^\s+ok\s' }).Count
$fail = @($ht | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_pwrsave: $pass ok, $fail FAIL, exit $htExit (full log $out\hosttest_pwrsave.txt)")
if ($htExit -ne 0 -or $fail -ne 0 -or -not ($ht -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-PWRSAVE: FAIL')
  exit 1
}
[Console]::WriteLine('SELFTEST-PWRSAVE: PASS')
exit 0
