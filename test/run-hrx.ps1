# run-hrx.ps1：编译并运行采集驱动纯函数的主机自测 hosttest_hrx.exe（MSVC x64 用户态，/W4 /WX）——
# HRX-CAP-AVS-DRV 的资源解析（hdmirx\hrx_calc.h 的 HrxParseResources 与自映射块表 HrxBlockDesc）；
# 快照解码、步骤表执行器、EDID 生成、5V 去抖等纯函数进入 hrx_calc.h / hrx_edid.h 后加进本文件。
# EDID 那一组另编译 driver\dispout_edid.c（只编译、不修改），用 RkgDispEdidParseEx 解析生成的 EDID。
# 源文件是 test\hosttest_hrx.c（检查骨架、共用夹具与 main）加 test\hrx\ 下全部 test_*.c（各组用例，共用声明在 test\hrx\hosttest_hrx.h），按文件名取，新加一组不用改本脚本。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：HRX-CAP
#
# 用法（pwsh 7，电脑上，不访问开发板）：
#   pwsh -NoProfile -File test\run-hrx.ps1
# 产物（test\out\hrx\）：
#   build\hosttest_hrx.exe、build\cl.log   编译产物与编译输出（0 警告才算过）
#   hosttest_hrx.txt                        全部标准输出（逐条 ok/FAIL、每节小计、最后一行 RESULT）
[CmdletBinding(PositionalBinding = $false)]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run-hrx.ps1'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out\hrx'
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
# 纯函数都在 hdmirx\ 的头文件里；格式转换 hrx_conv.c 与 hrx_conv_neon.c（在 HRX_HOSTTEST 下经
# 同语义内联兼容头编译同一份 NEON 源码）一并编译；EDID 的核对另编译 driver\dispout_edid.c 与它调用的
# driver\dispout_s3d_calc.c（不修改它们）。
$srcs = @('test\hosttest_hrx.c') + @(Get-ChildItem -LiteralPath (Join-Path $root 'test\hrx') -Filter 'test_*.c' -File |
  Sort-Object Name | ForEach-Object { "test\hrx\$($_.Name)" }) +
  @('hdmirx\hrx_conv.c', 'hdmirx\hrx_conv_neon.c', 'driver\dispout_edid.c', 'driver\dispout_s3d_calc.c') | ForEach-Object { Join-Path $root $_ }
$clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS', '/DHRX_HOSTTEST',
  "/I$root\hdmirx", "/I$root\driver", "/Fe$bin\hosttest_hrx.exe", "/Fo$bin\", "/Fd$bin\hosttest_hrx.pdb") + $srcs
$clOut = Invoke-HostCl $clArgs
$clExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl.log') (@("cl.exe $($clArgs -join ' ')", "exit $clExit") + $clOut)
$warn = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($clExit -ne 0 -or $warn.Count -ne 0) {
  $clOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_hrx compile failed (exit $clExit, $($warn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_hrx.exe")

# ---- 2. 运行 ----------------------------------------------------------------------------------------------------------
$ht = & "$bin\hosttest_hrx.exe" 2>&1 | ForEach-Object { "$_" }
$htExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_hrx.txt') $ht
$ht | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$pass = @($ht | Where-Object { $_ -match '^\s+ok\s' }).Count
$fail = @($ht | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_hrx: $pass ok, $fail FAIL, exit $htExit (full log $out\hosttest_hrx.txt)")
if ($htExit -ne 0 -or $fail -ne 0 -or -not ($ht -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-HRX: FAIL')
  exit 1
}
[Console]::WriteLine('SELFTEST-HRX: PASS')
exit 0
