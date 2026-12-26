# d12-regress.ps1：D3D12 的回归一步。按 -Modules、-Changed、-ChangedFile 或 -Groups 选出要跑的组，在开发板上
# 逐组运行包里的 d3d12probe，有 -Suite 时再按组运行 vkd3d-proton 的测试集，最后读内核日志这一次新写的一段。
# 组表与文件表在脚本同目录：d12-regress-groups.psd1（探针组、测试集组、共享代码前缀）与 d12-regress-files.psd1
# （mesa 的 src/panfrost/d3d12/ 下每个文件压到的中模块）。
# 探针组里只有 present 与 dflip 开窗口，在会话 1 里运行：-present 是一个 256×256 的置顶无边框窗口，底色
# RGB(64,64,64)；建立类的三项不呈现，呈现类的六项每帧整清同一底色，再在 y=112 画一个 32×32 的绿方块，
# 每帧右移 4 像素。-dflip 铺满主显示器，同样的底色，在屏幕中线上画一个 48×48 的绿方块，每帧右移 4 像素。
# 两者都是长时间不变的底色加一个小方块，符合项目的测试画面不闪烁规则；画面对照
# docs/d3d12/testing/probe-graphics/README.md 的"探针的画面"。会话 1 的每次调用由计划任务起 cmd.exe
# 把探针的输出重定向进文件，桌面上出现一个控制台窗口，探针结束时消失（与 vid-regress.ps1 的会话 1 调用相同）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D12-TEST
<#
.SYNOPSIS
  在开发板上运行 D3D12 的回归。每个选上的组一行 PASS、FAIL 或 INFO，末行 RESULT: PASS|FAIL|STOPPED，
  退出码 = 失败组数。停下原因自己记成一步失败，计入失败组数；除它之外没有别的失败组时末行为 STOPPED。
  -Plan 只打印选出的组与理由，不运行任何程序，退出码 0。

.DESCRIPTION
  选组的判定次序，从上到下第一条命中即定：
    1. 给了 -Groups：只跑这些组；有不认识的组名时退出码 1，写出不认识的名字。
    2. 给了 -All，或 -Modules、-Changed、-ChangedFile 都没给：全选。
    3. 否则把每个改动的路径换成中模块（反斜杠先换成 /），每个路径按下面的次序第一条命中即定：
       1. 含 src/panfrost/d3d12/tests/：电脑上的单测，不选组，理由 host unit test only。
       2. 含 src/panfrost/d3d12/：取 d12-regress-files.psd1 里这个文件的中模块；结果只有 VID 时不选组，
          理由 video: vid-regress.ps1 -D3d12Video；文件不在表里时全选，理由 not in the map。
       3. 是共享代码（d12-regress-groups.psd1 的 PathAll）：全选，理由 shared code。
       4. 是 mesa/tests/d3d12probe/ 下的 d3d12probe*.c（主程序与拆出的各 .c）、d3d12probe*_priv.h（私有头）、
          d3d12probe.h 或 gen-pso-dxil.ps1：选全部探针组，理由 probe main。
       5. 是 mesa/tests/d3d12probe/d3d12probe_<名>[_<后缀>…].h：只选探针组 <名>（d3d12probe_ 后的第一段）；
          组表里没有 <名> 时全选，理由 not in the map（新加的探针组不能静默漏测）。
       6. 其余：不选组，理由 outside D3D12。
    4. 模块集合与每个组的模块集合有交集即选；-Suite 没给时不选测试集的组。
    5. 要 -Session1 的组（present、dflip）、要 -Fault 的组（hang）、要包里有 x64 与 x86 探针的组（arch）
       在条件不满足时不选，计划里写 skipped: 与原因。
    6. 选出来是空集时不运行任何程序，末行 RESULT: PASS (nothing selected)，退出码 0。

  运行：
    - 探针组每个 Args 元素是一次运行（share 跑 -share 与 -sharefence，arch 对 probe-x64\ 与 probe-x86\ 各跑
      -device、-cmd、-compute 三次），输出存 <LogDir>\<组>.txt。除 off 外每组给子进程设 RK_D3D12=1、
      RK_D3D12_LEVEL=11_0；off 组删去 RK_D3D12，并先确认 C:\rock5t\rk_d3d12_on.txt 不存在（存在时这一组记
      INFO skipped: switch file present 并写出路径，不删文件）。本脚本不建、不删开关文件。
    - present 与 dflip 在会话 1 里运行：一次性交互计划任务（控制台用户、不存密码），由 cmd.exe 先设两个环境
      变量再起探针，输出重定向进 <LogDir>\<组>.txt。
    - 探针组的判定只看探针自己的 RESULT 行：pass 大于 0、fail=0、exit=0；pass=0 fail=0 不算通过。
      off 组的判据另算：本 GPU（按 D12P-DXCORE attr=d3d12_graphics 里不是软件适配器的 LUID 认，DXGI 0 号是
      与本 GPU 同名同 ID 的虚拟显示器）建设备失败、WARP 建设备成功，且本进程的用户态日志
      C:\rock5t\tmp\d3d12umd-<进程号>.log 有 d3d12 off。
    - 测试集一步调 <Suite>\run-vkd3d-tests.ps1 -PkgDir <Suite> -Groups <选出的组> -Jobs <SuiteJobs>
      -WorkDir <LogDir>\vkd3d；包里找到了 d3d12probe.exe 时另加 -Probe <该探针>，运行器选适配器就用这一份。读它末行 VKD3D-RUN: done：fail、timeout 都为 0、
      crash 只出现在名单里的两条（test_query_heap_cpu_resolve_timestamp、test_query_heap_cpu_resolve_occlusion；上游 vkd3d-proton 测试缺陷，见
      tools\vkd3d\expect.txt）且 pass 大于 0 为通过；名单外的 crash 照常判失败。
      适配器不符（VKD3D-RUN: stopped: 一行）或没有末行为失败。这一步的上限是 -TimeoutSec 乘以选出的组数。
      测试集的 results.csv 与 logs\ 在 <LogDir>\vkd3d\ 下，比对时 -Results 指那份 results.csv。
    - 内核日志：开始前记偏移，全部组跑完后等 15 s 读这一段。新出现的 E 行种类记一行，复位与超时恢复行
      记一行，各有即为 FAIL。-Fault 时 hang 组自己那一段时间里的 E 行与复位行不计：组的起止各取日志末行
      的时间戳，按行首时间戳定归属（续行沿用上一行的时间戳），运行期间日志轮转不影响。
    - -Baseline：与上一次的日志目录里同名的输出逐份比 TEST 行，变了的写进说明。
  以管理员运行（探针的 -hang 用管理级 Escape；其余组的管理员权限不影响结果）。

.PARAMETER Package
  驱动包目录（缺省脚本所在目录）。ARM64 探针在包根，x64、x86 的探针在 probe-x64\ 与 probe-x86\。

.PARAMETER GpuRoot
  板上工作目录（缺省 C:\rock5t\gpu）。工具的备用位置 <GpuRoot>\tools\、内核日志与日志目录的父目录。

.PARAMETER LogDir
  本次回归的日志目录（缺省 <GpuRoot>\logs\d12-regress-<yyyyMMdd-HHmmss>），每组一个 <组>.txt。

.PARAMETER Modules
  大、中、小模块的号都收，小模块号取前两段（D12-TEX-SAMP 按 D12-TEX）。逗号分隔或数组。

.PARAMETER Changed
  改动的路径，逗号分隔或数组，git diff --name-only 的输出可直接用作 -ChangedFile。

.PARAMETER ChangedFile
  文本文件，每行一个路径。

.PARAMETER Groups
  直接点名的组名，逗号分隔或数组；探针组与测试集组的名字都可给。

.PARAMETER All
  全选。

.PARAMETER Plan
  只打印选出的组（PLAN 行）、每个改动路径的换算（PATH 行）与末行 RESULT，不运行任何程序、不建目录。

.PARAMETER Suite
  测试集的产物目录（含 d3d12.exe、vkd3d-tests.txt、vkd3d-groups.csv 与 run-vkd3d-tests.ps1）。

.PARAMETER SuiteJobs
  测试集的并行进程数（缺省 4）。传给 run-vkd3d-tests.ps1 的 -Jobs。

.PARAMETER Session1
  运行要会话 1 的组（present、dflip）。没有控制台用户时这两组记 INFO。

.PARAMETER Fault
  运行要整卡复位的组（hang）。整卡复位会让屏幕短暂黑屏，随后恢复。

.PARAMETER Baseline
  上一次回归的日志目录；给出时最后与它逐份比同名输出的 TEST 行。

.PARAMETER TimeoutSec
  一次外部调用的超时秒数（缺省 300）。到时结束进程树，该组记 FAIL。测试集一步的上限是它乘以组数。

.PARAMETER DryRun
  打印假定的运行计划（选出的组、每组的环境、会话与命令、内核日志与对照两步），不运行任何程序、
  不建目录、不写文件，退出码 0。-Plan 与 -DryRun 同给时按 -Plan。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\d12-regress.ps1 -Plan -Changed src/panfrost/d3d12/d3d12_query_heap.c

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\d12-regress.ps1 -Modules D12-QRY -Suite C:\rock5t\tests\vkd3d-proton\arm64
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Package = $PSScriptRoot,
  [string]$GpuRoot = 'C:\rock5t\gpu',
  [string]$LogDir = '',
  [string[]]$Modules = @(),
  [string[]]$Changed = @(),
  [string]$ChangedFile = '',
  [string[]]$Groups = @(),
  [switch]$All,
  [switch]$Plan,
  [string]$Suite = '',
  [ValidateRange(1, 64)][int]$SuiteJobs = 4,
  [switch]$Session1,
  [switch]$Fault,
  [string]$Baseline = '',
  [ValidateRange(10, 3600)][int]$TimeoutSec = 300,
  [switch]$DryRun
)

