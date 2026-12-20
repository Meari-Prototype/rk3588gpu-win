# run-tests.ps1：tools\vkd3d\ 下三个脚本的单测（电脑上运行，不上板）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
  用法：pwsh -NoProfile -File tools\vkd3d\test\run-tests.ps1 [-Keep]
  做什么：
  1. 用 AST 从 run-vkd3d-tests.ps1 取出七个函数（Read-VkdCatalog、Select-VkdTests、Get-VkdTestResult、
     ConvertTo-CsvField、ConvertFrom-CsvLine、Get-ProbeCandidates、Find-FirstProbe），从 compare-vkd3d.ps1 取出五个（Read-ExpectList、
     Test-ExpectPattern、Find-ExpectEntry、Get-VkdCompareClass、Get-VkdStaleCase），逐项核对输入与期望。
  2. 用 fake-d3d12.ps1 冒充 d3d12.exe，经 run-vkd3d-tests.ps1 的 -ExeOverride 跑十一次：选组与 stress 过滤、
     并行两条中一条崩溃时与它重叠的另一条重跑（attempt 2，崩溃的这条本身不重跑）、超时杀进程树（不重跑）、
     同一工作目录续跑、dxvk_interop_device 只许按组点名、适配器行不符时停下、首条没有 Adapter: 行而后续
     用例有（退出 0）、整轮一条 Adapter: 行都没有（退出 1）、不认识的组名、-WhatIf 不建目录不跑程序。
  3. 跑一次 compare-vkd3d.ps1 的入口，核对五类报告、汇总行与退出码；再给一份只有两列的清单，
     核对退出码 1 与行号。
  4. 判定函数的输入除设想的行之外，还用运行器实际写出的 logs\*.txt（samples\t2-*.txt，取自一次假程序的
     实跑）。
  5. 分组函数在 tools\vkd3d\build-vkd3d-tests.ps1 里，与读 meson 表的 Get-MesonList 一起用 AST 取出。
     先用 samples\t1-src\ 的三份假源文件与用例名清单核对三项：test_query_timestamp 归 fake_a、
     test_shader_get_render_target_sample_count_dxbc 归 fake_b、test_renderpass_rendering 进 Missing。
     再用构建产物的 vkd3d-tests.txt 的 590 个用例名重新分组，与 vkd3d-groups.csv 逐行核对名字、组与
     文件三列，并核对 Missing 为空、用例取自 33 个源文件。产物目录不在时打一行 INFO 并跳过。

  样例目录 samples\：
    fake-list.txt             假测试程序的 --list-tests 清单，名字取自 vkd3d-proton 的 d3d12_tests.h
    groups.csv                name,group,file；拷成产物目录里的 vkd3d-groups.csv
    fake-<名字>.txt           假测试程序对一条用例的输出，第一行是动作指令（见 fake-d3d12.ps1）
    t2-*.txt                  运行器写出的 logs\*.txt 原文
    t3-*.csv、t3-expect*.txt  compare-vkd3d.ps1 的 results.csv、上一次、参照与已知失败清单
    t1-src\                   分组函数的三份假源文件与用例名清单

  任何一条不符就以退出码 1 结束，末行 all <n> checks passed。
#>
# 文档：D12-TEST-SUITE
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 保留临时目录，便于查看生成的产物目录、结果表与日志
  [switch]$Keep
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
$here = $PSScriptRoot
$tools = Split-Path $here -Parent
$runScript = Join-Path $tools 'run-vkd3d-tests.ps1'
$compareScript = Join-Path $tools 'compare-vkd3d.ps1'
# 分组函数与读 meson 表的函数在这个脚本里
$buildScript = Join-Path $tools 'build-vkd3d-tests.ps1'
# 本脚本在 tools\vkd3d\test 下，往上三级是仓库根；仓库根的父目录下是源码副本与构建产物，与构建脚本的缺省一致
$repo = [IO.Path]::GetFullPath((Join-Path $here '..\..\..'))
$dlRoot = Join-Path (Split-Path $repo -Parent) 'tools-dl\vkd3d-proton'
$fake = Join-Path $here 'fake-d3d12.ps1'
$samples = Join-Path $here 'samples'
$pwsh = Join-Path $PSHOME 'pwsh.exe'

$script:n = 0
$fails = [Collections.Generic.List[string]]::new()

function Expect([string]$What, $Got, $Want, [string[]]$Lines = @()) {
  $script:n++
  $bad = $null
  if ("$Got" -ne "$Want") { $bad = "want [$Want], got [$Got]" }
  $tag = if ($bad) { 'FAIL' } else { 'ok  ' }
  [Console]::WriteLine(('{0} {1,3} {2}' -f $tag, $script:n, $What))
  if ($bad) {
    $fails.Add("$What : $bad")
    [Console]::WriteLine("      $bad")
    if ($Lines.Count -gt 0) { Show-ScriptOutput $Lines }
  }
}

function Expect-Match([string]$What, [string]$Text, [string]$Pattern, [string[]]$Lines = @()) {
  $script:n++
  $bad = $null
  if ($Text -notmatch $Pattern) { $bad = "text lacks /$Pattern/ (read: [$Text])" }
  $tag = if ($bad) { 'FAIL' } else { 'ok  ' }
  [Console]::WriteLine(('{0} {1,3} {2}' -f $tag, $script:n, $What))
  if ($bad) {
    $fails.Add("$What : $bad")
    [Console]::WriteLine("      $bad")
    if ($Lines.Count -gt 0) { Show-ScriptOutput $Lines }
  }
}

