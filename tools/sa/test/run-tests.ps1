# run-tests.ps1：tools\sa\run-codeql.ps1 纯函数的单测（电脑上运行，不建库）。
# 用 AST 从 run-codeql.ps1 取出 Get-SarifSummary、Get-SarifFirstLocation、Format-SarifSummary 三个纯函数与
# $script:GroupTable 的赋值，写进临时文件后点源，不执行那份脚本的参数块与其余部分。
# 汇总用三份手写的 SARIF（两条规则三条结果其中一条没有 region、结果数组为空、没有 runs）核对；
# 选组用生产脚本里的组表（一组 kmd）核对；真实输入用一次真实运行的两份 SARIF，与那次运行打印的 RULE 行逐行比对。
# 用法：pwsh -NoProfile -File tools\sa\test\run-tests.ps1 [-WorkDir <临时文件目录>]
# 末行 all <n> checks passed；有失败时退出码 1。
#Requires -Version 7.0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
[CmdletBinding(PositionalBinding = $false)]
param([string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) ('run-codeql-test-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))))
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)
$here = $PSScriptRoot
$sa = Split-Path -Path $here -Parent
$runScript = Join-Path $sa 'run-codeql.ps1'
$samples = Join-Path $here 'samples'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $sa '..\..'))
New-Item -ItemType Directory -Force $WorkDir | Out-Null

$script:pass = 0
$script:fail = 0
$script:failures = [Collections.Generic.List[string]]::new()
function Check([string]$Name, [bool]$Ok, [string]$Detail = '') {
  if ($Ok) {
    $script:pass++
    [Console]::WriteLine(("PASS {0} {1}" -f $script:pass, $Name))
  } else {
    $script:fail++
    $msg = if ($Detail) { "$Name ($Detail)" } else { $Name }
    $script:failures.Add($msg)
    [Console]::WriteLine(("FAIL {0} {1}" -f $script:fail, $msg))
  }
}

function Read-Sample([string]$Name) {
  return [IO.File]::ReadAllText((Join-Path $samples $Name), $utf8)
}

# ---- 0. 从 AST 取出被核对的部分，写进临时文件后点源 ---------------------------------------------
# Get-SarifSummary 调用 Get-SarifFirstLocation，两者都要取；组表是 run-codeql.ps1 的 $script:GroupTable 赋值。
# 点源临时文件时 $script: 仍指本脚本的作用域，组表因此落在下面的 $script:GroupTable 上。
$tokens = $null
$errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($runScript, [ref]$tokens, [ref]$errors)
Check 'AST: no parse errors in run-codeql.ps1' ($errors.Count -eq 0) "got $($errors.Count)"
$names = @('Get-SarifSummary', 'Get-SarifFirstLocation', 'Format-SarifSummary')
$fns = @($ast.FindAll({ param($nd)
      $nd -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $nd.Name -in $script:names
    }, $false))
Check 'AST: three functions found in run-codeql.ps1' ($fns.Count -eq $names.Count) "got $($fns.Count), want $($names.Count)"
$tableAst = @($ast.FindAll({ param($nd)
      $nd -is [System.Management.Automation.Language.AssignmentStatementAst] -and
      $nd.Left.Extent.Text -eq '$script:GroupTable'
    }, $false))
Check 'AST: one $script:GroupTable assignment in run-codeql.ps1' ($tableAst.Count -eq 1) "got $($tableAst.Count)"
if ($script:fail -ne 0) {
  foreach ($f in $script:failures) { [Console]::WriteLine("  $f") }
  exit 1
}
$fnFile = Join-Path $WorkDir 'run-codeql-fn.ps1'
[IO.File]::WriteAllText($fnFile,
  ((@($tableAst[0].Extent.Text) + @($fns | ForEach-Object { $_.Extent.Text })) -join "`n"), $utf8)
. $fnFile
Check 'AST: the temp file defines the group table' ($null -ne $script:GroupTable -and $script:GroupTable.Groups.Count -eq 1)

# 选组库由 run-codeql.ps1 在运行时点源；它只提供判定与格式化的函数，单测在这里也加载一次。
. (Join-Path $repoRoot 'tools\lib\test-select.ps1')

# ---- 1. 最小 SARIF：两条规则、三条结果，其中一条没有 region ----
$s = Get-SarifSummary (Read-Sample 'minimal.sarif')
Check 'minimal: parses' ($s.Error -eq '') "got '$($s.Error)'"
Check 'minimal: two rules' ($s.Rules.Count -eq 2) "got $($s.Rules.Count)"
$lines = @(Format-SarifSummary $s)
Check 'minimal: two lines' ($lines.Count -eq 2) "got $($lines.Count)"
Check 'minimal: rule alpha count 2' ($lines[0] -ceq 'RULE rule.alpha level=error count=2 first=driver/alloc.c:120') "got '$($lines[0])'"
Check 'minimal: rule beta without region' ($lines[1] -ceq 'RULE rule.beta level=note count=1 first=driver/log.c:?') "got '$($lines[1])'"

