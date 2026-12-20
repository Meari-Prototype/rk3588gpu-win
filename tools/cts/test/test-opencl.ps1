# test-opencl.ps1：run-opencl-cts.ps1 的自测，由 run-tests.ps1 末尾点源执行，共用它的 Check、$tmp 与计数。
# 喂真实输入：结果解析用电脑上跑 x64 CTS 的原始输出（opencl-*.out 与 .json，机器相关的路径已换成 C:\cts）；
# 清单解析用快速清单的原文节选（opencl-profile-sample.csv）。
# 五种结果另用 fake-opencl-test.ps1 冒充测试程序跑一整轮，从 results.csv 逐行核对。
# 平台选择用 fake-clprobe.ps1 冒充 clprobe -loader：一个匹配、没有匹配、两个同版本、两个不同版本。
# 续跑（-Resume）的已完成组判据用板上 results.csv 的原文行，整条流程把一轮结果截成中途停下的样子再续跑。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：CMP-CTS
$openClRun = Join-Path $cts 'run-opencl-cts.ps1'
$fakeOpenClTest = Join-Path $here 'fake-opencl-test.ps1'
$fakeClProbe = Join-Path $here 'fake-clprobe.ps1'
. $openClRun

# ---- 8a. 清单解析：原文节选 ----
$profSample = Join-Path $here 'opencl-profile-sample.csv'
$rows = Read-OpenClProfile $profSample
Check 'opencl profile: 8 rows' ($rows.Count -eq 8) "got $($rows.Count)"
Check 'opencl profile: name of row 0' ($rows[0].Name -ceq 'Compute Info') "got '$($rows[0].Name)'"
Check 'opencl profile: relative path of row 0' ($rows[0].RelPath -ceq 'computeinfo/test_computeinfo') "got '$($rows[0].RelPath)'"
Check 'opencl profile: row 0 has no args' ($rows[0].Args.Count -eq 0) "got $($rows[0].Args.Count)"
Check 'opencl profile: wildcard arg kept' ($rows[2].Args.Count -eq 1 -and $rows[2].Args[0] -ceq 'quick*') "got '$($rows[2].Args -join ' ')'"
Check 'opencl profile: 4 args of image row' (($rows[3].Args -join '|') -ceq 'CL_FILTER_NEAREST|int|1D|1Darray') "got '$($rows[3].Args -join '|')'"
Check 'opencl profile: cpu row device type' ($rows[4].DeviceType -ceq 'CL_DEVICE_TYPE_CPU') "got '$($rows[4].DeviceType)'"
Check 'opencl profile: cpu row name' ($rows[4].Name -ceq 'Images (Kernel CL_FILTER_LINEAR)') "got '$($rows[4].Name)'"
Check 'opencl profile: cpu row path and args' ($rows[4].RelPath -ceq 'images/kernel_read_write/test_image_streams' -and ($rows[4].Args -join ' ') -ceq 'CL_FILTER_LINEAR') "got '$($rows[4].RelPath) / $($rows[4].Args -join ' ')'"
Check 'opencl profile: -w arg kept' (($rows[5].Args -join ' ') -ceq '-w') "got '$($rows[5].Args -join ' ')'"
Check 'opencl profile: gl sharing row read' ($rows[6].Name -ceq 'OpenCL-GL Sharing' -and $rows[6].RelPath -ceq 'gl/test_gl') "got '$($rows[6].Name)'"

# ---- 8b. 结果解析：电脑上跑 x64 CTS 的原始输出 ----
# 样本是电脑上用 x64 驱动包
#  与 x64 RusticlOpenCL.dll（RUSTICL_ENABLE=llvmpipe）跑出来的原文。
$basicOut = Read-OpenClOutput ([IO.File]::ReadAllText((Join-Path $here 'opencl-basic.out'), $utf8))
Check 'opencl out: basic 2 results' ($basicOut.Tests.Count -eq 2) "got $($basicOut.Tests.Count)"
Check 'opencl out: basic names and status' `
  (($basicOut.Tests | ForEach-Object { "$($_.Name)=$($_.Status)" }) -join ',' -ceq 'global_linear_id=Pass,local_linear_id=Pass') `
  "got $(($basicOut.Tests | ForEach-Object { "$($_.Name)=$($_.Status)" }) -join ',')"
# 测试自己打的两行（get_global_linear_id、get_local_linear_id 各打两次）不是 harness 的结果行，单独收
Check 'opencl out: basic 4 inner lines' ($basicOut.Inner.Count -eq 4 -and $basicOut.Inner[0].Name -ceq 'get_global_linear_id') "got $($basicOut.Inner.Count)"
Check 'opencl out: basic inner is pass' ($basicOut.Inner[0].Status -ceq 'Pass')
Check 'opencl out: basic summary' ($basicOut.Summary -ceq 'PASSED') "got '$($basicOut.Summary)'"
Check 'opencl out: basic no open test' ($basicOut.Running -ceq '') "got '$($basicOut.Running)'"

$pipesOut = Read-OpenClOutput ([IO.File]::ReadAllText((Join-Path $here 'opencl-pipes.out'), $utf8))
Check 'opencl out: pipes has no result line' ($pipesOut.Tests.Count -eq 0 -and $pipesOut.Inner.Count -eq 0) "tests=$($pipesOut.Tests.Count)"
Check 'opencl out: pipes summary SKIPPED' ($pipesOut.Summary -ceq 'SKIPPED') "got '$($pipesOut.Summary)'"

$argOut = Read-OpenClOutput ([IO.File]::ReadAllText((Join-Path $here 'opencl-argerror.out'), $utf8))
Check 'opencl out: rejected test name kept' ($argOut.ArgError -ceq 'cllinkprogram') "got '$($argOut.ArgError)'"
Check 'opencl out: rejected run has no summary' ($argOut.Summary -ceq '') "got '$($argOut.Summary)'"

$nsOut = Read-OpenClOutput ([IO.File]::ReadAllText((Join-Path $here 'opencl-notsupported.out'), $utf8))
Check 'opencl out: not supported is one result' ($nsOut.Tests.Count -eq 1 -and $nsOut.Tests[0].Status -ceq 'NotSupported') "got $($nsOut.Tests.Count)"
Check 'opencl out: not supported name' ($nsOut.Tests[0].Name -ceq 'consistency_missing_compiler') "got '$($nsOut.Tests[0].Name)'"
Check 'opencl out: not supported group still passes' ($nsOut.Summary -ceq 'PASSED') "got '$($nsOut.Summary)'"

# ---- 8c. JSON 结果：CTS 自己写的 ----
$basicJson = Read-OpenClJson (Join-Path $here 'opencl-basic.json')
Check 'opencl json: basic 2 entries' ($basicJson.Count -eq 2) "got $($basicJson.Count)"
Check 'opencl json: basic entries are pass' (($basicJson | ForEach-Object { $_.Status }) -join ',' -ceq 'Pass,Pass') "got $(($basicJson | ForEach-Object { $_.Status }) -join ',')"
$pipesJson = Read-OpenClJson (Join-Path $here 'opencl-pipes.json')
Check 'opencl json: pipes 55 entries' ($pipesJson.Count -eq 55) "got $($pipesJson.Count)"
Check 'opencl json: pipes entries are skip' (@($pipesJson | Where-Object { $_.Status -cne 'NotSupported' }).Count -eq 0)
Check 'opencl json: missing file is empty' ((Read-OpenClJson (Join-Path $tmp 'no-such.json')).Count -eq 0)

