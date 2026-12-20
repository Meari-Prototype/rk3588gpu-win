# run-tests.ps1：tools\webcts 下运行器、比对与清单生成三个脚本的纯函数单测（电脑上运行，不开浏览器、不上板）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
  用法：pwsh -NoProfile -File tools\webcts\test\run-tests.ps1 [-Kit <套件>] [-WorkDir <目录>]
  做什么：用 AST 从 run-web-cts.ps1 取出十个纯函数（Get-WebGroupOfUrl、Get-EdgeArgs、Test-WebRenderer、
  Resolve-KitPath、Get-WebSessionStop、Test-WebPageSelected、Get-WebPlanStamp、Get-WebRoundAction、
  Get-WebStaleName、Format-WebReusedLine），按组、Edge 参数、渲染器核对、路径越界与会话 0 的停止行逐项核对；
  按 WebGPU 的组名核对 -Groups 含逗号的两种写法；按 -Pages 核对单页复跑选中的页与三条拒绝；
  按计划戳与四种起法核对「每一轮都真跑」（缺省 fresh、-Resume 才复用、换计划不复用）与 REUSED 一行的原文；
  按套件清单算组与页数，
  用 tools\lib\test-select.ps1 按模块号选组，核对选组结果；用 samples\ 下的假三层清单核对 gen-webgl-list.ps1
  的版本过滤；把 compare-web-cts.ps1 当作程序运行，按它的七段输出核对归类次序与退出码。
  任何一条不符就以退出码 1 结束；末行 all <n> checks passed。

  单测输入的构造依据：
    - 开发板实测（1.0.4 的一轮，971 页）：samples\board-1.0.4-9fail-10pass.jsonl 是 results-1.0.4.jsonl 里
      9 行 fail 与头 10 行 pass 的原文；samples\texture-size-fail.jsonl 是其中
      conformance/textures/misc/texture-size.html 那一行的原文（index 733、pass 211、fail 2）。
      该页在 chromium\webgl_conformance_expectations.txt 里没有标签落在缺省 -Tags 内的行，因此按判据
      判为 driver；9 行 fail 的归类（4 页 browser-known、5 页 driver）由真实期望文件算出。
    - samples\texture-size-pass.jsonl、texture-size-timeout.jsonl、texture-size-stall-then-pass.jsonl 与上一行
      同一页、同一 index 与 pass/fail 计数，status 与 how 分别是 pass、timeout、stall。看护照写的 stall 行
      （index 为空串）照 run-web-cts.ps1 记一行的写法构造。
    - samples\webgl2-fail-3pages.jsonl 的三页取自 chromium\webgl2_conformance_expectations.txt 的真实行：
      第 569 行的 ovr_multiview2.html（标签 win passthrough angle-d3d11 全在缺省 -Tags 内）、第 352 行的
      fragment-shader-loop-crash.html（标签含 android）、第 341 行的 texture-switch-performance.html
      （没有标签段，只有 crbug.com/735483）。状态一律设成 fail，用来核对归类。
    - 选组的页数与组数是套件清单的实数：1.0.4 971 页 20 组、2.0.1 2865 页 43 组。套件缺省取
      仓库上两级目录的 tools-dl\web-cts-kit\20261128-t6，可用 -Kit 换一份。
#>
# 文档：TST-CONF-WEB
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 套件根：含 __list-1.0.4.json、__list-2.0.1.json；缺省为仓库上两级的 tools-dl 下 web-cts-kit\20261128-t6 那一份
  [string]$Kit = '',
  # 临时目录：本单测写出的清单与比对输出
  [string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) ('test-webcts-' + (Get-Date -Format 'yyyyMMdd-HHmmss')))
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
# 相对路径按当前目录换成绝对路径：Resolve-KitPath 返回绝对路径，期望值由 $WorkDir 拼出，两边要同一种写法。
$WorkDir = [IO.Path]::GetFullPath($WorkDir)
New-Item -ItemType Directory -Force $WorkDir | Out-Null
$fails = [Collections.Generic.List[string]]::new()
$n = 0

function Expect([string]$what, $got, $want) {
  $script:n++
  $bad = $null
  if ("$got" -ne "$want") { $bad = "want [$want], got [$got]" }
  $tag = if ($bad) { 'FAIL' } else { 'ok  ' }
  [Console]::WriteLine(('{0} {1,3} {2}' -f $tag, $script:n, $what))
  if ($bad) { $fails.Add("$what : $bad"); [Console]::WriteLine("      $bad") }
}
function Expect-Match([string]$what, [string]$text, [string]$pattern) {
  $script:n++
  $bad = $null
  if ($text -notmatch $pattern) { $bad = "text lacks /$pattern/: $text" }
  $tag = if ($bad) { 'FAIL' } else { 'ok  ' }
  [Console]::WriteLine(('{0} {1,3} {2}' -f $tag, $script:n, $what))
  if ($bad) { $fails.Add("$what : $bad"); [Console]::WriteLine("      $bad") }
}

$script:Webcts = Split-Path $PSScriptRoot -Parent
$script:Tools = Split-Path $script:Webcts -Parent
$script:Samples = Join-Path $PSScriptRoot 'samples'
$script:Runner = Join-Path $script:Webcts 'run-web-cts.ps1'
$script:Compare = Join-Path $script:Webcts 'compare-web-cts.ps1'
$script:GenList = Join-Path $script:Webcts 'gen-webgl-list.ps1'
$script:Pwsh = (Get-Process -Id $PID).Path
if (-not $Kit) {
  $repo = Split-Path $script:Tools -Parent
  $Kit = [IO.Path]::GetFullPath((Join-Path $repo '..\tools-dl\web-cts-kit\20261128-t6'))
}
$script:Kit = $Kit

