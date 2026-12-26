# run-disp.ps1：编译并运行显示纯函数的主机自测（MSVC x64 用户态，/W4 /WX）——D1 中断写字编码与
# VP 中断寄存器偏移、D2 子设备表、D3 拓扑判定、D4 模式表、
# D5 换基址的两笔写与读回（写钩子照 display/test/hdptx_test.c）、D6 固件扫描地址是否可用、
# D7 翻页面的核对、D8 扫描行估算、D9 直接翻转的段标志字与提交模式核对、
# D10 第一个口的完整时序；D11 第二个口 PHY 的写入序列与三步复位（用例迁自
# display/test/hdptx_test.c 的 PHY 那几条）；D12 蓝屏画面；D13 多平面叠加的平面核对；
# D14 按模式算锁相环参数（EDK2 表 20 档加 461.10125 MHz 一档共 21 档，码率上限 600 MHz；另有算式兜底）；D15 视频端口时序
#（1080p60 算出值等于旧常量、720p60、bg_dly 与 pre_scan、同步极性）；D31 端口描述表的端口 0 与 hdmi0 的访问
# 白名单（取值照 EDK2 点亮第一个口的代码，另喂开发板实测六次 SOC_STATUS1 原值；白名单按方向核对，读写都用
# 的偏移要求读、写都过，只读的偏移要求读过、写回只读）；D32 第一个口的模式表（已验模式 ∩ EDID ∩ 有
# 锁相环参数，喂 Linkr 与 Pixio 两份真实 EDID 的原始字节，所以 hosttest_disp 也链 driver\dispout_edid.c
# 与 driver\dispout_s3d_calc.c）；
# D33 端口 0 的控制器参数表项与一次性准备的只读核对（GRF 与 TX_ON 喂开发板实测原值）；
# D34 停止设备的步骤表与第一个口换模式失败后的处置（核对不通过时不写回、不排重写回；另加光标一步）；
# D41 硬件光标图层的绑定计划、ESMART3 写表与快照里光标的 6 项（输入开发板实测两种槽布局，状态 B 取自 Linux 会话）；
# D42～D44 光标的形状转 ARGB、位置裁剪与窗口写表、整组写回之后的重绑与指针的源核对；
# 另一支跑 EDID 解析的全部用例（原 display/test/edid_test.c）。
# M1 图层池规划：test\hosttest_mpo.c（骨架与 main）、test\disp\mpo_*.c（各节用例）+ driver\dispout_mpo_calc.c，单独
# 一支可执行文件，喂开发板实测状态 A 与状态 B 两组层序与归属读数，核对每口的桌面窗口与叠加窗口表（槽、混合器偏移、
# 总线、读通道号）或不可用原因。
# C1～C6 色彩变换矩阵：test\hosttest_ctm.c + driver\dispout_ctm_calc.c，核对类型与大小、矩阵解成 Q16、
# 3D 表与 1D 表的生成、恒等判定与第一个口快照写回；类型 0、1 按 SDK 各输入一遍。
# D1～D6 DDC/CI 传输的纯函数：test\hosttest_ddcci.c，核对目标号、七位地址、长度、位序列、应答判读与设备自报长度。
# S1～S6 立体 3D：test\hosttest_s3d.c + driver\dispout_s3d_calc.c，核对 VSDB、帧封装能力与 VOP2 时序、
# 厂商信息帧、立体表面布局与两个扫描窗口；VOP2 时序字一支也链 driver\dispout_calc.c。
# H1～H6 硬件翻转队列的纯函数：test\hosttest_hwfq.c + driver\dispout_hwfq_calc.c，核对声明、帧起点与到时、
# 提交判定、帧开始时的选择、翻页日志、完成上报与取消。
# 开关与 V1～V6 可变刷新率、呈现时长与周期帧通知的纯函数：test\hosttest_vrr.c + driver\dispout_vrr_calc.c，
# 核对 EDID 的范围与判定、HF-VSDB、链路能力、最长帧与当前行连读、不撕裂翻页的写入值、可达帧长与行号。
# W1 画面回读的纯函数：test\hosttest_wb.c + test\disp\test_wb.c + driver\dispout_wb_calc.c，核对出图尺寸、缩放
# 因子、WB_CTRL0 与 WB_XSPD_FACTOR 的写值、LUT_PORT_SEL 的读改写、校准结论与尾段区间。
# KMD-DIAG-DDIAG 显示诊断的纯映射：driver\dispout_diag_calc.c，核对两种读法的每个字段、采样伽马与 float 位型。
# 全部通过退出码 0。
# 用户态编过即满足"纯函数文件不包含 rk3588gpu.h/ntddk.h"的约束。
# 文档：TST-HOST-DISP
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# hosttest_disp 的源文件：test\hosttest_disp.c 是检查骨架与 main（main 的调用顺序就是输出顺序），各节用例按子系统
# 分在 test\disp\test_*.c，共用声明在 test\disp\hosttest_disp.h。本脚本按文件名取 test\disp\ 下全部 test_*.c，
# 新增一份不用改本脚本。每个源文件单独编成目标文件再链接（test\hostcl.ps1）：只改一份 test_*.c 时只重编这一份；
# 改 hosttest_disp.h 或它包含的驱动头时全部重编。
# 纯函数源文件里另链 driver\dispout_mpo_calc.c：test/disp/test_vop.c 的 CLUSTER0 搬口一条要它算的两笔目标值
# （混合槽划分的纯函数 RkgDispCalcMpoSlotSplit），这一支与多平面叠加那一支链同一份，不另写一份算式。
# 缺省开 AddressSanitizer：下面各支可执行文件的编译与链接都加 /fsanitize=address，连同被测的 driver 源文件；越界、
# 释放后使用等内存错误在电脑上就报出来，报告写进对应的 .txt，程序退出码非 0 判失败。-NoAsan 全部不开，
# 产物另放 build-noasan\，两种产物互不覆盖。
#
# 用法（pwsh 7，电脑上，不碰开发板）：
#   pwsh -NoProfile -File test\run-disp.ps1 [-NoAsan]
# 产物（test\out\disp\；-NoAsan 时下面 build\ 里的文件在 build-noasan\）：
#   build\hosttest_disp.exe、build\edid_test.exe、build\cl.log   编译产物与编译输出（0 警告才算过）
#   hosttest_disp.txt、edid_test.txt                            全部标准输出（逐条 ok/FAIL、每节小计、最后一行 RESULT）
#   build\hosttest_mpo.exe、build\cl-mpo.log                    多平面叠加那支的编译产物与输出
#   hosttest_mpo.txt                                            多平面叠加那支的全部标准输出
#   build\hosttest_ctm.exe、build\cl-ctm.log                    色彩变换矩阵那支的编译产物与输出
#   hosttest_ctm.txt                                            色彩变换矩阵那支的全部标准输出
#   build\hosttest_ddcci.exe、build\cl-ddcci.log                DDC/CI 传输那支的编译产物与输出
#   hosttest_ddcci.txt                                          DDC/CI 传输那支的全部标准输出
#   build\hosttest_s3d.exe、build\cl-s3d.log                    立体 3D 那支的编译产物与输出
#   hosttest_s3d.txt                                            立体 3D 那支的全部标准输出
#   build\hosttest_hwfq.exe、build\cl-hwfq.log                  硬件翻转队列那支的编译产物与输出
#   hosttest_hwfq.txt                                           硬件翻转队列那支的全部标准输出
#   build\hosttest_vrr.exe、build\cl-vrr.log                    可变刷新率、呈现时长与周期帧通知那支的编译产物与输出
#   hosttest_vrr.txt                                            可变刷新率、呈现时长与周期帧通知那支的全部标准输出
#   build\hosttest_wb.exe、build\cl-wb.log                      画面回读那支的编译产物与输出
#   hosttest_wb.txt                                             画面回读那支的全部标准输出
[CmdletBinding(PositionalBinding = $false)]
param(
  # 不开 AddressSanitizer（缺省开）
  [switch]$NoAsan
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 同一构建目录同一时间只一个构建或单测：先取 test\out 的目录锁，本进程结束时释放（tools\lib\build-dir-lock.ps1）
. (Join-Path $PSScriptRoot '..\tools\lib\build-dir-lock.ps1')
Enter-BuildDirLock (Join-Path $PSScriptRoot 'out') 'test\run-disp.ps1'

$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$out = Join-Path $PSScriptRoot 'out\disp'
$bin = Join-Path $out $(if ($NoAsan) { 'build-noasan' } else { 'build' })
New-Item -ItemType Directory -Force $out, $bin | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)
function Save-Lines([string]$Path, [string[]]$Lines) { [IO.File]::WriteAllText($Path, (($Lines -join "`n") + "`n"), $utf8) }
$asan = -not $NoAsan   # 下面各支可执行文件一律按这一个开关