# ---------------------------------------------------------------------------------------------
# 纯函数（单测 tools/test/test-d12-regress.ps1 用 AST 取出逐个核对；不读脚本级变量）
# ---------------------------------------------------------------------------------------------

# -Modules 的取值规范化：大、中、小模块号都收，取前两段（D12-TEX-SAMP 按 D12-TEX）。逗号分隔的一个字符串
# 也收（调用方按名字拼接时是一个元素）。组表里的模块号是大写，这里统一成大写再比。
function Get-D12ModuleList([string[]]$Values) {
  $out = [Collections.Generic.List[string]]::new()
  foreach ($v in @($Values)) {
    if ($null -eq $v) { continue }
    foreach ($x in ($v -split ',')) {
      $t = $x.Trim()
      if (-not $t) { continue }
      $p = @($t -split '-')
      $m = if ($p.Count -ge 2) { "$($p[0])-$($p[1])" } else { $p[0] }
      $m = $m.ToUpperInvariant()
      if (-not $out.Contains($m)) { $out.Add($m) }
    }
  }
  return , $out.ToArray()
}

# 一个改动路径换成中模块与理由（选组规则第 3 条的次序，第一条命中即定）。返回：
#   Modules    中模块号（文件表里的，已去掉 VID）
#   All        全选
#   Probe      只选这个探针组
#   ProbeAll   选全部探针组
#   Reason     判定用的理由；-Plan 的 PATH 行原样写出
# FileMap 是 d12-regress-files.psd1 的 Files（相对 mesa 的 src/panfrost/d3d12/），PathAll 是共享代码前缀，
# KnownProbes 是组表里的探针组名（探针头的新名字不在里面时按"不认识就全选"处理）。
function Get-D12PathModules([string]$Path, [hashtable]$FileMap, [string[]]$PathAll, [string[]]$KnownProbes) {
  $p = ($Path -replace '\\', '/')
  $r = [pscustomobject]@{ Path = $Path; Modules = @(); All = $false; Probe = ''; ProbeAll = $false; Reason = '' }
  # 电脑上的单测：不选组，单测在电脑上跑。
  if ($p -match '(^|/)src/panfrost/d3d12/tests/') { $r.Reason = 'host unit test only'; return $r }
  # mesa 的 D3D12 源文件：查文件表。表里没有的文件按"不认识就全选"处理，以免漏测。
  $m = [regex]::Match($p, '(^|/)src/panfrost/d3d12/(.+)$')
  if ($m.Success) {
    $rel = $m.Groups[2].Value
    if ($FileMap -and $FileMap.ContainsKey($rel)) {
      $mods = @($FileMap[$rel] | Where-Object { $_ -ne 'VID' })
      if (-not $mods.Count) { $r.Reason = 'video: vid-regress.ps1 -D3d12Video'; return $r }
      $r.Modules = $mods
      $r.Reason = "map: $rel"
      return $r
    }
    $r.All = $true
    $r.Reason = 'not in the map'
    return $r
  }
  # 四个 API 共享的代码：全选。
  foreach ($s in @($PathAll)) {
    if (-not $s) { continue }
    if ($p.StartsWith($s) -or $p.Contains("/$s")) { $r.All = $true; $r.Reason = 'shared code'; return $r }
  }
  # 探针的各 .c、私有头、公共头与 PSO 生成脚本：选全部探针组。
  if ($p -match '(^|/)tests/d3d12probe/(d3d12probe(?:_[a-z0-9]+)*\.c|d3d12probe(?:_[a-z0-9]+)*_priv\.h|d3d12probe\.h|gen-pso-dxil\.ps1)$') {
    $r.ProbeAll = $true; $r.Reason = 'probe main'; return $r
  }
  # 探针组的头文件：d3d12probe_ 后的第一段是组名。
  $m = [regex]::Match($p, '(^|/)tests/d3d12probe/d3d12probe_([a-z0-9]+)(?:_[a-z0-9]+)*\.h$')
  if ($m.Success) {
    $name = $m.Groups[2].Value
    if (@($KnownProbes) -notcontains $name) { $r.All = $true; $r.Reason = 'not in the map'; return $r }
    $r.Probe = $name
    $r.Reason = "probe $name"
    return $r
  }
  $r.Reason = 'outside D3D12'
  return $r
}

# 探针组的一条命令文本（-Plan 与 -DryRun 打印用）：一个 Args 元素一次运行，arch 对两份探针各跑一次。
function Get-D12ProbeCommand($Group) {
  $exes = $(if ([string]$Group.Needs -eq 'arch') { @('probe-x64\d3d12probe.exe', 'probe-x86\d3d12probe.exe') } else { @('d3d12probe.exe') })
  $list = [Collections.Generic.List[string]]::new()
  foreach ($e in $exes) { foreach ($a in @($Group.Args)) { $list.Add("$e $a") } }
  return ($list -join '; ')
}

# 选组的计划：每组一项（组名、命令、选上与否、理由），另给出每个改动路径的换算与不认识的组名。
# Tables 是 @{ Probe; Suite; PathAll; Files }：前三项来自 d12-regress-groups.psd1，Files 来自
# d12-regress-files.psd1。Changed 是 -Changed 与 -ChangedFile 合并后的路径。测试集的组只在给了 -Suite 时
# 进计划（-Groups 点名了测试集组时也进，理由写 skipped: needs -Suite）。
# 全选时每组理由写全选的起因：给了 -All 写 -All；三个选择参数都没给写 no selection given: all groups；
# 由改动路径引起时写第一条这样的路径的理由（shared code、not in the map）。
function Get-D12RegressPlan {
  param(
    $Tables,
    [string[]]$Modules = @(),
    [string[]]$Changed = @(),
    [string[]]$Groups = @(),
    [bool]$All = $false,
    [bool]$Suite = $false,
    [bool]$Session1 = $false,
    [bool]$Fault = $false,
    [bool]$ArchAvailable = $true
  )
  $probeNames = @($Tables.Probe | ForEach-Object { $_.Name })
  $suiteNames = @($Tables.Suite | ForEach-Object { $_.Name })
  $known = @($probeNames) + @($suiteNames)
  $unknown = @($Groups | Where-Object { $known -notcontains $_ })

  $mods = [Collections.Generic.List[string]]::new()
  foreach ($m in @($Modules)) { if ($m -and -not $mods.Contains($m)) { $mods.Add($m) } }
  $direct = [Collections.Generic.List[string]]::new()
  $pathInfo = [Collections.Generic.List[object]]::new()
  # 全选的判定与理由分两个变量：$selectAll 是工作变量，$All 是参数。PowerShell 的变量名不区分大小写，
  # 因此工作变量不能写成 $all，否则路径引起的全选会改掉 $All，"是否给了 -All" 与理由都跟着变。
  $selectAll = $All
  $allWhy = $(if ($All) { '-All' } else { '' })
  foreach ($p in @($Changed)) {
    $r = Get-D12PathModules $p $Tables.Files @($Tables.PathAll) $probeNames
    $pathInfo.Add($r)
    if ($r.All) {
      $selectAll = $true
      if (-not $allWhy) { $allWhy = $r.Reason }
    }
    elseif ($r.ProbeAll) { foreach ($n in $probeNames) { if (-not $direct.Contains($n)) { $direct.Add($n) } } }
    elseif ($r.Probe) { if (-not $direct.Contains($r.Probe)) { $direct.Add($r.Probe) } }
    else { foreach ($m in @($r.Modules)) { if (-not $mods.Contains($m)) { $mods.Add($m) } } }
  }
  # 选择参数都没给时全选。
  if ((@($Groups).Count -eq 0) -and (@($Changed).Count -eq 0) -and (@($Modules).Count -eq 0)) {
    $selectAll = $true
    if (-not $allWhy) { $allWhy = 'no selection given: all groups' }
  }

  $items = [Collections.Generic.List[object]]::new()
  foreach ($g in $Tables.Probe) {
    $sel = $false; $why = 'no module match'
    if (@($Groups).Count) {
      $sel = (@($Groups) -contains [string]$g.Name)
      if ($sel) { $why = 'named by -Groups' }
    } elseif ($selectAll) {
      $sel = $true; $why = $allWhy
    } elseif ($direct.Contains([string]$g.Name)) {
      $sel = $true; $why = 'probe file'
    } else {
      $hit = @($g.Modules | Where-Object { $mods.Contains(([string]$_).ToUpperInvariant()) })
      if ($hit.Count) { $sel = $true; $why = 'modules ' + ($hit -join ',') }
    }
    if ($sel) {
      $need = [string]$g.Needs
      if ($need -eq 'session1' -and -not $Session1) { $sel = $false; $why = 'skipped: needs -Session1' }
      elseif ($need -eq 'fault' -and -not $Fault) { $sel = $false; $why = 'skipped: needs -Fault' }
      elseif ($need -eq 'arch' -and -not $ArchAvailable) { $sel = $false; $why = 'skipped: no probe-x64 and probe-x86 in the package' }
    }
    $items.Add([pscustomobject]@{
        Name = [string]$g.Name; Kind = 'probe'; Modules = @($g.Modules); Needs = [string]$g.Needs
        Args = @($g.Args); Command = (Get-D12ProbeCommand $g); Selected = $sel; Reason = $why
      })
  }
  $withSuite = $Suite -or (@($Groups | Where-Object { $suiteNames -contains $_ }).Count -gt 0)
  if ($withSuite) {
    foreach ($g in $Tables.Suite) {
      $sel = $false; $why = 'no module match'
      if (@($Groups).Count) {
        $sel = (@($Groups) -contains [string]$g.Name)
        if ($sel) { $why = 'named by -Groups' }
      } elseif ($selectAll) {
        $sel = (@($g.Modules).Count -gt 0)
        $why = $(if ($sel) { $allWhy } else { 'no modules: only -Groups selects it' })
      } else {
        $hit = @($g.Modules | Where-Object { $mods.Contains(([string]$_).ToUpperInvariant()) })
        if ($hit.Count) { $sel = $true; $why = 'modules ' + ($hit -join ',') }
      }
      if ($sel -and -not $Suite) { $sel = $false; $why = 'skipped: needs -Suite' }
      $items.Add([pscustomobject]@{
          Name = [string]$g.Name; Kind = 'suite'; Modules = @($g.Modules); Needs = ''
          Args = @(); Command = "run-vkd3d-tests.ps1 -Groups $($g.Name)"; Selected = $sel; Reason = $why
        })
    }
  }
  return [pscustomobject]@{
    Items = $items.ToArray()
    Paths = $pathInfo.ToArray()
    Unknown = $unknown
    SelectedProbes = @($items | Where-Object { $_.Selected -and $_.Kind -eq 'probe' } | ForEach-Object { $_.Name })
    SelectedSuite = @($items | Where-Object { $_.Selected -and $_.Kind -eq 'suite' } | ForEach-Object { $_.Name })
  }
}