function Test-ParseErrors([string]$Path) {
  $e = $null
  [void][System.Management.Automation.Language.Parser]::ParseFile($Path, [ref]$null, [ref]$e)
  return , @($e)
}

# 把 compare-web-cts.ps1 的报告里一段的条目行取出：段的标题是 "<名>: <条数>"，条目行以两个空格开头，
# 遇到下一个不缩进的行结束。报告里段与段的次序固定（regress、driver、both、browser-known、known、stale）。
function Get-Section([string]$Text, [string]$Name) {
  $out = [Collections.Generic.List[string]]::new()
  $on = $false
  foreach ($l in ($Text -split "`r?`n")) {
    if ($l -match ('^' + [regex]::Escape($Name) + ': ')) { $on = $true; continue }
    if (-not $on) { continue }
    if ($l.StartsWith('  ')) { $out.Add($l.Trim()); continue }
    if ($l.Trim() -ne '') { break }
  }
  return , @($out)
}

# 运行 compare-web-cts.ps1，返回退出码与输出全文。它是程序而不是库：七段输出与退出码一起核对。
function Invoke-Compare([string[]]$Arguments) {
  $text = (& $script:Pwsh -NoProfile -File $script:Compare @Arguments 2>&1 | Out-String)
  return [pscustomobject]@{ Exit = $LASTEXITCODE; Text = $text }
}

# =============================================================================================
# 脚本解析与函数取出
# =============================================================================================
foreach ($p in @($script:Runner, $script:Compare, $script:GenList)) {
  Expect "parse: no errors in $(Split-Path $p -Leaf)" (Test-ParseErrors $p).Count 0
}
$tokens = $null
$astErrors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($script:Runner, [ref]$tokens, [ref]$astErrors)
$names = @('Get-WebGroupOfUrl', 'Get-EdgeArgs', 'Test-WebRenderer', 'Resolve-KitPath', 'Get-WebSessionStop', 'Test-WebPageSelected',
  'Get-WebPlanStamp', 'Get-WebRoundAction', 'Get-WebStaleName', 'Format-WebReusedLine')
$fns = @($ast.FindAll({ param($nd) $nd -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $nd.Name -in $script:names }, $false))
Expect 'AST: ten pure functions found in run-web-cts.ps1' $fns.Count $names.Count
if ($fns.Count -ne $names.Count) { $fails.Add('AST: pure functions missing'); [Console]::WriteLine("FAILED $($fails.Count) checks"); exit 1 }
$fnFile = Join-Path $WorkDir 'webcts-fn.ps1'
[IO.File]::WriteAllText($fnFile, (($fns | ForEach-Object { $_.Extent.Text }) -join "`n"), [Text.UTF8Encoding]::new($false))
. $fnFile
# 组表到选组库的转接也是纯函数，选组一节要用；它另取一次，第一个核对只数上面那四个。
$names2 = @('Get-WebRuleMatch', 'Get-WebRuleModules', 'New-WebSelectTable')
$fns2 = @($ast.FindAll({ param($nd) $nd -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $nd.Name -in $script:names2 }, $false))
Expect 'AST: the three group-table functions found in run-web-cts.ps1' $fns2.Count $names2.Count
if ($fns2.Count -ne $names2.Count) { $fails.Add('AST: group-table functions missing'); [Console]::WriteLine("FAILED $($fails.Count) checks"); exit 1 }
$fnFile2 = Join-Path $WorkDir 'webcts-fn2.ps1'
[IO.File]::WriteAllText($fnFile2, (($fns2 | ForEach-Object { $_.Extent.Text }) -join "`n"), [Text.UTF8Encoding]::new($false))
. $fnFile2
. (Join-Path $script:Tools 'lib\test-select.ps1')

# 两张组表的键：run-web-cts.ps1 的 New-WebSelectTable 只认这四个键，WebGPU 的规则每条给两列模块。
foreach ($t in @(@{ File = 'webgl-groups.psd1'; Keys = 'GroupRules,ModulesAll,PathDefault,PathRules' },
    @{ File = 'webgpu-groups.psd1'; Keys = 'GroupRules,ModulesAll,PathDefault,PathRules' })) {
  $d = Import-PowerShellDataFile -LiteralPath (Join-Path $script:Webcts $t.File)
  Expect "$($t.File): the four keys" ((@($d.Keys) | Sort-Object) -join ',') $t.Keys
}
$gpu = Import-PowerShellDataFile -LiteralPath (Join-Path $script:Webcts 'webgpu-groups.psd1')
$both = @($gpu.GroupRules | Where-Object { -not ($_.Contains('ModulesD3D11') -and $_.Contains('ModulesD3D12')) })
Expect 'webgpu-groups.psd1: every rule has ModulesD3D11 and ModulesD3D12' $both.Count 0

