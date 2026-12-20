# test-select.ps1：按组表与运行器参数算出要跑的组与理由。运行器 dot-source 本文件，读进组表后调用：
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
#     . (Join-Path $PSScriptRoot 'lib\test-select.ps1')
#     $table = Import-PowerShellDataFile <组表>
#     $plan  = Get-SelectPlan $table -Modules $Modules -Changed $Changed -Have $Have
#     Format-SelectPlan $plan | Write-Host
#     exit $plan.Exit
#
#   组表是 Import-PowerShellDataFile 读进来的哈希表，本库只认下面几个键：
#     Groups      = @( @{ Name; Modules = @('<中模块号>', …); Needs = ''; Threshold = 0.05 }, … )
#     ModulesAll  = @('KMD', 'UMC')：这些大模块号的改动落在各 API 的公共层，选中全部组
#     PathRules   = @( @{ Match = '<正则>'; Select = 'all' | 'none' | @('<组名通配>', …); Reason = '<英文>' }, … )
#     PathDefault = @{ Select = …; Reason = … }
#   其余键（Command、Runs 等）由运行器自己用，本库不读。
#
#   判定次序，从上到下第一条命中即定：
#     1. 给了 -Groups：只选这些组，理由 requested；有不认识的组名时 Exit 为 1，Error 列出这些名字。
#        各项按逗号拆开；组名含逗号时把相邻各段拼回成已知组名，见 Join-SelectGroupNames。
#     2. 给了 -All，或 -Modules、-Changed 都没给：全选，理由 all。
#     3. 每个改动的路径按 PathRules 从上到下第一条 Match 命中的规则定下组与理由；都不命中时用 PathDefault。
#        Select 为 all 时选中全部组，为 none 时一个都不选，为通配列表时取各通配命中的组的并集。
#     4. 每个模块号：第一段在 ModulesAll 里时全选，理由 shared layer；只有一段时选模块集合里有该段开头的组的组，
#        理由 module prefix <段>-；其余取前两段成中模块号，选模块集合含它的组，理由 module <中模块号>。
#     5. 第 3、4 步的结果取并集；同一个组的理由按出现次序去重后以 '; ' 接起来。
#     6. 组的 Needs 不为空、-Have 里没有这个开关名时不选，理由 skipped: needs <名>。预热的开关同样按这一条判断。
#     7. 一个组都没选上时不运行任何程序，Format-SelectPlan 的末行是 RESULT: PASS (nothing selected)。
#
#   输出行（英文，经 ssh 与日志传回不乱码）：
#     PATH <路径> -> <组名,...|ALL|none> (<理由>)      每个改动的路径一行，按 -Changed 的次序
#     PLAN <组> (<理由>)                               选上的组，按组名排序
#     SKIP <组> (skipped: needs <名>)                  要开关而没有给的组
#     RESULT: FAIL (unknown group: <名,...>)           -Groups 有不认识的名字时只有这一行
#     RESULT: PASS (nothing selected)                  一个组都没选上时的末行
#
#   约束：本文件的函数不运行任何程序，不写文件；只有 Read-ChangedFile 读调用方给出的那一个文本文件。
#   组表里指向不存在的组名的通配按错误处理（抛出异常并写出通配与组表里没有这个组），不静默漏测。

