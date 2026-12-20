# run-codeql.ps1：在电脑上对 GPU 内核驱动建 CodeQL 数据库，按 mustfix 与 recommended 两个套件分析，
# 汇总 SARIF，并用 recommended 的 SARIF 生成驱动验证日志 rk3588gpu.DVL.XML。
# 只分析内核驱动（/p:RkgMcdm=0 的 wddm 变体）；用户态驱动不在本脚本内。
# 不下载：CodeQL 命令行与查询包由调用方给出（缺了即停）。不签名、不打包，构建产物写到 -Work 下的 out\ 与 obj\，
# 不写槽位的 driver\build\。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\sa\run-codeql.ps1 -CodeQL ..\tools-dl\codeql\codeql\codeql.exe -Work ..\tools-dl\codeql\work

.DESCRIPTION
  1. 按组表选组（组表只有一组 kmd，模块 KMD；改动的路径以 driver/ 开头的选中，其余不选）。选出来是空集时
     末行 RESULT: PASS (nothing selected)，退出码 0；-Plan 只打印计划，不建库。
  2. 核对 codeql 命令行的版本与 -Pack 的版本表（2.15.4 配 microsoft/windows-drivers@1.1.0）。不符时写一行
     warn 继续：版本表是认证用的组合，自查时可以用别的版本对。
  3. 导入 vcvarsall x64_arm64（CodeQL 跟踪的编译要 cl.exe 在 PATH 上）。
  4. 用 CodeQL 的建库子命令 database create 跟踪一次驱动构建：语言 cpp，源码根 <Repo>\driver，数据库
     建在 <Work>\db。构建命令照 tools\build.ps1 的 MSBuild 一行，是一次 /t:Rebuild 的 ARM64 Release
     构建，另加 /p:OutDir=<Work>\out\ 与 /p:IntDir=<Work>\obj\，不写槽位的构建目录；另加 /flp 把 MSBuild
     的诊断写进 <Work>\logs\msbuild.log（UTF-8）。
     -SkipBuild 复用已有的数据库，不重建。建库里一个 C 文件都没有时判失败。
  5. 每个套件跑 CodeQL 的分析子命令 database analyze，输出 SARIF 2.1.0 到 <Work>\<短名>.sarif。
  6. 每个套件汇总：每条规则一行 RULE <ruleId> level=<级别> count=<n> first=<文件>:<行>（没有 region 时行号为 ?）。
  7. 把 recommended.sarif 拷进 <Work>\dvl\，运行 dvl.exe /manualCreate rk3588gpu Arm64 /sarifPath <Work>\dvl，
     核对 <Work>\dvl\rk3588gpu.DVL.XML 存在并含 CodeQL 一节。

  末行 RUN-CODEQL: OK mustfix=<n> recommended=<n> dvl=<路径>；mustfix 有结果时写 FINDINGS，退出码 2。
  工具出错时退出码 1，停止行写 RUN-CODEQL: FAIL (<哪一步> exit <码> log <路径>)。
  日志在 <Work>\logs\ 下，一步一份。建库那一步失败时，停止行后面再写一份 msbuild log <路径>：
  codeql 按 OEM 代码页解码子进程的 UTF-8 输出，MSBuild 的中文诊断在 create.log 里是乱码，原因以 msbuild.log 为准。

.PARAMETER CodeQL
  codeql.exe 的路径（CodeQL 命令行 2.15.4）。

.PARAMETER Pack
  查询包的引用，缺省 microsoft/windows-drivers@1.1.0。版本段用于核对命令行版本。

.PARAMETER PackDir
  --additional-packs 用的目录，缺省 <tools-dl>\codeql\packages；<tools-dl> 取环境变量 RK3588GPU_TOOLS_DL，
  没设时是仓库旁边的 tools-dl（<仓库根>\..\tools-dl）。

.PARAMETER Repo
  仓库根，缺省脚本所在仓库（tools\sa\ 的上两级）。驱动源码与构建工程都从这里取。

.PARAMETER Work
  数据库、驱动构建产物与日志的目录。-Work 下的 db\、out\、obj\、logs\、dvl\ 由本脚本创建或覆盖。

.PARAMETER Suites
  套件短名，缺省 mustfix,recommended。短名到 1.1.0 里的套件文件名的映射见脚本里的数据表；
  表里没有的短名报错退出 1。