# =============================================================================================
# 会话 0：不启动 Edge 的停止行
# =============================================================================================
Expect 'SessionStop session 0: the stop line' (Get-WebSessionStop 0) `
  'WEB-CTS: stop reason=session0 (Edge needs the interactive desktop of session 1; run this script through x8-run1.ps1)'
Expect 'SessionStop session 1: nothing' (Get-WebSessionStop 1) ''
Expect 'SessionStop session 2: nothing' (Get-WebSessionStop 2) ''

# =============================================================================================
# -Groups 的逗号组名：WebGPU 的组名由清单算出，api、shader 开头的取三段，含两个逗号。
# 开发板实测：-Groups api,operation,adapter 不加引号经 ssh 传入时 PowerShell 拆成三项，
# 旧写法报 unknown group: api, operation, adapter。
# =============================================================================================
$gpuNames = @(
  (Get-WebGroupOfUrl 'webgpu' 'webgpu:api,operation,adapter,requestAdapter:requestAdapter:*'),
  (Get-WebGroupOfUrl 'webgpu' 'webgpu:api,operation,rendering,draw:draw:*'),
  (Get-WebGroupOfUrl 'webgpu' 'webgpu:web_platform,canvas,context:canvas_type:*'))
$gpuSel = (New-WebSelectTable $gpu 'webgpu' 'd3d11' $gpuNames).Table
function Get-GroupPick([string[]]$Given) {
  $p = Get-SelectPlan $gpuSel -Groups $Given -Have @('webgpu', 'd3d11')
  if ($p.Exit -ne 0) { return "exit $($p.Exit): $($p.Error)" }
  return (@($p.Items | Where-Object { $_['Selected'] } | ForEach-Object { $_['Name'] }) -join ' ')
}
Expect 'Groups api,operation,adapter as one item' (Get-GroupPick @('api,operation,adapter')) 'api,operation,adapter'
Expect 'Groups api,operation,adapter split into three items' (Get-GroupPick @('api', 'operation', 'adapter')) 'api,operation,adapter'
Expect 'Groups two known items stay as given' (Get-GroupPick @('web_platform', 'api,operation,rendering')) `
  'api,operation,rendering web_platform'
Expect 'Groups an item that joins to no group is reported as given' (Get-GroupPick @('api', 'operation', 'nosuch')) `
  'exit 1: unknown group: api, operation, nosuch'

# =============================================================================================
# Get-WebGroupOfUrl：两个套件的组名
# =============================================================================================
Expect 'GroupOfUrl webgl: conformance2/transform_feedback' `
  (Get-WebGroupOfUrl 'webgl' 'sdk/tests/conformance2/transform_feedback/draw.html') 'conformance2/transform_feedback'
Expect 'GroupOfUrl webgl: no sdk/tests prefix' `
  (Get-WebGroupOfUrl 'webgl' 'conformance/textures/misc/texture-size.html') 'conformance/textures'
Expect 'GroupOfUrl webgpu: three segments of api,operation,rendering' `
  (Get-WebGroupOfUrl 'webgpu' 'webgpu:api,operation,rendering,draw:draw:*') 'api,operation,rendering'
Expect 'GroupOfUrl webgpu: web_platform takes the first segment' `
  (Get-WebGroupOfUrl 'webgpu' 'webgpu:web_platform,canvas,context:canvas_type:*') 'web_platform'

# =============================================================================================
# Test-WebRenderer：info.jsonl 里的渲染器串（开发板实测的串为 ANGLE (ARM, Mali-G610, OpenGL ES 3.2)）
# =============================================================================================
$boardRenderer = 'renderer=ANGLE (ARM, Mali-G610, OpenGL ES 3.2)'
Expect 'WebRenderer board string against RK3588|Mali-G610' (Test-WebRenderer $boardRenderer 'RK3588|Mali-G610') $true
Expect 'WebRenderer board string against the reference pattern' (Test-WebRenderer $boardRenderer 'Microsoft Basic Render Driver|WARP|SwiftShader') $false

# =============================================================================================
# 每一轮都是真跑：计划戳、这一轮怎么起、上一轮产物的去处、REUSED 一行的原文
# 开发板上同一个 -WorkDir（C:\cts\webgl-104-five）被反复使用，旧的 finished-1.0.4.txt 让新一轮一页都不跑，
# 连 adapter: 行都不出现（包 30.26.1214.2325 的 19 行里没有一条 adapter:），判据却按上一轮的结果判。
# =============================================================================================
$pagesA = @('sdk/tests/conformance/extensions/webgl-polygon-mode.html', 'sdk/tests/conformance/textures/misc/texture-size.html')
$pagesB = @('sdk/tests/conformance/extensions/webgl-polygon-mode.html')
$keyA = @('suite=webgl', 'version=1.0.4', 'ref=False', 'backend=d3d11', 'compat=False', 'limit=0', 'by=page')
$stampA = Get-WebPlanStamp -Key $keyA -Items $pagesA
Expect-Match 'PlanStamp: twelve lowercase hex characters' $stampA '^[0-9a-f]{12}$'
Expect 'PlanStamp: same plan, same stamp' (Get-WebPlanStamp -Key $keyA -Items $pagesA) $stampA
Expect 'PlanStamp: another page set gives another stamp' ((Get-WebPlanStamp -Key $keyA -Items $pagesB) -ne $stampA) $true
Expect 'PlanStamp: -Limit changes the stamp' `
  ((Get-WebPlanStamp -Key @($keyA[0..5] + 'limit=5' + $keyA[6]) -Items $pagesA) -ne $stampA) $true
Expect 'PlanStamp: a different order of the same pages is a different plan' `
  ((Get-WebPlanStamp -Key $keyA -Items @($pagesA[1], $pagesA[0])) -ne $stampA) $true

# 缺省 = fresh：没有 -Resume 时，上一轮的 finished 标记一律不算这一轮（开发板上就是这样静默跳过的）。
Expect 'RoundAction default: fresh even with a finished marker' `
  (Get-WebRoundAction -StoredStamp $stampA -NowStamp $stampA -Finished:$true) 'fresh'
Expect '-Resume with the same plan and a finished marker: reuse' `
  (Get-WebRoundAction -Resume -StoredStamp $stampA -NowStamp $stampA -Finished:$true) 'reuse'
Expect '-Resume without a finished marker: resume-partial' `
  (Get-WebRoundAction -Resume -StoredStamp $stampA -NowStamp $stampA) 'resume-partial'