# 把一个路径写成组表规则使用的形态：首尾空白去掉，反斜杠换成 /，去掉前导的 ./。
function ConvertTo-SelectPath {
  param([Parameter(Mandatory)][AllowEmptyString()][string]$Path)
  $p = $Path.Trim().Replace('\', '/')
  while ($p.StartsWith('./')) { $p = $p.Substring(2) }
  return $p
}

# 组名按序数排好返回。组表的次序由表决定，计划与单测里的次序要能复现，因此不按区域设置排序。
function Get-SelectGroupNames {
  param([Parameter(Mandatory)][hashtable]$Table)
  $names = [string[]]@($Table.Groups | ForEach-Object { $_['Name'] })
  [Array]::Sort($names, [StringComparer]::Ordinal)
  return $names
}

# 把规则的 Select 展开成组名列表：all、none 或组名通配的列表。
function Resolve-SelectGroups {
  param([Parameter(Mandatory)][hashtable]$Table, [Parameter(Mandatory)]$Select)
  $names = @(Get-SelectGroupNames $Table)
  $out = @()
  foreach ($tok in @($Select)) {
    if ($tok -ceq 'all') { return $names }
    if ($tok -ceq 'none') { return @() }
    $hit = @($names | Where-Object { $_ -clike $tok })
    if ($hit.Count -eq 0) {
      # 通配写错时选中零个组，运行器会当作"没有改动要测"而漏测，所以在这里停下。
      throw "test-select: group pattern '$tok' matches no group in the table (groups: $($names.Count))"
    }
    $out += $hit
  }
  $out = @($out | Select-Object -Unique)
  [Array]::Sort($out, [StringComparer]::Ordinal)
  return $out
}

# 把逗号分隔的字符串列表展开成字符串数组：运行器的参数既可能是 @('a','b')，也可能是一个 'a,b'。
# 组名本身可以含逗号（WebGPU 的 api,operation,adapter）。Expand-SelectList 按逗号拆开之后，各段都是已知
# 组名时照原样；否则从每个位置起取能拼成已知组名的最长一段相邻项，以逗号拼回成一项；拼不成的项照原样
# 留下，由调用处按不认识的组名报出原文。两种写法因此选中同一组：-Groups 'api,operation,adapter'
# （一项），与经 ssh 或 pwsh -File 传参时引号丢失、PowerShell 拆成的三项数组。
function Join-SelectGroupNames {
  param([string[]]$Parts, [string[]]$Known)
  $parts = @($Parts)
  # 结果逐项输出，调用处用 @() 收拢：空列表时不会多出一个空数组元素。
  if (@($parts | Where-Object { $Known -cnotcontains $_ }).Count -eq 0) { return $parts }
  $out = [Collections.Generic.List[string]]::new()
  $i = 0
  while ($i -lt $parts.Count) {
    $take = 1
    for ($j = $parts.Count - 1; $j -gt $i; $j--) {
      if ($Known -ccontains ($parts[$i..$j] -join ',')) { $take = $j - $i + 1; break }
    }
    $out.Add(($parts[$i..($i + $take - 1)] -join ','))
    $i += $take
  }
  return $out.ToArray()
}

function Expand-SelectList {
  param([string[]]$Value)
  $out = @()
  foreach ($v in @($Value)) {
    foreach ($part in ($v -split ',')) {
      $t = $part.Trim()
      if ($t -ne '') { $out += $t }
    }
  }
  return $out
}

# 判定次序第 3 步：一个改动的路径选中哪些组、理由是什么。
function Get-PathSelection {
  param([Parameter(Mandatory)][hashtable]$Table, [Parameter(Mandatory)][string]$Path)
  $p = ConvertTo-SelectPath $Path
  foreach ($rule in @($Table.PathRules)) {
    if ([regex]::IsMatch($p, $rule['Match'])) {
      $select = $rule['Select']
      $isAll = ($select -is [string]) -and ($select -ceq 'all')
      return @{ Path = $p; Groups = @(Resolve-SelectGroups $Table $select); Reason = [string]$rule['Reason']; All = $isAll }
    }
  }
  $d = $Table['PathDefault']
  if ($null -eq $d) {
    throw "test-select: path '$p' matches no PathRule and the table has no PathDefault"
  }
  $select = $d['Select']
  $isAll = ($select -is [string]) -and ($select -ceq 'all')
  return @{ Path = $p; Groups = @(Resolve-SelectGroups $Table $select); Reason = [string]$d['Reason']; All = $isAll }
}

# 判定次序第 4 步：一个文档号选中哪些组、理由是什么。大模块号、中模块号、小模块号都收，小模块号取前两段。
function Get-ModuleSelection {
  param([Parameter(Mandatory)][hashtable]$Table, [Parameter(Mandatory)][string]$Module)
  $m = $Module.Trim()
  $names = @(Get-SelectGroupNames $Table)
  if (@($Table['ModulesAll']) -contains ($m -split '-')[0]) {
    return @{ Module = $m; Groups = $names; Reason = 'shared layer' }
  }

  $sel = @()
  if ($m -notmatch '-') {
    # 只有一段：D3D 这样的前缀，含以 D11- 开头的模块号的组都算命中。
    foreach ($g in $Table.Groups) {
      foreach ($mm in @($g['Modules'])) {
        if (($mm -split '-')[0] -ceq $m) { $sel += $g['Name']; break }
      }
    }
    $reason = "module prefix $m-"
  } else {
    $parts = $m -split '-'
    $med = $parts[0..1] -join '-'
    foreach ($g in $Table.Groups) {
      if (@($g['Modules']) -ccontains $med) { $sel += $g['Name'] }
    }
    $reason = "module $med"
  }
  $sel = @($sel | Select-Object -Unique)
  [Array]::Sort($sel, [StringComparer]::Ordinal)
  return @{ Module = $m; Groups = $sel; Reason = $reason }
}

# 判定次序第 1～6 步：按运行器的参数算出计划。
# 返回 @{ Exit; Error; Items = @( @{ Name; Selected; Reason } … ); Paths = @( … ) }。
# Paths 每项是 Get-PathSelection 的结果，另带 All（该路径的规则选了全部组，供 Format-SelectPlan 写 ALL）。
function Get-SelectPlan {
  param(
    [Parameter(Mandatory)][hashtable]$Table,
    [string[]]$Groups,
    [switch]$All,
    [string[]]$Modules,
    [string[]]$Changed,
    [string[]]$Have
  )
  $names = @(Get-SelectGroupNames $Table)
  $plan = @{ Exit = 0; Error = ''; Items = @(); Paths = @() }
  $want = @(Join-SelectGroupNames @(Expand-SelectList $Groups) $names)
  $mods = @(Expand-SelectList $Modules)
  $paths = @(Expand-SelectList $Changed)
  $reasonOf = [ordered]@{}
  $pathItems = @()

  if ($want.Count -gt 0) {
    $bad = @($want | Where-Object { $names -cnotcontains $_ })
    if ($bad.Count -gt 0) {
      # 组名写错时不运行任何程序：照写错的名字跑下去会静默地少测一组。
      $plan.Exit = 1
      $plan.Error = 'unknown group: ' + ((@($bad | Select-Object -Unique)) -join ', ')
      return $plan
    }
    foreach ($g in $want) { if (-not $reasonOf.Contains($g)) { $reasonOf[$g] = 'requested' } }
  } elseif ($All -or ($mods.Count -eq 0 -and $paths.Count -eq 0)) {
    foreach ($g in $names) { $reasonOf[$g] = 'all' }
  } else {
    foreach ($p in $paths) {
      $r = Get-PathSelection $Table $p
      $pathItems += $r
      foreach ($g in @($r.Groups)) {
        if (-not $reasonOf.Contains($g)) { $reasonOf[$g] = $r.Reason }
        elseif (@($reasonOf[$g] -split '; ') -cnotcontains $r.Reason) { $reasonOf[$g] = $reasonOf[$g] + '; ' + $r.Reason }
      }
    }
    foreach ($m in $mods) {
      $r = Get-ModuleSelection $Table $m
      foreach ($g in @($r.Groups)) {
        if (-not $reasonOf.Contains($g)) { $reasonOf[$g] = $r.Reason }
        elseif (@($reasonOf[$g] -split '; ') -cnotcontains $r.Reason) { $reasonOf[$g] = $reasonOf[$g] + '; ' + $r.Reason }
      }
    }
  }

  $needs = @{}
  foreach ($g in $Table.Groups) { $needs[$g['Name']] = [string]$g['Needs'] }
  $have = @($Have)
  $items = @()
  foreach ($g in $names) {
    if (-not $reasonOf.Contains($g)) { continue }
    $need = $needs[$g]
    if ($need -ne '' -and $have -notcontains $need) {
      $items += @{ Name = $g; Selected = $false; Reason = "skipped: needs $need" }
    } else {
      $items += @{ Name = $g; Selected = $true; Reason = $reasonOf[$g] }
    }
  }
  $plan.Items = $items
  $plan.Paths = $pathItems
  return $plan
}

# 把计划写成输出行，返回字符串数组；只有一行时也是数组。调用方直接取下标或管道输出，不要再用 @() 包住
# （@() 会把数组当成一个元素，得到数组里的数组）。
function Format-SelectPlan {
  param([Parameter(Mandatory)][hashtable]$Plan)
  if ($Plan.Exit -ne 0) { return ,@("RESULT: FAIL ($($Plan.Error))") }

  $lines = @()
  foreach ($p in @($Plan.Paths)) {
    $g = if ($p['All']) { 'ALL' } elseif (@($p.Groups).Count -eq 0) { 'none' } else { @($p.Groups) -join ',' }
    $lines += "PATH $($p.Path) -> $g ($($p.Reason))"
  }
  $selected = 0
  foreach ($it in @($Plan.Items)) {
    if ($it['Selected']) {
      $lines += "PLAN $($it.Name) ($($it.Reason))"
      $selected++
    } else {
      $lines += "SKIP $($it.Name) ($($it.Reason))"
    }
  }
  if ($selected -eq 0) { $lines += 'RESULT: PASS (nothing selected)' }
  return ,$lines
}

# 读 git diff --name-only 输出的文本文件：每行一个路径，去掉空行与首尾空白。文件不存在时抛出异常。
function Read-ChangedFile {
  param([Parameter(Mandatory)][string]$Path)
  if (-not (Test-Path -LiteralPath $Path)) {
    throw "test-select: changed-file list not found: $Path"
  }
  $out = @()
  foreach ($line in [IO.File]::ReadAllLines($Path)) {
    $t = $line.Trim()
    if ($t -ne '') { $out += $t }
  }
  return $out
}