# ---- 8d. 一组折成结果行 ----
function New-OpenClRun([string]$OutFile, [string]$JsonFile, [int]$ExitCode = 0, [bool]$Killed = $false) {
  return [pscustomobject]@{
    Stdout = if ($OutFile) { [IO.File]::ReadAllText($OutFile, $utf8) } else { '' }
    JsonPath = if ($JsonFile) { $JsonFile } else { Join-Path $tmp 'no-such.json' }
    ExitCode = $ExitCode; Seconds = [double]1.5; Killed = $Killed
    OutPath = ''; ErrPath = ''
  }
}
$g = [pscustomobject]@{ Name = 'Basic' }
$res = ConvertTo-OpenClRows -Group $g -Run (New-OpenClRun (Join-Path $here 'opencl-basic.out') (Join-Path $here 'opencl-basic.json'))
Check 'opencl rows: basic group passes' ($res.Group -ceq 'Pass') "got '$($res.Group)'"
Check 'opencl rows: basic 5 rows' ($res.Rows.Count -eq 5) "got $($res.Rows.Count)"
Check 'opencl rows: group row first' ($res.Rows[0].Case -ceq 'Basic' -and $res.Rows[0].Status -ceq 'Pass' -and $res.Rows[0].Seconds -ceq '1.500') "got '$($res.Rows[0].Case)/$($res.Rows[0].Seconds)'"
Check 'opencl rows: subtest names use @' `
  (($res.Rows | Select-Object -Skip 1 | ForEach-Object { $_.Case }) -join ',' -ceq 'Basic@global_linear_id,Basic@local_linear_id,Basic@get_global_linear_id,Basic@get_local_linear_id') `
  "got $(($res.Rows | Select-Object -Skip 1 | ForEach-Object { $_.Case }) -join ',')"
Check 'opencl rows: subtest seconds empty' (@($res.Rows | Select-Object -Skip 1 | Where-Object { $_.Seconds -ne '' }).Count -eq 0)

$g = [pscustomobject]@{ Name = 'Pipes' }
$res = ConvertTo-OpenClRows -Group $g -Run (New-OpenClRun (Join-Path $here 'opencl-pipes.out') (Join-Path $here 'opencl-pipes.json'))
Check 'opencl rows: init skip is notsupported' ($res.Group -ceq 'NotSupported') "got '$($res.Group)'"
# 整组在初始化阶段跳过时不给 55 个测试各写一行：只有组名一行，原因写在 note 里
Check 'opencl rows: init skip writes one row' ($res.Rows.Count -eq 1) "got $($res.Rows.Count)"
Check 'opencl rows: init skip note' ($res.Note -match 'suite initialization' -and $res.Note -match '55') "got '$($res.Note)'"

$g = [pscustomobject]@{ Name = 'API' }
$res = ConvertTo-OpenClRows -Group $g -Run (New-OpenClRun (Join-Path $here 'opencl-argerror.out') '' 1)
Check 'opencl rows: rejected name is crash' ($res.Group -ceq 'Crash') "got '$($res.Group)'"
Check 'opencl rows: rejected name in note' ($res.Note -match 'not accepted: cllinkprogram') "got '$($res.Note)'"

$g = [pscustomobject]@{ Name = 'API' }
$res = ConvertTo-OpenClRows -Group $g -Run (New-OpenClRun (Join-Path $here 'opencl-notsupported.out') (Join-Path $here 'opencl-notsupported.json'))
Check 'opencl rows: unsupported subtest makes group notsupported' ($res.Group -ceq 'NotSupported' -and $res.Rows.Count -eq 2) "got '$($res.Group)' rows=$($res.Rows.Count)"
Check 'opencl rows: unsupported subtest row' ($res.Rows[1].Case -ceq 'API@consistency_missing_compiler' -and $res.Rows[1].Status -ceq 'NotSupported') "got '$($res.Rows[1].Case)/$($res.Rows[1].Status)'"

$g = [pscustomobject]@{ Name = 'Basic' }
$res = ConvertTo-OpenClRows -Group $g -Run (New-OpenClRun (Join-Path $here 'opencl-basic.out') '' 137 $true)
Check 'opencl rows: killed is timeout' ($res.Group -ceq 'Timeout') "got '$($res.Group)'"
Check 'opencl rows: killed keeps the finished subtests' ($res.Rows.Count -eq 5) "got $($res.Rows.Count)"
# 停在某一条里被杀：这一条记 Timeout，其余用例没有开始，不写行
$openTestOut = Join-Path $tmp 'opencl-open-test.out'
[IO.File]::WriteAllText($openTestOut, "test_a...`r`n", $utf8)
$g = [pscustomobject]@{ Name = 'Basic' }
$res = ConvertTo-OpenClRows -Group $g -Run (New-OpenClRun $openTestOut '' 137 $true)
Check 'opencl rows: killed inside a test marks it' ($res.Rows.Count -eq 2 -and $res.Rows[1].Case -ceq 'Basic@test_a' -and $res.Rows[1].Status -ceq 'Timeout') "got $($res.Rows.Count) '$($res.Rows[1].Case)/$($res.Rows[1].Status)'"
Check 'opencl rows: killed inside a test notes it' ($res.Note -match 'running test: test_a') "got '$($res.Note)'"

# test_spir 判出设备不支持 cl_khr_spir 后直接从 main 返回 0，只打一行跳过说明、没有总结行。
# 样本是开发板实测的 SPIR 一节全文（353 字节），开发板上整轮记成 Crash。
$spirOut = Read-OpenClOutput ([IO.File]::ReadAllText((Join-Path $here 'opencl-spir.out'), $utf8))
Check 'opencl out: spir self skip line kept' ($spirOut.SelfSkip -ceq 'cl_khr_spir is not supported on this device. Skipping test.') "got '$($spirOut.SelfSkip)'"
Check 'opencl out: spir has no summary' ($spirOut.Summary -ceq '' -and $spirOut.Running -ceq '') "summary='$($spirOut.Summary)' running='$($spirOut.Running)'"
$g = [pscustomobject]@{ Name = 'SPIR' }
$res = ConvertTo-OpenClRows -Group $g -Run (New-OpenClRun (Join-Path $here 'opencl-spir.out') '' 0)
Check 'opencl rows: self skip with exit 0 is notsupported' ($res.Group -ceq 'NotSupported' -and $res.Rows.Count -eq 1) "got '$($res.Group)' rows=$($res.Rows.Count)"
Check 'opencl rows: self skip note' ($res.Note -match 'skipped itself \(exit 0\): cl_khr_spir') "got '$($res.Note)'"
# 同样的输出但退出码不为 0（例如退出时崩溃）仍记 Crash
$res = ConvertTo-OpenClRows -Group $g -Run (New-OpenClRun (Join-Path $here 'opencl-spir.out') '' -1073741819)
Check 'opencl rows: self skip with bad exit is crash' ($res.Group -ceq 'Crash') "got '$($res.Group)'"
Check 'opencl rows: self skip crash note has exit code' ($res.Note -match 'exit -1073741819, no result summary') "got '$($res.Note)'"

# 平台表：电脑上 clprobe -loader 的原始输出（3 个平台，模块路径是系统路径）
# 样本是电脑上用 mesa\tests\out\x64\clprobe.exe 跑出来的原文。
$probeText = [IO.File]::ReadAllText((Join-Path $here 'opencl-clprobe-loader.out'), $utf8)
$plats = Read-OpenClProbePlatforms $probeText
Check 'opencl probe: 3 platforms' ($plats.Count -eq 3) "got $($plats.Count)"
Check 'opencl probe: indices in order' ((($plats | ForEach-Object { $_.Index }) -join ',') -ceq '0,1,2') "got $(($plats | ForEach-Object { $_.Index }) -join ',')"
Check 'opencl probe: names in order' (($plats | ForEach-Object { $_.Name }) -join '|' -ceq 'rusticl|NVIDIA CUDA|Intel(R) OpenCL Graphics') "got $(($plats | ForEach-Object { $_.Name }) -join '|')"
# 平台一节与设备一节省两节，driver version 要按设备一节里的 "platform[N]: n device(s)" 归属。
# 挂在最后见到的平台头上的话，rusticl 的版本会被记到 Intel 上，测试就会被送到别的平台的驱动上。
Check 'opencl probe: rusticl driver version' ($plats[0].Driver -ceq '26.0.8 (git-977e8e322a)') "got '$($plats[0].Driver)'"
Check 'opencl probe: nvidia driver version' ($plats[1].Driver -ceq '591.86') "got '$($plats[1].Driver)'"
Check 'opencl probe: intel driver version' ($plats[2].Driver -ceq '32.0.101.7088') "got '$($plats[2].Driver)'"
Check 'opencl probe: one platform matches the expected commit' `
  (@($plats | Where-Object { $_.Driver -like '*977e8e32*' }).Count -eq 1 -and (@($plats | Where-Object { $_.Driver -like '*977e8e32*' })[0].Name -ceq 'rusticl')) `
  "got $(($plats | Where-Object { $_.Driver -like '*977e8e32*' } | ForEach-Object { $_.Name }) -join ',')"

