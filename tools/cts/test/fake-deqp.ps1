# fake-deqp.ps1：自测用的假 deqp-vk.exe。run-tests.ps1 生成一个 .cmd 外壳调用它，交给 run-deqp-vk.ps1 的 -Exe。
# 输出照 CTS 的格式：stdout 先打 "Test case '<名字>'.."，qpa 再写 #beginTestCaseResult
# [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuTestSessionExecutor.cpp:223-232]；跑完写 Result 与 #endTestCaseResult，
# stdout 打 "  Pass (Pass)"（同文件 :307）；整份清单走完时 qpa 写 #endSession，stdout 打 "Test run totals:"
# [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuApp.cpp:251]。
# 环境变量 FAKE_DEQP_CRASH：逗号分隔的用例名。跑到这条只写开头，以退出码 3 退出，像板上 panvk 断言触发的 abort()。
# 环境变量 FAKE_DEQP_CRASH_NOLOG：逗号分隔的用例名。跑到这条只打 stdout 的开头行，不写 qpa，以退出码 3 退出，
# 像板上 abort() 把 qpa 里还没落盘的那点内容一起丢掉：stdout 有用例开头，日志里一条结果都没有。
# 环境变量 FAKE_DEQP_SKIP：逗号分隔的用例名。这些不跑也不报，像清单里有、程序里没有的用例。
# 环境变量 FAKE_DEQP_EXE：.cmd 外壳写进被冒充的程序名。为 glcts.exe 时先核对运行时数据目录 <archive>\gl_cts
# （deqp-vk 的数据在 vulkan\ 下），把除清单与日志文件名以外的参数原样打一行，单测据此核对 -ExtraArgs 传到了程序。
# 命令行由 .cmd 外壳放进 FAKE_DEQP_ARGS 再转过来：pwsh -File 会把 "--x=C:\y" 在冒号处拆成两个参数，加 -- 也一样。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-CONF-CTS、TST-CONF-GLCTS
$caselist = ''
$qpa = ''
$archive = ''
$rest = [Collections.Generic.List[string]]::new()
foreach ($m in [regex]::Matches([string]$env:FAKE_DEQP_ARGS, '"([^"]*)"|(\S+)')) {
  $a = if ($m.Groups[1].Success) { $m.Groups[1].Value } else { $m.Groups[2].Value }
  if ($a.StartsWith('--deqp-caselist-file=')) { $caselist = $a.Substring(21) }
  elseif ($a.StartsWith('--deqp-log-filename=')) { $qpa = $a.Substring(20) }
  else {
    # 清单与日志文件名是假程序自己要用的两个参数；其余（含运行器在末尾追加的 -ExtraArgs）原样留着。
    if ($a.StartsWith('--deqp-archive-dir=')) { $archive = $a.Substring(19) }
    $rest.Add($a)
  }
}
if (-not $caselist -or -not $qpa) {
  [Console]::Error.WriteLine('fake-deqp: missing --deqp-caselist-file or --deqp-log-filename')
  exit 2
}
$exeName = [string]$env:FAKE_DEQP_EXE
if ($exeName -ieq 'glcts.exe') {
  # glcts 的运行时数据在 <archive>\gl_cts 下。运行器已经把目录检查放在启动之前，这里再核一次，
  # 让单测即使绕过运行器也能看出数据目录给错了。
  $dataDir = if ($archive) { Join-Path $archive 'gl_cts' } else { 'gl_cts' }
  if (-not (Test-Path -LiteralPath $dataDir)) {
    [Console]::Error.WriteLine("fake-deqp: glcts data dir not found: $dataDir")
    exit 2
  }
}
$utf8 = [Text.UTF8Encoding]::new($false)
function Split-Names([string]$Value) {
  if (-not $Value) { return @() }
  return @($Value.Split(',') | ForEach-Object { $_.Trim() } | Where-Object { $_ })
}
$crash = Split-Names $env:FAKE_DEQP_CRASH
$crashNoLog = Split-Names $env:FAKE_DEQP_CRASH_NOLOG
$skip = Split-Names $env:FAKE_DEQP_SKIP
function Write-Std([string]$Text) { [Console]::Out.Write($Text); [Console]::Out.Flush() }
function Write-Qpa([string]$Text) { [IO.File]::AppendAllText($qpa, $Text, $utf8) }

Write-Std "Writing test log into $qpa`n"
# 收到的参数打一行：运行器自带的在前，-ExtraArgs 追加在最后，单测核对末尾这一段原样到达。
Write-Std ("fake-deqp: exe={0} args={1}`n" -f $exeName, ($rest -join ' '))
Write-Qpa "#sessionInfo releaseName fake-deqp`n`n#beginSession`n"
$passed = 0
foreach ($raw in [IO.File]::ReadAllLines($caselist, $utf8)) {
  $name = $raw.Trim()
  if (-not $name -or $skip -contains $name) { continue }
  Write-Std "`nTest case '$name'..`n"
  if ($crashNoLog -contains $name) {
    # 板上 abort() 把 qpa 里还没落盘的内容一起丢掉：stdout 有开头行，日志里没有这一条。
    [Console]::Error.WriteLine('Assertion failed: !ret, file fake-deqp.ps1')
    exit 3
  }
  Write-Qpa "`n#beginTestCaseResult $name`n<TestCaseResult CasePath=`"$name`">`n"
  if ($crash -contains $name) {
    [Console]::Error.WriteLine('Assertion failed: !ret, file fake-deqp.ps1')
    exit 3
  }
  Write-Qpa " <Number Name=`"TestDuration`" Description=`"Test case duration in microseconds`" Tag=`"Time`" Unit=`"us`">1000</Number>`n"
  Write-Qpa " <Result StatusCode=`"Pass`">Pass</Result>`n</TestCaseResult>`n`n#endTestCaseResult`n"
  Write-Std "  Pass (Pass)`n"
  $passed++
}
Write-Qpa "`n#endSession`n"
Write-Std "`nDONE!`n`nTest run totals:`n  Passed:        $passed/$passed (100.0%)`n"
exit 0