# -Plan 的一行：PLAN <组> <命令> (<理由>)。
function Format-PlanItem($Item) {
  return ('PLAN {0} {1} ({2})' -f $Item.Name, $Item.Command, $Item.Reason)
}

# -Plan 的一个改动路径：PATH <路径> -> <模块|ALL|none> (<理由>)。探针头的路径写 probe:<名> 或 probe:*。
function Format-D12PathItem($Info) {
  $what = if ($Info.All) { 'ALL' }
    elseif ($Info.ProbeAll) { 'probe:*' }
    elseif ($Info.Probe) { "probe:$($Info.Probe)" }
    elseif (@($Info.Modules).Count) { (@($Info.Modules) -join ',') }
    else { 'none' }
  return ('PATH {0} -> {1} ({2})' -f $Info.Path, $what, $Info.Reason)
}

# 探针输出的结论：最后一行 RESULT（行首没有时找拼在别的输出后面的，标准错误与标准输出可能混在一行），
# FAIL 与 SKIP 的 TEST 名。没有 RESULT 时 Line 为空串。
function Get-ProbeResult([string[]]$Lines) {
  $res = ''
  foreach ($l in $Lines) { if ($l -match '^RESULT ') { $res = $l } }
  if (-not $res) {
    foreach ($l in $Lines) { $m = [regex]::Match($l, 'RESULT pass=\d+ fail=\d+.*$'); if ($m.Success) { $res = $m.Value } }
  }
  $pass = -1; $fail = -1; $exit = -1
  $m = [regex]::Match($res, 'RESULT pass=(\d+) fail=(\d+)(?: \S+)* exit=(-?\d+)')
  if ($m.Success) { $pass = [int]$m.Groups[1].Value; $fail = [int]$m.Groups[2].Value; $exit = [int]$m.Groups[3].Value }
  $fails = @(); $skips = @()
  foreach ($l in $Lines) {
    if ($l -match '^TEST\s+(\S+)\s+FAIL\b') { $fails += $Matches[1] }
    elseif ($l -match '^TEST\s+(\S+)\s+SKIP\b') { $skips += $Matches[1] }
  }
  [pscustomobject]@{ Line = $res; Pass = $pass; Fail = $fail; Exit = $exit; Fails = $fails; Skips = $skips }
}

# 探针一次调用的判定：pass 大于 0、fail=0、exit=0 为通过；pass=0 fail=0 不算通过。Strict 时 SKIP 判失败
# （d12-regress.ps1 不用，留给与 vid-regress.ps1 同样的调用写法）。
function Get-ProbeVerdict([string[]]$Lines, [bool]$Strict = $false, [string]$AllowSkip = '') {
  $r = Get-ProbeResult $Lines
  if (-not $r.Line) { return [pscustomobject]@{ Ok = $false; Note = 'no RESULT line' } }
  $note = "last RESULT: $($r.Line)"
  if ($r.Pass -lt 0) { return [pscustomobject]@{ Ok = $false; Note = "$note; want RESULT pass=<n> fail=<n> exit=<n>" } }
  if ($r.Fails.Count) { $note += "; FAIL: $(@($r.Fails | Select-Object -First 3) -join ', ')$(if ($r.Fails.Count -gt 3) { " (+$($r.Fails.Count - 3) more)" })" }
  $ok = ($r.Pass -gt 0) -and ($r.Fail -eq 0) -and ($r.Exit -eq 0)
  if ($r.Pass -eq 0 -and $r.Fail -eq 0) { $note += '; nothing was run (pass=0 fail=0)' }
  elseif (-not $ok) { $note += '; want pass>0 fail=0 exit=0' }
  if ($r.Skips.Count) {
    $bad = @($r.Skips | Where-Object { -not $AllowSkip -or $_ -notmatch $AllowSkip })
    $note += "; SKIP: $($r.Skips -join ', ')"
    if ($Strict -and $bad.Count) { $ok = $false; $note += "; SKIP not allowed: $($bad -join ', ')" }
  }
  [pscustomobject]@{ Ok = [bool]$ok; Note = $note }
}

# off 组的判定（缺省关时不影响其他接口）：本 GPU 一行建设备失败、WARP 一行建设备成功、本进程的用户态日志
# 有 d3d12 off。本 GPU 按 LUID 认：D12P-DXCORE attr=d3d12_graphics 里不是软件适配器的那一个 LUID。
# 不按名称、厂商与设备号或 DXGI 序号 0 认：DXGI 0 号是与本 GPU 同名同 ID 的虚拟显示器，在它前面。
# Probe 是 -caps 的输出行，Log 是本进程的用户态日志行（取不到时给空数组）。
function Get-OffVerdict([string[]]$Probe, [string[]]$Log) {
  $bad = @(); $parts = @()
  $adapters = [Collections.Generic.List[object]]::new()
  foreach ($l in @($Probe)) {
    $m = [regex]::Match($l, 'D12P-ADAPTER\s+a(?<idx>\d+)\s+luid=(?<luid>\S+).*?software=(?<sw>[01])')
    if ($m.Success) {
      $adapters.Add([pscustomobject]@{ Index = [int]$m.Groups['idx'].Value; Luid = $m.Groups['luid'].Value; Software = ($m.Groups['sw'].Value -eq '1') })
    }
  }
  $coreLuids = [Collections.Generic.List[string]]::new()
  foreach ($l in @($Probe)) {
    $m = [regex]::Match($l, 'D12P-DXCORE\s+attr=d3d12_graphics\b.*?luids=(?<list>\S*)')
    if (-not $m.Success) { continue }
    foreach ($x in ($m.Groups['list'].Value -split ',')) { $t = $x.Trim(); if ($t) { $coreLuids.Add($t) } }
  }
  if (-not $adapters.Count) { $bad += 'the probe printed no D12P-ADAPTER line' }
  if (-not $coreLuids.Count) { $bad += 'the probe printed no D12P-DXCORE attr=d3d12_graphics line with a luid' }
  $creates = @{}
  foreach ($l in @($Probe)) {
    $m = [regex]::Match($l, 'D12P-CREATE\s+a(?<idx>\d+)\b.*?\bhr=0x(?<hr>[0-9A-Fa-f]+)')
    if (-not $m.Success) { continue }
    $i = [int]$m.Groups['idx'].Value
    if (-not $creates.ContainsKey($i)) { $creates[$i] = [Collections.Generic.List[string]]::new() }
    $creates[$i].Add($m.Groups['hr'].Value)
  }
  $gpu = @($adapters | Where-Object { (-not $_.Software) -and ($coreLuids -contains $_.Luid) })
  if ($gpu.Count -ne 1) {
    $bad += ("expected one hardware adapter in the DXCORE list, found {0} of {1} LUID(s)" -f $gpu.Count, $coreLuids.Count)
  } else {
    $g = $gpu[0]
    if (-not $creates.ContainsKey($g.Index)) { $bad += "no D12P-CREATE line for the GPU (a$($g.Index) luid=$($g.Luid))" }
    else {
      $built = @($creates[$g.Index] | Where-Object { $_ -match '^0+$' })
      $total = @($creates[$g.Index]).Count
      $parts += "GPU a$($g.Index) luid=$($g.Luid): $total create line(s): $($built.Count) built, $($total - $built.Count) failed"
      if ($built.Count) { $bad += "the GPU built a device (a$($g.Index) hr=0x$($built[0])); the switch is not off" }
    }
  }
  $soft = @($adapters | Where-Object { $_.Software })
  if (-not $soft.Count) { $bad += 'no software adapter (WARP) in the D12P-ADAPTER lines' }
  else {
    $hit = @($soft | Where-Object { $creates.ContainsKey($_.Index) -and @($creates[$_.Index] | Where-Object { $_ -match '^0+$' }).Count })
    if (-not $hit.Count) { $bad += "WARP built no device ($(($soft | ForEach-Object { "a$($_.Index)" }) -join ', '))" }
    else { $parts += "WARP a$($hit[0].Index): built a device" }
  }
  $off = @($Log | Where-Object { $_ -match 'd3d12 off' })
  if (-not @($Log).Count) { $bad += 'no user-mode log lines (C:\rock5t\tmp\d3d12umd-<pid>.log)' }
  elseif (-not $off.Count) { $bad += 'the user-mode log has no "d3d12 off" line' }
  else { $parts += "log: $($off[0].Trim())" }
  $note = (@($parts) + @($bad) | Where-Object { $_ }) -join '; '
  [pscustomobject]@{ Ok = ($bad.Count -eq 0); Note = $note }
}