# 平台表：开发板上包里的驱动已向系统注册、-Icd 又指定同一份时的原文，加载器列出两个平台，
# 两行的 driver version 一字不差。选平台取第一个，并写一行说明看到几个、取了哪一个。
# 样本是开发板实测的 clprobe 输出原文。
$twoSameText = [IO.File]::ReadAllText((Join-Path $here 'opencl-clprobe-loader-two-same.out'), $utf8)
$twoSame = Read-OpenClProbePlatforms $twoSameText
Check 'opencl probe same: 2 platforms' ($twoSame.Count -eq 2) "got $($twoSame.Count)"
Check 'opencl probe same: both driver versions equal' `
  ($twoSame[0].Driver -ceq '26.0.8 (git-b2743a7aee)' -and $twoSame[1].Driver -ceq $twoSame[0].Driver) `
  "got '$($twoSame[0].Driver)' / '$($twoSame[1].Driver)'"
$pick = Select-OpenClPlatform $twoSame 'b2743a7aee'
Check 'opencl pick same: no error' ($pick.Error -ceq '') "got '$($pick.Error)'"
Check 'opencl pick same: takes the first platform' ($pick.Platform.Index -eq 0) "got $($pick.Platform.Index)"
Check 'opencl pick same: note says how many and which' `
  ($pick.Note -ceq 'platform: 2 platforms match ''b2743a7aee'' with the same driver version "26.0.8 (git-b2743a7aee)"; using platform[0] name="rusticl"') `
  "got '$($pick.Note)'"
# 只有一个匹配时不多写一行；一个匹配都没有时停下。
$pick = Select-OpenClPlatform $plats '977e8e32'
Check 'opencl pick one: platform 0 and no note' ($pick.Platform.Index -eq 0 -and $pick.Note -ceq '' -and $pick.Error -ceq '') "got '$($pick.Note)' / '$($pick.Error)'"
$pick = Select-OpenClPlatform $plats 'deadbeef'
Check 'opencl pick none: stops and lists the table' ($pick.Error -match 'got 0; seen: platform\[0\] name="rusticl" driver="26.0.8 \(git-977e8e322a\)"') "got '$($pick.Error)'"
# 版本不同的多个匹配：分不清是哪个实现，仍然停下。两个版本取自上面两个平台的版本，第二个改一位。
$twoDiff = @(
  [pscustomobject]@{ Index = 0; Name = 'rusticl'; Driver = '26.0.8 (git-b2743a7aee)' }
  [pscustomobject]@{ Index = 1; Name = 'rusticl'; Driver = '26.0.9 (git-b2743a7aee)' }
)
$pick = Select-OpenClPlatform $twoDiff 'b2743a7aee'
Check 'opencl pick diff: stops' ($pick.Error -match 'got 2 with 2 different driver versions; seen: platform\[0\].*platform\[1\]') "got '$($pick.Error)'"
Check 'opencl pick diff: no platform' ($null -eq $pick.Platform)

# ---- 8e. 整条流程：假测试程序跑五种结果 ----
$openClPkg = Join-Path $tmp 'opencl-pkg'
New-Item -ItemType Directory -Force $openClPkg | Out-Null
# 冒充测试程序的 .cmd 外壳：run-opencl-cts.ps1 只能启动 exe 或 cmd，模式经参数转给 fake-opencl-test.ps1。
foreach ($mode in @('pass', 'fail', 'skip', 'crash', 'timeout')) {
  $dir = Join-Path $openClPkg ('fake-' + $mode)
  New-Item -ItemType Directory -Force $dir | Out-Null
  $body = '@"{0}" -NoProfile -File "{1}" -Mode {2} -Name fake_case' -f $pwsh, $fakeOpenClTest, $mode
  [IO.File]::WriteAllText((Join-Path $dir ('test_' + $mode + '.cmd')), $body + "`r`n@exit /b %ERRORLEVEL%`r`n", $utf8)
}
# 被测 DLL 的内容不影响脚本，只要文件在
$openClIcd = Join-Path $openClPkg 'RusticlOpenCL.dll'
[IO.File]::WriteAllText($openClIcd, 'not a real dll', $utf8)
foreach ($mode in @('one', 'none', 'same', 'two', 'fail')) {
  $body = '@"{0}" -NoProfile -File "{1}" -Mode {2}' -f $pwsh, $fakeClProbe, $mode
  [IO.File]::WriteAllText((Join-Path $openClPkg ('clprobe-' + $mode + '.cmd')), $body + "`r`n@exit /b %ERRORLEVEL%`r`n", $utf8)
}
$openClProfile = Join-Path $openClPkg 'profile.csv'
$profileLines = @(
  'Pass Group,fake-pass/test_pass.cmd'
  'Fail Group,fake-fail/test_fail.cmd'
  'Skip Group,fake-skip/test_skip.cmd'
  'Crash Group,fake-crash/test_crash.cmd'
  'Timeout Group,fake-timeout/test_timeout.cmd'
  'CL_DEVICE_TYPE_CPU, Cpu Only,fake-pass/test_pass.cmd'
  'OpenCL-GL Sharing,gl/test_gl'
  'Missing Group,fake-missing/test_missing'
)
[IO.File]::WriteAllText($openClProfile, ($profileLines -join "`r`n") + "`r`n", $utf8)

$openClOutDir = Join-Path $tmp 'opencl-run'
$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-one.cmd') -TimeoutSec 2 -OutDir $openClOutDir 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl run: exit 0' ($code -eq 0) "got $code text='$text'"
Check 'opencl run: platform index from probe' ($text -match 'platform: index=1 name="rusticl" driver="26.0.8 \(git-0e128d7e5b\)"') "got '$text'"
$csvPath = Join-Path $openClOutDir 'results.csv'
Check 'opencl run: results.csv written' (Test-Path -LiteralPath $csvPath) $csvPath
$csv = @()
if (Test-Path -LiteralPath $csvPath) { $csv = @([IO.File]::ReadAllLines($csvPath, $utf8) | Where-Object { $_ }) }
Check 'opencl run: header' ($csv.Count -gt 0 -and $csv[0] -ceq 'case,result,seconds') "got '$($csv | Select-Object -First 1)'"
$want = @(
  'Pass Group,Pass,'
  'Pass Group@fake_case,Pass,'
  'Pass Group@get_fake_case,Pass,'
  'Fail Group,Fail,'
  'Fail Group@fake_case,Fail,'
  'Skip Group,NotSupported,'
  'Skip Group@fake_case,NotSupported,'
  'Crash Group,Crash,'
  'Crash Group@fake_case,Crash,'
  'Timeout Group,Timeout,'
  'Timeout Group@fake_case,Timeout,'
)
Check 'opencl run: 12 lines with header' ($csv.Count -eq 12) "got $($csv.Count)"
for ($i = 0; $i -lt $want.Count; $i++) {
  $lineText = if ($csv.Count -gt $i + 1) { $csv[$i + 1] } else { '' }
  Check "opencl run: results.csv line $($i + 1)" ($lineText.StartsWith($want[$i])) "got '$lineText' want '$($want[$i])...'"
}
Check 'opencl run: group row carries seconds' ($csv.Count -gt 1 -and $csv[1] -match ',[0-9]+\.[0-9]{3}$') "got '$(if ($csv.Count -gt 1) { $csv[1] } else { '' })'"
Check 'opencl run: RESULT line' `
  ($text -match 'RESULT groups=5 pass=1 fail=1 notsupported=1 crash=1 timeout=1 platform="rusticl" driver="26.0.8 \(git-0e128d7e5b\)"') `
  "got '$text'"
