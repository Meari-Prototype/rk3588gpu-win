# fake-d3d12.ps1：单测用的假 d3d12.exe。
# run-tests.ps1 经 run-vkd3d-tests.ps1 的 -ExeOverride 启动它，用来核对运行器对用例输出的判定与调度，
# 不需要开发板与真正的测试程序。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D12-TEST-SUITE
#
# --list-tests 打印 samples\fake-list.txt 后以 0 退出：真程序也只打印用例名，不建设备。
# 其余情形取环境变量 VKD3D_TEST_MATCH 作为用例名，打印 samples\fake-<名字>.txt 的正文（第一行除外），
# 再按第一行的指令行事。第一行以 # 开头，用空格分隔，可写的词：
#   sleep <毫秒>  先等这么久再退出，让并行的另一条用例与它时间重叠
#   crash         以 0xC0000005 退出，模拟访问违例
#   hang          睡 600 秒，由运行器的超时杀掉
#   exit <码>     以该码退出，缺省 0
# --feature-level、--adapter、--warp 收下不用：运行器对它们的核对由 argv 记录完成，这里只看输出与退出码。
# 样例文件缺失或第一行不是指令时，打印一行错误并以 2 退出：运行器会记 Crash，便于看出是单测的输入错了。
$ErrorActionPreference = 'Stop'
$samples = Join-Path $PSScriptRoot 'samples'
$utf8 = [Text.UTF8Encoding]::new($false)

if ($args -contains '--list-tests') {
  [Console]::Out.Write([IO.File]::ReadAllText((Join-Path $samples 'fake-list.txt'), $utf8))
  [Console]::Out.Flush()
  exit 0
}

$name = [string]$env:VKD3D_TEST_MATCH
$path = Join-Path $samples ('fake-' + $name + '.txt')
if (-not $name -or -not (Test-Path -LiteralPath $path -PathType Leaf)) {
  [Console]::Error.WriteLine(('fake-d3d12: no sample for VKD3D_TEST_MATCH={0}: want {1}' -f $name, $path))
  exit 2
}

$lines = [IO.File]::ReadAllLines($path, $utf8)
if ($lines.Count -eq 0 -or -not $lines[0].StartsWith('#')) {
  [Console]::Error.WriteLine(('fake-d3d12: the first line of {0} is not a directive' -f $path))
  exit 2
}

$delayMs = 0
$mode = 'exit'
$code = 0
$tokens = @($lines[0].Substring(1) -split '\s+' | Where-Object { $_ })
for ($i = 0; $i -lt $tokens.Count; $i++) {
  switch ($tokens[$i]) {
    'sleep' {
      $i++
      if ($i -ge $tokens.Count) { [Console]::Error.WriteLine('fake-d3d12: sleep without a value'); exit 2 }
      $delayMs = [int]$tokens[$i]
    }
    'crash' { $mode = 'crash' }
    'hang' { $mode = 'hang' }
    'exit' {
      $i++
      if ($i -ge $tokens.Count) { [Console]::Error.WriteLine('fake-d3d12: exit without a value'); exit 2 }
      $mode = 'exit'
      $code = [int]$tokens[$i]
    }
    default {
      [Console]::Error.WriteLine(('fake-d3d12: unknown directive word ''{0}'' in {1}' -f $tokens[$i], $path))
      exit 2
    }
  }
}

if ($lines.Count -gt 1) {
  [Console]::Out.Write((($lines[1..($lines.Count - 1)]) -join "`r`n") + "`r`n")
  [Console]::Out.Flush()
}
if ($delayMs -gt 0) { Start-Sleep -Milliseconds $delayMs }
switch ($mode) {
  'crash' { exit -1073741819 }
  'hang' { Start-Sleep -Seconds 600; exit 0 }
  default { exit $code }
}