# 测试集一步交给 pwsh 的参数（纯函数）。Probe 是本脚本在包里找到的探针：非空时以 -Probe 交给运行器，
# 运行器的 -Adapter auto 就用这一份，不再按它自己的候选次序（正在用的驱动包目录、<Suite>）去找；
# 为空时不加，由运行器自己找，找不到时它的原因行进本步的输出。
function Get-SuiteRunArgs([string]$SuiteScript, [string]$Suite, [string]$Groups, [int]$Jobs, [string]$WorkDir, [string]$Probe) {
  $a = @('-NoProfile', '-File', $SuiteScript, '-PkgDir', $Suite, '-Groups', $Groups, '-Jobs', "$Jobs", '-WorkDir', $WorkDir)
  if ($Probe) { $a += @('-Probe', $Probe) }
  return , $a
}

# 测试集一步的判定：读末行 VKD3D-RUN: done tests=<n> pass=<n> fail=<n> skip=<n> crash=<n> timeout=<n>；
# fail、timeout 都为 0、pass 大于 0，且 crash 的用例名都在 -KnownCrash 名单里（调用处给的是两条上游测试缺陷）为通过。
# 有 VKD3D-RUN: stopped: 一行（例如适配器不符）或没有末行为失败。skip 只写进说明。
function Get-SuiteVerdict([string[]]$Lines, [int]$ExitCode, [string[]]$KnownCrash = @()) {
  $stop = @($Lines | Where-Object { $_ -match '^VKD3D-RUN: stopped: ' } | Select-Object -Last 1)
  if ($stop.Count) { return [pscustomobject]@{ Ok = $false; Note = "exit $ExitCode; $($stop[0].Trim())" } }
  $done = @($Lines | Where-Object { $_ -match '^VKD3D-RUN: done ' } | Select-Object -Last 1)
  if (-not $done.Count) { return [pscustomobject]@{ Ok = $false; Note = "exit $ExitCode; no 'VKD3D-RUN: done' line (did run-vkd3d-tests.ps1 finish?)" } }
  $line = $done[0].Trim()
  $m = [regex]::Match($line, 'tests=(\d+) pass=(\d+) fail=(\d+) skip=(\d+) crash=(\d+) timeout=(\d+)')
  if (-not $m.Success) { return [pscustomobject]@{ Ok = $false; Note = "exit $ExitCode; last line is not in the expected format: $line" } }
  $pass = [int]$m.Groups[2].Value; $fail = [int]$m.Groups[3].Value
  $skip = [int]$m.Groups[4].Value; $crash = [int]$m.Groups[5].Value; $timeout = [int]$m.Groups[6].Value
  $bad = @()
  if ($pass -le 0) { $bad += 'no test passed (want pass>0)' }
  if ($fail -ne 0) { $bad += "fail=$fail (want 0)" }
  # 上游已知的崩溃按名放过：只认 Crash，用例名取每条的 "done <名>: Crash" 行（重跑的同名行只算一次）；
  # 名单外的 crash 照常判失败。count 与取到的名字对不上时也判失败，查不清归属的不放过。
  $crashNames = @(foreach ($l in @($Lines)) {
    $dm = [regex]::Match($l, '^(?:rerun )?done ([^:]+): Crash ')
    if ($dm.Success) { $dm.Groups[1].Value }
  })
  $crashNames = @($crashNames | Select-Object -Unique)
  $crashHit = @($crashNames | Where-Object { $KnownCrash -contains $_ })
  $crashOther = @($crashNames | Where-Object { $KnownCrash -notcontains $_ })
  $crashUnnamed = [Math]::Max(0, $crash - $crashNames.Count)
  if ($crashUnnamed -ne 0 -or $crashOther.Count -ne 0) {
    $others = @($crashOther)
    $bad += "crash=$crash ($($others.Count + $crashUnnamed) not in the known list$(if ($others.Count) { ': ' + ($others -join ', ') }))"
  }
  if ($timeout -ne 0) { $bad += "timeout=$timeout (want 0)" }
  $note = "exit $ExitCode; $line"
  if ($crashHit.Count) { $note += "; known crash: $($crashHit -join ', ')" }
  if ($bad.Count) { $note += "; $($bad -join '; ')" }
  [pscustomobject]@{ Ok = ($bad.Count -eq 0); Note = $note }
}

# 内核日志的 E 行种类：去掉十六进制与十进制数字，同一类错误不因地址或计数不同算成新种类。
function Get-EKinds([string[]]$Lines) {
  $set = [Collections.Generic.HashSet[string]]::new()
  foreach ($l in $Lines) {
    if ($l -match '\] E (.*)$') {
      $m = $Matches[1]
      $m = $m -replace '0x[0-9a-fA-F]+', '0x#'
      $m = $m -replace '\b\d+\b', '#'
      [void]$set.Add($m)
    }
  }
  return @($set | Sort-Object)
}

# 内核日志里的复位与超时恢复行：行格式是 "[   33.999808] W 正文"；复位一类的消息前缀是 tdr:
# （ResetFromTimeout、RestartFromTimeout、ResetEngine）、reset: 与 sched: pre-reset/post-reset。
function Test-KlogResetLine([string]$Line) {
  if (-not $Line) { return $false }
  return [regex]::IsMatch($Line, '\] [DEWI] (?:tdr: (?:ResetFromTimeout|RestartFromTimeout|ResetEngine)|reset: |sched: (?:pre|post)-reset)')
}

# 内核日志行首的时间戳，单位秒：行格式是 "[   33.999808] E 正文"，驱动每写一条日志加一次这个前缀。
# 没有时间戳时返回 -1：一条消息里带换行时后半段没有前缀，栈、寄存器表一类的续行也没有，调用方沿用上一行的时间戳。
function Get-KlogTime([string]$Line) {
  if (-not $Line) { return -1.0 }
  $m = [regex]::Match($Line, '^\[\s*(?<s>\d+)\.(?<f>\d{6})\]')
  if (-not $m.Success) { return -1.0 }
  return ([double]$m.Groups['s'].Value + [double]$m.Groups['f'].Value / 1000000.0)
}

# 去掉时间窗 (From, To]（秒）内的行，返回其余的行。-Fault 时用来剔除 hang 组自己引起的复位行与 E 行：
# 按行首的时间戳定归属，日志在运行期间轮转也不影响；字节区间在轮转后失去意义。From 取这一组开始前日志的
# 最后一个时间戳，与它同一时刻的那一行是组开始之前写的，留下；续行沿用上一行的时间戳。时间戳取不到时保留
# 该行，查不清归属的行不悄悄丢掉。
function Select-KlogOutsideWindow([string[]]$Lines, [double]$From, [double]$To) {
  $keep = [Collections.Generic.List[string]]::new()
  $t = -1.0
  foreach ($l in @($Lines)) {
    $x = Get-KlogTime $l
    if ($x -ge 0) { $t = $x }
    if ($t -gt $From -and $t -le $To) { continue }
    $keep.Add($l)
  }
  return $keep.ToArray()
}

# 内核日志新写的一段从哪里读。驱动按大小轮转：当前文件改名为 <日志>.1，再新建一个文件从 0 写起。
# BeforeLen 是开始前的长度；CurLen 是此刻当前文件的长度（-1 表示文件不在）；OldLen 是此刻 .1 的长度
# （-1 表示不在）。不变短：当前文件从 BeforeLen 起。变短而 .1 不短于 BeforeLen：轮转过，先读 .1 从
# BeforeLen 起，再读当前文件从 0 起。其它情况（.1 不在或更短，即截断或轮转了两次）读不到这一段。
# Parts 每项是 { Old = 是否 .1; From = 起始字节 }。
function Get-KlogReadPlan([long]$BeforeLen, [long]$CurLen, [long]$OldLen) {
  if ($CurLen -lt 0) { return [pscustomobject]@{ Ok = $false; Parts = @(); Note = ''; Reason = 'kernel log not found' } }
  if ($CurLen -ge $BeforeLen) { return [pscustomobject]@{ Ok = $true; Parts = @([pscustomobject]@{ Old = $false; From = $BeforeLen }); Note = "read from offset $BeforeLen"; Reason = '' } }
  if ($OldLen -ge $BeforeLen) {
    return [pscustomobject]@{ Ok = $true; Parts = @([pscustomobject]@{ Old = $true; From = $BeforeLen }, [pscustomobject]@{ Old = $false; From = 0L })
      Note = "rotated: offset $BeforeLen is beyond length $CurLen; read .1 from $BeforeLen, then the log from 0"; Reason = '' }
  }
  $old = if ($OldLen -lt 0) { '.1 not found' } else { ".1 is $OldLen B" }
  [pscustomobject]@{ Ok = $false; Parts = @(); Note = ''; Reason = "log shorter than the offset $BeforeLen (now $CurLen B) and $old`: truncated or rotated twice, the new lines cannot be read" }
}

