# run-glcts.ps1：在开发板上按 GL 版本与选中的组跑 ARM64 版 glcts.exe（VK-GL-CTS 的 KHR-GL 组）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-CONF-GLCTS
#
# 做法：读 mustpass 清单取组，按 glcts-groups.psd1 的规则给每组定模块，用 tools\lib\test-select.ps1 选组；
# 参数取 mustpass.xml 里该清单的第 -Config 种配置，再加 --deqp-visibility=hidden；先只跑一条 KHR-GL<版本>.info.renderer
# 核对渲染器，然后整轮交给 run-deqp-vk.ps1（批次、续跑、超时、结果表都在它那里，不另写一份）。
# GL 由系统 opengl32.dll 经 ICD 交给 zink，zink 再建在 PanVK 上；程序目录不放驱动包自带的 opengl32.dll，
# 也不设 GALLIUM_DRIVER。开发板实测：GL_RENDERER 为 "zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))"，上下文报 4.6 核心。
# 参数取 64×64、种子 1 的那一种配置：WGL 平台只有可见与隐藏两种窗口，没有 pbuffer，Mesa 在 Linux 上用的
# pbuffer 与 256×256 在 Windows 上走不通；隐藏窗口在会话 0 不画任何东西。
# 渲染器与 -ExpectRenderer 不符时停下、退出码 1，停止行写出读到的串：这时测到的不是本驱动，结果不能算。
#
# 用法：
#   pwsh -NoProfile -File run-glcts.ps1 -PkgDir C:\cts\glcts -Plan -Modules VK-GTS-XFB
#   pwsh -NoProfile -File run-glcts.ps1 -PkgDir C:\cts\glcts -ChangedFile changed.txt -Jobs 4
#
# 退出码：0 = 跑完或只打印计划；1 = 输入或脚本出错、渲染器不符、运行器报错。
#
# 本文件的纯函数（单测直接调用，都不跑程序、不写文件）：
#   Get-GlGroups -Names <用例名数组>                        -> @( @{ Name; Count }, … )，按组名序数排序
#   Get-GlGroupModules -Group <组名> -Rules <GroupRules>    -> @('GL-ZINK', <模块…>)
#   Get-MustpassArgs -Xml <mustpass.xml 全文> -ListName <清单名> -Config <序号> -> @{ Args; Reason }
#   Test-GlRenderer -Text <deqp 输出文本> -Pattern <正则>    -> @{ Ok; Renderer; Reason }
#Requires -Version 7.0
[CmdletBinding(SupportsShouldProcess = $true, PositionalBinding = $false)]
param(
  # 产物目录，含 glcts.exe、gl_cts\、mustpass\、mustpass.xml。缺省是脚本所在目录
  [string]$PkgDir,
  # GL 版本，决定清单 mustpass\gl<版本>-main.txt 与 info 用例的名字。开发板实测 KHR-GL46 能建上下文
  [ValidateSet('30', '31', '32', '33', '40', '41', '42', '43', '44', '45', '46')][string]$GlVersion = '46',
  # 取 mustpass.xml 里该清单的第几种配置，从 1 数。第 1 种是 64×64、种子 1（WGL 上可用）
  [ValidateRange(1, 6)][int]$Config = 1,
  # 期望的渲染器正则。缺省要求 zink 且是本 GPU（Mali-G610），不符时停下
  [string]$ExpectRenderer = 'zink.*Mali-G610',
  # 选组：文档号列表，见 tools\lib\test-select.ps1 的判定次序
  [string[]]$Modules,
  # 选组：改动的路径（相对仓库根目录），逗号分开
  [string[]]$Changed,
  # 选组：git diff --name-only 的输出文件，每行一个路径
  [string]$ChangedFile,
  # 选组：组名，不给时按 -Modules、-Changed 选
  [string[]]$Groups,
  # 选组：全部组
  [switch]$All,
  # 只打印选组结果与参数，不运行
  [switch]$Plan,
  # 并行的 glcts.exe 进程数，交给 run-deqp-vk.ps1
  [ValidateRange(1, 64)][int]$Jobs = 4,
  # 每批用例数，交给 run-deqp-vk.ps1；缺省值取开发板实测的批大小
  [ValidateRange(1, 1000000)][int]$BatchSize = 500,
  # 单条用例的超时秒数，交给 run-deqp-vk.ps1。mustpass 的配置关掉了 deqp 自己的 watchdog
  [ValidateRange(0, 86400)][int]$TestTimeoutSec = 300,
  # 工作目录，放 results.csv、logs\ 与渲染器核对用的子目录。缺省 <PkgDir>\run-gl<版本>-<时间>
  [string]$WorkDir
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$ProgressPreference = 'SilentlyContinue'
$utf8 = [Text.UTF8Encoding]::new($false)

# 中文错误消息经 ssh 传回会乱码，换成 '?'；ASCII 正文（路径、参数名）留着。
function ConvertTo-GlAsciiText([string]$Text) {
  if ($null -eq $Text) { return '' }
  return ($Text -replace '[^\x20-\x7E]', '?')
}

# 从用例名取组与条数：组是用例名的第二段（KHR-GL33.transform_feedback.… 的组是 transform_feedback）。
# 返回按组名序数排好的对象数组（Name、Count），组名的次序可复现，不受区域设置影响。
function Get-GlGroups {
  param([string[]]$Names)
  $counts = [Collections.Generic.Dictionary[string, int]]::new([StringComparer]::Ordinal)
  foreach ($raw in @($Names)) {
    $n = "$raw".Trim()
    if (-not $n) { continue }
    $parts = $n.Split('.')
    $g = if ($parts.Count -ge 2) { $parts[1] } else { $parts[0] }
    if ($counts.ContainsKey($g)) { $counts[$g] = $counts[$g] + 1 } else { $counts[$g] = 1 }
  }
  $order = [string[]]@($counts.Keys)
  [Array]::Sort($order, [StringComparer]::Ordinal)
  return @(foreach ($g in $order) { [pscustomobject]@{ Name = $g; Count = $counts[$g] } })
}

# 组到模块：GroupRules 第一条命中的规则给出模块，每组另加 GL-ZINK。一条规则都不命中时抛异常，
# 不静默当成缺省模块：组表的兜底规则写错会漏测一整类用例。
function Get-GlGroupModules {
  param([Parameter(Mandatory)][string]$Group, [Parameter(Mandatory)]$Rules)
  $matched = $false
  $mods = @()
  foreach ($r in @($Rules)) {
    foreach ($p in @($r['Match'])) {
      if ($Group -clike $p) { $mods = @($r['Modules']); $matched = $true; break }
    }
    if ($matched) { break }
  }
  if (-not $matched) { throw "glcts-groups: no GroupRule matches group '$Group'" }
  return @(@('GL-ZINK') + $mods)
}

# 从 mustpass.xml 取该清单第 Config 种配置的 commandLine，另加 --deqp-visibility=hidden（隐藏窗口，会话 0 不画东西）。
# 返回 @{ Args; Reason }：找不到时 Args 为空、Reason 写出清单名、序号与实际的配置数。
function Get-MustpassArgs {
  param([Parameter(Mandatory)][AllowEmptyString()][string]$Xml, [Parameter(Mandatory)][string]$ListName, [int]$Config)
  if (-not $Xml) { return @{ Args = ''; Reason = 'mustpass.xml is empty' } }
  $tag = '<Configuration\b[^>]*\bcaseListFile="' + [regex]::Escape($ListName) + '"[^>]*>'
  $hits = [regex]::Matches($Xml, $tag)
  if ($hits.Count -eq 0) {
    return @{ Args = ''; Reason = "no Configuration for $ListName in mustpass.xml" }
  }
  if ($Config -lt 1 -or $Config -gt $hits.Count) {
    return @{ Args = ''; Reason = "configuration $Config out of range for $ListName (mustpass.xml has $($hits.Count))" }
  }
  $m = [regex]::Match($hits[$Config - 1].Value, 'commandLine="([^"]*)"')
  if (-not $m.Success) {
    return @{ Args = ''; Reason = "configuration $Config for $ListName has no commandLine attribute" }
  }
  return @{ Args = ($m.Groups[1].Value.Trim() + ' --deqp-visibility=hidden'); Reason = '' }
}

# 从 deqp 的输出找 GL_RENDERER，与正则比。qpa 的开头有 #sessionInfo renderer "<串>"，
# KHR-GL<版本>.info.renderer 的结果里有 <Text><串></Text>；两种都认，先取前者。
# 返回 @{ Ok; Renderer; Reason }：读不到时 Renderer 为空、Reason 写出找过的地方；不符时 Reason 写出读到的串与正则。
function Test-GlRenderer {
  param([Parameter(Mandatory)][AllowEmptyString()][string]$Text, [Parameter(Mandatory)][string]$Pattern)
  $renderer = ''
  $m = [regex]::Match($Text, '#sessionInfo\s+renderer\s+"(?<r>[^"]*)"')
  if ($m.Success) {
    $renderer = $m.Groups['r'].Value
  } else {
    $m = [regex]::Match($Text, '(?s)#beginTestCaseResult\s+KHR-GL\d+\.info\.renderer.*?<Text>(?<r>[^<]*)</Text>')
    if ($m.Success) { $renderer = $m.Groups['r'].Value }
  }
  if (-not $renderer) {
    return @{ Ok = $false; Renderer = ''; Reason = 'renderer not found: no #sessionInfo renderer line and no info.renderer result in the log' }
  }
  if ($renderer -match $Pattern) { return @{ Ok = $true; Renderer = $renderer; Reason = '' } }
  return @{ Ok = $false; Renderer = $renderer; Reason = "renderer '$renderer' does not match '$Pattern'" }
}

# 调一层 run-deqp-vk.ps1：glcts 的批次、续跑、超时与结果表都由它负责，这里只传参数。
# 顺序参数写在一起，-Include 与 -ExtraArgs 是它参数块的末尾两个；-WhatIf 只统计用例数。
function Invoke-DeqpRunner {
  param(
    [string]$PkgDir, [string]$Caselist, [string]$Include, [string]$ExtraArgs,
    [int]$Jobs, [int]$BatchSize, [int]$TestTimeoutSec, [string]$WorkDir, [bool]$WhatIf
  )
  $argv = @('-NoProfile', '-File', (Join-Path $PSScriptRoot 'run-deqp-vk.ps1'),
    '-PkgDir', $PkgDir, '-Exe', 'glcts.exe', '-Caselist', $Caselist,
    '-Jobs', "$Jobs", '-BatchSize', "$BatchSize", '-TestTimeoutSec', "$TestTimeoutSec", '-WorkDir', $WorkDir)
  if ($Include) { $argv += @('-Include', $Include) }
  if ($ExtraArgs) { $argv += @('-ExtraArgs', $ExtraArgs) }
  if ($WhatIf) { $argv += '-WhatIf' }
  # 子进程的输出直接显示在控制台（经 ssh 与日志传回），不进本脚本的返回值。
  & (Join-Path $PSHOME 'pwsh.exe') @argv | Out-Host
  return $LASTEXITCODE
}

function Invoke-RunGlCts {
  if (-not $PkgDir) { $PkgDir = $PSScriptRoot }
  $PkgDir = [IO.Path]::GetFullPath($PkgDir)
  $listName = 'gl' + $GlVersion + '-main.txt'
  $listPath = Join-Path $PkgDir (Join-Path 'mustpass' $listName)
  if (-not (Test-Path -LiteralPath $listPath)) { throw "caselist not found: $listPath (package incomplete)" }
  $xmlPath = Join-Path $PkgDir (Join-Path 'mustpass' 'mustpass.xml')
  if (-not (Test-Path -LiteralPath $xmlPath)) { throw "mustpass.xml not found: $xmlPath (package incomplete)" }

  # 清单是平铺的，一行一个用例名；组与条数从它算，不另外维护一份组名表。
  $names = @(foreach ($raw in [IO.File]::ReadLines($listPath, $utf8)) {
      $n = $raw.Trim()
      if ($n -and -not $n.StartsWith('#')) { $n }
    })
  if ($names.Count -eq 0) { throw "caselist is empty: $listPath" }
  $glGroups = @(Get-GlGroups $names)
  $countOf = @{}
  foreach ($g in $glGroups) { $countOf[$g.Name] = $g.Count }

  . (Join-Path $PSScriptRoot '..\lib\test-select.ps1')
  $rules = Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'glcts-groups.psd1')
  $table = @{
    Groups     = @(foreach ($g in $glGroups) {
        @{ Name = $g.Name; Modules = @(Get-GlGroupModules -Group $g.Name -Rules $rules.GroupRules); Needs = '' }
      })
    ModulesAll = @($rules.ModulesAll)
    PathRules  = @($rules.PathRules)
    PathDefault = $rules.PathDefault
  }

  $paths = @(Expand-SelectList $Changed)
  if ($ChangedFile) { $paths += @(Read-ChangedFile $ChangedFile) }
  $selection = Get-SelectPlan $table -Groups $Groups -All:$All -Modules $Modules -Changed $paths

  [Console]::WriteLine(("GLCTS: pkg={0} list={1} version={2} config={3} expect={4}" -f `
        $PkgDir, $listPath, $GlVersion, $Config, $ExpectRenderer))
  [Console]::WriteLine(("GLCTS: cases={0} groups={1}" -f $names.Count, $glGroups.Count))
  $selected = @(if ($selection.Exit -eq 0) { @($selection.Items | Where-Object { $_['Selected'] }) } else { @() })
  $selectedCases = 0
  foreach ($it in $selected) { $selectedCases += $countOf[$it['Name']] }
  [Console]::WriteLine(("GLCTS: selected groups={0} cases={1}" -f $selected.Count, $selectedCases))
  foreach ($line in (Format-SelectPlan $selection)) { [Console]::WriteLine($line) }
  if ($selection.Exit -ne 0) { return 1 }
  if ($selected.Count -eq 0) { return 0 }
  if ($Plan) { return 0 }

  $mp = Get-MustpassArgs -Xml ([IO.File]::ReadAllText($xmlPath, $utf8)) -ListName $listName -Config $Config
  if (-not $mp.Args) {
    [Console]::WriteLine(("GLCTS: FAIL ({0})" -f $mp.Reason))
    return 1
  }
  [Console]::WriteLine(("GLCTS: args {0}" -f $mp.Args))

  # 组名带结尾的点，避免 transform_feedback 顺带命中 transform_feedback2。
  $prefixes = @(foreach ($it in $selected) { 'KHR-GL' + $GlVersion + '.' + $it['Name'] + '.' })
  $includeArg = $prefixes -join ','
  if (-not $WorkDir) { $WorkDir = Join-Path $PkgDir ('run-gl' + $GlVersion + '-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
  $WorkDir = [IO.Path]::GetFullPath($WorkDir)
  [Console]::WriteLine(("GLCTS: include {0} prefixes, jobs {1}, batch size {2}, workdir {3}" -f `
        $prefixes.Count, $Jobs, $BatchSize, $WorkDir))

  # 渲染器核对每次都重跑：沿用上一次的日志会把换驱动包前后的结果混在一起。
  # 探测放在单独的 WorkDir（<WorkDir>\renderer）下，每次运行前整个删掉；主轮的 results.csv 里不留这条用例，
  # 上一次的探测日志也不会被当成这一次的读数。
  if (-not $WhatIfPreference) {
    $probeCase = 'KHR-GL' + $GlVersion + '.info.renderer'
    $probeDir = Join-Path $WorkDir 'renderer'
    if (Test-Path -LiteralPath $probeDir) { Remove-Item -LiteralPath $probeDir -Recurse -Force }
    New-Item -ItemType Directory -Force $probeDir | Out-Null
    $probeList = Join-Path $probeDir 'caselist.txt'
    [IO.File]::WriteAllText($probeList, $probeCase + "`n", $utf8)
    [Console]::WriteLine(("GLCTS: renderer probe {0}" -f $probeCase))
    $probeCode = Invoke-DeqpRunner -PkgDir $PkgDir -Caselist $probeList -Include '' -ExtraArgs $mp.Args `
      -Jobs 1 -BatchSize $BatchSize -TestTimeoutSec $TestTimeoutSec -WorkDir $probeDir -WhatIf $false
    $probeLogs = @()
    $probeLogDir = Join-Path $probeDir 'logs'
    if (Test-Path -LiteralPath $probeLogDir) {
      $probeLogs = @(Get-ChildItem -LiteralPath $probeLogDir -Filter 'b*.qpa' -File | Sort-Object LastWriteTime)
    }
    if ($probeLogs.Count -eq 0) {
      [Console]::WriteLine(("GLCTS: FAIL (renderer probe {0} wrote no log under {1}, exit {2})" -f `
            $probeCase, $probeLogDir, $probeCode))
      return 1
    }
    $verdict = Test-GlRenderer -Text ([IO.File]::ReadAllText($probeLogs[$probeLogs.Count - 1].FullName, $utf8)) -Pattern $ExpectRenderer
    if (-not $verdict.Ok) {
      [Console]::WriteLine(("GLCTS: FAIL ({0})" -f $verdict.Reason))
      return 1
    }
    [Console]::WriteLine(("GLCTS: renderer {0} matches {1}" -f $verdict.Renderer, $ExpectRenderer))
    if ($probeCode -ne 0) {
      [Console]::WriteLine(("GLCTS: warn: renderer probe exit {0}, the batch was requeued or crashed; see {1}" -f $probeCode, $probeLogDir))
    }
  }

  $code = Invoke-DeqpRunner -PkgDir $PkgDir -Caselist $listPath -Include $includeArg -ExtraArgs $mp.Args `
    -Jobs $Jobs -BatchSize $BatchSize -TestTimeoutSec $TestTimeoutSec -WorkDir $WorkDir -WhatIf $WhatIfPreference
  [Console]::WriteLine(("GLCTS: done exit={0} groups={1} cases={2} workdir={3}" -f $code, $selected.Count, $selectedCases, $WorkDir))
  return $code
}

# 被单测点源时只加载函数，不启动。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    exit (Invoke-RunGlCts)
  } catch {
    [Console]::WriteLine(("GLCTS: FAIL ({0})" -f (ConvertTo-GlAsciiText $_.Exception.Message)))
    exit 1
  }
}