Check 'opencl run: DONE line' ($text -match 'RUN-OPENCL-CTS: DONE \(1 crash, 1 timeout; see logs\)') "got '$text'"
Check 'opencl run: output is ascii' (-not ($text -match '[^\x00-\x7E]')) "got '$text'"
# 跳过原因：CPU 专用行、GL 互操作组、包里缺 exe
$skipPath = Join-Path $openClOutDir 'skipped.txt'
$skipText = if (Test-Path -LiteralPath $skipPath) { [IO.File]::ReadAllText($skipPath, $utf8) } else { '' }
Check 'opencl run: skip cpu row' ($skipText -match 'Cpu Only: row is for CL_DEVICE_TYPE_CPU, not for the GPU run') "got '$skipText'"
Check 'opencl run: skip gl sharing' ($skipText -match 'OpenCL-GL Sharing: OpenGL/CL interop group, not built \(GL_IS_SUPPORTED=OFF\)') "got '$skipText'"
Check 'opencl run: skip missing exe' ($skipText -match 'Missing Group: executable missing in package: fake-missing/test_missing\.exe') "got '$skipText'"
Check 'opencl run: console lists skips' ($text -match 'skip: Cpu Only: row is for CL_DEVICE_TYPE_CPU')
Check 'opencl run: profile line counts' ($text -match 'profile: .* \(5 groups to run, 3 skipped\)') "got '$text'"
# 每组一份原始输出与一份 JSON：崩溃与超时没有 JSON，这正是判据
Check 'opencl run: 5 stdout logs' (@(Get-ChildItem -LiteralPath (Join-Path $openClOutDir 'logs') -Filter '*.out').Count -eq 5)
Check 'opencl run: 5 stderr logs' (@(Get-ChildItem -LiteralPath (Join-Path $openClOutDir 'logs') -Filter '*.err').Count -eq 5)
$jsonNames = @(Get-ChildItem -LiteralPath (Join-Path $openClOutDir 'json') -Filter '*.json' | ForEach-Object { $_.Name } | Sort-Object)
Check 'opencl run: 3 json files' ($jsonNames.Count -eq 3) ($jsonNames -join ',')
Check 'opencl run: crash json absent' (-not (Test-Path -LiteralPath (Join-Path $openClOutDir 'json\004-Crash_Group.json')))
Check 'opencl run: crash log has the started test' `
  ((Get-Content -Raw -LiteralPath (Join-Path $openClOutDir 'logs\004-Crash_Group.out')) -match '(?m)^fake_case\.\.\.\r?$')
Check 'opencl run: timeout log kept' ((Get-Content -Raw -LiteralPath (Join-Path $openClOutDir 'logs\005-Timeout_Group.out')) -match '(?m)^fake_case\.\.\.\r?$')
$infoPath = Join-Path $openClOutDir 'run-info.txt'
$infoText = if (Test-Path -LiteralPath $infoPath) { [IO.File]::ReadAllText($infoPath, $utf8) } else { '' }
Check 'opencl run: run-info has platform index' ($infoText -match 'platform   : index=1') "got '$infoText'"
Check 'opencl run: run-info says serial' ($infoText -match 'panfrost-g610-single-thread\.txt')

# ---- 8e-2. 同一个 -OutDir 重跑：缺省重写结果表，-Append 接在后面并写 run 分隔 ----
# 两轮结果接在同一个 results.csv 里时，同名 case 各出现一行、同名子测试一轮 Pass 一轮 NotSupported
# （电脑上实测的 results.csv：13 行，Compute Info 出现 3 次，pci_bus_info 一轮 Pass 一轮 NotSupported）。
# 所以缺省每轮重写这个文件；要留两轮就显式给 -Append，并在本轮结果前写一行 "# run <时间>"。
$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-one.cmd') -TimeoutSec 2 -OutDir $openClOutDir 2>&1
$rerunText = @($o | ForEach-Object { "$_" }) -join "`n"
$csvRerun = @([IO.File]::ReadAllLines($csvPath, $utf8) | Where-Object { $_ })
Check 'opencl rerun: exit 0' ($LASTEXITCODE -eq 0) "got $LASTEXITCODE text='$rerunText'"
Check 'opencl rerun: results.csv rewritten' ($csvRerun.Count -eq 12) "got $($csvRerun.Count)"
Check 'opencl rerun: no run separator' (@($csvRerun | Where-Object { $_ -like '# run *' }).Count -eq 0) `
  "got '$(($csvRerun | Where-Object { $_ -like '# run *' }) -join '|')'"
Check 'opencl rerun: run-info overwritten, not appended' `
  (@([IO.File]::ReadAllLines($infoPath, $utf8) | Where-Object { $_ -match '^run\s+:' }).Count -eq 1)

$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-one.cmd') -TimeoutSec 2 -OutDir $openClOutDir -Append 2>&1
$appendText = @($o | ForEach-Object { "$_" }) -join "`n"
$csvAppend = @([IO.File]::ReadAllLines($csvPath, $utf8) | Where-Object { $_ })
Check 'opencl append: exit 0' ($LASTEXITCODE -eq 0) "got $LASTEXITCODE text='$appendText'"
Check 'opencl append: keeps both runs' ($csvAppend.Count -eq 24) "got $($csvAppend.Count)"
Check 'opencl append: one header, separator before this run' `
  ($csvAppend[0] -ceq 'case,result,seconds' -and $csvAppend[11] -cne '' -and $csvAppend[11] -notlike '# run *' -and $csvAppend[12] -like '# run *' -and @($csvAppend | Where-Object { $_ -ceq 'case,result,seconds' }).Count -eq 1) `
  "got '$($csvAppend[11])' / '$($csvAppend[12])'"
Check 'opencl append: RESULT counts this run only' `
  ($appendText -match 'RESULT groups=5 pass=1 fail=1 notsupported=1 crash=1 timeout=1') "got '$appendText'"

# 过滤：只跑组名匹配的那一组，其余不写结果
$filterOut = Join-Path $tmp 'opencl-run-filter'
$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -Filter '^Pass Group$' -ClProbe (Join-Path $openClPkg 'clprobe-one.cmd') -TimeoutSec 2 -OutDir $filterOut 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl filter: exit 0' ($code -eq 0) "got $code text='$text'"
Check 'opencl filter: only the group matching' ($text -match 'RESULT groups=1 pass=1 fail=0 notsupported=0 crash=0 timeout=0') "got '$text'"
Check 'opencl filter: others skipped with reason' ((@([IO.File]::ReadAllLines((Join-Path $filterOut 'skipped.txt'), $utf8) | Where-Object { $_ -match ': filter$' }).Count) -eq 5)

# ---- 8e-3. 续跑：-Resume 跳过 results.csv 里有组名一行的组，接着跑剩下的 ----
# 已完成组的判据用开发板实测 results.csv 的末尾 4 行原文：开跑后跑完 24 组停下。
# 只有组名一行才算跑完：Images (Kernel 1D float) 在这 4 行里只剩子测试行，不算。
$boardTail = Join-Path $tmp 'opencl-board-tail.csv'
[IO.File]::WriteAllText($boardTail, ("case,result,seconds`r`n" +
    "Images (Kernel 1D float)@1Darray,Fail,`r`n" +
    "Images (Kernel 2D float),Fail,905.350`r`n" +
    "Images (Kernel 2D float)@2D,Fail,`r`n" +
    "Images (Kernel 2D float)@2Darray,Fail,`r`n"), $utf8)
$doneRead = Read-OpenClDoneGroups $boardTail
Check 'opencl done: board tail has 4 result rows' ($doneRead.Rows -eq 4 -and $doneRead.Bad.Count -eq 0) "rows=$($doneRead.Rows) bad=$($doneRead.Bad -join '|')"
Check 'opencl done: board tail group row' ($doneRead.Groups.Count -eq 1 -and $doneRead.Groups['Images (Kernel 2D float)'] -ceq 'Fail') `
  "got $(($doneRead.Groups.Keys) -join '|')"