# 两份探针输出的对照（与上一次回归比）：只比 TEST 行，取"名 状态"的有序表逐项比（D3D12 探针的各组不输出
# CRC/MD5 值，那是视频组的输出）。用例名与状态逐项相同为相同，否则写出前三处不同。
function Compare-ProbeOutput([string[]]$Base, [string[]]$New) {
  $tests = { param($ls) @($ls | Where-Object { $_ -match '^TEST\s+\S+\s+\S+' } | ForEach-Object { $p = -split $_; "$($p[1]) $($p[2])" }) }
  $tb = @(& $tests $Base); $tn = @(& $tests $New)
  if (($tb -join "`n") -ceq ($tn -join "`n")) { return [pscustomobject]@{ Ok = $true; Note = "$($tn.Count) TEST line(s), name and status identical" } }
  $d = @()
  for ($i = 0; $i -lt [math]::Max($tb.Count, $tn.Count) -and $d.Count -lt 3; $i++) {
    $b = if ($i -lt $tb.Count) { $tb[$i] } else { '-' }
    $n = if ($i -lt $tn.Count) { $tn[$i] } else { '-' }
    if ($b -ceq $n) { continue }
    $bn = ($b -split ' ')[0]; $nn = ($n -split ' ')[0]
    $d += if ($bn -eq $nn) { "TEST $nn base $(($b -split ' ')[1]), new $(($n -split ' ')[1])" } else { "TEST #$($i + 1) base [$b], new [$n]" }
  }
  [pscustomobject]@{ Ok = $false; Note = "TEST lines differ (base $($tb.Count), new $($tn.Count)): $($d -join '; ')" }
}

# 汇总的 RESULT 行与退出码：退出码一律是失败组数。停下原因自己也记成一步失败（precheck、aborted），
# 计入失败组数：除它之外没有别的失败组时末行写 STOPPED，还有别的失败组时写 FAIL，停下原因写在
# RESULT 行之前，末行始终是 RESULT。空集为 PASS (nothing selected)、退出码 0（调用方按退出码 0 当作通过）。
function Get-RunVerdict([int]$Fails, [string]$StopReason = '', [bool]$Nothing = $false) {
  if ($StopReason -and $Fails -le 1) {
    return [pscustomobject]@{ Verdict = 'STOPPED'; Lines = @("RESULT: STOPPED ($StopReason)"); Exit = $Fails }
  }
  if ($Fails -gt 0) {
    $l = @()
    if ($StopReason) { $l += "  stopped: $StopReason" }
    $l += "RESULT: FAIL ($Fails failed group(s))"
    return [pscustomobject]@{ Verdict = 'FAIL'; Lines = $l; Exit = $Fails }
  }
  if ($Nothing) { return [pscustomobject]@{ Verdict = 'PASS'; Lines = @('RESULT: PASS (nothing selected)'); Exit = 0 } }
  [pscustomobject]@{ Verdict = 'PASS'; Lines = @('RESULT: PASS (0 failed group(s))'); Exit = 0 }
}

# ---------------------------------------------------------------------------------------------
# 运行部分
# ---------------------------------------------------------------------------------------------
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$clock = [Diagnostics.Stopwatch]::StartNew()
if (-not $LogDir) { $LogDir = Join-Path $GpuRoot "logs\d12-regress-$stamp" }
$KernelLog = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log'
$KlogWaitSec = 15
# 用户态日志与开关文件的路径由驱动与服务端的约定固定，与 GpuRoot 无关。
$UmdLogDir = 'C:\rock5t\tmp'
$SwitchFile = 'C:\rock5t\rk_d3d12_on.txt'
$script:Results = [Collections.Generic.List[object]]::new()
$script:Fails = 0
$script:StepNo = 0
$script:SummaryPath = $null

