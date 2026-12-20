# run-core.ps1：编译并运行第 1 段纯逻辑库的主机自测 hosttest_core.exe（MSVC x64 用户态，/W4 /WX）——页表属性与锁定区、vamap、
# jobseq、surfdesc、gpuclk、disponce（dispout_calc.c 里的启动标记匹配与显示开关判定）、
# present（Present 分类）、blt（Blt / ColorFill 的矩形核对、行拷贝与颜色填充）、logring
# （logring.h 的落盘阈值判断与 overwritten 记号行）、
# enggreset（engreset_calc.c 的单引擎复位判定与受害组）、diaginfo（diaginfo.h 的
# CollectDiagnosticInfo 分桶/说明字符串与数据块长度）、resvlink、pwrsave（pwrsave_calc.c 的断电前
# 挂起全部在槽组判定）、feature interface（feature_calc.c 的 3.2 特性表与两种查询）、KMD-DIAG-PERF
# 的 timebase 与 histbuf（csffw.h 的时基选择、histbuf_calc.c 的类型 10 出参与格式化拷贝）。全部通过退出码 0。
# 文档：TST-HOST-KMD
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 源文件：test\hosttest_core.c 是检查骨架与 main（main 的调用顺序就是输出顺序），各节用例按子系统分在
# test\core\test_*.c，共用声明在 test\core\hosttest_core.h。本脚本按文件名取 test\core\ 下全部 test_*.c，
# 新增一份不用改本脚本。每个源文件单独编成目标文件再链接（test\hostcl.ps1）：只改一份 test_*.c 时只重编这一份；
# 改 hosttest_core.h 或它包含的驱动头时全部重编。
# 缺省开 AddressSanitizer（编译与链接都加 /fsanitize=address，连同被测的 driver 源文件）：越界、释放后使用等内存错误
# 在电脑上就报出来，报告写进 hosttest_core.txt，程序退出码非 0 判失败。-NoAsan 不开，产物另放 build-noasan\，
# 两种产物互不覆盖。
#
# 用法（pwsh 7，电脑上，不碰板子）：
#   pwsh -NoProfile -File test\run-core.ps1 [-NoAsan]
# 产物（test\out\core\）：
#   build\hosttest_core.exe、build\cl.log   编译产物与编译输出（0 警告才算过）；-NoAsan 时在 build-noasan\
#   hosttest_core.txt                         全部标准输出（逐条 ok/FAIL、每节小计、最后一行 RESULT）
# 同一组 .c 能否过内核态 /kernel 编译用 test\compile-kernel-one.ps1 另查。
[CmdletBinding(PositionalBinding = $false)]
param(
  # 不开 AddressSanitizer（缺省开）
  [switch]$NoAsan
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run-core.ps1'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out\core'
$bin = Join-Path $out $(if ($NoAsan) { 'build-noasan' } else { 'build' })
New-Item -ItemType Directory -Force $out, $bin | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
function Save-Lines([string]$Path, [string[]]$Lines) { [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n"), $utf8) }

# ---- 1. 编译：导入 vcvars64.bat 的环境，再直接调 cl.exe（同 test\run.ps1） -------------------------------------------
$env:VSLANG = '1033'
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
. (Join-Path $PSScriptRoot 'hostcl.ps1')   # Invoke-HostCl：按源文件缓存目标文件，只重编有改动的源文件
Merge-DuplicateEnvironment
# vcvars64.bat 的环境：父脚本已导入时沿用，否则先查 test\out\vcvars\ 下的缓存（tools\env-dedup.ps1 的 Import-VcVars64）。
$null = Import-VcVars64 -CacheDir (Join-Path $PSScriptRoot 'out\vcvars')
# dispout_calc.c 整个编进来是因为多份测试都调用它的 RkgDispCalc* 纯函数：test\core\ 下 test_present.c/test_mem.c/test_pwr.c/
# test_vid_pwr.c 共调用 43 个不同的 RkgDispCalc* 函数，test\hosttest_core.c 另调用 RkgDispCalcSwitchAtLoad 与 RkgDispCalcOptHasWord
# （合计 45 个）；它是驱动里唯一的显示纯函数文件，不含内核头。
$srcs = @('test\hosttest_core.c') + @(Get-ChildItem -LiteralPath (Join-Path $root 'test\core') -Filter 'test_*.c' -File |
  Sort-Object Name | ForEach-Object { "test\core\$($_.Name)" }) + @('driver\vamap.c', 'driver\jobseq.c', 'driver\mcupt.c',
  'driver\dispout_calc.c', 'driver\dispout_s3d_calc.c', 'driver\engreset_calc.c', 'driver\pwrsave_calc.c', 'driver\hwq_calc.c',
  'driver\feature_calc.c', 'driver\vopmmu_calc.c', 'driver\histbuf_calc.c', 'driver\bstor_calc.c',
  'driver\cpuev_calc.c') |
  ForEach-Object { Join-Path $root $_ }
$clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_core.exe", "/Fo$bin\", "/Fd$bin\hosttest_core.pdb") + $srcs
[Console]::WriteLine($(if ($NoAsan) { 'asan: off (-NoAsan)' } else { 'asan: on (default; -NoAsan turns it off)' }))
$clOut = Invoke-HostCl $clArgs -Asan:(-not $NoAsan)
$clExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl.log') (@("cl.exe $($clArgs -join ' ')", "asan $(-not $NoAsan)", "exit $clExit") + $clOut)
$warn = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($clExit -ne 0 -or $warn.Count -ne 0) {
  $clOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_core compile failed (exit $clExit, $($warn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_core.exe")

# ---- 2. 运行 ----------------------------------------------------------------------------------------------------------
$ht = & "$bin\hosttest_core.exe" 2>&1 | ForEach-Object { "$_" }
$htExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_core.txt') $ht
$ht | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$pass = @($ht | Where-Object { $_ -match '^\s+ok\s' }).Count
$fail = @($ht | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_core: $pass ok, $fail FAIL, exit $htExit (full log $out\hosttest_core.txt)")
if ($htExit -ne 0 -or $fail -ne 0 -or -not ($ht -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-CORE: FAIL')
  exit 1
}
[Console]::WriteLine('SELFTEST-CORE: PASS')
exit 0
