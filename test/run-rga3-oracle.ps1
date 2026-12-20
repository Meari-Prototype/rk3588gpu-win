# run-rga3-oracle.ps1：编译并运行 RGA3 与 IEP2 的离线寄存器对照台 rga3_oracle.exe（MSVC x64 用户态，/W4 /WX），
# 把本仓库驱动的写表描述、作业写序与影子页表项编码，与 Linux 厂商内核、MPP 用户态、librga 的同一件事逐项比较。
# 用例与判据见 test\rga3_oracle\rga3_oracle.c 开头。只在电脑上运行，不连开发板。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST-KMD
#
# 参照代码不入库：先以 python -I 运行 test\rga3_oracle\extract_ref.py，从 -ExtSrc 指向的 ext-src 按名字取出厂商
# 内核 rga3、mpp、iommu 三处，MPP 用户态 iep2 与 librga 的条目，写到 test\out\rga3_oracle\gen\；缺文件或缺条目时
# 逐条写出缺什么，本脚本以退出码 1 结束。内容不变时不重写，未改动的源文件不重编（test\hostcl.ps1 按头文件时刻判断）。
# 源文件：test\rga3_oracle\rga3_oracle.c（主程序，只含驱动头与 ref_api.h）、test\rga3_oracle\ref_rga3.c、
# test\rga3_oracle\ref_iep2.c、test\rga3_oracle\ref_iommu.c（三份参照包装，原样编译抽取的代码）。
# 缺省开 AddressSanitizer；-NoAsan 不开，产物另放 build-noasan\。
# 已知与参照不一致而驱动未改的用例缺省不比对，各打印一行 "SKIP <用例>: known driver difference <简述>"。
# -KnownDiff 照常比对它们：逐项 ok/FAIL 写进 -Findings 给出的文件（缺省 test\out\rga3_oracle\known-diff.txt），
# 不计入通过与否，屏幕上每个用例一行 "KNOWN <用例>: ..."。-Findings 只与 -KnownDiff 一起用，单给时以退出码 1 结束。
#
# 用法（pwsh 7，电脑上）：
#   pwsh -NoProfile -File test\run-rga3-oracle.ps1 [-NoAsan] [-ExtSrc <目录>] [-KnownDiff]
#     [-Findings <文件>]
# 产物（test\out\rga3_oracle\）：
#   gen\            抽取的参照头文件与 manifest.txt（来源文件的大小与 sha256）
#   build\rga3_oracle.exe、build\cl.log   编译产物与编译输出（0 警告才算过）；-NoAsan 时在 build-noasan\
#   rga3_oracle.txt                        全部标准输出（逐条 ok/FAIL/SKIP、最后一行 RESULT）
# 通过时末行：SELFTEST-RGA3-ORACLE: PASS (<n> ok, 0 warnings)
[CmdletBinding(PositionalBinding = $false)]
param(
  # 不开 AddressSanitizer（缺省开）
  [switch]$NoAsan,
  # 参照源码的根目录；缺省为仓库所在目录旁的 ext-src
  [string]$ExtSrc = '',
  # 比对已知与参照不一致的用例（缺省跳过）
  [switch]$KnownDiff,
  # -KnownDiff 时已知差异用例的逐项结果写到这个文件；缺省 test\out\rga3_oracle\known-diff.txt
  [string]$Findings = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run-rga3-oracle.ps1'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out\rga3_oracle'
$gen = Join-Path $out 'gen'
$bin = Join-Path $out $(if ($NoAsan) { 'build-noasan' } else { 'build' })
New-Item -ItemType Directory -Force $out, $gen, $bin | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
function Save-Lines([string]$Path, [string[]]$Lines) { [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n"), $utf8) }
function Exit-Fail([string]$Why) {
  [Console]::WriteLine("SELFTEST-RGA3-ORACLE: FAIL ($Why)")
  exit 1
}
# 已知差异用例的结果只在 -KnownDiff 时产生，单给 -Findings 没有内容可写
if ($Findings -and -not $KnownDiff) { Exit-Fail '-Findings takes effect only together with -KnownDiff' }
if ($KnownDiff -and -not $Findings) { $Findings = Join-Path $out 'known-diff.txt' }

# ---- 1. 抽取参照 ------------------------------------------------------------------------------------------------------
if (-not $ExtSrc) { $ExtSrc = Join-Path $root '..\ext-src' }
$ExtSrc = [IO.Path]::GetFullPath($ExtSrc)
$py = Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $py) { Exit-Fail 'python not found on PATH; it runs test\rga3_oracle\extract_ref.py' }
$ex = & $py.Source -I (Join-Path $PSScriptRoot 'rga3_oracle\extract_ref.py') --ext-src $ExtSrc --out $gen 2>&1 |
  ForEach-Object { "$_" }
$exExit = $LASTEXITCODE
$ex | ForEach-Object { [Console]::WriteLine($_) }
if ($exExit -ne 0) { Exit-Fail "reference extraction from $ExtSrc failed (exit $exExit)" }

# ---- 2. 编译：导入 vcvars64.bat 的环境，再直接调 cl.exe（同 test\run-core.ps1） ---------------------------------------
$env:VSLANG = '1033'
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
. (Join-Path $PSScriptRoot 'hostcl.ps1')   # Invoke-HostCl：按源文件缓存目标文件，只重编有改动的源文件
Merge-DuplicateEnvironment
$null = Import-VcVars64 -CacheDir (Join-Path $PSScriptRoot 'out\vcvars')
$srcs = @('test\rga3_oracle\rga3_oracle.c', 'test\rga3_oracle\ref_rga3.c', 'test\rga3_oracle\ref_iep2.c',
  'test\rga3_oracle\ref_iommu.c') | ForEach-Object { Join-Path $root $_ }
$clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/I$root\test\rga3_oracle", "/I$gen",
  "/Fe$bin\rga3_oracle.exe", "/Fo$bin\", "/Fd$bin\rga3_oracle.pdb") + $srcs
[Console]::WriteLine($(if ($NoAsan) { 'asan: off (-NoAsan)' } else { 'asan: on (default; -NoAsan turns it off)' }))
$clOut = Invoke-HostCl $clArgs -Asan:(-not $NoAsan)
$clExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl.log') (@("cl.exe $($clArgs -join ' ')", "asan $(-not $NoAsan)", "exit $clExit") + $clOut)
$warn = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($clExit -ne 0 -or $warn.Count -ne 0) {
  $clOut | ForEach-Object { [Console]::WriteLine($_) }
  Exit-Fail "compile failed (exit $clExit, $($warn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\rga3_oracle.exe")

# ---- 3. 运行 ----------------------------------------------------------------------------------------------------------
$runArgs = @()
if ($KnownDiff) {
  $f = [IO.Path]::GetFullPath($Findings)
  New-Item -ItemType Directory -Force (Split-Path $f -Parent) | Out-Null
  $runArgs += @('--known-diff', '--findings', $f)
}
$rt = & "$bin\rga3_oracle.exe" @runArgs 2>&1 | ForEach-Object { "$_" }
$rtExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'rga3_oracle.txt') $rt
$rt | Where-Object { $_ -notmatch '^ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$pass = @($rt | Where-Object { $_ -match '^ok\s' }).Count
$fail = @($rt | Where-Object { $_ -match '^FAIL\s' }).Count
[Console]::WriteLine("rga3_oracle: $pass ok, $fail FAIL, exit $rtExit (full log $out\rga3_oracle.txt)")
if ($rtExit -ne 0 -or $fail -ne 0 -or -not ($rt | Where-Object { $_ -like 'RESULT: PASS*' })) {
  Exit-Fail "$pass ok, $fail FAIL"
}
[Console]::WriteLine("SELFTEST-RGA3-ORACLE: PASS ($pass ok, 0 warnings)")
exit 0