function Say([string]$s = '') {
  [Console]::Out.WriteLine($s); [Console]::Out.Flush()
  if ($script:SummaryPath) { try { [IO.File]::AppendAllText($script:SummaryPath, $s + "`n", $Utf8) } catch { } }
}
# 一步的登记：$Ok 为 $null → INFO；true/false → PASS/FAIL。Sec 是这一组的耗时。
function Record([string]$Name, $Ok, [string]$Note = '', [double]$Sec = 0) {
  $script:StepNo++
  $v = if ($null -eq $Ok) { 'INFO' } elseif ($Ok) { 'PASS' } else { 'FAIL' }
  if ($Ok -eq $false) { $script:Fails++ }
  $script:Results.Add([pscustomobject]@{ No = $script:StepNo; Name = $Name; Result = $v; Sec = $Sec; Note = $Note })
  Say ("  [{0}] {1} — {2}" -f $v, $Name, $Note)
}
# 工具查找：包目录 → <GpuRoot>\tools\。找不到返回空串，由调用方记原因。
function Resolve-Tool([string]$Relative) {
  foreach ($p in @((Join-Path $Package $Relative), (Join-Path (Join-Path $GpuRoot 'tools') $Relative))) {
    if (Test-Path -LiteralPath $p -PathType Leaf) { return $p }
  }
  return ''
}
# 会话 0 起一个外部程序：逐行打屏并存档，有超时；到时结束整个进程树。EnvVars 只加在这个子进程的环境里，
# EnvRemove 里的变量从这个子进程的环境里删去（off 组要用）。
function Invoke-Exe([string]$Exe, [string[]]$ArgList, [string]$SaveTo, [int]$Limit, [hashtable]$EnvVars = $null, [string[]]$EnvRemove = @()) {
  $psi = [Diagnostics.ProcessStartInfo]::new($Exe)
  foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
  if ($EnvVars) { foreach ($k in $EnvVars.Keys) { $psi.Environment[$k] = [string]$EnvVars[$k] } }
  foreach ($k in @($EnvRemove)) { if ($k) { [void]$psi.Environment.Remove($k) } }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $Utf8
  $psi.StandardErrorEncoding = $Utf8
  $psi.CreateNoWindow = $true
  $out = [Collections.Generic.List[string]]::new()
  $p = [Diagnostics.Process]::Start($psi)
  $pid2 = $p.Id
  $errTask = $p.StandardError.ReadToEndAsync()
  $deadline = [DateTime]::UtcNow.AddSeconds($Limit)
  $timedOut = $false
  $exitedAt = $null
  $pending = $p.StandardOutput.ReadLineAsync()
  while ($true) {
    if ($pending.Wait(500)) {
      $l = $pending.Result
      if ($null -eq $l) { break }
      $out.Add($l); Say "    | $l"
      $pending = $p.StandardOutput.ReadLineAsync()
      continue
    }
    if ($p.HasExited) {
      # 进程退了而管道仍被它的子进程占着：再等 5 s 就不等了。
      if ($null -eq $exitedAt) { $exitedAt = [DateTime]::UtcNow } elseif (([DateTime]::UtcNow - $exitedAt).TotalSeconds -ge 5) { break }
    }
    if ([DateTime]::UtcNow -ge $deadline) { $timedOut = $true; break }
  }
  if ($timedOut) {
    Say "    ! $(Split-Path -Leaf $Exe) $($ArgList -join ' ') still running after $Limit s: terminating it"
    try { $p.Kill($true) } catch { Say "    ! kill failed: $($_.Exception.Message)" }
  }
  [void]$p.WaitForExit(10000)
  $code = if ($p.HasExited) { $p.ExitCode } else { -1 }
  if ($errTask.Wait(1000) -and $errTask.Result) {
    foreach ($l in ($errTask.Result -split "`r?`n")) { if ($l) { $out.Add($l); Say "    ! $l" } }
  }
  if ($SaveTo) { Write-LineFile $SaveTo $out }
  return [pscustomobject]@{ Code = $code; Lines = $out.ToArray(); TimedOut = $timedOut; Pid = $pid2; Err = '' }
}
# 会话 1 计划任务动作 cmd.exe 的参数。退出码用 /v:on 与 !ERRORLEVEL! 延迟展开（%ERRORLEVEL% 在一行里解析时
# 就展开，恒为 0），/d 不运行用户的 AutoRun；整串只包一层外层引号，cmd /c 去掉这一对后原样执行。
# EnvVars 用 set 在同一个 cmd 里先设好，再起程序（计划任务不继承本进程的环境）。
function Get-Session1CmdArgs([string]$Exe, [string]$ExeArgs, [string]$Out, [hashtable]$EnvVars = $null) {
  $prefix = ''
  if ($EnvVars) { foreach ($k in @($EnvVars.Keys | Sort-Object)) { $prefix += "set $k=$($EnvVars[$k])& " } }
  $inner = "$prefix`"$Exe`" $ExeArgs > `"$Out`" 2>&1 & echo D12REG_EXIT_!ERRORLEVEL! >> `"$Out`""
  return "/d /v:on /c `"$inner`""
}
# >>> session1-principal
# 会话 1 一次性计划任务的 principal：交互登录的控制台用户，缺省以最高权限运行（RunLevel Highest）。
# 不写 RunLevel 时任务以最低权限的用户账户（LUA）运行 [网页: https://learn.microsoft.com/powershell/module/scheduledtasks/new-scheduledtaskprincipal?view=windowsserver2025-ps]：
# 子进程不带 Administrators 组，读写不了只许 SYSTEM 与 Administrators 访问的位置，例如内核日志目录 C:\rock5t\gpu\logs
# （开发板实测：capture-check.ps1 的子进程读日志时 Access ... is denied）与 gpudiag 的管理员级 Escape（返回 0xC0000022）。
# 缺省与会话 1 常驻代理（tools\board\lc\lc-agent-run.ps1 的 ensure）同为 Highest：同一份脚本经代理或经计划任务进会话 1，
# 权限相同。给 -Limited 时必须给 -Reason，写明为何要受限令牌，例如第三方应用要按控制台用户平常的样子不提升运行。
function New-Session1Principal {
    param([Parameter(Mandatory)][string]$UserId, [switch]$Limited, [string]$Reason = '')
    if ($Limited -and -not $Reason.Trim()) {
        throw 'New-Session1Principal -Limited needs -Reason: say why the session 1 child must not get the admin token'
    }
    $level = if ($Limited) { 'Limited' } else { 'Highest' }
    return New-ScheduledTaskPrincipal -UserId $UserId -LogonType Interactive -RunLevel $level
}
# <<< session1-principal
# 会话 1 运行一次：一次性交互计划任务（控制台用户、不存密码），输出与 D12REG_EXIT_<n> 写进 SaveTo。
# 输出目录在 C:\rock5t\ 下：运行本脚本的账号的 %TEMP% 控制台用户读不进（cmd 只写一行 Access is denied）。
# 令牌取最高权限（New-Session1Principal 的缺省）：SaveTo 缺省在 <GpuRoot>\logs\d12-regress-<时刻>\ 下，会话 0 建的这个
# 目录继承日志目录只许 SYSTEM 与 Administrators 写的权限，受限令牌的 cmd 重定向写不进去。
function Invoke-Session1([string]$Exe, [string[]]$ArgList, [string]$SaveTo, [int]$Limit, [string]$User, [hashtable]$EnvVars = $null) {
  $task = "rock5t-d12-regress-$stamp-$script:StepNo"
  $registered = $false; $err = ''; $timedOut = $false; $lines = @(); $code = -1
  try {
    $action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument (Get-Session1CmdArgs $Exe ($ArgList -join ' ') $SaveTo $EnvVars) -WorkingDirectory (Split-Path $Exe -Parent)
    $principal = New-Session1Principal -UserId $User
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds $Limit)
    Register-ScheduledTask -TaskName $task -Action $action -Principal $principal -Settings $settings -ErrorAction Stop | Out-Null
    $registered = $true
    Start-ScheduledTask -TaskName $task
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $st = (Get-ScheduledTask -TaskName $task).State
    while ($st -ne 'Running' -and $sw.Elapsed.TotalSeconds -lt 10) { Start-Sleep -Milliseconds 200; $st = (Get-ScheduledTask -TaskName $task).State }
    while ($st -eq 'Running' -and $sw.Elapsed.TotalSeconds -lt $Limit) { Start-Sleep -Milliseconds 500; $st = (Get-ScheduledTask -TaskName $task).State }
    if ($st -eq 'Running') {
      $timedOut = $true
      # 结束计划任务只结束 cmd：同一路径的探针进程另外结束。
      Get-Process -ErrorAction SilentlyContinue | Where-Object { try { $_.Path -eq $Exe } catch { $false } } | ForEach-Object { try { $_.Kill($true) } catch { } }
    }
    for ($i = 0; $i -lt 6 -and -not (Test-Path -LiteralPath $SaveTo); $i++) { Start-Sleep -Milliseconds 500 }
    if (Test-Path -LiteralPath $SaveTo) { $lines = @(Get-Content -LiteralPath $SaveTo) }
    foreach ($l in $lines) { Say "    | $l"; if ($l -match '^D12REG_EXIT_(-?\d+)') { $code = [int]$Matches[1] } }
    if (-not $lines.Count) {
      $last = try { '0x{0:X8}' -f [uint32](Get-ScheduledTaskInfo -TaskName $task).LastTaskResult } catch { 'unknown' }
      $err = "no output file $SaveTo (task last result $last; can the console user $User write there?)"
    }
  } catch {
    $err = "scheduled task for $User failed: $($_.Exception.Message)"
  } finally {
    if ($registered) {
      try { Stop-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue } catch { }
      try { Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction Stop } catch { $err += "; unregister failed: $($_.Exception.Message)" }
    }
  }
  return [pscustomobject]@{ Code = $code; Lines = $lines; TimedOut = $timedOut; Err = $err }
}
# 按行写一个无 BOM 的 UTF-8 文件。$Lines 可以是 $null、空数组、单个字符串或字符串列表：@( … ) 把这几种都变成数组，
# $null 与空列表写出 0 字节的文件。$null 先判掉：@($null) 是含一个空元素的数组，会写出一个空行。
function Write-LineFile([string]$Path, $Lines) {
  [IO.File]::WriteAllLines($Path, [string[]]@(if ($null -ne $Lines) { $Lines }), $Utf8)
}
# 文件长度（字节），不在为 -1。驱动正在写的文件按共享读写打开。
function Get-FileLength([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return -1L }
  $fs = [IO.FileStream]::new($Path, 'Open', 'Read', 'ReadWrite')
  try { return [long]$fs.Length } finally { $fs.Dispose() }
}
# 日志末尾最后一个时间戳（秒），取不到为 -1。给 -Fault 的 hang 组定起止时间：组的开始与结束各取一次。
# 只读最后 64 KiB 并从后往前找：末尾那半行还没写完，没有时间戳，取上一行的。Bytes 是文件此刻的长度。
function Get-KlogLastTime([string]$Path, [long]$Bytes) {
  $size = [int][Math]::Min([long]65536, $Bytes)
  if ($size -le 0 -or -not (Test-Path -LiteralPath $Path -PathType Leaf)) { return -1.0 }
  $text = ''
  $fs = [IO.FileStream]::new($Path, 'Open', 'Read', 'ReadWrite')
  try {
    if ($fs.Length -lt $Bytes) { return -1.0 }
    [void]$fs.Seek($Bytes - $size, 'Begin')
    $buf = [byte[]]::new($size)
    $read = $fs.Read($buf, 0, $size)
    $text = [Text.Encoding]::ASCII.GetString($buf, 0, $read)
  } finally { $fs.Dispose() }
  $lines = @($text -split "`r?`n")
  for ($i = $lines.Count - 1; $i -ge 0; $i--) {
    $t = Get-KlogTime $lines[$i]
    if ($t -ge 0) { return $t }
  }
  return -1.0
}
# 读 [From, To) 这一段字节并切成行。末尾不是整行时丢掉最后一段：写的一方按块落盘，末尾可能是半行。
function Read-LogBetween([string]$Path, [long]$From, [long]$To) {
  if ($To -le $From) { return @() }
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return @() }
  $text = ''
  $fs = [IO.FileStream]::new($Path, 'Open', 'Read', 'ReadWrite')
  try {
    if ($fs.Length -le $From) { return @() }
    $len = [int][Math]::Min([long]($To - $From), [long]($fs.Length - $From))
    [void]$fs.Seek($From, 'Begin')
    $buf = [byte[]]::new($len)
    $read = $fs.Read($buf, 0, $len)
    $text = [Text.Encoding]::ASCII.GetString($buf, 0, $read)
  } finally { $fs.Dispose() }
  if ($text.Length -and -not $text.EndsWith("`n")) {
    $cut = $text.LastIndexOf("`n")
    if ($cut -lt 0) { return @() }
    $text = $text.Substring(0, $cut + 1)
  }
  return @($text -split "`r?`n" | Where-Object { $_ -ne '' })
}
# 从 From 字节读到文件末尾，只取整行。End 是最后一个整行之后的字节偏移（日志是 ASCII，字符数即字节数），
# 下一次从这里接着读不会切开一行。
function Read-LogFrom([string]$Path, [long]$From) {
  $fs = [IO.FileStream]::new($Path, 'Open', 'Read', 'ReadWrite')
  try { [void]$fs.Seek($From, 'Begin'); $txt = [IO.StreamReader]::new($fs, [Text.Encoding]::ASCII).ReadToEnd() } finally { $fs.Dispose() }
  if ($txt.Length -and -not $txt.EndsWith("`n")) { $txt = $txt.Substring(0, $txt.LastIndexOf("`n") + 1) }
  [pscustomobject]@{ Lines = @($txt -split "`r?`n" | Where-Object { $_ -ne '' }); End = $From + $txt.Length }
}
# 运行前的快照：整行结束处的长度与整份文件里的 E 行种类（整份只在这里读一次）。
function Get-KernelSnapshot {
  if ((Get-FileLength $KernelLog) -lt 0) { return $null }
  $r = Read-LogFrom $KernelLog 0
  [pscustomobject]@{ Length = $r.End; Kinds = @(Get-EKinds $r.Lines) }
}
function Show-Summary([string]$StopReason, [double]$Total, [bool]$Nothing) {
  Say ''
  Say ('  {0,3}  {1,-32} {2,-5} {3,7}  {4}' -f '#', 'group', 'res', 'sec', 'notes')
  foreach ($x in $script:Results) { Say ('  {0,3}  {1,-32} {2,-5} {3,7:N1}  {4}' -f $x.No, $x.Name, $x.Result, $x.Sec, $x.Note) }
  Say ('  total {0:N1} s' -f $Total)
  $v = Get-RunVerdict $script:Fails $StopReason $Nothing
  foreach ($l in $v.Lines) { Say $l }
  exit $v.Exit
}

