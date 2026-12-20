# fake-opencl-test.ps1：冒充一个 OpenCL CTS 测试程序，给 run-opencl-cts.ps1 的自测喂五种结果。
# 输出按 CTS 的 harness 写（test_common/harness/testHarness.cpp）：开跑前打 "<名字>..."，
# 结果行打 "<名字> passed" / "<名字> FAILED" / "<名字> test not supported"，
# 末行打 "PASSED|FAILED|SKIPPED ... tests."；设了 CL_CONFORMANCE_RESULTS_FILENAME 就另写一份 JSON。
# 崩溃与超时不写 JSON：真实的 CTS 只在跑完之后才写，进程中途没了就没有这个文件。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：CMP-CTS
param(
  # pass、fail、skip 走完整的一组；crash 死在第一条里；timeout 开跑后一直不退出
  [ValidateSet('pass', 'fail', 'skip', 'crash', 'timeout')][string]$Mode = 'pass',
  # 测试名，出现在结果行里
  [string]$Name = 'fake_case'
)
$ErrorActionPreference = 'Stop'
$utf8 = [Text.UTF8Encoding]::new($false)

function Out([string]$Text) { [Console]::WriteLine($Text) }

function Write-FakeJson([string]$Status) {
  $path = $env:CL_CONFORMANCE_RESULTS_FILENAME
  if (-not $path) { return }
  $body = "{`n`t`"cmd`": `"fake`",`n`t`"args`": `"`",`n`t`"results`": {`n`t`t`"$Name`": `"$Status`"`n`t}`n}`n"
  [IO.File]::WriteAllText($path, $body, $utf8)
  Out ("Saving results to ${path}: success!")
}

# 与真 CTS 一样的固定开头。真程序按 CL_PLATFORM_INDEX 选平台，这里只回显读到的那两个变量，
# 便于核对脚本有没有把它们传进来。
Out ' Initializing random seed to 0.'
Out ("Requesting Default device based on command line for platform index {0} and device index 0" -f $env:CL_PLATFORM_INDEX)
Out 'Compute Device Name = fake device, Compute Device Vendor = Mesa, Compute Device Version = OpenCL 3.0 , CL C Version = OpenCL C 1.2 '
Out 'Initialize timer'
Out ("{0}..." -f $Name)

switch ($Mode) {
  'pass' {
    # 测试自己打的一行：mesa 的基线清单里有这种行（Basic@get_global_linear_id），JSON 里没有
    Out ("get_{0} passed" -f $Name)
    Out ("{0} passed" -f $Name)
    Out 'PASSED sub-test.'
    Out 'PASSED 1 of 1 tests.'
    Write-FakeJson 'pass'
    exit 0
  }
  'fail' {
    Out ("{0} FAILED" -f $Name)
    Out 'FAILED 1 of 1 tests.'
    Write-FakeJson 'fail'
    exit 1
  }
  'skip' {
    Out ("{0} test not supported" -f $Name)
    Out 'PASSED sub-test.'
    Out 'PASSED 1 of 1 tests.'
    Write-FakeJson 'skip'
    exit 0
  }
  'crash' {
    # 进程在第一条测试里退出：没有结果行、没有总结行、没有 JSON
    [Console]::Error.WriteLine('fake crash: access violation')
    exit 3
  }
  'timeout' {
    Start-Sleep -Seconds 120
    exit 0
  }
}