Expect '-Resume with another plan: run-plan-changed' `
  (Get-WebRoundAction -Resume -StoredStamp $stampA -NowStamp 'ffffffffffff' -Finished:$true) 'run-plan-changed'
Expect '-Resume with a finished marker but no stamp: run-plan-unknown' `
  (Get-WebRoundAction -Resume -Finished:$true) 'run-plan-unknown'

Expect 'StaleName: stale-<yyyyMMdd-HHmmss>, sorts by time' (Get-WebStaleName ([datetime]'2026-12-15T00:34:31')) 'stale-20261215-003431'

# REUSED 一行：判据侧按 '^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d REUSED results of ' 配（运行器写的行都有时刻前缀）。
$reusedLine = Format-WebReusedLine -When '2026-12-14T09:33:40' -Version '1.0.4' -Results 5 -WorkDir 'C:\cts\webgl-104-five'
Expect 'ReusedLine: the timestamp of the earlier round first' $reusedLine `
  'REUSED results of 2026-12-14T09:33:40 version=1.0.4 results=5 workdir=C:\cts\webgl-104-five (-Resume: this round ran nothing; drop -Resume or pass -Fresh to run it again)'
Expect-Match 'ReusedLine: matches the pattern the board check should use' "2026-12-15 00:34:31 $reusedLine" `
  '^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d REUSED results of '
Expect 'ReusedLine: says nothing about the renderer' ($reusedLine -like '*adapter:*') $false
Expect 'ReusedLine with no timestamp: the word unknown, never an empty field' `
  (Format-WebReusedLine -Version '1.0.4' -Results 0) `
  'REUSED results of unknown version=1.0.4 results=0 workdir= (-Resume: this round ran nothing; drop -Resume or pass -Fresh to run it again)'