# 表：组表与文件表在脚本同目录，跟着脚本一起拷到板上。
$GroupsPath = Join-Path $PSScriptRoot 'd12-regress-groups.psd1'
$FilesPath = Join-Path $PSScriptRoot 'd12-regress-files.psd1'
foreach ($p in @($GroupsPath, $FilesPath)) {
  if (-not (Test-Path -LiteralPath $p -PathType Leaf)) {
    Say "missing table: $p"
    exit 1
  }
}
$gt = Import-PowerShellDataFile -LiteralPath $GroupsPath
$ft = Import-PowerShellDataFile -LiteralPath $FilesPath
$tables = @{ Probe = $gt.Probe; Suite = $gt.Suite; PathAll = $gt.PathAll; Files = $ft.Files }

$probeRoot = Resolve-Tool 'd3d12probe.exe'
$probeX64 = Resolve-Tool 'probe-x64\d3d12probe.exe'
$probeX86 = Resolve-Tool 'probe-x86\d3d12probe.exe'
$archAvailable = [bool]($probeX64 -and $probeX86)

$paths = [Collections.Generic.List[string]]::new()
foreach ($p in @($Changed)) { foreach ($x in ($p -split ',')) { $t = $x.Trim(); if ($t) { $paths.Add($t) } } }
if ($ChangedFile) {
  if (-not (Test-Path -LiteralPath $ChangedFile -PathType Leaf)) { Say "changed-paths file not found: $ChangedFile"; exit 1 }
  foreach ($raw in [IO.File]::ReadAllLines($ChangedFile, $Utf8)) {
    $t = $raw.Trim()
    if ($t) { $paths.Add($t) }
  }
}
$groupNames = @(foreach ($g in @($Groups)) { foreach ($x in ($g -split ',')) { $t = $x.Trim(); if ($t) { $t } } })

$regPlan = Get-D12RegressPlan -Tables $tables -Modules (Get-D12ModuleList $Modules) -Changed $paths.ToArray() `
  -Groups $groupNames -All $All.IsPresent -Suite ([bool]$Suite) -Session1 $Session1.IsPresent -Fault $Fault.IsPresent `
  -ArchAvailable $archAvailable
if (@($regPlan.Unknown).Count) {
  Say ("unknown group(s): {0}" -f (@($regPlan.Unknown) -join ', '))
  exit 1
}
$nothing = [bool](@($regPlan.SelectedProbes).Count -eq 0 -and @($regPlan.SelectedSuite).Count -eq 0)

if ($Plan) {
  Say 'D3D12 regression (plan only)'
  foreach ($it in $regPlan.Items) {
    if ($it.Selected -or $it.Reason -like 'skipped:*') { Say (Format-PlanItem $it) }
  }
  foreach ($pi in $regPlan.Paths) { Say (Format-D12PathItem $pi) }
  $v = Get-RunVerdict 0 '' $nothing
  foreach ($l in $v.Lines) { Say $l }
  exit $v.Exit
}

if ($DryRun) {
  Say 'D3D12 regression (dry run)'
  Say "  package: $Package"
  Say "  gpu root: $GpuRoot"
  Say "  log dir: $LogDir"
  Say "  kernel log: $KernelLog"
  Say "  probes: d3d12probe.exe=$(if ($probeRoot) { $probeRoot } else { 'not found' }), probe-x64=$(if ($probeX64) { $probeX64 } else { 'not found' }), probe-x86=$(if ($probeX86) { $probeX86 } else { 'not found' })"
  Say "  suite: $(if ($Suite) { $Suite } else { '(no -Suite)' })"
  Say ''
  Say '=== plan'
  foreach ($it in $regPlan.Items) {
    if (-not ($it.Selected -or $it.Reason -like 'skipped:*')) { continue }
    $envText = if ($it.Kind -eq 'suite') { '' } elseif ($it.Name -eq 'off') { 'env: RK_D3D12 removed' } else { 'env: RK_D3D12=1 RK_D3D12_LEVEL=11_0' }
    $ses = if ($it.Kind -eq 'suite') { 'run-vkd3d-tests.ps1' } elseif ($it.Needs -eq 'session1') { 'session 1 (scheduled task)' } else { 'session 0' }
    Say (Format-PlanItem $it)
    if ($it.Selected) { Say ("  {0}  {1}  timeout {2} s" -f $ses, $envText, $TimeoutSec) }
  }
  foreach ($pi in $regPlan.Paths) { Say (Format-D12PathItem $pi) }
  Say ''
  Say '=== steps'
  Say "  klog       after the groups: wait $KlogWaitSec s for the flush, then new E line kinds and reset lines"
  if ($Baseline) { Say "  baseline   compare TEST lines with $Baseline" }
  Say 'RESULT: DRYRUN (nothing was run, nothing was written)'
  exit 0
}

# 意外的异常（程序起不来、日志读写出错）也要有汇总与末行 RESULT：记一步 FAIL 并写异常与位置，再汇总退出。
trap {
  Record 'aborted' $false "$($_.Exception.Message) at $($_.InvocationInfo.PositionMessage -replace '\s*\r?\n\s*', ' ')"
  Say "  stack: $($_.ScriptStackTrace -replace '\s*\r?\n\s*', ' ')"
  Show-Summary 'aborted by an unexpected error' $clock.Elapsed.TotalSeconds $false
}
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$script:SummaryPath = Join-Path $LogDir 'd12-regress.txt'
Say 'D3D12 regression'
Say "  package: $Package"
Say "  gpu root: $GpuRoot"
Say "  log dir: $LogDir"
Say "  kernel log: $KernelLog"

# 前置：要跑的探针在、测试集脚本在。缺了无法得到有意义的结果，记一行并停下。
$pre = @()
if (@($regPlan.SelectedProbes).Count -and -not $probeRoot) { $pre += "d3d12probe.exe not found in $Package or $GpuRoot\tools" }
if (@($regPlan.SelectedProbes) -contains 'arch' -and -not $archAvailable) { $pre += 'the arch group needs probe-x64\d3d12probe.exe and probe-x86\d3d12probe.exe' }
$suiteScript = if ($Suite) { Join-Path $Suite 'run-vkd3d-tests.ps1' } else { '' }
if (@($regPlan.SelectedSuite).Count) {
  foreach ($f in @('d3d12.exe', 'vkd3d-tests.txt', 'vkd3d-groups.csv', 'run-vkd3d-tests.ps1')) {
    if (-not (Test-Path -LiteralPath (Join-Path $Suite $f) -PathType Leaf)) { $pre += "not found: $(Join-Path $Suite $f)" }
  }
}
if ($pre.Count) {
  Record 'precheck' $false ($pre -join '; ')
  Show-Summary ($pre -join '; ') $clock.Elapsed.TotalSeconds $false
}
Record 'precheck' $null ("probes: d3d12probe=$(if ($probeRoot) { $probeRoot } else { 'missing' }), probe-x64=$(if ($probeX64) { $probeX64 } else { 'missing' }), probe-x86=$(if ($probeX86) { $probeX86 } else { 'missing' }); suite: $(if ($Suite) { $Suite } else { '(no -Suite)' })")

# 空集：不运行任何程序，也不读内核日志（否则"没选到组"会被日志一条记成失败）。
if ($nothing) {
  Record 'select' $null 'no group selected: nothing was run'
  Show-Summary '' $clock.Elapsed.TotalSeconds $true
}

$kBefore = Get-KernelSnapshot
$pwshExe = [Environment]::ProcessPath
$consoleUser = $null
$hangFromTime = -1.0; $hangToTime = -1.0; $hangRan = $false