# ---- 2. 结果数组为空：0 条 ----
$s = Get-SarifSummary (Read-Sample 'empty-results.sarif')
Check 'empty results: parses' ($s.Error -eq '') "got '$($s.Error)'"
Check 'empty results: no rules' ($s.Rules.Count -eq 0) "got $($s.Rules.Count)"
Check 'empty results: no lines' (@(Format-SarifSummary $s).Count -eq 0)

# ---- 3. 没有 runs：返回原因 ----
$s = Get-SarifSummary (Read-Sample 'no-runs.sarif')
Check 'no runs: reason' ($s.Error -ceq 'not a SARIF 2.1.0 log: runs missing') "got '$($s.Error)'"
Check 'no runs: no rules' ($s.Rules.Count -eq 0) "got $($s.Rules.Count)"
$lines = @(Format-SarifSummary $s)
Check 'no runs: one line with the reason' ($lines.Count -eq 1 -and $lines[0] -ceq 'not a SARIF 2.1.0 log: runs missing') "got '$($lines -join ' | ')'"

# ---- 4. 选组：改动的路径落在 driver/ 时选 kmd，其余不选 ----
$table = $script:GroupTable
Check 'group table: one group kmd' ($table.Groups.Count -eq 1 -and $table.Groups[0]['Name'] -ceq 'kmd') "got $($table.Groups.Count)"
$selectPlan = Get-SelectPlan $table -Changed @('driver/hw.c') -Have @()
$sel = @($selectPlan.Items | Where-Object { $_['Selected'] })
Check 'select: driver/hw.c selects one group' ($sel.Count -eq 1 -and $sel[0]['Name'] -ceq 'kmd') "got $(@($sel | ForEach-Object { $_['Name'] }) -join ',')"
Check 'select: reason is the kernel driver rule' ($sel.Count -eq 1 -and $sel[0]['Reason'] -ceq 'kernel driver change') "got '$(if ($sel.Count) { $sel[0]['Reason'] })'"
$lines = Format-SelectPlan $selectPlan
Check 'select: plan line' ($lines[0] -ceq 'PATH driver/hw.c -> ALL (kernel driver change)') "got '$($lines[0])'"

$selectPlan = Get-SelectPlan $table -Changed @('docs/x.md') -Have @()
$sel = @($selectPlan.Items | Where-Object { $_['Selected'] })
Check 'select: docs/x.md selects nothing' ($sel.Count -eq 0) "got $($sel.Count)"
$lines = Format-SelectPlan $selectPlan
Check 'select: nothing selected line' ($lines[-1] -ceq 'RESULT: PASS (nothing selected)') "got '$($lines[-1])'"

$selectPlan = Get-SelectPlan $table -Modules @('KMD') -Have @()
$sel = @($selectPlan.Items | Where-Object { $_['Selected'] })
Check 'select: module KMD selects kmd' ($sel.Count -eq 1 -and $sel[0]['Name'] -ceq 'kmd') "got $(@($sel | ForEach-Object { $_['Name'] }) -join ',')"

# ---- 5. 真实输入：一次真实运行的 SARIF，汇总与那次运行的输出相同 ----
# 两份取自 2026-11-28 02:46 跑的那次运行（-SkipBuild 复用库，两段的结论行是 results=0 与 results=22；
# 两份 SARIF 在 02:48 写出）。期望的 RULE 行是那次运行打印的原文，原样写进 samples\<短名>.summary.txt。
# 样本就是那次运行的原始输出：CodeQL 2.15.4 缺省不写 snippet 字段（要 --sarif-add-snippets 才有）。
# 只改过一处：维护者本机工作区的路径前缀换成了 C:/build/（查询包位置、artifacts 与 relatedLocations 里的
# wdm.h）；汇总只读每条结果 locations 的第一项，这几处不进汇总。
# <Work> 下的同名文件此后被别的运行覆盖，与样本不再逐字节相同：结果数一样，artifacts 数组的次序随运行变化。
foreach ($pair in @(@{ Sarif = 'mustfix.sarif'; Want = 'mustfix.summary.txt' },
    @{ Sarif = 'recommended.sarif'; Want = 'recommended.summary.txt' })) {
  $text = Read-Sample $pair.Sarif
  Check "$($pair.Sarif): no snippet fields" (-not ($text -match '"snippet"'))
  $s = Get-SarifSummary $text
  Check "$($pair.Sarif): parses" ($s.Error -eq '') "got '$($s.Error)'"
  $lines = @(Format-SarifSummary $s)
  $want = @([IO.File]::ReadAllLines((Join-Path $samples $pair.Want), $utf8))
  Check "$($pair.Sarif): same rule count" ($lines.Count -eq $want.Count) "got $($lines.Count), want $($want.Count)"
  for ($i = 0; $i -lt [Math]::Min($lines.Count, $want.Count); $i++) {
    Check "$($pair.Sarif): line $($i + 1) same as the run" ($lines[$i] -ceq $want[$i]) "got '$($lines[$i])', want '$($want[$i])'"
  }
}

# ---- 6. 汇总 ----
[Console]::WriteLine(("checks: {0} (failed {1})" -f ($script:pass + $script:fail), $script:fail))
if ($script:fail -ne 0) {
  foreach ($f in $script:failures) { [Console]::WriteLine("  $f") }
  exit 1
}
[Console]::WriteLine("all $($script:pass) checks passed")
exit 0