# 子进程的输出原文：运行类的核对不符时打出来，据此分出是脚本出错、判定错了还是停止行不符。
function Show-ScriptOutput([string[]]$Lines) {
  [Console]::WriteLine('      the script printed:')
  foreach ($l in @($Lines)) { [Console]::WriteLine('        ' + $l) }
}

# 整轮运行的最后一条停止行原文；没有停止时写明，用作期望值。
function Get-StopLine([string[]]$Lines) {
  $hit = @(@($Lines) | Where-Object { $_ -like 'VKD3D-RUN: stopped:*' })
  if ($hit.Count -eq 0) { return '(the run did not stop)' }
  return $hit[$hit.Count - 1]
}

# 跑一次脚本，收下合并后的标准输出与标准错误。子进程的 stderr 在合并后是 ErrorRecord，
# 不让它按 -ErrorAction Stop 中断本脚本，因此这次调用期间把偏好设为 Continue。
function Invoke-Script([string[]]$Arguments) {
  $old = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  try {
    $out = & $pwsh @Arguments 2>&1
    $code = $LASTEXITCODE
  } finally {
    $ErrorActionPreference = $old
  }
  return [pscustomobject]@{ Code = $code; Lines = @($out | ForEach-Object { "$_" }) }
}

# results.csv 按用例名建表，值是 13 个字段的数组。表头跳过；末尾的 reason 为空时也是 13 列。
function Get-ResultTable([string]$Path) {
  $table = @{}
  foreach ($raw in [IO.File]::ReadLines($Path, $utf8)) {
    $line = $raw.TrimEnd("`r")
    if (-not $line -or $line.StartsWith('name,')) { continue }
    $f = ConvertFrom-CsvLine $line
    $table[$f[0]] = $f
  }
  return $table
}