foreach ($it in $regPlan.Items) {
  if (-not $it.Selected -or $it.Kind -ne 'probe') { continue }
  $name = $it.Name
  Say ''
  Say "=== $name"
  $t0 = $clock.Elapsed.TotalSeconds
  $save = Join-Path $LogDir "$name.txt"
  # off 组先确认开关文件不在：在时这一组无从判定，记 INFO 并写出路径，不删文件。
  if ($name -eq 'off' -and (Test-Path -LiteralPath $SwitchFile)) {
    Record $name $null "skipped: switch file present: $SwitchFile"
    continue
  }
  if (-not $probeRoot) { Record $name $false "program not found: d3d12probe.exe (looked in $Package and $GpuRoot\tools)"; continue }
  if ($it.Needs -eq 'session1' -and -not $consoleUser) {
    try { $consoleUser = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10 -ErrorAction Stop).UserName } catch { }
    if (-not $consoleUser) { Record $name $null 'skipped: no console user (Win32_ComputerSystem.UserName is empty): session 1 cannot be used'; continue }
  }
  # 一次运行的列表：一个 Args 元素一次；arch 对两份探针各跑一遍。表里的一个元素是"一次运行的参数"，
  # 可以是带空格的写法（-devloop 50），这里按空格拆成各自的参数。
  $runs = [Collections.Generic.List[object]]::new()
  $exes = if ($name -eq 'arch') { @($probeX64, $probeX86) } else { @($probeRoot) }
  foreach ($e in $exes) {
    foreach ($a in @($it.Args)) {
      $runs.Add([pscustomobject]@{ Exe = $e; Args = @(($a -split '\s+') | Where-Object { $_ }) })
    }
  }
  $env1 = $(if ($name -eq 'off') { $null } else { @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' } })
  $lines = [Collections.Generic.List[string]]::new()
  $ok = $true
  $notes = [Collections.Generic.List[string]]::new()
  if ($name -eq 'hang') {
    # 这一组的开始时间戳；结束时再记一次，两者之间写进日志的行归这一组。
    $hangRan = $true
    $hangFromTime = Get-KlogLastTime $KernelLog (Get-FileLength $KernelLog)
  }
  foreach ($run in $runs) {
    $limit = $TimeoutSec
    $r = if ($it.Needs -eq 'session1') { Invoke-Session1 $run.Exe $run.Args $save $limit $consoleUser $env1 }
      elseif ($name -eq 'off') { Invoke-Exe $run.Exe $run.Args $save $limit $null @('RK_D3D12') }
      else { Invoke-Exe $run.Exe $run.Args $save $limit $env1 }
    foreach ($l in @($r.Lines)) { $lines.Add($l) }
    if ($r.TimedOut) {
      $ok = $false
      $notes.Add("hung: killed after $limit s ($(Split-Path -Leaf $run.Exe) $($run.Args -join ' '))")
      continue
    }
    if ($r.Err -and -not @($r.Lines).Count) { $ok = $false; $notes.Add("session 1 run produced no output: $($r.Err)"); continue }
    $v = if ($name -eq 'off') {
      $umd = Join-Path $UmdLogDir ("d3d12umd-{0}.log" -f $r.Pid)
      $umdLines = $(if (Test-Path -LiteralPath $umd -PathType Leaf) { @(Get-Content -LiteralPath $umd) } else { @() })
      Get-OffVerdict @($r.Lines) $umdLines
    } else { Get-ProbeVerdict @($r.Lines) }
    # arch 对两份探针共运行六次：说明里带程序与参数。其余组一次运行，说明就是探针的 RESULT 行。
    $notes.Add($(if (@($runs).Count -gt 1) { "$(Split-Path -Leaf $run.Exe) $($run.Args -join ' '): $($v.Note)" } else { $v.Note }))
    if (-not $v.Ok) { $ok = $false }
  }
  if ($name -eq 'hang') { $hangToTime = Get-KlogLastTime $KernelLog (Get-FileLength $KernelLog) }
  # 一组的所有运行的输出写进同一个文件，-Baseline 逐份对照的就是它。
  Write-LineFile $save @($lines)
  Record $name $ok ($notes -join '; ') ($clock.Elapsed.TotalSeconds - $t0)
}

# 测试集一步：一组进程按 -Groups 跑选出的组。上限是 -TimeoutSec 乘以组数：一条用例自身的超时由
# run-vkd3d-tests.ps1 的缺省 120 秒与它自己的并行数管，这一步只是外层的保险。
if ($Suite -and -not @($regPlan.SelectedSuite).Count) {
  Say ''
  Say '=== suite'
  Record 'suite' $null 'no suite group selected by the modules'
}
if (@($regPlan.SelectedSuite).Count) {
  $name = 'suite'
  Say ''
  Say "=== $name"
  $t0 = $clock.Elapsed.TotalSeconds
  $save = Join-Path $LogDir 'suite.txt'
  $suiteGroups = @($regPlan.SelectedSuite) -join ','
  $limit = $TimeoutSec * @($regPlan.SelectedSuite).Count
  $r = Invoke-Exe $pwshExe (Get-SuiteRunArgs $suiteScript $Suite $suiteGroups $SuiteJobs (Join-Path $LogDir 'vkd3d') $probeRoot) $save $limit
  if ($r.TimedOut) {
    Record $name $false "hung: killed after $limit s (run-vkd3d-tests.ps1 -Groups $suiteGroups)" ($clock.Elapsed.TotalSeconds - $t0)
  } else {
    # 上游 vkd3d-proton 测试缺陷、按名放过的两条 crash（与 tools\vkd3d\expect.txt 里的同名条目对应）：
    # ID3D12Device15 不支持时 skip() 之后漏 return，后面的代码在空设备上跑，WARP 参照上同样崩（tests/d3d12_query.c）。
    $knownCrash = @('test_query_heap_cpu_resolve_timestamp', 'test_query_heap_cpu_resolve_occlusion')
    $v = Get-SuiteVerdict @($r.Lines) $r.Code $knownCrash
    Record $name $v.Ok $v.Note ($clock.Elapsed.TotalSeconds - $t0)
  }
}

# 内核日志：等 15 s 让落盘，只读开始之后新写的一段。新出现的 E 行种类与复位行各记一行。
Say ''
Say '=== klog'
$t0 = $clock.Elapsed.TotalSeconds
Start-Sleep -Seconds $KlogWaitSec
$bLen = if ($kBefore) { $kBefore.Length } else { 0L }
$bKinds = @(if ($kBefore) { $kBefore.Kinds })
$curLen = Get-FileLength $KernelLog
$kp = Get-KlogReadPlan $bLen $curLen (Get-FileLength "$KernelLog.1")
if (-not $kp.Ok) {
  Write-LineFile (Join-Path $LogDir 'e-kinds.txt') @()
  $ok = if ($kp.Reason -eq 'kernel log not found') { $false } else { $null }
  Record 'klog' $ok "$($kp.Reason): $KernelLog; E kinds and reset lines not checked" ($clock.Elapsed.TotalSeconds - $t0)
} else {
  $parts = @($kp.Parts)
  $note = $kp.Note
  $seg = @(foreach ($pt in $parts) { Read-LogBetween $(if ($pt.Old) { "$KernelLog.1" } else { $KernelLog }) $pt.From $(if ($pt.Old) { (Get-FileLength "$KernelLog.1") } else { $curLen }) })
  if ($Fault -and $hangRan) {
    # -Fault 时 hang 组自己那一段时间里写出的行（整卡复位是它要的效果）不计：按行首时间戳定归属，
    # 日志在运行期间轮转也照样剔得掉。时间戳取不到时说明这一段的归属查不清，照常判定。
    if ($hangFromTime -ge 0 -and $hangToTime -ge $hangFromTime) {
      $kept = @(Select-KlogOutsideWindow $seg $hangFromTime $hangToTime)
      # 时间窗写成 "起..止 s"：直接写在字符串里会被当成 PowerShell 的区间运算符。
      $window = '{0}..{1} s' -f $hangFromTime, $hangToTime
      $note += "; the hang group's own segment ($window, $($seg.Count - $kept.Count) line(s)) is not counted"
      $seg = $kept
    } else {
      $note += "; the hang group's time window could not be read (no timestamp at the tail of $KernelLog): its E lines and reset lines count"
    }
  }
  $kinds = @(Get-EKinds $seg)
  Write-LineFile (Join-Path $LogDir 'e-kinds.txt') $kinds
  $new = @($kinds | Where-Object { $bKinds -notcontains $_ })
  $note0 = "$note; $($seg.Count) new line(s); E kinds before $($bKinds.Count), in the new lines $($kinds.Count)$(if ($new.Count) { "; new: $($new -join ' | ')" })"
  Record 'klog' ($new.Count -eq 0) $note0
  $resets = @($seg | Where-Object { Test-KlogResetLine $_ })
  Record 'klog reset' ($resets.Count -eq 0) ("$($resets.Count) reset/timeout line(s) in the new segment$(if ($resets.Count) { ': ' + (($resets | Select-Object -First 3 | ForEach-Object { $_.Trim() }) -join ' | ') })")
}

# 与上一次回归对照：两边都有的输出逐份比 TEST 行，一边有的记 INFO。
if ($Baseline) {
  Say ''
  Say '=== baseline'
  if (-not (Test-Path -LiteralPath $Baseline -PathType Container)) {
    Record 'baseline' $null "baseline directory not found: $Baseline"
  } else {
    foreach ($name in (@($regPlan.SelectedProbes) + @($regPlan.SelectedSuite) + @('suite'))) {
      $f = "$name.txt"
      if ($name -eq 'suite' -and -not @($regPlan.SelectedSuite).Count) { continue }
      $bp = Join-Path $Baseline $f; $np = Join-Path $LogDir $f
      $hb = Test-Path -LiteralPath $bp -PathType Leaf; $hn = Test-Path -LiteralPath $np -PathType Leaf
      if (-not $hb -and -not $hn) { continue }
      if (-not ($hb -and $hn)) {
        Record "baseline $f" $null "only in $(if ($hb) { "the baseline ($bp)" } else { "this run ($np)" }): not compared"
        continue
      }
      $c = Compare-ProbeOutput @(Get-Content -LiteralPath $bp) @(Get-Content -LiteralPath $np)
      Record "baseline $f" $c.Ok $c.Note
    }
  }
}

Show-Summary '' $clock.Elapsed.TotalSeconds $nothing
