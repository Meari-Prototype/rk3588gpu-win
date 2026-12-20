# run-usbc.ps1：编译并运行连接器驱动的纯函数主机自测 hosttest_usbc.exe（MSVC x64 用户态，/W4 /WX，0 警告）。
#   组 DPA-TC-CONN-DEV：ACPI 资源的分类与缺项判定（usbc/usbc_calc.h）、诊断契约的布局（usbc/usbc_ioctl.h）。
#   全部通过时退出码 0，最后一行 SELFTEST-USBC: PASS。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：DPA-TC-CONN
#
# 用法（pwsh 7，电脑上，不访问开发板）：
#   pwsh -NoProfile -File test\run-usbc.ps1
# 产物（test\out\usbc\）：
#   build\hosttest_usbc.exe、build\cl.log   编译产物与编译输出（0 警告才算过）
#   hosttest_usbc.txt                       全部标准输出（逐条 ok/FAIL、每节小计、最后一行 RESULT）
[CmdletBinding(PositionalBinding = $false)]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run-usbc.ps1'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out\usbc'
$bin = Join-Path $out 'build'
New-Item -ItemType Directory -Force $out, $bin | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
function Save-Lines([string]$Path, [string[]]$Lines) { [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n"), $utf8) }

# ---- 1. 编译：合并重名的 Path 变量（会话里可能有三份），导入 vcvars64 后再调 cl.exe（同 test\run-core.ps1） ----------
$env:VSLANG = '1033'
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
. (Join-Path $PSScriptRoot 'hostcl.ps1')   # Invoke-HostCl：按源文件缓存目标文件，只重编有改动的源文件
Merge-DuplicateEnvironment
# vcvars64.bat 的环境：父脚本已导入时沿用，否则先查 test\out\vcvars\ 下的缓存（tools\env-dedup.ps1 的 Import-VcVars64）。
$null = Import-VcVars64 -CacheDir (Join-Path $PSScriptRoot 'out\vcvars')
$src = Join-Path $root 'test\hosttest_usbc.c'
$clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', "/I$(Join-Path $root 'usbc')",
  "/Fe$bin\hosttest_usbc.exe", "/Fo$bin\", "/Fd$bin\hosttest_usbc.pdb", $src)
$clOut = Invoke-HostCl $clArgs
$clExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl.log') (@("cl.exe $($clArgs -join ' ')", "exit $clExit") + $clOut)
$warn = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($clExit -ne 0 -or $warn.Count -ne 0) {
  $clOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_usbc compile failed (exit $clExit, $($warn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_usbc.exe")

# ---- 2. 运行 ----------------------------------------------------------------------------------------------------------
$ht = & "$bin\hosttest_usbc.exe" 2>&1 | ForEach-Object { "$_" }
$htExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_usbc.txt') $ht
$ht | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$pass = @($ht | Where-Object { $_ -match '^\s+ok\s' }).Count
$fail = @($ht | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_usbc: $pass ok, $fail FAIL, exit $htExit (full log $out\hosttest_usbc.txt)")
if ($htExit -ne 0 -or $fail -ne 0 -or -not ($ht -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-USBC: FAIL')
  exit 1
}
[Console]::WriteLine('SELFTEST-USBC: PASS')
exit 0
