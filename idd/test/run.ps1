# run.ps1：编并跑 idd\test\idd_render_policy_test.cpp、idd_vmon_policy_test.cpp、idd_edid_test.cpp
#   的自测。x64 cl /W4 /WX /EHsc /O2，纯函数头 idd\idd_render_policy.h、idd\idd_vmon_policy.h、
#   idd\idd_edid.h 的 PC 单测（GPU 实例账本、卡死看门狗，时间线取自板上日志；虚拟显示器的 Presence 状态机与
#   0xE03 打包 / 解析，掩码取板上读数；Mode 解析与 EDID 生成，DTD 字段对 DMT / CTA-861 标准时序）。
#   三个文件编进同一个 exe，共用一份计数。输出放系统临时目录 %TEMP%\idd_render_policy_test\（不在仓库里，
#   不用 .gitignore）。不碰板子、不下载、不安装。
#   再跑 test-vmon-log.ps1（板上取日志脚本 vmon-log.ps1，及按开发板证据回放显示器报告的开发板切片）、
#   test-vmon-identity.ps1（虚拟显示器的 ContainerId 与连接器号只取自驱动的常量表，与 ccd-topo.ps1 的表一致）与
#   test-vmon-config.ps1（板上配置脚本 vmon-config.ps1 的判断与等待），两者都把系统边界全部替换，
#   不碰注册表与设备，日志写在同一个临时目录。
#   再编 idd_swapchain_test.cpp（交换链由谁删、停止方等不等，按板上日志重放拆除序列）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-DRV、VDP-CFG
<#
.EXAMPLE
  pwsh -NoProfile -File idd\test\run.ps1
#>
[CmdletBinding(PositionalBinding = $false)]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path -LiteralPath $vcvars)) { throw "vcvarsall.bat not found: $vcvars" }
$out = Join-Path ([IO.Path]::GetTempPath()) 'idd_render_policy_test'
New-Item -ItemType Directory -Force $out | Out-Null
$src = Join-Path $PSScriptRoot 'idd_render_policy_test.cpp'
$srcVmon = Join-Path $PSScriptRoot 'idd_vmon_policy_test.cpp'
$srcEdid = Join-Path $PSScriptRoot 'idd_edid_test.cpp'
$srcSwap = Join-Path $PSScriptRoot 'idd_swapchain_test.cpp'
$exe = Join-Path $out 'idd_render_policy_test.exe'
if (Test-Path -LiteralPath $exe) { Remove-Item -LiteralPath $exe -Force }

# cl 的 stdout 在 cmd 里直接带出；/utf-8 保证源码里的中文注释不触发 C4819
$cmd = "`"$vcvars`" x64 >nul 2>&1 && cl /nologo /W4 /WX /EHsc /O2 /utf-8 /Fe:`"$exe`" /Fo:`"$out\\`" `"$src`" `"$srcVmon`" `"$srcEdid`" `"$srcSwap`" 2>&1"
$o = & cmd.exe /c $cmd
$o | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $exe)) { throw "cl failed ($LASTEXITCODE)" }
Write-Host '=== run'
& $exe
$unit = $LASTEXITCODE
Write-Host '=== vmon-log.ps1'
& pwsh -NoProfile -File (Join-Path $PSScriptRoot 'test-vmon-log.ps1') -TempRoot $out
$logExit = $LASTEXITCODE
Write-Host '=== vmon identity'
& pwsh -NoProfile -File (Join-Path $PSScriptRoot 'test-vmon-identity.ps1')
$identExit = $LASTEXITCODE
Write-Host '=== vmon-config.ps1'
& pwsh -NoProfile -File (Join-Path $PSScriptRoot 'test-vmon-config.ps1') -TempRoot $out
$scriptExit = $LASTEXITCODE
if ($unit -ne 0) { exit $unit }
if ($logExit -ne 0) { exit $logExit }
if ($identExit -ne 0) { exit $identExit }
exit $scriptExit