Check 'opencl done: subtest row alone is not a finished group' (-not $doneRead.Groups.ContainsKey('Images (Kernel 1D float)'))
# 构造的表：-Append 留下的 "# run" 行要跳过；同一组两轮各一行时取最后一行；半截的行报出来，不算结果行。
$doneMixed = Join-Path $tmp 'opencl-done-mixed.csv'
[IO.File]::WriteAllText($doneMixed, ("case,result,seconds`r`n" +
    "Basic,Pass,1.000`r`n" +
    "Basic@global_linear_id,Pass,`r`n" +
    "# run 2026-10-29 18:00:00`r`n" +
    "Basic,Fail,2.000`r`n" +
    "Images (Kernel 3D fl`r`n"), $utf8)
$doneRead = Read-OpenClDoneGroups $doneMixed
Check 'opencl done: run separator skipped' ($doneRead.Rows -eq 3) "got $($doneRead.Rows)"
Check 'opencl done: last row of a group wins' ($doneRead.Groups.Count -eq 1 -and $doneRead.Groups['Basic'] -ceq 'Fail') "got '$($doneRead.Groups['Basic'])'"
Check 'opencl done: broken line reported' ($doneRead.Bad.Count -eq 1 -and $doneRead.Bad[0] -ceq 'line 6: Images (Kernel 3D fl') "got '$($doneRead.Bad -join '|')'"
Check 'opencl done: missing file has no rows' ((Read-OpenClDoneGroups (Join-Path $tmp 'no-such.csv')).Rows -eq 0)
$infoSample = Join-Path $tmp 'opencl-run-info-sample.txt'
[IO.File]::WriteAllText($infoSample, ("run        : 2026-10-29 17:35:11`r`n" +
    "icd        : C:\cts\bin\RusticlOpenCL.dll (100 bytes, sha256 $('ab' * 32))`r`n" +
    "`r`nrun        : 2026-10-29 21:30:00`r`n" +
    "icd        : C:\cts\bin\RusticlOpenCL.dll (100 bytes, sha256 $('AB' * 32))`r`n"), $utf8)
$hashes = Read-OpenClInfoHashes $infoSample
Check 'opencl info: sha256 of every section' ($hashes.Count -eq 2 -and $hashes[0] -ceq ('ab' * 32) -and $hashes[1] -ceq ('ab' * 32)) "got '$($hashes -join '|')'"

# 整条流程：同一个 -OutDir 先全新跑一轮，再截成"跑完 2 组、第 3 组被打断"的样子续跑。
function Invoke-OpenClResume([string]$OutDir, [string]$IcdPath, [string[]]$Extra = @()) {
  $o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $IcdPath -ExpectDriver '0e128d7e5b' `
    -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-one.cmd') -TimeoutSec 2 -OutDir $OutDir -Resume @Extra 2>&1
  return [pscustomobject]@{ Code = $LASTEXITCODE; Text = (@($o | ForEach-Object { "$_" }) -join "`n") }
}
function Get-OpenClOutNames([string]$OutDir) {
  return (@(Get-ChildItem -LiteralPath (Join-Path $OutDir 'logs') -Filter '*.out' | ForEach-Object { $_.Name } | Sort-Object) -join ',')
}
$allOutNames = '001-Pass_Group.out,002-Fail_Group.out,003-Skip_Group.out,004-Crash_Group.out,005-Timeout_Group.out'