# ---- 1. 编译：导入 vcvars64.bat 的环境，再直接调 cl.exe（同 test\run.ps1） -------------------------------------------
$env:VSLANG = '1033'
. (Join-Path $PSScriptRoot '..\tools\env-dedup.ps1')
. (Join-Path $PSScriptRoot 'hostcl.ps1')   # Invoke-HostCl：按源文件缓存目标文件，只重编有改动的源文件
Merge-DuplicateEnvironment
# vcvars64.bat 的环境：父脚本已导入时沿用，否则先查 test\out\vcvars\ 下的缓存（tools\env-dedup.ps1 的 Import-VcVars64）。
$null = Import-VcVars64 -CacheDir (Join-Path $PSScriptRoot 'out\vcvars')
$srcs = @('test\hosttest_disp.c') + @(Get-ChildItem -LiteralPath (Join-Path $root 'test\disp') -Filter 'test_*.c' -File |
  Sort-Object Name | ForEach-Object { "test\disp\$($_.Name)" }) + @('driver\dispout_calc.c', 'driver\dispout_wb_calc.c',
  'driver\dispout_ctm_calc.c', 'driver\dispout_pll.c',
  'driver\dispout_edid.c', 'driver\dispout_s3d_calc.c', 'driver\dispout_diag_calc.c', 'driver\dispout_mpo_calc.c') |
  ForEach-Object { Join-Path $root $_ }
$clArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_disp.exe", "/Fo$bin\", "/Fd$bin\hosttest_disp.pdb") + $srcs
[Console]::WriteLine($(if ($NoAsan) { 'asan: off (-NoAsan)' } else {
  'asan: on (default; -NoAsan turns it off)' }))
$clOut = Invoke-HostCl $clArgs -Asan:$asan
$clExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl.log') (@("cl.exe $($clArgs -join ' ')", "asan $asan", "exit $clExit") + $clOut)
$warn = @($clOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($clExit -ne 0 -or $warn.Count -ne 0) {
  $clOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_disp compile failed (exit $clExit, $($warn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_disp.exe")

# ---- 2. 运行 ----------------------------------------------------------------------------------------------------------
$ht = & "$bin\hosttest_disp.exe" 2>&1 | ForEach-Object { "$_" }
$htExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_disp.txt') $ht
$ht | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$pass = @($ht | Where-Object { $_ -match '^\s+ok\s' }).Count
$fail = @($ht | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_disp: $pass ok, $fail FAIL, exit $htExit (full log $out\hosttest_disp.txt)")

# ---- 3. EDID 解析：test\edid_test.c + driver\dispout_edid.c + driver\dispout_s3d_calc.c --------------------------------
#   单独一支可执行文件：原 display\test\edid_test.c 的全部用例原样保留（自带的 main 与 CHECK 宏），
#   用例数不随 hosttest_disp.c 的分节增减而变。
$edidArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\edid_test.exe", "/Fo$bin\", "/Fd$bin\edid_test.pdb",
  "$root\test\edid_test.c", "$root\driver\dispout_edid.c", "$root\driver\dispout_s3d_calc.c")
$edidClOut = Invoke-HostCl $edidArgs -Asan:$asan
$edidClExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl-edid.log') (@("cl.exe $($edidArgs -join ' ')", "asan $asan", "exit $edidClExit") + $edidClOut)
$edidWarn = @($edidClOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($edidClExit -ne 0 -or $edidWarn.Count -ne 0) {
  $edidClOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "edid_test compile failed (exit $edidClExit, $($edidWarn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\edid_test.exe")
$ed = & "$bin\edid_test.exe" 2>&1 | ForEach-Object { "$_" }
$edExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'edid_test.txt') $ed
$ed | ForEach-Object { [Console]::WriteLine($_) }
$edidSum = @($ed | Where-Object { $_ -match '^edid_test: \d+ checks' }) -join ''
$edidSum = $edidSum -replace '^edid_test: ', ''
[Console]::WriteLine("edid_test: $edidSum, exit $edExit (full log $out\edid_test.txt)")

# ---- 4. 多平面叠加的图层池规划：test\hosttest_mpo.c + test\disp\mpo_*.c + driver\dispout_mpo_calc.c ------------------
#   混合器、槽区间与归属不重写：与 hosttest_disp 共用 driver\dispout_calc.c 的纯函数，所以这支也链它。
#   test\hosttest_mpo.c 是检查骨架、影子寄存器夹具与 main（main 的调用顺序就是输出顺序），各节用例按主题分在
#   test\disp\mpo_*.c（按文件名取、排序，新增一份不用改本脚本），共用声明在 test\disp\hosttest_mpo.h。文件名不用
#   test_ 前缀：第 1 节按 test\disp\test_*.c 收 hosttest_disp 的源文件，用了会多出一个 main。driver 的两个源文件
#   照旧写成字面量（tools\ci\host-ci.py 只认正文里写全的 driver\<名>.c）。
$mpoSrcs = @('test\hosttest_mpo.c') + @(Get-ChildItem -LiteralPath (Join-Path $root 'test\disp') -Filter 'mpo_*.c' -File |
  Sort-Object Name | ForEach-Object { "test\disp\$($_.Name)" }) + @('driver\dispout_mpo_calc.c', 'driver\dispout_calc.c') |
  ForEach-Object { Join-Path $root $_ }
$mpoArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_mpo.exe", "/Fo$bin\", "/Fd$bin\hosttest_mpo.pdb") + $mpoSrcs
$mpoClOut = Invoke-HostCl $mpoArgs -Asan:$asan
$mpoClExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl-mpo.log') (@("cl.exe $($mpoArgs -join ' ')", "asan $asan", "exit $mpoClExit") + $mpoClOut)
$mpoWarn = @($mpoClOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($mpoClExit -ne 0 -or $mpoWarn.Count -ne 0) {
  $mpoClOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_mpo compile failed (exit $mpoClExit, $($mpoWarn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_mpo.exe")
$mp = & "$bin\hosttest_mpo.exe" 2>&1 | ForEach-Object { "$_" }
$mpExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_mpo.txt') $mp
$mp | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$mpPass = @($mp | Where-Object { $_ -match '^\s+ok\s' }).Count
$mpFail = @($mp | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_mpo: $mpPass ok, $mpFail FAIL, exit $mpExit (full log $out\hosttest_mpo.txt)")
if ($mpExit -ne 0 -or $mpFail -ne 0 -or -not ($mp -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-DISP: FAIL')
  exit 1
}

# ---- 5. 色彩变换矩阵：test\hosttest_ctm.c + driver\dispout_ctm_calc.c ----------------------------------------------------
#   1D 表的打包与恒等判定复用 driver\dispout_calc.c 的纯函数，所以这支也链它。
$ctmArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_ctm.exe", "/Fo$bin\", "/Fd$bin\hosttest_ctm.pdb",
  "$root\test\hosttest_ctm.c", "$root\driver\dispout_ctm_calc.c", "$root\driver\dispout_calc.c")
$ctmClOut = Invoke-HostCl $ctmArgs -Asan:$asan
$ctmClExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl-ctm.log') (@("cl.exe $($ctmArgs -join ' ')", "asan $asan", "exit $ctmClExit") + $ctmClOut)
$ctmWarn = @($ctmClOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($ctmClExit -ne 0 -or $ctmWarn.Count -ne 0) {
  $ctmClOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_ctm compile failed (exit $ctmClExit, $($ctmWarn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_ctm.exe")
$ct = & "$bin\hosttest_ctm.exe" 2>&1 | ForEach-Object { "$_" }
$ctExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_ctm.txt') $ct
$ct | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$ctPass = @($ct | Where-Object { $_ -match '^\s+ok\s' }).Count
$ctFail = @($ct | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_ctm: $ctPass ok, $ctFail FAIL, exit $ctExit (full log $out\hosttest_ctm.txt)")
if ($ctExit -ne 0 -or $ctFail -ne 0 -or -not ($ct -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-DISP: FAIL')
  exit 1
}

# ---- 6. DDC/CI 传输的纯函数：test\hosttest_ddcci.c --------------------------------------------------------------------
#   纯函数都在 driver\dispout_ddcci.h，没有要链的 .c；执行入口在 driver\dispout_ddcci.c，只在内核里编。
$ddcciArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_ddcci.exe", "/Fo$bin\", "/Fd$bin\hosttest_ddcci.pdb",
  "$root\test\hosttest_ddcci.c")
$ddcciClOut = Invoke-HostCl $ddcciArgs -Asan:$asan
$ddcciClExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl-ddcci.log') (@("cl.exe $($ddcciArgs -join ' ')", "asan $asan", "exit $ddcciClExit") + $ddcciClOut)
$ddcciWarn = @($ddcciClOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($ddcciClExit -ne 0 -or $ddcciWarn.Count -ne 0) {
  $ddcciClOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_ddcci compile failed (exit $ddcciClExit, $($ddcciWarn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_ddcci.exe")
$dd = & "$bin\hosttest_ddcci.exe" 2>&1 | ForEach-Object { "$_" }
$ddExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_ddcci.txt') $dd
$dd | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$ddPass = @($dd | Where-Object { $_ -match '^\s+ok\s' }).Count
$ddFail = @($dd | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_ddcci: $ddPass ok, $ddFail FAIL, exit $ddExit (full log $out\hosttest_ddcci.txt)")
if ($ddExit -ne 0 -or $ddFail -ne 0 -or -not ($dd -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-DISP: FAIL')
  exit 1
}

# ---- 7. 立体 3D 的纯函数：test\hosttest_s3d.c + driver\dispout_s3d_calc.c ---------------------------------------------
#   VOP2 时序字复用 driver\dispout_calc.c 的 RkgDispCalcVpTiming，所以这支也链它。
$s3dArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_s3d.exe", "/Fo$bin\", "/Fd$bin\hosttest_s3d.pdb",
  "$root\test\hosttest_s3d.c", "$root\driver\dispout_s3d_calc.c", "$root\driver\dispout_calc.c")
$s3dClOut = Invoke-HostCl $s3dArgs -Asan:$asan
$s3dClExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl-s3d.log') (@("cl.exe $($s3dArgs -join ' ')", "asan $asan", "exit $s3dClExit") + $s3dClOut)
$s3dWarn = @($s3dClOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($s3dClExit -ne 0 -or $s3dWarn.Count -ne 0) {
  $s3dClOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_s3d compile failed (exit $s3dClExit, $($s3dWarn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_s3d.exe")
$s3 = & "$bin\hosttest_s3d.exe" 2>&1 | ForEach-Object { "$_" }
$s3Exit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_s3d.txt') $s3
$s3 | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$s3Pass = @($s3 | Where-Object { $_ -match '^\s+ok\s' }).Count
$s3Fail = @($s3 | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_s3d: $s3Pass ok, $s3Fail FAIL, exit $s3Exit (full log $out\hosttest_s3d.txt)")
if ($s3Exit -ne 0 -or $s3Fail -ne 0 -or -not ($s3 -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-DISP: FAIL')
  exit 1
}

# ---- 8. 硬件翻转队列的纯函数：test\hosttest_hwfq.c + driver\dispout_hwfq_calc.c ----------------------------------------
#   声明、到时、提交、选择、取消与日志环都是纯算术与位操作，不含 WDK 头；队列与寄存器访问在 dispout_hwfq.c。
$hwfqArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_hwfq.exe", "/Fo$bin\", "/Fd$bin\hosttest_hwfq.pdb",
  "$root\test\hosttest_hwfq.c", "$root\driver\dispout_hwfq_calc.c")
$hwfqClOut = Invoke-HostCl $hwfqArgs -Asan:$asan
$hwfqClExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl-hwfq.log') (@("cl.exe $($hwfqArgs -join ' ')", "asan $asan", "exit $hwfqClExit") + $hwfqClOut)
$hwfqWarn = @($hwfqClOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($hwfqClExit -ne 0 -or $hwfqWarn.Count -ne 0) {
  $hwfqClOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_hwfq compile failed (exit $hwfqClExit, $($hwfqWarn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_hwfq.exe")
$hf = & "$bin\hosttest_hwfq.exe" 2>&1 | ForEach-Object { "$_" }
$hfExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_hwfq.txt') $hf
$hf | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$hfPass = @($hf | Where-Object { $_ -match '^\s+ok\s' }).Count
$hfFail = @($hf | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_hwfq: $hfPass ok, $hfFail FAIL, exit $hfExit (full log $out\hosttest_hwfq.txt)")
if ($hfExit -ne 0 -or $hfFail -ne 0 -or -not ($hf -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-DISP: FAIL')
  exit 1
}

# ---- 9. 可变刷新率、呈现时长与周期帧通知的纯函数：test\hosttest_vrr.c + driver\dispout_vrr_calc.c ----------------------
#   EDID 的范围、能力判定、最长帧、不撕裂翻页的写入值、可达帧长与行号都是算术与位操作，不含 WDK 头。
$vrrArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/Fe$bin\hosttest_vrr.exe", "/Fo$bin\", "/Fd$bin\hosttest_vrr.pdb",
  "$root\test\hosttest_vrr.c", "$root\driver\dispout_vrr_calc.c")
$vrrClOut = Invoke-HostCl $vrrArgs -Asan:$asan
$vrrClExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl-vrr.log') (@("cl.exe $($vrrArgs -join ' ')", "asan $asan", "exit $vrrClExit") + $vrrClOut)
$vrrWarn = @($vrrClOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($vrrClExit -ne 0 -or $vrrWarn.Count -ne 0) {
  $vrrClOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_vrr compile failed (exit $vrrClExit, $($vrrWarn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_vrr.exe")
$vr = & "$bin\hosttest_vrr.exe" 2>&1 | ForEach-Object { "$_" }
$vrExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_vrr.txt') $vr
$vr | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$vrPass = @($vr | Where-Object { $_ -match '^\s+ok\s' }).Count
$vrFail = @($vr | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_vrr: $vrPass ok, $vrFail FAIL, exit $vrExit (full log $out\hosttest_vrr.txt)")
if ($vrExit -ne 0 -or $vrFail -ne 0 -or -not ($vr -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-DISP: FAIL')
  exit 1
}

# ---- 10. 画面回读的纯函数：test\hosttest_wb.c + test\disp\test_wb.c + driver\dispout_wb_calc.c -------------------------
#   用例与 hosttest_disp 共用 test\disp\test_wb.c；本支单独链接一份，只跑画面回读一组，不重编 hosttest_disp。
#   出图尺寸、缩放因子、写回寄存器写值、校准结论与尾段核对都是算术与位操作，不含 WDK 头。
$wbArgs = @('/nologo', '/W4', '/WX', '/utf-8', '/O2', '/Zi', '/D_CRT_SECURE_NO_WARNINGS',
  "/I$root\driver", "/I$root\test\disp", "/Fe$bin\hosttest_wb.exe", "/Fo$bin\", "/Fd$bin\hosttest_wb.pdb",
  "$root\test\hosttest_wb.c", "$root\test\disp\test_wb.c", "$root\driver\dispout_calc.c",
  "$root\driver\dispout_wb_calc.c", "$root\driver\dispout_ctm_calc.c", "$root\driver\dispout_pll.c", "$root\driver\dispout_edid.c",
  "$root\driver\dispout_s3d_calc.c", "$root\driver\dispout_diag_calc.c")
$wbClOut = Invoke-HostCl $wbArgs -Asan:$asan
$wbClExit = $LASTEXITCODE
Save-Lines (Join-Path $bin 'cl-wb.log') (@("cl.exe $($wbArgs -join ' ')", "asan $asan", "exit $wbClExit") + $wbClOut)
$wbWarn = @($wbClOut | Where-Object { $_ -match '\b(warning|error) [A-Z]+\d+' })
if ($wbClExit -ne 0 -or $wbWarn.Count -ne 0) {
  $wbClOut | ForEach-Object { [Console]::WriteLine($_) }
  throw "hosttest_wb compile failed (exit $wbClExit, $($wbWarn.Count) warnings/errors)"
}
[Console]::WriteLine("compile: ok (0 warnings), $bin\hosttest_wb.exe")
$wb = & "$bin\hosttest_wb.exe" 2>&1 | ForEach-Object { "$_" }
$wbExit = $LASTEXITCODE
Save-Lines (Join-Path $out 'hosttest_wb.txt') $wb
$wb | Where-Object { $_ -notmatch '^\s+ok\s' } | ForEach-Object { [Console]::WriteLine($_) }
$wbPass = @($wb | Where-Object { $_ -match '^\s+ok\s' }).Count
$wbFail = @($wb | Where-Object { $_ -match '^\s+FAIL\s' }).Count
[Console]::WriteLine("hosttest_wb: $wbPass ok, $wbFail FAIL, exit $wbExit (full log $out\hosttest_wb.txt)")
if ($wbExit -ne 0 -or $wbFail -ne 0 -or -not ($wb -contains 'RESULT: PASS')) {
  [Console]::WriteLine('SELFTEST-DISP: FAIL')
  exit 1
}

if ($htExit -ne 0 -or $fail -ne 0 -or -not ($ht -contains 'RESULT: PASS') -or
    $edExit -ne 0 -or -not ($edidSum -match ', 0 failures$')) {
  [Console]::WriteLine('SELFTEST-DISP: FAIL')
  exit 1
}
[Console]::WriteLine('SELFTEST-DISP: PASS')
exit 0