# =============================================================================================
# 判据与运行器输出逐行对齐：'adapter:'、'done' 两条从前缀之后配，'^' 锚只用在步骤自己写的行上
# 历史问题（包 30.26.1214.921 的 FAIL）：运行器自己写的行带 'yyyy-MM-dd HH:mm:ss ' 前缀，判据却把
# '^adapter: renderer=…' 锚在行首，于是五页都跑了、适配器也读到了，仍判 FAIL；同一轮 'done' 一样。
# 这一段把判据文件读回来对：一个说错的模式，或者有人把它"简化"回 '^adapter:'，这里就判红。
# 另把 webgl-104-five-pages 的内核日志判据钉住（页面 PASS 但打出页错误时必须判 FAIL）。
# =============================================================================================
$checkFile = Join-Path $PSScriptRoot '..\..\..\docs\testing\conformance\web-cts\board-checks.psd1'
Expect 'board checks: the criteria file is where the module says it is' (Test-Path -LiteralPath $checkFile) $true
if (Test-Path -LiteralPath $checkFile) {
  $spec = Import-PowerShellDataFile -LiteralPath $checkFile
  $five = @($spec.Slices | Where-Object { $_.Name -eq 'webgl-104-five-pages' })
  Expect 'board checks: the five-pages slice exists' $five.Count 1
  if ($five.Count -eq 1) {
    $five = $five[0]
    # 步骤自己写在行首的行（没有时刻前缀）：KIT、RUNNER-EXIT、PAGES-SUMMARY 等
    $adapterCheck = @($five.Checks | Where-Object { $_.Id -eq 'adapter' })[0]
    $doneCheck = @($five.Checks | Where-Object { $_.Id -eq 'done' })[0]
    Expect 'board checks: the adapter check is a match' $adapterCheck.Kind 'match'
    Expect 'board checks: the done check is a match' $doneCheck.Kind 'match'

    # 运行器的 Say 行：时刻前缀 + 正文。原文照板上 evidence 里 webgl-104-five-pages 的 five.txt
    # （logs\board\20261215-1546-board-run\TST-CONF-WEB\webgl-104-five-pages\five.txt 第 10、15 行）。
    $adapterLine = '2026-12-15 15:48:46 adapter: renderer=ANGLE (0x50434B52, RK3588 GPU (0x35303033) Direct3D11 vs_5_0 ps_5_0, D3D11) | Google Inc. (0x50434B52)'
    $doneLine = '2026-12-15 15:48:58 WEB-CTS: done suite=webgl versions=1.0.4 results=5 relaunches=0 workdir=C:\cts\webgl-104-five total=5 reused=0 adapters=1'
    Expect-Match 'board checks: the adapter pattern takes the runner line with its timestamp' $adapterLine $adapterCheck.Pattern
    Expect-Match 'board checks: the done pattern takes the runner line with its timestamp' $doneLine $doneCheck.Pattern
    # 锚在行首的老写法必须配不上带前缀的行：这是那一次 FAIL 的形状，不能悄悄回来
    Expect 'board checks: an anchored ^adapter: pattern would not match the runner line' `
      ($adapterLine -match '^adapter: renderer=') $false
    Expect 'board checks: an anchored ^WEB-CTS: done pattern would not match the runner line' `
      ($doneLine -match '^WEB-CTS: done suite=webgl') $false
    # done 那一行还要核 results=5：页数不对时不能靠"有一行 done"就过
    Expect 'board checks: the done pattern refuses fewer than five results' `
      ($doneLine.Replace('results=5', 'results=4') -match $doneCheck.Pattern) $false

    # 内核日志干净：页面 PASS 而打出页错误时必须判 FAIL（oob 探针片就是这样抓到一次真页错误）
    $klogCheck = @($five.Checks | Where-Object { $_.Kind -eq 'klog-clean' })
    Expect 'board checks: the five-pages slice judges the kernel log' $klogCheck.Count 1
    if ($klogCheck.Count -eq 1) {
      Expect 'board checks: the kernel log check reads the step kernel window' $klogCheck[0].From 'five:klog'
    }
    $fiveStep = @($five.Steps | Where-Object { $_.Name -eq 'five' })[0]
    Expect 'board checks: the five step captures the kernel log' ([bool]$fiveStep.KernelLog) $true

    # 步骤自己写的行没有前缀，'^' 锚对它们才是对的：抽两条代表性的
    $rowsCheck = @($five.Checks | Where-Object { $_.Id -eq 'rows' })[0]
    $exitCheck = @($five.Checks | Where-Object { $_.Id -eq 'exit' })[0]
    Expect-Match 'board checks: the summary pattern takes the line the step writes' 'PAGES-SUMMARY rows=5 fail=2 pass=3' $rowsCheck.Pattern
    Expect-Match 'board checks: the exit pattern takes the line the step writes' 'RUNNER-EXIT 0' $exitCheck.Pattern
  }
}


# =============================================================================================
# Resolve-KitPath：越界与正常取文件
# =============================================================================================
$root = Join-Path $WorkDir 'kit'
$work = Join-Path $WorkDir 'work'
New-Item -ItemType Directory -Force $root, $work | Out-Null
[IO.File]::WriteAllText((Join-Path $root 'page.html'), '<html></html>')
[IO.File]::WriteAllText((Join-Path $root '__plan-2.0.1.json'), '["a"]')
[IO.File]::WriteAllText((Join-Path $work '__plan-2.0.1.json'), '["b"]')
[IO.File]::WriteAllText((Join-Path $WorkDir 'outside.html'), '<html></html>')
Expect 'KitPath ../ escapes the kit root' (Resolve-KitPath -Root $root -Work $work -RelPath '../outside.html') ''
Expect 'KitPath absolute path is refused' (Resolve-KitPath -Root $root -Work $work -RelPath "$env:windir\win.ini") ''
Expect 'KitPath %2e%2e escapes the kit root' (Resolve-KitPath -Root $root -Work $work -RelPath '%2e%2e/outside.html') ''
Expect 'KitPath %2e%2e after the kit name is refused' (Resolve-KitPath -Root $root -Work $work -RelPath 'a/%2e%2e/%2e%2e/outside.html') ''
Expect 'KitPath a page under the root resolves' (Resolve-KitPath -Root $root -Work $work -RelPath 'page.html') (Join-Path $root 'page.html')
Expect 'KitPath __ file is looked up in the work dir first' `
  ([IO.File]::ReadAllText((Resolve-KitPath -Root $root -Work $work -RelPath '__plan-2.0.1.json'))) '["b"]'
Expect 'KitPath missing file gives an empty string' (Resolve-KitPath -Root $root -Work $work -RelPath 'missing.html') ''

# =============================================================================================
# Get-EdgeArgs：参照、WebGPU 的 d3d12、兼容模式
# =============================================================================================
$ref = @(Get-EdgeArgs -Suite webgl -Reference)
Expect 'EdgeArgs reference: --use-angle=d3d11-warp' (@($ref | Where-Object { $_ -eq '--use-angle=d3d11-warp' }).Count) 1
Expect 'EdgeArgs reference: no WebGPU switch' (@($ref | Where-Object { $_ -like '--use-webgpu-*' -or $_ -eq '--enable-unsafe-webgpu' }).Count) 0
Expect 'EdgeArgs reference: headless and window size kept' `
  ((@($ref | Where-Object { $_ -in '--headless=new', '--window-size=1280,1024' }) -join ' ')) '--headless=new --window-size=1280,1024'
$d12 = @(Get-EdgeArgs -Suite webgpu -Backend d3d12)
Expect 'EdgeArgs webgpu d3d12: adapter switch and unsafe webgpu' `
  ((@($d12 | Where-Object { $_ -in '--use-webgpu-adapter=d3d12', '--enable-unsafe-webgpu', '--enable-webgpu-developer-features' }) -join ' ')) `
  '--enable-unsafe-webgpu --use-webgpu-adapter=d3d12 --enable-webgpu-developer-features'
Expect 'EdgeArgs webgpu d3d12: no angle switch' (@($d12 | Where-Object { $_ -like '--use-angle=*' }).Count) 0
# 兼容模式只给驱动页：run-web-cts.ps1 把 compat 写进页面 URL，Edge 的参数与不兼容时相同，
# 所以 Get-EdgeArgs 的参数表里没有 Compat，WebGPU 的 d3d11 只有一组固定的 WebGPU 开关。
$compatParams = @((Get-Command Get-EdgeArgs).Parameters.Keys)
Expect 'EdgeArgs: no -Compat parameter, the switch reaches the page only' (@($compatParams | Where-Object { $_ -eq 'Compat' }).Count) 0
$d11 = @(Get-EdgeArgs -Suite webgpu -Backend d3d11)
Expect 'EdgeArgs webgpu d3d11: unsafe webgpu and the d3d11 adapter' `
  ((@($d11 | Where-Object { $_ -like '--*webgpu*' -or $_ -like '--use-*' }) -join ' ')) `
  '--enable-unsafe-webgpu --use-webgpu-adapter=d3d11 --enable-webgpu-developer-features'
Expect-Match 'EdgeArgs compat run: run-web-cts.ps1 puts compat in the page URL' `
  ([IO.File]::ReadAllText($script:Runner)) '&compat='

# =============================================================================================
# gen-webgl-list.ps1：假的三层清单，1.0.4 与 2.0.1 各取到的页
# =============================================================================================
$listRoot = Join-Path $script:Samples 'test-list'
foreach ($v in @('1.0.4', '2.0.1')) {
  $out = Join-Path $WorkDir "list-$v.json"
  $text = (& $script:Pwsh -NoProfile -File $script:GenList -Root $listRoot -Version $v -Out $out 2>&1 | Out-String)
  Expect "GenList ${v}: exit code" $LASTEXITCODE 0
  Expect-Match "GenList ${v}: last line" $text "GEN-WEBGL-LIST: version=$([regex]::Escape($v)) pages="
  $pages = @([IO.File]::ReadAllText($out) | ConvertFrom-Json)
  Expect "GenList ${v}: the pages the three levels give" ($pages -join ' ') $(
    if ($v -eq '1.0.4') {
      'sdk/tests/conformance/top.html sdk/tests/conformance/legacy.html sdk/tests/conformance/textures/alpha.html'
    } else {
      'sdk/tests/conformance/top.html sdk/tests/conformance2/only-20.html ' +
      'sdk/tests/conformance/textures/alpha.html sdk/tests/conformance/textures/beta.html'
    })
}

# =============================================================================================
# 选组：套件的清单 + webgl-groups.psd1 + tools\lib\test-select.ps1
# =============================================================================================
$list104 = Join-Path $Kit '__list-1.0.4.json'
$list201 = Join-Path $Kit '__list-2.0.1.json'
Expect 'kit: __list-1.0.4.json and __list-2.0.1.json present' `
  (@(@($list104, $list201) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf }).Count) 2
if (-not (Test-Path -LiteralPath $list104) -or -not (Test-Path -LiteralPath $list201)) {
  [Console]::WriteLine("FAILED $($fails.Count) checks")
  exit 1
}

# 按清单算每个版本的组、每组的页数；group 表由 run-web-cts.ps1 的 New-WebSelectTable 补成选组库认的形态。
function Get-VersionGroups([string]$Version, [string]$ListPath) {
  $pages = @([IO.File]::ReadAllText($ListPath) | ConvertFrom-Json)
  $hist = @{}
  $gs = [Collections.Generic.List[string]]::new()
  $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($p in $pages) {
    $g = Get-WebGroupOfUrl 'webgl' $p
    if (-not $g) { continue }
    if ($seen.Add($g)) { $gs.Add($g) }
    $hist[$g] = 1 + $(if ($hist.ContainsKey($g)) { $hist[$g] } else { 0 })
  }
  return [pscustomobject]@{ Version = $Version; Pages = $pages.Count; Groups = @($gs); Hist = $hist }
}
function Get-Selection($Table, $V, [string]$Module) {
  $plan = Get-SelectPlan $Table -Modules @($Module) -Have @('webgl', 'd3d11')
  $sel = @($plan.Items | Where-Object { $_['Selected'] } | ForEach-Object { $_['Name'] })
  $pages = 0
  foreach ($g in $sel) { $pages += $V.Hist[$g] }
  return [pscustomobject]@{ Groups = @($sel | Sort-Object); Count = $sel.Count; Pages = $pages }
}

$table = Import-PowerShellDataFile -LiteralPath (Join-Path $script:Webcts 'webgl-groups.psd1')
$v104 = Get-VersionGroups '1.0.4' $list104
$v201 = Get-VersionGroups '2.0.1' $list201
Expect 'groups 1.0.4: pages and groups of the kit list' "$($v104.Pages)/$($v104.Groups.Count)" '971/20'
Expect 'groups 2.0.1: pages and groups of the kit list' "$($v201.Pages)/$($v201.Groups.Count)" '2865/43'
$build104 = New-WebSelectTable $table 'webgl' 'd3d11' @($v104.Groups)
$build201 = New-WebSelectTable $table 'webgl' 'd3d11' @($v201.Groups)
Expect 'groups: every group matches a GroupRule (1.0.4, 2.0.1)' "$($build104.Unmatched)/$($build201.Unmatched)" '0/0'

$s = Get-Selection $build201.Table $v201 'D3D-GSSO'
Expect 'select 2.0.1 -Modules D3D-GSSO: 1 group, 10 pages' "$($s.Count)/$($s.Pages)" '1/10'
Expect 'select 2.0.1 -Modules D3D-GSSO: the group name' ($s.Groups -join ',') 'conformance2/transform_feedback'
$s = Get-Selection $build201.Table $v201 'D3D-SHD'
Expect 'select 2.0.1 -Modules D3D-SHD: 10 groups, 1359 pages' "$($s.Count)/$($s.Pages)" '10/1359'
Expect 'select 2.0.1 -Modules D3D-SHD: deqp and glsl3 included' `
  (@($s.Groups | Where-Object { $_ -in 'conformance2/glsl3', 'conformance2/programs', 'conformance2/uniforms', 'deqp/data', 'deqp/functional', 'deqp/framework' }).Count) 6
$s = Get-Selection $build104.Table $v104 'D3D-PRES'
Expect 'select 1.0.4 -Modules D3D-PRES: 3 groups, 51 pages' "$($s.Count)/$($s.Pages)" '3/51'
Expect 'select 1.0.4 -Modules D3D-PRES: the three groups' ($s.Groups -join ' ') `
  'conformance/canvas conformance/context conformance/offscreencanvas'
$s = Get-Selection $build104.Table $v104 'D3D-GSSO'
Expect 'select 1.0.4 -Modules D3D-GSSO: no group (transform_feedback is 2.0 only)' "$($s.Count)/$($s.Pages)" '0/0'
$s = Get-Selection $build104.Table $v104 'KMD-MEM'
Expect 'select 1.0.4 -Modules KMD-MEM: the shared layer selects everything' "$($s.Count)/$($s.Pages)" '20/971'
$s = Get-Selection $build201.Table $v201 'KMD-MEM'
Expect 'select 2.0.1 -Modules KMD-MEM: the shared layer selects everything' "$($s.Count)/$($s.Pages)" '43/2865'

# =============================================================================================
# -Pages：单页复跑（清单 A14.5 的五页，路径取自 samples\board-1.0.4-9fail-10pass.jsonl 里同一页的 url）
# 期望值：五页都在 1.0.4 的清单里、只选中这五页（-Plan 不启动 Edge，-Edge 给一个存在的程序即可）。
# =============================================================================================
$fivePages = @(
  'sdk/tests/conformance/context/context-attributes-alpha-depth-stencil-antialias.html',
  'sdk/tests/conformance/extensions/webgl-polygon-mode.html',
  'sdk/tests/conformance/rendering/out-of-bounds-array-buffers.html',
  'sdk/tests/conformance/textures/misc/texture-size.html',
  'sdk/tests/conformance/textures/misc/texture-size-cube-maps.html')
$kitPages104 = @([IO.File]::ReadAllText($list104) | ConvertFrom-Json)
Expect 'Pages: the five A14.5 pages are all in the 1.0.4 list' `
  (@($fivePages | Where-Object { $kitPages104 -ccontains $_ }).Count) 5
Expect 'Pages: a listed page is selected' (Test-WebPageSelected $fivePages[0] $fivePages) $true
Expect 'Pages: the sixth page of the folder is not selected' `
  (Test-WebPageSelected 'sdk/tests/conformance/textures/misc/texture-size-cube-maps.html' @($fivePages[3])) $false
Expect 'Pages: matching is ordinal, not case-insensitive' `
  (Test-WebPageSelected 'sdk/tests/conformance/extensions/WebGL-Polygon-Mode.html' $fivePages) $false
Expect 'Pages: an empty page path matches nothing' (Test-WebPageSelected '' $fivePages) $false
$fivePlan = Join-Path $WorkDir 'plan-five'
$planText = (& $script:Pwsh -NoProfile -File $script:Runner -Suite webgl -Kit $Kit -Versions 1.0.4 `
    -Pages ($fivePages -join ',') -WorkDir $fivePlan -Edge $script:Pwsh -Plan 2>&1 | Out-String)
Expect 'Pages: -Plan exit code' $LASTEXITCODE 0
Expect-Match 'Pages: the plan counts the five pages of 971' $planText 'PLAN 1\.0\.4: pages=5 of 971 \(by page\)'
Expect-Match 'Pages: the plan end line' $planText 'WEB-CTS: plan suite=webgl versions=1\.0\.4'
$guard = (& $script:Pwsh -NoProfile -File $script:Runner -Suite webgl -Kit $Kit -Pages ($fivePages -join ',') `
    -Groups conformance/context -WorkDir $fivePlan -Edge $script:Pwsh -Plan 2>&1 | Out-String)
Expect 'Pages with -Groups: exit code 1' $LASTEXITCODE 1
Expect-Match 'Pages with -Groups: the refusal names the other selectors' $guard `
  'WEB-CTS: FAIL \(-Pages runs the listed pages only; do not combine it with -Groups'
$missing = (& $script:Pwsh -NoProfile -File $script:Runner -Suite webgl -Kit $Kit `
    -Pages 'sdk/tests/conformance/textures/misc/texture-size-cubemaps.html' -WorkDir $fivePlan -Edge $script:Pwsh -Plan 2>&1 | Out-String)
Expect 'Pages: a name that is in no list exits 1' $LASTEXITCODE 1
Expect-Match 'Pages: the refusal writes the name as given' $missing 'page not in __list-<version>\.json: ''sdk/tests/conformance/textures/misc/texture-size-cubemaps\.html'''

# =============================================================================================
# compare-web-cts.ps1：归类次序与退出码
# =============================================================================================
$expectEmpty = Join-Path $script:Samples 'web-expect-empty.txt'
$tsFail = Join-Path $script:Samples 'texture-size-fail.jsonl'
$tsPass = Join-Path $script:Samples 'texture-size-pass.jsonl'
$tsTimeout = Join-Path $script:Samples 'texture-size-timeout.jsonl'
$tsUrl = 'sdk/tests/conformance/textures/misc/texture-size.html'

# 本次 fail、上一次 pass、参照 pass -> regress
$r = Invoke-Compare @('-Results', $tsFail, '-Previous', $tsPass, '-Reference', $tsPass, '-ExpectFile', $expectEmpty)
Expect 'compare regress: exit code 2' $r.Exit 2
Expect 'compare regress: the page in the regress section' ((Get-Section $r.Text 'regress') -join '|') "$tsUrl fail"
Expect 'compare regress: not listed as driver, both or known' `
  "$((Get-Section $r.Text 'driver').Count)/$((Get-Section $r.Text 'both').Count)/$((Get-Section $r.Text 'known').Count)" '0/0/0'

# 本次 timeout、没有上一次、参照 fail 但原文不同 -> driver，退出码 2
$r = Invoke-Compare @('-Results', $tsTimeout, '-Reference', $tsFail, '-ExpectFile', $expectEmpty)
Expect 'compare different-failure: the page in the driver section' ((Get-Section $r.Text 'driver') -join '|') `
  "$tsUrl timeout ref=fail different-failure"
Expect 'compare different-failure: regress and both empty' `
  "$((Get-Section $r.Text 'regress').Count)/$((Get-Section $r.Text 'both').Count)" '0/0'
Expect-Match 'compare different-failure: the summary counts' $r.Text 'COMPARE-WEB-CTS: webgl regress=0 driver=1 both=0 '
Expect 'compare different-failure: exit code 2' $r.Exit 2

# 本次 fail、参照 fail 且失败原文一致 -> both，退出码 0
$r = Invoke-Compare @('-Results', $tsFail, '-Reference', $tsFail, '-ExpectFile', $expectEmpty)
Expect 'compare both: the page in the both section' ((Get-Section $r.Text 'both') -join '|') "$tsUrl fail ref=fail"
Expect 'compare both: driver empty' ((Get-Section $r.Text 'driver').Count) 0
Expect-Match 'compare both: the summary counts' $r.Text 'COMPARE-WEB-CTS: webgl regress=0 driver=0 both=1 '
Expect 'compare both: exit code 0' $r.Exit 0

# 本次 fail、参照 pass、不在任何清单 -> driver，退出码 2
$r = Invoke-Compare @('-Results', $tsFail, '-Reference', $tsPass, '-ExpectFile', $expectEmpty)
Expect 'compare driver: exit code 2' $r.Exit 2
Expect 'compare driver: the page in the driver section' ((Get-Section $r.Text 'driver') -join '|') "$tsUrl fail ref=pass"

# WebGL 2.0.1：期望文件的标签全在 -Tags 内 -> browser-known 且带 crbug 号；含 android 的不算；没有标签段的算
$g2 = Join-Path $script:Samples 'webgl2-fail-3pages.jsonl'
$r = Invoke-Compare @('-Results', $g2, '-ExpectFile', $expectEmpty)
Expect 'compare browser-known: the two lines and their reasons' ((Get-Section $r.Text 'browser-known') -join '|') `
  ('sdk/tests/conformance2/extensions/ovr_multiview2.html fail crbug.com/949249 Failure|' +
   'sdk/tests/conformance/rendering/texture-switch-performance.html fail crbug.com/735483 Skip')
Expect 'compare browser-known: the android-tagged page is not browser-known' `
  ((Get-Section $r.Text 'driver') -join '|') 'sdk/tests/conformance2/glsl3/fragment-shader-loop-crash.html fail ref=none'
Expect 'compare browser-known: the android-tagged page is not listed as known either' ((Get-Section $r.Text 'known').Count) 0
Expect 'compare browser-known: exit code 2 (one driver)' $r.Exit 2

# 本次 pass、清单写 fail -> stale
$r = Invoke-Compare @('-Results', $tsPass, '-ExpectFile', (Join-Path $script:Samples 'web-expect-stale.txt'))
Expect 'compare stale: the page in the stale section' ((Get-Section $r.Text 'stale') -join '|') "$tsUrl pass expect=fail"
Expect-Match 'compare stale: counted as pass' $r.Text 'results: total=1 pass=1 skip=0 warn=0 fail=0'

# 清单里有的失败 -> known（先于 browser-known 与参照判定）
$r = Invoke-Compare @('-Results', $tsFail, '-Reference', $tsFail, '-ExpectFile', (Join-Path $script:Samples 'web-expect-stale.txt'))
Expect 'compare known: the page in the known section' ((Get-Section $r.Text 'known') -join '|') "$tsUrl fail expect=fail"
Expect 'compare known: exit code 0' $r.Exit 0

# 同一页先 stall 后 pass -> 按最后一行算 pass
$r = Invoke-Compare @('-Results', (Join-Path $script:Samples 'texture-size-stall-then-pass.jsonl'), '-ExpectFile', $expectEmpty)
Expect-Match 'compare stall then pass: one row, counted as pass' $r.Text 'results: total=1 pass=1 skip=0 warn=0 fail=0'
Expect 'compare stall then pass: no failure section filled' `
  "$((Get-Section $r.Text 'driver').Count)/$((Get-Section $r.Text 'both').Count)" '0/0'

# 开发板实测的 19 行：9 页失败、10 页通过；按真实的 chromium 期望文件与 -Tags 算出 4 页 browser-known、5 页 driver
$r = Invoke-Compare @('-Results', (Join-Path $script:Samples 'board-1.0.4-9fail-10pass.jsonl'), '-ExpectFile', $expectEmpty)
Expect 'board 9 fail: exit code 2' $r.Exit 2
Expect-Match 'board 9 fail: the summary counts' $r.Text `
  'COMPARE-WEB-CTS: webgl regress=0 driver=5 both=0 browser_known=4 known=0 stale=0 pass=10 skip=0'
$crbugs = @((Get-Section $r.Text 'browser-known') | ForEach-Object { [regex]::Match($_, 'crbug\.com/\d+').Value })
Expect 'board 9 fail: the four crbug numbers from the real expectation file' ($crbugs -join ',') `
  'crbug.com/849572,crbug.com/486945330,crbug.com/418089323,crbug.com/418089323'
Expect 'board 9 fail: the five pages left to the driver' `
  (((Get-Section $r.Text 'driver') | ForEach-Object { ($_ -split ' ')[0].Split('/')[-1] }) -join ',') `
  'context-attributes-alpha-depth-stencil-antialias.html,webgl-polygon-mode.html,out-of-bounds-array-buffers.html,texture-size.html,texture-size-cube-maps.html'
Expect 'board 9 fail: nothing stale on a run of real failures' ((Get-Section $r.Text 'stale').Count) 0

# =============================================================================================
# 汇总
# =============================================================================================
if ($fails.Count) {
  [Console]::WriteLine("FAILED $($fails.Count) of $n checks:")
  foreach ($f in $fails) { [Console]::WriteLine('  ' + $f) }
  exit 1
}
[Console]::WriteLine("all $n checks passed")
exit 0