$tmp = Join-Path ([IO.Path]::GetTempPath()) ('vkd3d-test-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
New-Item -ItemType Directory -Force $tmp | Out-Null

# ---- 0. AST 取纯函数 ----
$tokens = $null; $errors = $null
$runAst = [System.Management.Automation.Language.Parser]::ParseFile($runScript, [ref]$tokens, [ref]$errors)
Expect 'ast: run-vkd3d-tests.ps1 parses without errors' $errors.Count 0
$runNames = @('Read-VkdCatalog', 'Select-VkdTests', 'Get-VkdTestResult', 'ConvertTo-CsvField', 'ConvertFrom-CsvLine',
  'Get-ProbeCandidates', 'Find-FirstProbe')
$runFns = @($runAst.FindAll({ param($nd) $nd -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $script:runNames -ccontains $nd.Name }, $false))
Expect 'ast: seven functions found in run-vkd3d-tests.ps1' $runFns.Count $runNames.Count

$tokens = $null; $errors = $null
$cmpAst = [System.Management.Automation.Language.Parser]::ParseFile($compareScript, [ref]$tokens, [ref]$errors)
Expect 'ast: compare-vkd3d.ps1 parses without errors' $errors.Count 0
$cmpNames = @('Read-ExpectList', 'Test-ExpectPattern', 'Find-ExpectEntry', 'Get-VkdCompareClass', 'Get-VkdStaleCase')
$cmpFns = @($cmpAst.FindAll({ param($nd) $nd -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $script:cmpNames -ccontains $nd.Name }, $false))
Expect 'ast: five functions found in compare-vkd3d.ps1' $cmpFns.Count $cmpNames.Count

# 分组函数与读 meson 表的函数在构建脚本里。它是本目录脚本的一部分，缺了它这几项无从核对。
$buildExists = Test-Path -LiteralPath $buildScript -PathType Leaf
Expect 'ast: build-vkd3d-tests.ps1 exists' $buildExists $true
if (-not $buildExists) { exit 1 }
$tokens = $null; $errors = $null
$buildAst = [System.Management.Automation.Language.Parser]::ParseFile($buildScript, [ref]$tokens, [ref]$errors)
Expect 'ast: build-vkd3d-tests.ps1 parses without errors' $errors.Count 0
$buildNames = @('Get-VkdTestGroups', 'Get-MesonList')
$buildFns = @($buildAst.FindAll({ param($nd) $nd -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $script:buildNames -ccontains $nd.Name }, $false))
Expect 'ast: two functions found in build-vkd3d-tests.ps1' $buildFns.Count $buildNames.Count
if (($runFns.Count -ne $runNames.Count) -or ($cmpFns.Count -ne $cmpNames.Count) -or
    ($buildFns.Count -ne $buildNames.Count)) { exit 1 }

$fnFile = Join-Path $tmp 'vkd3d-fn.ps1'
[IO.File]::WriteAllText($fnFile, (($runFns + $cmpFns + $buildFns | ForEach-Object { $_.Extent.Text }) -join "`n`n"), $utf8)
. $fnFile
# 取 meson 表的函数出错时调用构建脚本的 Stop-Build 退出；单测里那个函数没有取来，换成抛出带原因的报错，
# 免得只看到"找不到命令"。
function Stop-Build([string]$Step, [string]$Msg) { throw "build-vkd3d-tests.ps1 would stop at '$Step': $Msg" }

# ---- 1. 分组函数：三份假源文件与真实产物的分组表 ----
$t1dir = Join-Path $samples 't1-src'
$t1missing = @(@('d3d12_fake_a.c', 'd3d12_fake_b.c', 'd3d12_fake_c.c', 'list.txt') |
  Where-Object { -not (Test-Path -LiteralPath (Join-Path $t1dir $_) -PathType Leaf) })
Expect 't1 src: three sources and the name list exist' $t1missing.Count 0
$t1a = [IO.File]::ReadAllText((Join-Path $t1dir 'd3d12_fake_a.c'), $utf8)
$t1b = [IO.File]::ReadAllText((Join-Path $t1dir 'd3d12_fake_b.c'), $utf8)
$t1c = [IO.File]::ReadAllText((Join-Path $t1dir 'd3d12_fake_c.c'), $utf8)
Expect-Match 't1 src: fake_a defines void test_query_timestamp(void)' $t1a 'void test_query_timestamp\(void\)'
Expect-Match 't1 src: fake_b registers test_shader_get_render_target_sample_count_dxbc by a macro call' `
  $t1b 'TEST\(test_shader_get_render_target_sample_count_dxbc\)'
Expect 't1 src: fake_b has no void test_shader_get_render_target_sample_count_dxbc(void)' `
  ([regex]::IsMatch($t1b, 'void test_shader_get_render_target_sample_count_dxbc\(void\)')) $false
Expect 't1 src: fake_c never mentions test_renderpass_rendering' ([regex]::IsMatch($t1c, 'test_renderpass_rendering')) $false
$t1names = @([IO.File]::ReadAllLines((Join-Path $t1dir 'list.txt'), $utf8) | Where-Object { $_.Trim() })
Expect 't1 src: the name list has three cases' $t1names.Count 3

# 三条路径：有定义的一条按所在文件归组；只由宏调用登记的一条靠名字出现在唯一一份文件里找到；
# 一份文件都没有提到的一条进 Missing，不静默归进某个组。
$t1groups = Get-VkdTestGroups -TestsDir $t1dir `
  -TestSources @('d3d12_fake_a.c', 'd3d12_fake_b.c', 'd3d12_fake_c.c') -Names $t1names
$t1rows = @($t1groups.Rows)
Expect 't1: two of the three cases are grouped' $t1rows.Count 2
$row = @($t1rows | Where-Object { ($_ -split ',')[0] -eq 'test_query_timestamp' })
Expect 't1: the case with a definition goes to that file group' ($row -join ';') `
  'test_query_timestamp,fake_a,d3d12_fake_a.c'
$row = @($t1rows | Where-Object { ($_ -split ',')[0] -eq 'test_shader_get_render_target_sample_count_dxbc' })
Expect 't1: the case only a macro call registers goes to its file group' ($row -join ';') `
  'test_shader_get_render_target_sample_count_dxbc,fake_b,d3d12_fake_b.c'
Expect 't1: the case no source mentions is reported, not grouped' ((@($t1groups.Missing) -join ',')) `
  'test_renderpass_rendering'

# 真实产物：构建脚本按 --list-tests 与源文件定义写出的清单与分组表。两份产物不在时跳过，不计入核对数，
# 也不算失败（没有构建过测试程序的电脑上仍可运行其余各项）。
$pkgX64 = Join-Path $dlRoot 'pkg-x64'
$realTests = Join-Path $pkgX64 'vkd3d-tests.txt'
$realGroups = Join-Path $pkgX64 'vkd3d-groups.csv'
if (-not (Test-Path -LiteralPath $realTests -PathType Leaf) -or
    -not (Test-Path -LiteralPath $realGroups -PathType Leaf)) {
  [Console]::WriteLine(('INFO grouping on the package: {0} or {1} missing, not checked' -f `
        'pkg-x64\vkd3d-tests.txt', 'vkd3d-groups.csv'))
} else {
  $vkSrc = Join-Path $dlRoot 'src'
  $realNames = @([IO.File]::ReadAllLines($realTests, $utf8) | Where-Object { $_ })
  $csvLines = @([IO.File]::ReadAllLines($realGroups, $utf8) | Where-Object { $_ })
  Expect 'real: the group table starts with name,group,file' $csvLines[0] 'name,group,file'
  Expect 'real: vkd3d-tests.txt lists 590 cases' $realNames.Count 590
  $csvRows = @($csvLines | Select-Object -Skip 1)
  Expect 'real: vkd3d-groups.csv holds 590 rows' $csvRows.Count 590
  # 文件表取 tests\meson.build 的 d3d12_test_src，与构建脚本调用分组函数时同一份，不在这里另抄。
  $realSources = @(Get-MesonList (Join-Path $vkSrc 'tests\meson.build') 'd3d12_test_src') + 'd3d12_test_utils.c'
  $groups = Get-VkdTestGroups -TestsDir (Join-Path $vkSrc 'tests') -TestSources $realSources -Names $realNames
  $realRows = @($groups.Rows)
  Expect 'real: one group row per case' ("{0}/{1}" -f $realRows.Count, $realNames.Count) '590/590'
  Expect 'real: no case is missing a source definition' (@($groups.Missing).Count) 0
  # 逐行比名字、组与文件三列。不一致时只写第一处，不打印 590 行。
  $bad = ''
  if ($realRows.Count -ne $csvRows.Count) {
    $bad = "row count: computed $($realRows.Count), csv $($csvRows.Count)"
  } else {
    for ($i = 0; $i -lt $realRows.Count; $i++) {
      if ($realRows[$i] -cne $csvRows[$i]) {
        $bad = "row $($i + 1): computed [$($realRows[$i])], csv [$($csvRows[$i])]"
        break
      }
    }
  }
  if (-not $bad) { $bad = 'same' }
  Expect 'real: every row is the same as vkd3d-groups.csv' $bad 'same'
  Expect 'real: the cases come from 33 source files' `
    (@($realRows | ForEach-Object { ($_ -split ',')[2] } | Sort-Object -Unique).Count) 33
}

# ---- 2. 产物目录的用例清单与分组表 ----
$pkg = Join-Path $tmp 'pkg'
New-Item -ItemType Directory -Force $pkg | Out-Null
$testsPath = Join-Path $pkg 'vkd3d-tests.txt'
$groupsPath = Join-Path $pkg 'vkd3d-groups.csv'
Copy-Item -LiteralPath (Join-Path $samples 'fake-list.txt') -Destination $testsPath -Force
Copy-Item -LiteralPath (Join-Path $samples 'groups.csv') -Destination $groupsPath -Force
$catalog = Read-VkdCatalog $testsPath $groupsPath
Expect 'catalog: eleven cases read from the package list' $catalog.Count 11
Expect 'catalog: order follows vkd3d-tests.txt' $catalog[0].Name 'test_query_timestamp'
Expect 'catalog: the last case keeps its group' $catalog[10].Group 'render_target'

$sel = Select-VkdTests -Catalog $catalog -Groups @('query')
Expect 'select: -Groups query takes two cases' (@($sel.Names).Count) 2
Expect 'select: -Groups query keeps the catalog order' ((@($sel.Names) -join ',')) 'test_query_timestamp,test_query_occlusion'
$sel = Select-VkdTests -Catalog $catalog -Groups @('resource')
Expect 'select: a stress case is dropped without -IncludeStress' (@($sel.Names).Count) 0
$sel = Select-VkdTests -Catalog $catalog -Groups @('resource') -IncludeStress $true
Expect 'select: -IncludeStress keeps the stress case' ((@($sel.Names) -join ',')) 'test_stress_suballocation'
$sel = Select-VkdTests -Catalog $catalog
Expect 'select: without -Tests and -Groups, stress and dxvk_interop_device are left out' `
  ((@($sel.Names) -join ',')) ('test_query_timestamp,test_query_occlusion,test_create_device,test_descriptor_tables,' +
  'test_texture_resource_barriers,test_copy_texture,test_fence_wait_multiple,test_renderpass_rendering')
$sel = Select-VkdTests -Catalog $catalog -Groups @('nope') -Tests @('nope')
Expect 'select: an unknown group is reported' ((@($sel.UnknownGroups) -join ',')) 'nope'
Expect 'select: an unknown case is reported' ((@($sel.UnknownTests) -join ',')) 'nope'

# ---- 3. 一条用例的判定（运行器的关键单测表）----
$gpu = 'd3d12:511: Adapter: RK3588 Mali-G610 GPU, 50434b52:35303033.'
$r = Get-VkdTestResult -Lines @($gpu, 'd3d12: 25 tests executed (0 failures, 0 successful todo, 1 skipped, 0 todo, 0 bugs).') -ExitCode 0
Expect 'judge 1: 25 executed and 1 skipped is a pass' $r.Status 'Pass'
Expect 'judge 1: executed and skipped counts' ("$($r.Executed)/$($r.Skipped)") '25/1'
$r = Get-VkdTestResult -Lines @('d3d12:308: Test failed: Got unexpected occlusion count 0.',
  'd3d12: 3 tests executed (2 failures, 0 successful todo, 0 skipped, 0 todo, 0 bugs).') -ExitCode 1
Expect 'judge 2: two failures is a fail' $r.Status 'Fail'
Expect 'judge 2: the reason is the first Test failed line' $r.Reason 'd3d12:308: Test failed: Got unexpected occlusion count 0.'
$r = Get-VkdTestResult -Lines @('d3d12:900: Test skipped: not supported at this feature level.',
  'd3d12: 0 tests executed (0 failures, 0 successful todo, 4 skipped, 0 todo, 0 bugs).') -ExitCode 0
Expect 'judge 3: nothing executed is a skip' ("$($r.Status)/$($r.Skipped)") 'Skip/4'
$r = Get-VkdTestResult -Lines @($gpu) -ExitCode -1073741819
Expect 'judge 4: no summary line is a crash' $r.Status 'Crash'
Expect 'judge 4: the reason is the exit code in hex' $r.Reason 'exit 0xC0000005'
$r = Get-VkdTestResult -Lines @($gpu) -TimedOut $true
Expect 'judge 5: the timeout flag wins over the output' ("$($r.Status)/$($r.Reason)") 'Timeout/timed out'
$r = Get-VkdTestResult -Lines @('es: fixme: noise d3d12: 5 tests executed (0 failures, 0 successful todo, 0 skipped, 0 todo, 0 bugs).') -ExitCode 0
Expect 'judge 6: a summary line glued after stderr text is found' ("$($r.Status)/$($r.Executed)") 'Pass/5'

# 运行器写出的 logs\*.txt 原文（开发板上的输出格式相同）。
$r = Get-VkdTestResult -Lines ([IO.File]::ReadAllLines((Join-Path $samples 't2-t_pass1.txt'), $utf8)) -ExitCode 0
Expect 'real log t_pass1: pass with 25 executed' ("$($r.Status)/$($r.Executed)") 'Pass/25'
$r = Get-VkdTestResult -Lines ([IO.File]::ReadAllLines((Join-Path $samples 't2-t_fail.txt'), $utf8)) -ExitCode 1
Expect 'real log t_fail: fail' $r.Status 'Fail'
Expect-Match 'real log t_fail: the reason keeps the failure line' $r.Reason 'Got unexpected occlusion count 0'
$r = Get-VkdTestResult -Lines ([IO.File]::ReadAllLines((Join-Path $samples 't2-t_skip.txt'), $utf8)) -ExitCode 0
Expect 'real log t_skip: skip with 2 skipped' ("$($r.Status)/$($r.Skipped)") 'Skip/2'

# ---- 4. 结果表的一行 CSV：带逗号与引号的原因 ----
$field = ConvertTo-CsvField 'Got 1, want "0"'
Expect 'csv: a comma and a quote are quoted' $field '"Got 1, want ""0"""'
$back = ConvertFrom-CsvLine $field
Expect 'csv: one field comes back unchanged' ("$($back.Count)/$($back[0])") '1/Got 1, want "0"'

# ---- 5. 五类归类与清单过期（比对脚本的关键单测）----
$expectPath = Join-Path $samples 't3-expect.txt'
$expectSet = Read-ExpectList $expectPath
Expect 'compare: three entries read from the list' $expectSet.Count 3
Expect 'compare: the entry with * is kept as a pattern' (@($expectSet.Patterns).Count) 1
$barrier = Find-ExpectEntry $expectSet 'test_texture_resource_barriers'
Expect 'compare: a case outside the list has no entry' ($null -eq $barrier) $true

$c = Get-VkdCompareClass -Status 'Fail' -Previous 'Pass' -Reference 'Pass' -HasReference -Known $null
Expect 'compare 1: a case passing last time and in the reference is a regression' $c.Class 1
Expect 'compare 1: the evidence' $c.Evidence 'previous Pass'
$c = Get-VkdCompareClass -Status 'Crash' -Previous '' -Reference 'Crash' -HasReference -Known $barrier
Expect 'compare 3: a case the reference fails too is not the driver' $c.Class 3
Expect 'compare 3: the evidence' $c.Evidence 'reference Crash'
$c = Get-VkdCompareClass -Status 'Fail' -Previous '' -Reference 'Pass' -HasReference -Known $null
Expect 'compare 2: a case the reference passes is the driver' ("$($c.Class)/$($c.Evidence)") '2/reference Pass'
$c = Get-VkdCompareClass -Status 'Fail' -Previous '' -Reference '' -HasReference:$false -Known $null
Expect 'compare 2: without a reference it counts as the driver' ("$($c.Class)/$($c.Evidence)") '2/no reference'
$copy = Find-ExpectEntry $expectSet 'test_copy_texture'
Expect 'compare: the pattern entry matches a case' $copy.Pattern 'test_copy_*'
$c = Get-VkdCompareClass -Status 'Fail' -Previous 'Pass' -Reference 'Pass' -HasReference -Known $copy
Expect 'compare 4: the list entry wins over the regression' $c.Class 4
Expect-Match 'compare 4: the evidence names the module' $c.Evidence '^known D12-DRAW:'

$passRows = @(
  [pscustomobject]@{ Name = 'test_descriptor_tables'; Group = 'descriptors'; Status = 'Pass'; Reason = '' }
  [pscustomobject]@{ Name = 'test_vkd3d_out_of_band_interop'; Group = 'dxvk_interop_device'; Status = 'Pass'; Reason = '' }
  [pscustomobject]@{ Name = 'test_query_timestamp'; Group = 'query'; Status = 'Pass'; Reason = '' }
)
$stale = @(Get-VkdStaleCase -Rows $passRows -ExpectSet $expectSet)
Expect 'compare 5: one stale case' $stale.Count 1
Expect 'compare 5: it is the case the list says fails' $stale[0].Row.Name 'test_descriptor_tables'
Expect 'compare 5: an entry that says Skip is never stale' `
  (@($stale | Where-Object { $_.Row.Name -eq 'test_vkd3d_out_of_band_interop' }).Count) 0

# ---- 6. compare-vkd3d.ps1 的入口：五类报告、汇总行与退出码 ----
$report = Join-Path $tmp 'compare-report.txt'
$res = Invoke-Script @('-NoProfile', '-File', $compareScript,
  '-Results', (Join-Path $samples 't3-results.csv'),
  '-Previous', (Join-Path $samples 't3-previous.csv'),
  '-Reference', (Join-Path $samples 't3-reference.csv'),
  '-Expect', $expectPath, '-OutFile', $report)
$text = ($res.Lines -join "`n")
Expect 'compare run: exit 2 for a regression and a driver failure' $res.Code 2
Expect-Match 'compare run: the summary line' $text 'COMPARE-VKD3D: regress=1 driver=1 both=1 known=1 stale=1 skip=1'
Expect-Match 'compare run: the regression names its evidence' $text '(?m)^\s*test_query_timestamp,query,Fail,previous Pass;'
Expect-Match 'compare run: the stale section counts one' $text '5\. stale \(pass now, expect\.txt says Fail\): 1'
Expect-Match 'compare run: the skip is counted, not classified' $text 'rows: total=6 pass=1 failed=4 skip=1'
# -OutFile 与标准输出的逐行内容相同；行尾不同（控制台的行用一个换行，文件用两个字符），比之前先统一。
$outText = if (Test-Path -LiteralPath $report -PathType Leaf) {
  ([IO.File]::ReadAllText($report, $utf8).TrimEnd() -replace "`r`n", "`n")
} else { '(no report file)' }
Expect 'compare run: -OutFile has the same text' $outText ($text.TrimEnd())
$res = Invoke-Script @('-NoProfile', '-File', $compareScript,
  '-Results', (Join-Path $samples 't3-results.csv'), '-Expect', (Join-Path $samples 't3-expect-bad.txt'))
Expect 'compare run: a list line with two columns exits 1' $res.Code 1
Expect-Match 'compare run: the bad line number is written' ($res.Lines -join "`n") 'expect\.txt line 2: expected'

# ---- 7. 运行器的端到端：假测试程序跑十一次 ----
$umd = Join-Path $tmp 'umd'
New-Item -ItemType Directory -Force $umd | Out-Null
$klog = Join-Path $tmp 'no-kernel.log'
$base = @('-NoProfile', '-File', $runScript, '-PkgDir', $pkg, '-ExeOverride', $fake,
  '-Adapter', '1', '-KernelLog', $klog, '-UmdLogDir', $umd)

# 选三个组：四条用例并行两条，全部通过。
$workA = Join-Path $tmp 'run-a'
$res = Invoke-Script ($base + @('-Groups', 'query,descriptors,render_target', '-Jobs', '2', '-WorkDir', $workA))
$text = ($res.Lines -join "`n")
Expect 'run a: exit 0' $res.Code 0 $res.Lines
Expect-Match 'run a: the adapter comes from the index, the probe is not run' $text 'VKD3D-RUN: adapter index=1 luid=- via=index' $res.Lines
Expect-Match 'run a: the done line' $text 'VKD3D-RUN: done tests=4 pass=4 fail=0 skip=0 crash=0 timeout=0 rerun=0 workdir=' $res.Lines
$rows = Get-ResultTable (Join-Path $workA 'results.csv')
Expect 'run a: four result rows' $rows.Count 4
Expect 'run a: every case passes' (@($rows.Keys | Where-Object { $rows[$_][2] -ne 'Pass' }).Count) 0
Expect 'run a: the occlusion case reports its executed count' $rows['test_query_occlusion'][3] '3'
$logsA = @(Get-ChildItem -LiteralPath (Join-Path $workA 'logs') -File)
Expect 'run a: one log per case and no second attempt' `
  (("{0}/{1}" -f $logsA.Count, @($logsA | Where-Object { $_.Name -like '*.attempt2.txt' }).Count)) '4/0'

# -Groups 点名只有 stress 用例的组：不给 -IncludeStress 时一条也不选，不跑程序。
$workB = Join-Path $tmp 'run-b'
$res = Invoke-Script ($base + @('-Groups', 'resource', '-WorkDir', $workB))
$text = ($res.Lines -join "`n")
Expect 'run b: exit 0 with nothing selected' $res.Code 0 $res.Lines
Expect-Match 'run b: zero cases selected' $text 'VKD3D-RUN: cases 11 in vkd3d-tests\.txt, 0 selected' $res.Lines
Expect-Match 'run b: nothing ran' $text 'VKD3D-RUN: done tests=0 ' $res.Lines
Expect 'run b: the stress case has no log' `
  (Test-Path -LiteralPath (Join-Path $workB 'logs\test_stress_suballocation.txt')) $false

# 并行两条，一条崩溃：与它运行时间重叠的另一条在全部跑完后单独重跑，attempt 记 2；
# 崩溃的这条本身不与任何用例重叠，不重跑，保留第一次的结果。
$workC = Join-Path $tmp 'run-c'
$res = Invoke-Script ($base + @('-Tests', 'test_query_occlusion,test_texture_resource_barriers', '-Jobs', '2', '-WorkDir', $workC))
$text = ($res.Lines -join "`n")
Expect 'run c: exit 0' $res.Code 0 $res.Lines
Expect-Match 'run c: the case overlapping the crash is rerun alone' $text 'VKD3D-RUN: rerun 1 test\(s\) alone: test_query_occlusion' $res.Lines
Expect-Match 'run c: the crash is judged from the exit code' $text 'done test_texture_resource_barriers: Crash .*exit 0xC0000005' $res.Lines
$rows = Get-ResultTable (Join-Path $workC 'results.csv')
Expect 'run c: the crashed case keeps its first attempt' `
  ("$($rows['test_texture_resource_barriers'][2])/$($rows['test_texture_resource_barriers'][11])") 'Crash/1' $res.Lines
Expect 'run c: its reason' $rows['test_texture_resource_barriers'][12] 'exit 0xC0000005'
Expect 'run c: the case that overlapped it passes at attempt 2' `
  ("$($rows['test_query_occlusion'][2])/$($rows['test_query_occlusion'][11])") 'Pass/2' $res.Lines
$att1 = Get-ResultTable (Join-Path $workC 'results-attempt1.csv')
Expect 'run c: only the rerun case has a first-attempt row' `
  (("{0}/{1}" -f $att1.Count, (@($att1.Keys) -join ','))) '1/test_query_occlusion' $res.Lines
Expect 'run c: the rerun case has a second-attempt log' `
  (Test-Path -LiteralPath (Join-Path $workC 'logs\test_query_occlusion.attempt2.txt')) $true
Expect 'run c: the crashed case is not rerun alone' `
  (Test-Path -LiteralPath (Join-Path $workC 'logs\test_texture_resource_barriers.attempt2.txt')) $false

# 一条挂住的用例：超时后杀进程树，记 Timeout。命中的这条用例本身不重跑，attempt 记 1。
# 超时给 15 秒：pwsh 启动与打印输出要占用一两秒，给 2 秒时偶尔还没打出 Adapter: 行就被杀掉。
$workD = Join-Path $tmp 'run-d'
$res = Invoke-Script ($base + @('-Tests', 'test_fence_wait_multiple', '-TestTimeoutSec', '15', '-WorkDir', $workD))
$text = ($res.Lines -join "`n")
Expect 'run d: exit 0' $res.Code 0 $res.Lines
Expect-Match 'run d: the timeout kills the process' $text 'timeout test_fence_wait_multiple: killed after 15 s' $res.Lines
$rows = Get-ResultTable (Join-Path $workD 'results.csv')
Expect 'run d: Timeout at attempt 1' ("$($rows['test_fence_wait_multiple'][2])/$($rows['test_fence_wait_multiple'][11])") 'Timeout/1' $res.Lines
Expect 'run d: the reason' $rows['test_fence_wait_multiple'][12] 'timed out'
Expect 'run d: a timed-out case has no exit code' $rows['test_fence_wait_multiple'][9] ''
Expect 'run d: the timed-out case is not rerun alone' `
  (Test-Path -LiteralPath (Join-Path $workD 'logs\test_fence_wait_multiple.attempt2.txt')) $false

# 同一个工作目录续跑：已有结果的用例全部跳过。
$before = @([IO.File]::ReadAllLines((Join-Path $workA 'results.csv'), $utf8)).Count
$res = Invoke-Script ($base + @('-Groups', 'query,descriptors,render_target', '-Jobs', '2', '-WorkDir', $workA))
$text = ($res.Lines -join "`n")
Expect 'resume: exit 0' $res.Code 0 $res.Lines
Expect-Match 'resume: everything is done already' $text '4 done in a previous run, 0 to run' $res.Lines
Expect-Match 'resume: nothing ran' $text 'VKD3D-RUN: done tests=0 ' $res.Lines
Expect 'resume: results.csv keeps its rows' (@([IO.File]::ReadAllLines((Join-Path $workA 'results.csv'), $utf8)).Count) $before
Expect 'resume: no log is overwritten' (@(Get-ChildItem -LiteralPath (Join-Path $workA 'logs') -File).Count) 4

# dxvk_interop_device 的用例用 -Tests 点名时拒绝，退出码 1，连工作目录都不建。
$workF = Join-Path $tmp 'run-f'
$res = Invoke-Script ($base + @('-Tests', 'test_vkd3d_dxvk_cmdbuf_interop', '-WorkDir', $workF))
Expect 'interop: exit 1' $res.Code 1 $res.Lines
Expect-Match 'interop: it names the case and the group' ($res.Lines -join "`n") `
  'VKD3D-RUN: FAIL test test_vkd3d_dxvk_cmdbuf_interop belongs to dxvk_interop_device' $res.Lines
Expect 'interop: nothing was created' (Test-Path -LiteralPath $workF) $false

# 适配器行不符时停下，退出码 1，停止行写出读到的那一行。
$workH = Join-Path $tmp 'run-h'
$res = Invoke-Script ($base + @('-Tests', 'test_copy_texture', '-WorkDir', $workH))
Expect 'adapter check: exit 1' $res.Code 1 $res.Lines
Expect-Match 'adapter check: the line read back is written' (Get-StopLine $res.Lines) `
  'adapter mismatch: want /50434b52:35303033/, the test printed: d3d12:516: Adapter: Microsoft Basic Render Driver, 1414:008c\.' $res.Lines

# 首条没有 Adapter: 行、后面的用例有：一条都没读到时不在中途停止，全部跑完照样退出 0。
# test_create_device 的样例输出为空（用例在打印任何东西之前就崩溃），test_descriptor_tables 打印本 GPU 的
# Adapter: 行。
$workK = Join-Path $tmp 'run-k'
$res = Invoke-Script ($base + @('-Tests', 'test_create_device,test_descriptor_tables', '-Jobs', '1', '-WorkDir', $workK))
$text = ($res.Lines -join "`n")
Expect 'adapter check: exit 0 when a later case printed the Adapter: line' $res.Code 0 $res.Lines
Expect 'adapter check: a case without the line does not stop the run' (Get-StopLine $res.Lines) '(the run did not stop)' $res.Lines
Expect-Match 'adapter check: both cases ran' $text 'VKD3D-RUN: done tests=2 pass=1 fail=0 skip=0 crash=1 timeout=0 rerun=0 ' $res.Lines

# 整轮一条 Adapter: 行都没有：全部跑完之后退出 1，停止行写 cannot verify the adapter。
$workL = Join-Path $tmp 'run-l'
$res = Invoke-Script ($base + @('-Tests', 'test_create_device', '-WorkDir', $workL))
Expect 'adapter check: exit 1 when no case printed an Adapter: line' $res.Code 1 $res.Lines
Expect-Match 'adapter check: the stop line says the adapter cannot be verified' (Get-StopLine $res.Lines) `
  'VKD3D-RUN: stopped: no Adapter: line in any test output, cannot verify the adapter' $res.Lines

# 不认识的组名；-WhatIf 不建目录、不跑程序。
$res = Invoke-Script ($base + @('-Groups', 'nosuch', '-WorkDir', (Join-Path $tmp 'run-g')))
Expect 'unknown group: exit 1' $res.Code 1 $res.Lines
Expect-Match 'unknown group: the name is written' ($res.Lines -join "`n") 'VKD3D-RUN: FAIL \(unknown group\(s\): nosuch\)' $res.Lines
$workJ = Join-Path $tmp 'run-j'
$res = Invoke-Script ($base + @('-Groups', 'query', '-WorkDir', $workJ, '-WhatIf'))
Expect 'whatif: exit 0' $res.Code 0 $res.Lines
Expect 'whatif: the last line says nothing ran' $res.Lines[$res.Lines.Count - 1] 'DRY-RUN: nothing executed' $res.Lines
Expect 'whatif: no directory is created' (Test-Path -LiteralPath $workJ) $false

# ---- 8. 探针的位置：正在用的驱动包目录在前，运行器旁边在后 ----
# 板上布局：驱动包在 <驱动根>\<版本>\，探针在包根；版本取 GPU 设备的 DriverVersion，下面用一个临时目录的
# 版本号作样例。用临时目录摆出这两处，核对次序与找不到时的说明。
$drvRoot = Join-Path $tmp 'drivers\rk3588gpu'
$runDir = Join-Path $tmp 'tests\vkd3d-proton\arm64'
$ver = '30.0.1127.1827'
New-Item -ItemType Directory -Force (Join-Path $drvRoot $ver), $runDir | Out-Null
$pkgProbe = [IO.Path]::GetFullPath((Join-Path (Join-Path $drvRoot $ver) 'd3d12probe.exe'))
$sideProbe = [IO.Path]::GetFullPath((Join-Path $runDir 'd3d12probe.exe'))
$cands = Get-ProbeCandidates $runDir $ver $drvRoot
Expect 'probe: two candidates when the driver version is known' $cands.Count 2
Expect 'probe: the installed package comes first' $cands[0] $pkgProbe
Expect 'probe: next to the runner comes second' $cands[1] $sideProbe
Expect 'probe: no package candidate without a driver version' ((Get-ProbeCandidates $runDir '' $drvRoot) -join '|') $sideProbe

# 只有包目录里有探针：选中它（开发板上的情形：C:\rock5t\gpu\ 下没有探针，包根有）。
[IO.File]::WriteAllText($pkgProbe, 'x', $utf8)
Expect 'probe: only the package has it -> the package' (Find-FirstProbe $cands '') $pkgProbe
# 两处都有：仍取包目录的。
[IO.File]::WriteAllText($sideProbe, 'x', $utf8)
Expect 'probe: both have it -> the package' (Find-FirstProbe $cands '') $pkgProbe
# 只有运行器旁边有：取它。
Remove-Item -LiteralPath $pkgProbe
Expect 'probe: only next to the runner -> next to the runner' (Find-FirstProbe $cands '') $sideProbe
# 都没有：报错列出全部候选，取不到版本时另写原因。
Remove-Item -LiteralPath $sideProbe
$msg = ''
try { [void](Find-FirstProbe $cands '') } catch { $msg = $_.Exception.Message }
Expect 'probe: none -> the message lists every candidate' $msg ("probe not found, tried: {0}, {1} (give -Probe)" -f $pkgProbe, $sideProbe)
$msg = ''
try { [void](Find-FirstProbe (Get-ProbeCandidates $runDir '' $drvRoot) 'ACPI\RKCP3005\0 has no DEVPKEY_Device_DriverVersion') } catch { $msg = $_.Exception.Message }
Expect 'probe: none without a version -> the reason is in the message' $msg `
  ("probe not found, tried: {0}; installed package: ACPI\RKCP3005\0 has no DEVPKEY_Device_DriverVersion (give -Probe)" -f $sideProbe)

# ---- 9. 假测试程序自己的 --list-tests ----
$res = Invoke-Script @('-NoProfile', '-File', $fake, '--list-tests')
Expect 'fake: --list-tests exits 0' $res.Code 0 $res.Lines
Expect 'fake: --list-tests prints the sample list' (($res.Lines -join '|')) `
  ((@([IO.File]::ReadAllLines((Join-Path $samples 'fake-list.txt'), $utf8)) -join '|')) $res.Lines

if (-not $Keep) { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue }
if ($fails.Count) {
  [Console]::WriteLine("FAILED $($fails.Count) of $n checks:")
  foreach ($f in $fails) { [Console]::WriteLine('  ' + $f) }
  exit 1
}
[Console]::WriteLine("all $n checks passed")
exit 0