.PARAMETER Modules
  文档号列表，逗号分隔：按中模块号选组（模块 KMD 选中 kmd）。

.PARAMETER Changed
  改动的路径列表，逗号分隔：按组表的路径规则选组。

.PARAMETER ChangedFile
  git diff --name-only 输出的文本文件：每行一个路径，与 -Changed 相同处理。

.PARAMETER Groups
  组名列表，逗号分隔：只选这些组；有不认识的组名时退出码 1。

.PARAMETER All
  选中全部组。

.PARAMETER Plan
  只打印选组结果与理由，不建库、不分析，退出码 0。

.PARAMETER SkipBuild
  复用 -Work\db 里已有的数据库，不重建（不运行 MSBuild，也不导入 vcvarsall）。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # codeql.exe 的路径，运行前核对，缺了即停。
  [string]$CodeQL,
  [string]$Pack = 'microsoft/windows-drivers@1.1.0',
  [string]$PackDir,
  [string]$Repo,
  [string]$Work,
  [string[]]$Suites = @('mustfix', 'recommended'),
  [string[]]$Modules,
  [string[]]$Changed,
  [string]$ChangedFile,
  [string[]]$Groups,
  [switch]$All,
  [switch]$Plan,
  [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# 套件短名到查询包 1.1.0 里的文件名。1.1.0 没有 mustfix.qls / recommended.qls，
# 上游仓库的 mustrun 与 recommended 是同一套，这里对应到 recommended 的 partial 文件。
$script:SuiteFiles = @{
  mustfix     = 'windows_mustfix_partial.qls'
  recommended = 'windows_recommended_partial.qls'
}
# 认证用的组合：查询包的版本段 → 应配的 CodeQL 命令行版本（Windows 11 24H2，WHCP_24H2）。
$script:PackCli = @{
  '1.1.0' = '2.15.4'
}
# 组表：只有一个组 kmd（模块 KMD）。改动落在 driver\ 之外的路径时不选，理由写明不是内核驱动的改动。
$script:GroupTable = @{
  Groups      = @(@{ Name = 'kmd'; Modules = @('KMD'); Needs = ''; Threshold = 0.05 })
  ModulesAll  = @('KMD', 'UMC')
  PathRules   = @(@{ Match = '^driver/'; Select = 'all'; Reason = 'kernel driver change' })
  PathDefault = @{ Select = 'none'; Reason = 'no kernel driver change' }
}

function Write-Step([string]$Text) {
  [Console]::WriteLine($Text)
  [Console]::Out.Flush()
}

# 停止行：写出哪一步、退出码与日志路径（Note 非空时再补一句，例如建库那一步的 MSBuild 日志），之后退出码 1。
function Stop-Run([string]$Step, [int]$Code, [string]$Log, [string]$Note = '') {
  $tail = if ($Note) { ", $Note" } else { '' }
  Write-Step ("RUN-CODEQL: FAIL ({0} exit {1}, log {2}{3})" -f $Step, $Code, $Log, $tail)
  return 1
}

# 跑一个外部程序，输出整份写进日志；成功时不回显（建库的输出有几百行），失败时回显末 20 行。
# 子进程的输出是 UTF-8：codeql 自己如此，MSBuild 把重定向的输出也写成 UTF-8。运行期间把 [Console]::OutputEncoding
# 切到 UTF-8 再解码，否则 PowerShell 按 OEM 代码页读一遍，日志里会多一层乱码（实测：同一行切到 936 时多一层）。
function Invoke-Tool {
  param(
    [Parameter(Mandatory)][string]$Step,
    [Parameter(Mandatory)][string]$LogPath,
    [Parameter(Mandatory)][string]$Exe,
    [string[]]$Arguments = @()
  )
  Write-Step ("step {0}: {1} {2}" -f $Step, (Split-Path -Leaf $Exe), ($Arguments -join ' '))
  $saved = [Console]::OutputEncoding
  [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
  try {
    $lines = @(& $Exe @Arguments 2>&1 | ForEach-Object { "$_" })
    $code = $LASTEXITCODE
  } finally {
    [Console]::OutputEncoding = $saved
  }
  [IO.File]::WriteAllLines($LogPath, [string[]]$lines, [Text.UTF8Encoding]::new($false))
  if ($code -ne 0) {
    foreach ($l in @($lines | Select-Object -Last 20)) { Write-Step "  $l" }
  }
  return $code
}

# SARIF 文本 → 每条规则的条数、级别与第一个位置。返回 @{ Error; Rules }：
# Error 非空时 Rules 为空（不是 SARIF 2.1.0 的日志）；没有任何结果时 Rules 为空、Error 为空。
# 级别取结果的 level，没有时取规则的 defaultConfiguration.level，都没有时按 SARIF 的缺省记 warning。
function Get-SarifSummary {
  param([Parameter(Mandatory)][AllowEmptyString()][string]$Text)
  $summary = [pscustomobject]@{ Error = ''; Rules = [Collections.Generic.List[object]]::new() }
  if (-not $Text.Trim()) {
    $summary.Error = 'not a SARIF 2.1.0 log: empty'
    return $summary
  }
  $doc = $null
  try { $doc = $Text | ConvertFrom-Json -Depth 100 } catch {
    $summary.Error = 'not a SARIF 2.1.0 log: invalid JSON'
    return $summary
  }
  $runsProp = $doc.PSObject.Properties['runs']
  if (-not $runsProp -or $null -eq $runsProp.Value) {
    $summary.Error = 'not a SARIF 2.1.0 log: runs missing'
    return $summary
  }

  # 规则按第一次出现的结果排序；同一规则的多条结果合并成一行。
  $order = [Collections.Generic.List[string]]::new()
  $acc = [Collections.Generic.Dictionary[string, object]]::new([StringComparer]::Ordinal)
  foreach ($run in @($runsProp.Value)) {
    if ($null -eq $run) { continue }
    # 规则的缺省级别：结果没有 level 时用它。
    $defaultLevel = @{}
    $toolProp = $run.PSObject.Properties['tool']
    if ($toolProp -and $toolProp.Value) {
      $driverProp = $toolProp.Value.PSObject.Properties['driver']
      if ($driverProp -and $driverProp.Value) {
        $rulesProp = $driverProp.Value.PSObject.Properties['rules']
        if ($rulesProp) {
          foreach ($rule in @($rulesProp.Value)) {
            if ($null -eq $rule) { continue }
            $idProp = $rule.PSObject.Properties['ruleId']
            $dcProp = $rule.PSObject.Properties['defaultConfiguration']
            if ($idProp -and $dcProp -and $dcProp.Value) {
              $lvProp = $dcProp.Value.PSObject.Properties['level']
              if ($lvProp -and $lvProp.Value) { $defaultLevel[[string]$idProp.Value] = [string]$lvProp.Value }
            }
          }
        }
      }
    }
    $resultsProp = $run.PSObject.Properties['results']
    if (-not $resultsProp -or $null -eq $resultsProp.Value) { continue }
    foreach ($res in @($resultsProp.Value)) {
      if ($null -eq $res) { continue }
      $idProp = $res.PSObject.Properties['ruleId']
      $id = if ($idProp -and $idProp.Value) { [string]$idProp.Value } else { '(none)' }
      if (-not $acc.ContainsKey($id)) {
        $order.Add($id)
        $acc[$id] = [pscustomobject]@{ RuleId = $id; Level = ''; Count = 0; First = '?' }
      }
      $item = $acc[$id]
      $item.Count++
      if ($item.Count -eq 1) {
        $lv = ''
        $lvProp = $res.PSObject.Properties['level']
        if ($lvProp -and $lvProp.Value) { $lv = [string]$lvProp.Value }
        elseif ($defaultLevel.ContainsKey($id)) { $lv = $defaultLevel[$id] }
        else { $lv = 'warning' }
        $item.Level = $lv
        $item.First = Get-SarifFirstLocation $res
      }
    }
  }
  foreach ($id in $order) { $summary.Rules.Add($acc[$id]) }
  return $summary
}

# 一条结果的第一个位置，写成 <文件>:<行>；有文件没有 region（或没有 startLine）时行号写 ?。
function Get-SarifFirstLocation($Result) {
  $locsProp = $Result.PSObject.Properties['locations']
  if (-not $locsProp -or $null -eq $locsProp.Value) { return '?' }
  $locs = @($locsProp.Value)
  if ($locs.Count -eq 0 -or $null -eq $locs[0]) { return '?' }
  $plProp = $locs[0].PSObject.Properties['physicalLocation']
  if (-not $plProp -or $null -eq $plProp.Value) { return '?' }
  $file = '?'
  $alProp = $plProp.Value.PSObject.Properties['artifactLocation']
  if ($alProp -and $alProp.Value) {
    $uriProp = $alProp.Value.PSObject.Properties['uri']
    if ($uriProp -and $uriProp.Value) { $file = [string]$uriProp.Value }
  }
  $line = '?'
  $regionProp = $plProp.Value.PSObject.Properties['region']
  if ($regionProp -and $regionProp.Value) {
    $slProp = $regionProp.Value.PSObject.Properties['startLine']
    if ($slProp -and $slProp.Value) { $line = [string]$slProp.Value }
  }
  return "${file}:${line}"
}

# 汇总写成行：每条规则一行；不是 SARIF 时只有一行，写原因。没有行时没有输出，
# 调用方要取 .Count 时先用 @() 包住（PowerShell 把空的 List 输出成 $null）。
function Format-SarifSummary {
  param([Parameter(Mandatory)]$Summary)
  $out = [Collections.Generic.List[string]]::new()
  if ($Summary.Error) {
    $out.Add([string]$Summary.Error)
    return $out
  }
  foreach ($r in $Summary.Rules) {
    $out.Add(('RULE {0} level={1} count={2} first={3}' -f $r.RuleId, $r.Level, $r.Count, $r.First))
  }
  return $out
}

# 查询包里 dvl.exe 的位置：取 if_re\packages 下 WDK 包里的那一份（x64 包优先，与 tools\build.ps1 用的包一致）。
function Find-DvlExe([string]$RepoRoot) {
  $pkgs = [IO.Path]::GetFullPath((Join-Path $RepoRoot '..\if_re\packages'))
  $found = @(Get-ChildItem -Path (Join-Path $pkgs 'Microsoft.Windows.WDK.*\c\tools\dvl\dvl.exe') -ErrorAction SilentlyContinue)
  if ($found.Count -eq 0) { return '' }
  $x64 = @($found | Where-Object { $_.FullName -like '*\Microsoft.Windows.WDK.x64.*' })
  $pick = if ($x64.Count -gt 0) { $x64[0] } else { $found[0] }
  return $pick.FullName
}

function Invoke-RunCodeQL {
  if (-not $CodeQL) {
    Write-Step 'RUN-CODEQL: FAIL (-CodeQL is required)'
    return 1
  }
  if (-not $Work) {
    Write-Step 'RUN-CODEQL: FAIL (-Work is required)'
    return 1
  }
  if (-not (Test-Path -LiteralPath $CodeQL -PathType Leaf)) {
    Write-Step "RUN-CODEQL: FAIL (codeql not found: $CodeQL)"
    return 1
  }
  $repo = if ($Repo) { [IO.Path]::GetFullPath($Repo) } else { [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..')) }
  $vcxproj = Join-Path $repo 'driver\rk3588gpu.vcxproj'
  if (-not (Test-Path -LiteralPath $vcxproj -PathType Leaf)) {
    Write-Step "RUN-CODEQL: FAIL (driver project not found: $vcxproj)"
    return 1
  }
  $work = [IO.Path]::GetFullPath($Work)
  $logDir = Join-Path $work 'logs'
  $db = Join-Path $work 'db'
  $outDir = (Join-Path $work 'out') + '\'
  $objDir = (Join-Path $work 'obj') + '\'
  $dvlDir = Join-Path $work 'dvl'
  $dvlXml = Join-Path $dvlDir 'rk3588gpu.DVL.XML'
  foreach ($d in @($work, $logDir, $outDir, $objDir)) { New-Item -ItemType Directory -Force $d | Out-Null }

  # ---- 1. 选组 -------------------------------------------------------------------------------------
  $lib = Join-Path $repo 'tools\lib\test-select.ps1'
  if (-not (Test-Path -LiteralPath $lib -PathType Leaf)) {
    Write-Step "RUN-CODEQL: FAIL (test-select.ps1 not found: $lib)"
    return 1
  }
  . $lib
  $changedList = @(@($Changed) | Where-Object { $_ })
  if ($ChangedFile) {
    try { $changedList += @(Read-ChangedFile $ChangedFile) } catch {
      Write-Step "RUN-CODEQL: FAIL ($($_.Exception.Message))"
      return 1
    }
  }
  $selectPlan = Get-SelectPlan $script:GroupTable -Groups $Groups -All:$All.IsPresent -Modules $Modules -Changed $changedList -Have @()
  foreach ($l in (Format-SelectPlan $selectPlan)) { Write-Step $l }
  if ($selectPlan.Exit -ne 0) { return 1 }
  $selected = @($selectPlan.Items | Where-Object { $_['Selected'] })
  if ($Plan) { return 0 }
  if ($selected.Count -eq 0) { return 0 }

  # ---- 2. 套件短名与版本核对（版本不符只警告） -----------------------------------------------------
  # 短名先核对：写错时在花几分钟建库之前停下。逗号分隔的写法与数组写法都认（Expand-SelectList）。
  $suiteNames = @(Expand-SelectList $Suites)
  $unknown = @($suiteNames | Where-Object { -not $script:SuiteFiles.ContainsKey($_) } | Select-Object -Unique)
  if ($unknown.Count -gt 0) {
    Write-Step ("RUN-CODEQL: FAIL (unknown suite: {0}; known: {1})" -f ($unknown -join ', '),
      (@($script:SuiteFiles.Keys | Sort-Object) -join ', '))
    return 1
  }
  $verLog = Join-Path $logDir 'version.log'
  $verLines = @(& $CodeQL version 2>&1 | ForEach-Object { "$_" })
  $verCode = $LASTEXITCODE
  [IO.File]::WriteAllLines($verLog, [string[]]$verLines, [Text.UTF8Encoding]::new($false))
  if ($verCode -ne 0) { return (Stop-Run 'codeql version' $verCode $verLog) }
  $vm = [regex]::Match(($verLines -join "`n"), 'release\s+(\d+\.\d+\.\d+)')
  $cliVer = if ($vm.Success) { $vm.Groups[1].Value } else { 'unknown' }
  $packVer = if ($Pack -match '@(.+)$') { $Matches[1] } else { '' }
  if (-not $script:PackCli.ContainsKey($packVer)) {
    Write-Step "warn: no expected CodeQL version for pack $Pack; running with $cliVer"
  } elseif ($cliVer -ne $script:PackCli[$packVer]) {
    Write-Step "warn: codeql $cliVer does not match pack $Pack (expected $($script:PackCli[$packVer]))"
  }

  # ---- 3. 建库（跟踪一次驱动构建） -----------------------------------------------------------------
  if (-not $SkipBuild) {
    # CodeQL 把 --command 拆成参数表再交给 cmd，带引号的路径若以反斜杠结尾，\" 会被当成转义引号；
    # 因此构建命令里的输出目录不加引号，含空格的路径在这里停下，不静默改写到别处。
    if ($outDir -match '\s' -or $objDir -match '\s') {
      Write-Step "RUN-CODEQL: FAIL (work dir must not contain spaces: $work)"
      return 1
    }
    $vsRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
    $msbuild = Join-Path $vsRoot 'MSBuild\Current\Bin\amd64\MSBuild.exe'
    $vcvars = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvarsall.bat'
    if (-not (Test-Path -LiteralPath $msbuild -PathType Leaf)) {
      Write-Step "RUN-CODEQL: FAIL (msbuild not found: $msbuild)"
      return 1
    }
    if (-not (Test-Path -LiteralPath $vcvars -PathType Leaf)) {
      Write-Step "RUN-CODEQL: FAIL (vcvarsall.bat not found: $vcvars)"
      return 1
    }
    . (Join-Path $repo 'tools\env-dedup.ps1')
    Merge-DuplicateEnvironment
    $env:VSLANG = '1033'
    $envLines = & cmd.exe /d /c "`"$vcvars`" x64_arm64 >nul 2>&1 && set"
    if ($LASTEXITCODE -ne 0) {
      Write-Step 'RUN-CODEQL: FAIL (vcvarsall x64_arm64 failed)'
      return 1
    }
    foreach ($line in $envLines) {
      if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
    }
    # 与 tools\build.ps1 的 MSBuild 一行相同：/p:SignMode=Off 不签名、/p:SpectreMitigation=false 不要
    # Spectre 缓解库（本机没装，缺这项时构建报 MSB8040 停下）。
    # 另加 /flp 把 MSBuild 的诊断写到文件日志（UTF-8）：codeql 按 OEM 代码页解码子进程的输出，MSBuild 的中文警告
    # 在 create.log 里因此是乱码，可读的一份在这里；-SkipBuild 时没有这一份。
    $buildLog = Join-Path $logDir 'msbuild.log'
    $buildCmd = '"{0}" "{1}" /t:Rebuild /p:Configuration=Release /p:Platform=ARM64 /p:SignMode=Off /p:SpectreMitigation=false /p:RkgMcdm=0 /p:OutDir={2} /p:IntDir={3} /flp:LogFile={4};Verbosity=normal;Encoding=UTF-8' -f `
      $msbuild, $vcxproj, $outDir, $objDir, $buildLog
    $createLog = Join-Path $logDir 'create.log'
    . (Join-Path $repo 'tools\lib\build-queue.ps1')
    # cl.exe 把编译器 PDB 写到工程目录（缺省的 PDB 名在 Microsoft.Cpp.props 求值时 IntDir 还是空的），
    # 槽位的 driver\ 因此会多出 vc140.pdb。运行前没有这一份时在构建后删掉，槽位的 driver\ 保持原样。
    $strayPdb = Join-Path $repo 'driver\vc140.pdb'
    $strayExisted = Test-Path -LiteralPath $strayPdb
    $queue = Enter-BuildQueue 'tools\sa\run-codeql.ps1'
    try {
      $createCode = Invoke-Tool 'database create' $createLog $CodeQL @(
        'database', 'create', $db, '--language=cpp', '--source-root', (Join-Path $repo 'driver'),
        '--command', $buildCmd, '--overwrite')
    } finally {
      Exit-BuildQueue $queue
      if (-not $strayExisted -and (Test-Path -LiteralPath $strayPdb)) {
        Remove-Item -LiteralPath $strayPdb -Force
      }
    }
    if ($createCode -ne 0) { return (Stop-Run 'database create' $createCode $createLog "msbuild log $buildLog") }
  } elseif (-not (Test-Path -LiteralPath $db)) {
    Write-Step "RUN-CODEQL: FAIL (-SkipBuild but no database at $db)"
    return 1
  }

  # 建库跟踪不到编译时数据库是空的，后面的分析只会得到 0 条结果，当作失败。
  # 2.15.4 的 print-baseline 只打一行汇总（"Counted a baseline of <n> lines of code for cpp."），不给逐文件清单，
  # 因此以它报的代码行数判断；读不出这一行时同样停下，不把空数据库当成通过。
  $baseLog = Join-Path $logDir 'baseline.log'
  $baseCode = Invoke-Tool 'database print-baseline' $baseLog $CodeQL @('database', 'print-baseline', $db)
  if ($baseCode -ne 0) { return (Stop-Run 'database print-baseline' $baseCode $baseLog) }
  $bm = [regex]::Match([IO.File]::ReadAllText($baseLog), 'baseline of (\d+) lines of code')
  if (-not $bm.Success) {
    Write-Step "RUN-CODEQL: FAIL (cannot read the extracted code size from $baseLog)"
    return 1
  }
  if ([long]$bm.Groups[1].Value -eq 0) {
    Write-Step "RUN-CODEQL: FAIL (no C sources were extracted, log $baseLog)"
    return 1
  }

  # ---- 4. 两个套件的分析 ---------------------------------------------------------------------------
  if (-not $PackDir) {
    $toolsDl = if ($env:RK3588GPU_TOOLS_DL) { $env:RK3588GPU_TOOLS_DL } else { Join-Path $PSScriptRoot '..\..\..\tools-dl' }
    $PackDir = [IO.Path]::GetFullPath((Join-Path $toolsDl 'codeql\packages'))
  }
  $sarifPath = @{}
  $summary = @{}
  $count = @{}
  foreach ($name in $suiteNames) {
    $path = Join-Path $work "$name.sarif"
    $log = Join-Path $logDir "analyze-$name.log"
    $query = '{0}:windows-driver-suites/{1}' -f $Pack, $script:SuiteFiles[$name]
    $code = Invoke-Tool "analyze $name" $log $CodeQL @('database', 'analyze', $db, $query,
      '--format=sarifv2.1.0', "--output=$path", '--additional-packs', $PackDir)
    if ($code -ne 0) { return (Stop-Run "analyze $name" $code $log) }
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
      Write-Step "RUN-CODEQL: FAIL (analyze $name exit 0 but no SARIF at $path)"
      return 1
    }
    $sarifPath[$name] = $path
    $s = Get-SarifSummary ([IO.File]::ReadAllText($path, [Text.UTF8Encoding]::new($false)))
    if ($s.Error) {
      Write-Step "RUN-CODEQL: FAIL ($name.sarif: $($s.Error))"
      return 1
    }
    $summary[$name] = $s
    $count[$name] = 0
    foreach ($r in $s.Rules) { $count[$name] += $r.Count }
    Write-Step ("--- {0}: results={1}" -f "$name.sarif", $count[$name])
    foreach ($l in (Format-SarifSummary $s)) { Write-Step "  $l" }
  }

  # ---- 5. 驱动验证日志 -----------------------------------------------------------------------------
  # dvl 要 mustrun 口径的 SARIF，即 recommended。
  if (-not $sarifPath.ContainsKey('recommended')) {
    Write-Step 'RUN-CODEQL: FAIL (no recommended SARIF to build the DVL; add recommended to -Suites)'
    return 1
  }
  $dvl = Find-DvlExe $repo
  if (-not $dvl) {
    Write-Step "RUN-CODEQL: FAIL (dvl.exe not found under $(Join-Path $repo '..\if_re\packages'))"
    return 1
  }
  New-Item -ItemType Directory -Force $dvlDir | Out-Null
  Copy-Item -LiteralPath $sarifPath['recommended'] -Destination $dvlDir -Force
  $dvlLog = Join-Path $logDir 'dvl.log'
  Push-Location $work
  try {
    $dvlCode = Invoke-Tool 'dvl manualCreate' $dvlLog $dvl @('/manualCreate', 'rk3588gpu', 'Arm64', '/sarifPath', $dvlDir)
  } finally {
    Pop-Location
  }
  if ($dvlCode -ne 0) { return (Stop-Run 'dvl manualCreate' $dvlCode $dvlLog) }
  # dvl.exe 1.1.0.0 把产物写在 /sarifPath 指的目录里（日志最后两行写出路径），文件名是 <驱动名>.DVL.XML。
  if (-not (Test-Path -LiteralPath $dvlXml -PathType Leaf)) {
    $alt = Join-Path $work 'rk3588gpu.DVL.XML'
    if (Test-Path -LiteralPath $alt -PathType Leaf) { $dvlXml = $alt } else {
      Write-Step "RUN-CODEQL: FAIL (dvl exit 0 but no $dvlXml, log $dvlLog)"
      return 1
    }
  }
  # DVL 的 CodeQL 一节：XML 里是 rk3588gpu.<架构>.Semmle.* 的评分（CodeQL 原名 Semmle），
  # 见本次运行产物的 rk3588gpu.arm64.Semmle.Summary 一行；dvl 不写 "CodeQL" 这个词。
  $xmlText = [IO.File]::ReadAllText($dvlXml, [Text.UTF8Encoding]::new($false))
  if ($xmlText -notmatch '(?i)\.Semmle\.Summary') {
    Write-Step "RUN-CODEQL: FAIL ($dvlXml has no CodeQL (Semmle) section)"
    return 1
  }

  # ---- 6. 末行 -------------------------------------------------------------------------------------
  $mustfixCount = if ($count.ContainsKey('mustfix')) { $count['mustfix'] } else { 0 }
  $recommendedCount = if ($count.ContainsKey('recommended')) { $count['recommended'] } else { 0 }
  if ($mustfixCount -gt 0) {
    Write-Step ("RUN-CODEQL: FINDINGS mustfix={0} recommended={1} dvl={2}" -f $mustfixCount, $recommendedCount, $dvlXml)
    return 2
  }
  Write-Step ("RUN-CODEQL: OK mustfix={0} recommended={1} dvl={2}" -f $mustfixCount, $recommendedCount, $dvlXml)
  return 0
}

try {
  exit (Invoke-RunCodeQL)
} catch {
  Write-Step "RUN-CODEQL: FAIL ($($_.Exception.Message))"
  exit 1
}