$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-one.cmd') -TimeoutSec 2 -Resume 2>&1
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl resume: needs -OutDir' ($LASTEXITCODE -eq 1 -and $text -match 'RUN-OPENCL-CTS: FAIL \(-Resume needs -OutDir') "got $LASTEXITCODE '$text'"

# 没有 results.csv：等同全新运行，结果表里没有 "# run" 行
$resumeOut = Join-Path $tmp 'opencl-resume'
$resumeCsv = Join-Path $resumeOut 'results.csv'
$resumeInfo = Join-Path $resumeOut 'run-info.txt'
$r = Invoke-OpenClResume $resumeOut $openClIcd
$lines = @(if (Test-Path -LiteralPath $resumeCsv) { [IO.File]::ReadAllLines($resumeCsv, $utf8) | Where-Object { $_ } })
Check 'opencl resume fresh: exit 0' ($r.Code -eq 0) "got $($r.Code) text='$($r.Text)'"
Check 'opencl resume fresh: says new run' ($r.Text -match 'resume: results.csv has no result rows, running as a new run') "got '$($r.Text)'"
Check 'opencl resume fresh: results.csv like a new run' `
  ($lines.Count -eq 12 -and $lines[0] -ceq 'case,result,seconds' -and @($lines | Where-Object { $_.StartsWith('#') }).Count -eq 0) "got $($lines.Count)"
Check 'opencl resume fresh: RESULT' ($r.Text -match 'RESULT groups=5 pass=1 fail=1 notsupported=1 crash=1 timeout=1 ') "got '$($r.Text)'"
Check 'opencl resume fresh: logs numbered from 001' ((Get-OpenClOutNames $resumeOut) -ceq $allOutNames) "got '$(Get-OpenClOutNames $resumeOut)'"
Check 'opencl resume fresh: one run-info section' (@([IO.File]::ReadAllLines($resumeInfo, $utf8) | Where-Object { $_ -match '^run\s+:' }).Count -eq 1)

# 截成中途停下的样子：前 2 组的行留着（表头加 5 行），第 3 组只留一份残缺日志、没有 JSON，后 2 组没开跑。
[IO.File]::WriteAllText($resumeCsv, (($lines[0..5] -join "`r`n") + "`r`n"), $utf8)
$logs = Join-Path $resumeOut 'logs'
[IO.File]::WriteAllText((Join-Path $logs '001-Pass_Group.out'), "old log of a finished group`r`n", $utf8)
[IO.File]::WriteAllText((Join-Path $logs '003-Skip_Group.out'), "partial log of the interrupted group`r`n", $utf8)
Remove-Item -LiteralPath (Join-Path $resumeOut 'json\003-Skip_Group.json') -Force
foreach ($f in '004-Crash_Group', '005-Timeout_Group') {
  Remove-Item -LiteralPath (Join-Path $logs "$f.out"), (Join-Path $logs "$f.err") -Force
}
$r = Invoke-OpenClResume $resumeOut $openClIcd
$lines = @([IO.File]::ReadAllLines($resumeCsv, $utf8) | Where-Object { $_ })
Check 'opencl resume: exit 0' ($r.Code -eq 0) "got $($r.Code) text='$($r.Text)'"
Check 'opencl resume: finished groups listed with their numbers' `
  ($r.Text -match '(?m)^done: 001 Pass Group: Pass \(already in results\.csv\)$' -and $r.Text -match '(?m)^done: 002 Fail Group: Fail ') "got '$($r.Text)'"
Check 'opencl resume: start line' ($r.Text -match 'resume: 2 of 5 groups already in results\.csv, 3 to run') "got '$($r.Text)'"
Check 'opencl resume: finished groups not run again' (-not ($r.Text -match '(?m)^00[12] (Pass|Fail) Group:')) "got '$($r.Text)'"
Check 'opencl resume: interrupted group and the rest run with their own numbers' `
  ($r.Text -match '(?m)^003 Skip Group: NotSupported' -and $r.Text -match '(?m)^004 Crash Group: Crash' -and $r.Text -match '(?m)^005 Timeout Group: Timeout') `
  "got '$($r.Text)'"
Check 'opencl resume: old rows, separator, then new rows' `
  ($lines.Count -eq 13 -and $lines[5] -ceq 'Fail Group@fake_case,Fail,' -and $lines[6] -like '# run *' -and $lines[7].StartsWith('Skip Group,NotSupported,')) `
  "got $($lines.Count): '$($lines -join '|')'"
Check 'opencl resume: one group row per group' `
  (@('Pass Group', 'Fail Group', 'Skip Group', 'Crash Group', 'Timeout Group' | Where-Object { $n = $_; @($lines | Where-Object { $_.StartsWith("$n,") }).Count -ne 1 }).Count -eq 0) `
  "got '$($lines -join '|')'"
Check 'opencl resume: logs keep the profile numbers' ((Get-OpenClOutNames $resumeOut) -ceq $allOutNames) "got '$(Get-OpenClOutNames $resumeOut)'"
Check 'opencl resume: finished group log untouched' `
  ([IO.File]::ReadAllText((Join-Path $logs '001-Pass_Group.out'), $utf8) -ceq "old log of a finished group`r`n")
$skipLog = [IO.File]::ReadAllText((Join-Path $logs '003-Skip_Group.out'), $utf8)
Check 'opencl resume: interrupted group log rewritten' ($skipLog -notmatch 'partial log' -and $skipLog -match '(?m)^fake_case test not supported') "got '$skipLog'"
Check 'opencl resume: interrupted group json written' (Test-Path -LiteralPath (Join-Path $resumeOut 'json\003-Skip_Group.json'))
Check 'opencl resume: RESULT counts the old rows too' `
  ($r.Text -match '(?m)^resume: skipped 2 finished groups already in results\.csv, ran 3; RESULT counts every group in results\.csv\nRESULT groups=5 pass=1 fail=1 notsupported=1 crash=1 timeout=1 ') `
  "got '$($r.Text)'"
$infoLines = @([IO.File]::ReadAllLines($resumeInfo, $utf8))
Check 'opencl resume: run-info keeps the first section and adds one' `
  (@($infoLines | Where-Object { $_ -match '^run\s+:' }).Count -eq 2 -and @($infoLines | Where-Object { $_ -match '^icd\s+:.*sha256 [0-9a-f]{64}\)$' }).Count -eq 2 -and `
    @($infoLines | Where-Object { $_ -ceq 'resume     : 2 finished groups found in results.csv skipped, 3 to run' }).Count -eq 1) `
  "got '$($infoLines -join '|')'"

# 全部跑完后再续跑：一组都不跑，结果表不动，RESULT 仍是整张表
$csvLen = (Get-Item -LiteralPath $resumeCsv).Length
$r = Invoke-OpenClResume $resumeOut $openClIcd
Check 'opencl resume all done: exit 0, nothing to run' `
  ($r.Code -eq 0 -and $r.Text -match 'resume: 5 of 5 groups already in results\.csv, 0 to run' -and -not ($r.Text -match '(?m)^\d{3} ')) "got $($r.Code) '$($r.Text)'"
Check 'opencl resume all done: results.csv unchanged' ((Get-Item -LiteralPath $resumeCsv).Length -eq $csvLen)
Check 'opencl resume all done: RESULT and DONE' `
  ($r.Text -match 'RESULT groups=5 pass=1 fail=1 notsupported=1 crash=1 timeout=1 ' -and $r.Text -match 'RUN-OPENCL-CTS: DONE \(1 crash, 1 timeout; see logs\)') `
  "got '$($r.Text)'"

# 换了 ICD 再续跑：停下，消息写出两边的 sha256，结果表与 run-info.txt 不动
$otherIcdDir = Join-Path $openClPkg 'other-icd'
New-Item -ItemType Directory -Force $otherIcdDir | Out-Null
$otherIcd = Join-Path $otherIcdDir 'RusticlOpenCL.dll'
[IO.File]::WriteAllText($otherIcd, 'another dll', $utf8)
$oldHash = (Get-FileHash -LiteralPath $openClIcd -Algorithm SHA256).Hash.ToLowerInvariant()
$newHash = (Get-FileHash -LiteralPath $otherIcd -Algorithm SHA256).Hash.ToLowerInvariant()
$csvBefore = [IO.File]::ReadAllText($resumeCsv, $utf8)
$infoBefore = [IO.File]::ReadAllText($resumeInfo, $utf8)
$r = Invoke-OpenClResume $resumeOut $otherIcd
Check 'opencl resume other icd: exit 1' ($r.Code -eq 1) "got $($r.Code) text='$($r.Text)'"
Check 'opencl resume other icd: message has both sha256' `
  ($r.Text -match "RUN-OPENCL-CTS: FAIL \(ICD differs from the run being resumed: run-info\.txt records sha256 $oldHash, now .*RusticlOpenCL\.dll has sha256 $newHash;") `
  "got '$($r.Text)'"
Check 'opencl resume other icd: no group run' (-not ($r.Text -match '(?m)^\d{3} ')) "got '$($r.Text)'"
Check 'opencl resume other icd: results.csv and run-info.txt untouched' `
  ([IO.File]::ReadAllText($resumeCsv, $utf8) -ceq $csvBefore -and [IO.File]::ReadAllText($resumeInfo, $utf8) -ceq $infoBefore)

# -Resume 与 -Filter 一起：先按 Filter 选组，再去掉已完成的。已完成的 Pass Group 三行取自上面全新那一轮。
$resumeFilterOut = Join-Path $tmp 'opencl-resume-filter'
New-Item -ItemType Directory -Force $resumeFilterOut | Out-Null
[IO.File]::WriteAllText((Join-Path $resumeFilterOut 'results.csv'), (($lines[0..3] -join "`r`n") + "`r`n"), $utf8)
Copy-Item -LiteralPath $resumeInfo -Destination (Join-Path $resumeFilterOut 'run-info.txt')
$r = Invoke-OpenClResume $resumeFilterOut $openClIcd @('-Filter', '^(Pass|Fail) Group$')
Check 'opencl resume filter: exit 0' ($r.Code -eq 0) "got $($r.Code) text='$($r.Text)'"
Check 'opencl resume filter: finished group skipped, the other selected group run' `
  ($r.Text -match '(?m)^done: 001 Pass Group: Pass' -and $r.Text -match '(?m)^002 Fail Group: Fail' -and -not ($r.Text -match '(?m)^\d{3} (Pass|Skip|Crash|Timeout) Group:')) `
  "got '$($r.Text)'"
Check 'opencl resume filter: RESULT' ($r.Text -match 'RESULT groups=2 pass=1 fail=1 notsupported=0 crash=0 timeout=0 ') "got '$($r.Text)'"
Check 'opencl resume filter: other groups skipped by the filter' `
  (@([IO.File]::ReadAllLines((Join-Path $resumeFilterOut 'skipped.txt'), $utf8) | Where-Object { $_ -match ': filter$' }).Count -eq 4)

# ---- 8f. 平台选择：两个同版本取第一个，两个不同版本或没有匹配时停下 ----
$noOut = Join-Path $tmp 'opencl-run-none'
$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-none.cmd') -TimeoutSec 2 -OutDir $noOut 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl no platform: exit 1' ($code -eq 1) "got $code"
Check 'opencl no platform: says how many matched' ($text -match 'got 0; seen: platform\[0\] name="rusticl" driver="26.0.8 \(git-1111111111\)"') "got '$text'"
Check 'opencl no platform: FAIL line' ($text -match 'RUN-OPENCL-CTS: FAIL \(cannot pick platform') "got '$text'"
Check 'opencl no platform: no results.csv' (-not (Test-Path -LiteralPath (Join-Path $noOut 'results.csv')))
Check 'opencl no platform: probe output kept' (Test-Path -LiteralPath (Join-Path $noOut 'clprobe-loader.txt'))

# 两个平台报同一个 driver version：取第一个继续，并写一行说明看到几个、取了哪一个。
$sameOut = Join-Path $tmp 'opencl-run-same'
$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-same.cmd') -TimeoutSec 2 -OutDir $sameOut 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl same platforms: exit 0' ($code -eq 0) "got $code text='$text'"
Check 'opencl same platforms: note says 2 and platform 0' `
  ($text -match 'platform: 2 platforms match ''0e128d7e5b'' with the same driver version "26\.0\.8 \(git-0e128d7e5b\)"; using platform\[0\] name="rusticl"') `
  "got '$text'"
Check 'opencl same platforms: selected index 0' ($text -match 'platform: index=0 name="rusticl"') "got '$text'"
Check 'opencl same platforms: results.csv written' (Test-Path -LiteralPath (Join-Path $sameOut 'results.csv'))

$twoOut = Join-Path $tmp 'opencl-run-two'
$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-two.cmd') -TimeoutSec 2 -OutDir $twoOut 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl two platforms: exit 1' ($code -eq 1) "got $code"
Check 'opencl two platforms: says 2 matched with different versions' `
  ($text -match 'got 2 with 2 different driver versions; seen: .*platform\[1\] name="rusticl" driver="26\.0\.9 \(git-0e128d7e5b\)"') `
  "got '$text'"
Check 'opencl two platforms: no results.csv' (-not (Test-Path -LiteralPath (Join-Path $twoOut 'results.csv')))

# ---- 8g. clprobe 自己失败：失败消息带它的退出码与三项 TEST 结论 ----
# 假 clprobe 照真程序载入失败的样子输出（见 docs/compute/opencl-testing/clprobe/testing.md）：
# TEST load/platforms/devices FAIL，退出码 1。根因只写在 clprobe-loader.txt 里，消息不带出来就得再上板一轮。
$probeFailOut = Join-Path $tmp 'opencl-run-probe-fail'
$o = & $pwsh -NoProfile -File $openClRun -CtsDir $openClPkg -Icd $openClIcd -ExpectDriver '0e128d7e5b' `
  -Profile $openClProfile -ClProbe (Join-Path $openClPkg 'clprobe-fail.cmd') -TimeoutSec 2 -OutDir $probeFailOut 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl probe fail: exit 1' ($code -eq 1) "got $code"
Check 'opencl probe fail: message has clprobe exit code and TEST results' `
  ($text -match 'clprobe -loader listed no platform \(clprobe exits 1, TEST load FAIL, TEST platforms FAIL, TEST devices FAIL; icd .*\); output kept in clprobe-loader\.txt') `
  "got '$text'"
Check 'opencl probe fail: FAIL line' ($text -match 'RUN-OPENCL-CTS: FAIL \(clprobe -loader listed no platform') "got '$text'"
Check 'opencl probe fail: probe output kept' (Test-Path -LiteralPath (Join-Path $probeFailOut 'clprobe-loader.txt'))
Check 'opencl probe fail: no results.csv' (-not (Test-Path -LiteralPath (Join-Path $probeFailOut 'results.csv')))

# ---- 8h. 比对：OpenCL 口径 ----
# 基线样本 opencl-baseline-*.txt 逐行取自 mesa 26.3.0-rc2 的 panfrost-g610-{fails,flakes,skips}.txt 原文，
# 出处写在每个样本文件的头部注释里。快速清单样本 opencl-compare-profile.csv 取自包内
# opencl_conformance_tests_mesa.csv 的组名行。
# 结果样本 opencl-results-sample.csv 的前 9 行取自电脑上跑 x64 CTS 的 results.csv 原文
# （电脑上实测）；另加 1 行 Basic@get_global_linear_id 与 3 行
# Images (clCopyImage *) 基线原文里的名字，用来核对"基线失败而本项目通过"一段与带括号的名字按精确名字匹配。
$ocCi = Join-Path $tmp 'opencl-ci'
New-Item -ItemType Directory -Force $ocCi | Out-Null
foreach ($pair in @(@('opencl-baseline-fails.txt', 'panfrost-g610-fails.txt'),
    @('opencl-baseline-flakes.txt', 'panfrost-g610-flakes.txt'),
    @('opencl-baseline-skips.txt', 'panfrost-g610-skips.txt'))) {
  Copy-Item -LiteralPath (Join-Path $here $pair[0]) -Destination (Join-Path $ocCi $pair[1]) -Force
}
$ocProfile = Join-Path $here 'opencl-compare-profile.csv'

$ocNames = Read-OpenClProfileNames $ocProfile
Check 'opencl compare: 5 profile names' ($ocNames.Count -eq 5) "got $($ocNames.Count)"
Check 'opencl compare: parenthesis name kept' (@($ocNames) -contains 'Images (clCopyImage 2D)') "got $((@($ocNames) -join '|'))"

$ocFails = Read-OpenClBaseline (Join-Path $ocCi 'panfrost-g610-fails.txt') 'fails' $ocNames
Check 'opencl compare: 8 baseline entries' (@($ocFails.Entries).Count -eq 8) "got $(@($ocFails.Entries).Count)"
# 原文里 4 行 piglit 的 CL 用例（api@…、program@execute@…）不是 CTS，跳过。
Check 'opencl compare: 4 piglit rows skipped' ($ocFails.Piglit -eq 4) "got $($ocFails.Piglit)"
Check 'opencl compare: group row keeps its result' `
  (@($ocFails.Entries | Where-Object { $_.Pattern -ceq 'Basic' -and $_.Expected -ceq 'Fail' }).Count -eq 1)
# 快速清单里没有 Images (clCopyImage 3D)，它的行丢掉。
Check 'opencl compare: group outside profile dropped' `
  (@($ocFails.Entries | Where-Object { $_.Pattern.StartsWith('Images (clCopyImage 3D)') }).Count -eq 0)
$ocFlakes = Read-OpenClBaseline (Join-Path $ocCi 'panfrost-g610-flakes.txt') 'flakes' $ocNames
Check 'opencl compare: no OpenCL flakes' (@($ocFlakes.Entries).Count -eq 0) "got $(@($ocFlakes.Entries).Count)"
# 原文里的 OpenCL-GL Sharing 在快速清单里是注释掉的，所以 skips 也是 0 条。
$ocSkips = Read-OpenClBaseline (Join-Path $ocCi 'panfrost-g610-skips.txt') 'skips' $ocNames
Check 'opencl compare: GL sharing skip dropped' (@($ocSkips.Entries).Count -eq 0) "got $(@($ocSkips.Entries).Count)"

$ocSample = Join-Path $here 'opencl-results-sample.csv'
$o = & $pwsh -NoProfile -File $compareScript -Results $ocSample -Suite opencl -Profile $ocProfile -MesaCi $ocCi 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl compare: exit 2' ($code -eq 2) "got $code text='$text'"
Check 'opencl compare: says the profile' ($text -match 'compare: profile=.*opencl-compare-profile\.csv') "got '$text'"
Check 'opencl compare: baseline line' `
  ($text -match 'baseline: fails=8 flakes=0 skips=0 \(OpenCL CTS entries of the quick profile; piglit rows skipped: 4\)') `
  "got '$text'"
Check 'opencl compare: 6 unique failures' ($text -match 'unique failures: 6') "got '$text'"
Check 'opencl compare: unique names' `
  ($text -match '  API,Fail' -and $text -match '  Images \(API Info\)@2D,Fail' -and $text -match '  Images \(clCopyImage 3D\)@3Dto2D,Fail') `
  "got '$text'"
# 带括号的基线名字按精确名字命中，不能因为括号被当成正则就落到"本项目独有的失败"。
Check 'opencl compare: parenthesis name is baseline' `
  (-not ($text -match '  Images \(clCopyImage 1D\)@1D,Fail')) "got '$text'"
Check 'opencl compare: baseline failure that passes' `
  ($text -match 'baseline failures that pass here: 1' -and $text -match '  Basic@get_global_linear_id') "got '$text'"
Check 'opencl compare: summary counts' `
  ($text -match 'total=13' -and $text -match 'pass=3' -and $text -match 'hard_failures=9' -and $text -match 'fail=8' -and `
    $text -match 'timeout=1' -and $text -match 'known_baseline_failure=3' -and $text -match 'known_flake=0' -and `
    $text -match 'skipped_by_mesa=0' -and $text -match 'not_supported=1' -and $text -match 'unique_failures=6') `
  "got '$text'"
Check 'opencl compare: three sections' `
  ($text -match '(?m)^unique failures: ' -and $text -match '(?m)^baseline failures that pass here: ' -and $text -match '(?m)^summary:$') `
  "got '$text'"
Check 'opencl compare: FAIL line' ($text -match 'COMPARE-BASELINE: FAIL \(6 unique failures\)') "got '$text'"

# 去掉独有的失败后只剩基线里的与通过的：三段仍照写，末行 OK。
$ocClean = Join-Path $tmp 'opencl-results-clean.csv'
[IO.File]::WriteAllLines($ocClean, @([IO.File]::ReadAllLines($ocSample, $utf8) |
    Where-Object { $_ -notmatch 'API|3Dto2D' }), $utf8)
$o = & $pwsh -NoProfile -File $compareScript -Results $ocClean -Suite opencl -Profile $ocProfile -MesaCi $ocCi 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl compare clean: exit 0' ($code -eq 0) "got $code text='$text'"
Check 'opencl compare clean: 0 unique' ($text -match 'unique failures: 0' -and $text -match 'COMPARE-BASELINE: OK') "got '$text'"

# ---- 8h-2. 名字同时带括号与 * 的基线条目：整条按通配符，括号不当分组 ----
# 名字取自 mesa 清单原文的 Images (clCopyImage 1D)@1D，把子测试换成 * 成为通配条目；结果行用原文里的名字。
# 按正则解释时括号变成一个分组、@1D* 变成 "1" 后跟若干个 D，匹配不上，这些行就被报成 unique failure。
# 组级条目 Images (clCopyImage 1D)* 另要能过白名单：白名单按逐字比组名时它会被滤掉。
$ocGlobCi = Join-Path $tmp 'opencl-ci-glob'
New-Item -ItemType Directory -Force $ocGlobCi | Out-Null
[IO.File]::WriteAllText((Join-Path $ocGlobCi 'panfrost-g610-fails.txt'),
  ("# 构造的条目：名字同时带括号与 *`r`n" +
    "Images (clCopyImage 1D)*,Fail`r`n" +
    "Images (clCopyImage 2D)@1D*,Fail`r`n"), $utf8)
foreach ($k in 'flakes', 'skips') {
  [IO.File]::WriteAllText((Join-Path $ocGlobCi "panfrost-g610-$k.txt"), "# 本条口径没有条目`r`n", $utf8)
}
$ocGlobProfile = Join-Path $ocGlobCi 'profile.csv'
[IO.File]::WriteAllText($ocGlobProfile,
  ("Images (clCopyImage 1D),images/cl_copy_image/test_cl_copy_image 1D`r`n" +
    "Images (clCopyImage 2D),images/cl_copy_image/test_cl_copy_image 2D`r`n"), $utf8)
$ocGlobResults = Join-Path $ocGlobCi 'results.csv'
[IO.File]::WriteAllText($ocGlobResults,
  ("case,result,seconds`r`n" +
    "Images (clCopyImage 1D),Fail,1.000`r`n" +
    "Images (clCopyImage 1D)@1D,Fail,`r`n" +
    "Images (clCopyImage 2D)@1D,Fail,`r`n"), $utf8)
Check 'opencl glob: parenthesis name is a glob' (Test-NamePattern 'Images (clCopyImage 1D)@1D*' 'Images (clCopyImage 1D)@1D' -Glob)
# vk 口径没有开关，同一个写法仍按正则；这一支不能改。
Check 'opencl glob: pattern stays regex without the switch' (-not (Test-NamePattern 'Images (clCopyImage 1D)@1D*' 'Images (clCopyImage 1D)@1D'))
$o = & $pwsh -NoProfile -File $compareScript -Results $ocGlobResults -Suite opencl -Profile $ocGlobProfile -MesaCi $ocGlobCi 2>&1
$code = $LASTEXITCODE
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl glob: 2 baseline entries' ($text -match 'baseline: fails=2 ') "got '$text'"
Check 'opencl glob: glob entries counted as baseline failures' `
  ($text -match 'unique failures: 0' -and $text -match 'known_baseline_failure=3') "got '$text'"
Check 'opencl glob: exit 0' ($code -eq 0 -and $text -match 'COMPARE-BASELINE: OK') "got $code text='$text'"

# -Suite opencl 不给 -Profile 或 -MesaCi 时停下并写出要补哪个参数。
$o = & $pwsh -NoProfile -File $compareScript -Results $ocSample -Suite opencl -MesaCi $ocCi 2>&1
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl compare: -Profile required' `
  ($LASTEXITCODE -eq 1 -and $text -match '-Profile is required for -Suite opencl') "got '$text'"
$o = & $pwsh -NoProfile -File $compareScript -Results $ocSample -Suite opencl -Profile $ocProfile 2>&1
$text = @($o | ForEach-Object { "$_" }) -join "`n"
Check 'opencl compare: -MesaCi required' `
  ($LASTEXITCODE -eq 1 -and $text -match '-MesaCi is required for -Suite opencl') "got '$text'"

# 真实输入：直接读 mesa 26.3.0-rc2 的清单与包里的快速清单。两份都是下载来的固定文件，不在仓库里。
$ocRealCi = Join-Path ([IO.Path]::GetFullPath((Split-Path -Path $repo -Parent))) `
  'tools-dl\mesa-26.3.0-rc2\src\mesa-26.3.0-rc2\src\panfrost\ci'
$ocRealProfile = Join-Path ([IO.Path]::GetFullPath((Split-Path -Path $repo -Parent))) `
  'tools-dl\opencl-cts\pkg-x64\20261029-041958\opencl_conformance_tests_mesa.csv'
if ((Test-Path -LiteralPath (Join-Path $ocRealCi 'panfrost-g610-fails.txt')) -and (Test-Path -LiteralPath $ocRealProfile)) {
  $realNames = Read-OpenClProfileNames $ocRealProfile
  Check 'opencl compare real: 63 profile groups' ($realNames.Count -eq 63) "got $($realNames.Count)"
  $realFails = Read-OpenClBaseline (Join-Path $ocRealCi 'panfrost-g610-fails.txt') 'fails' $realNames
  Check 'opencl compare real: 17 baseline entries' (@($realFails.Entries).Count -eq 17) "got $(@($realFails.Entries).Count)"
  Check 'opencl compare real: 9 piglit rows' ($realFails.Piglit -eq 9) "got $($realFails.Piglit)"
} else {
  [Console]::WriteLine('skip: mesa 26.3.0-rc2 baseline or the x64 package is missing')
}
