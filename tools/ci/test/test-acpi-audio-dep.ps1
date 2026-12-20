# test-acpi-audio-dep.ps1：切片 INS-ACPI-GPU:audio-dep 的 devices 一步的回归自测，电脑上运行，不连开发板。
# 读 docs\install\acpi\gpu-node\board-checks.psd1，核两件事：
#   1. 步骤命令里五个设备实例号各只有一个反斜杠。.psd1 的单引号字符串不转义反斜杠，写两个时开发板上的
#      Get-PnpDevice -InstanceId 查不到设备，五项都打印 missing。
#   2. 问题码按数字写出。开发板上 Get-PnpDevice 的 Problem 属性直接插值得到枚举名（开发板实测：
#      'PKGDEV ACPI\RKCP3005\0 status=OK problem=CM_PROB_NONE'），判定的正则写的是 problem=0。
# 做法：用本地的同名函数代替 Get-PnpDevice（返回 Status 为 OK、Problem 为枚举值 CM_PROB_NONE 的对象），运行切片里
# 的命令原文，把输出逐行交给切片的五条判定正则；开发板实测的那一行另交一遍，应当不匹配。
# 末行：TEST-ACPI-AUDIO-DEP: PASS (<n> checks) 或 TEST-ACPI-AUDIO-DEP: FAIL (<n> of <m> checks)。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-ACPI-GPU
Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'

enum TestCmProb { CM_PROB_NONE = 0 }

$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
$spec = Import-PowerShellDataFile -LiteralPath (Join-Path $root 'docs\install\acpi\gpu-node\board-checks.psd1')
$slice = @($spec.Slices | Where-Object { $_.Name -ceq 'audio-dep' })[0]
$step = @($slice.Steps | Where-Object { $_.Name -ceq 'devices' })[0]
$cmd = "$($step.Args[2])"

$script:n = 0
$script:bad = 0
function Check([bool]$Ok, [string]$What) {
  $script:n++
  if (-not $Ok) { $script:bad++; "FAIL $What" }
}

$ids = 'ACPI\RKCP3005\0', 'ACPI\RKCP3003\5', 'ACPI\RKCP3003\6', 'ACPI\RKCP3003\4', 'ACPI\RKCP3009\0'
foreach ($id in $ids) { Check ($cmd.Contains("'$id'")) "instance id $id is written with one backslash" }
Check (-not $cmd.Contains('\\')) 'the command has no doubled backslash'
Check ($cmd.Contains('[int]$d.Problem')) 'the problem code is printed as a number'

# 本地代替开发板的 Get-PnpDevice：五个设备都在、状态 OK、问题码为枚举值。
function Get-PnpDevice {
  param([string]$InstanceId, $ErrorAction)
  [pscustomobject]@{ InstanceId = $InstanceId; Status = 'OK'; Problem = [TestCmProb]::CM_PROB_NONE }
}
$lines = @(& ([scriptblock]::Create($cmd)))
Check ($lines.Count -eq 5) "five PKGDEV lines (got $($lines.Count))"

$board = 'PKGDEV ACPI\RKCP3005\0 status=OK problem=CM_PROB_NONE'
foreach ($c in @($slice.Checks | Where-Object { $_.ContainsKey('From') -and $_.From -ceq 'devices' -and $_.Kind -ceq 'match' })) {
  $hit = @($lines | Where-Object { $_ -match $c.Pattern })
  Check ($hit.Count -eq 1) "check $($c.Id) matches one line of the step output"
}
$gpu = @($slice.Checks | Where-Object { $_.Id -ceq 'gpu' })[0]
Check (-not ($board -match $gpu.Pattern)) 'the board line with the enum name does not pass the gpu check'

if ($script:bad -eq 0) { "TEST-ACPI-AUDIO-DEP: PASS ($script:n checks)"; exit 0 }
"TEST-ACPI-AUDIO-DEP: FAIL ($script:bad of $script:n checks)"
exit 1
