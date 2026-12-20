# run-vkd3d-tests.ps1：在开发板上按组运行 vkd3d-proton 的 d3d12.exe 用例：每条用例一个进程，结果追加到 results.csv，可续跑。
# 命令行、环境变量与输出行的格式取自 vkd3d-proton（见 .DESCRIPTION 的"参考"）；并行调度、超时杀进程树、
# 结果表的追加与续跑、重复警告只打第一条、-WhatIf 的写法照 tools/cts/run-deqp-vk.ps1。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  在开发板上按组运行 vkd3d-proton 的 d3d12.exe 用例，结果写 results.csv，可断点续跑。
  单测可以用 -ExeOverride 换成假的测试程序，把整条运行流程跑一遍。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\tests\vkd3d-proton\arm64\run-vkd3d-tests.ps1 -Groups query -Jobs 4

.EXAMPLE
  pwsh -NoProfile -File .\run-vkd3d-tests.ps1 -PkgDir F:\vkd3d\pkg-x64 -Groups query -Warp -Jobs 2

.DESCRIPTION
  1. 适配器的选法。d3d12.exe 的 --adapter 是 DXGI 序号，而开发板上 DXGI 0 号是与本 GPU 同名同 ID 的
     虚拟显示器（IndirectDisplayDevice），两者都能建 D3D12 设备，测到它上面时 Adapter: 行与本 GPU 相同，
     核对查不出来。所以 -Adapter auto（缺省）在排用例之前运行一次 <Probe> -caps（子进程环境 RK_D3D12=1），
     取 D12P-DXCORE attr=d3d12_graphics 一行 luids= 里不是软件适配器的那个 LUID（DXCore 只列有渲染能力的
     适配器，不列虚拟显示器），再在 D12P-ADAPTER a<k> luid=<该 LUID> 一行得到 DXGI 序号 k-1。
     -AdapterLuid 给 LUID 时按它找序号。找不到或找到不止一个时退出码 1，并写出 -caps 的适配器各行。
     -Adapter 给纯数字时直接用作 DXGI 序号：不找探针、不跑 -caps，探针缺失或损坏也不影响。
     开头打印一行 VKD3D-RUN: adapter index=<n> luid=<LUID> via=<auto|luid|index>，给数字时 luid=-；
     -Warp 时为 index=- luid=- via=warp（WARP 不用 --adapter）。
  2. 选用例：读 <PkgDir>\vkd3d-tests.txt 与 <PkgDir>\vkd3d-groups.csv（列 name,group,file）。
     有 -Tests 时只取这些名字，否则有 -Groups 时取这些组，否则全部；不给 -IncludeStress 时去掉名字含
     stress 的用例；dxvk_interop_device 组只在 -Groups 点名时运行（该组用 vkd3d 专有接口）：-Tests 点名
     该组的用例时不运行，退出码 1 并写出用例名与原因。不认识的组名或用例名退出码 1 并写出名字。
  3. 每条用例一个进程：环境 = 当前环境 + VKD3D_TEST_MATCH=<名字>，删去 VKD3D_TEST_FILTER；不给 -Warp 时
     另设 RK_D3D12=1；参数 --feature-level <级>，-Warp 时加 --warp，否则 --adapter <n>。
     程序缺省是 <PkgDir>\d3d12.exe；-ExeOverride 给出的程序代替它，取值为 .ps1 时以
     pwsh -NoProfile -File 启动，其余取值当作可执行文件直接启动。该参数只在单测里用。
     标准输出与标准错误写进 <WorkDir>\logs\<名字>.txt（第二次运行写 <名字>.attempt2.txt，不覆盖第一次）。
  4. 判一条用例（Get-VkdTestResult）：超时 Timeout；没有末行 Crash（原因写退出码的十六进制）；
     失败数大于 0 Fail（原因写第一条 Test failed: 行）；执行数为 0 Skip（原因写第一条 Test skipped: 行）；
     其余 Pass（successful todo 大于 0 时原因写 todo succeeded <n>）。
  5. 适配器核对：每条用例跑完（含重跑）都在它自己的输出里找 Adapter: 行，与 -ExpectAdapter（大小写不敏感）
     不符时停止排新用例，在跑的收尾后退出码 1，停止行写出读到的那一行；-Warp 时期望 1414:008c。
     一条 Adapter: 行都没读到时不中途停止：全部跑完（含重跑）仍一条都没读到时退出码 1，停止行写
     cannot verify the adapter。理由：首条用例超时、重跑才打出这一行时，中途停止会把这一轮误判为停止。
  6. 重叠重跑：一条用例记 Crash、Timeout，或它运行期间的用户态日志出现设备移除行、内核日志出现复位或
     超时恢复行时，与它运行时间有重叠的其它用例在全部跑完后再逐条单独运行一次（-Jobs 视为 1），以第二次
     的结果为准，attempt 列记 2；命中条件的这条用例本身不重跑，保留第一次的结果。理由：开发板只有一块
     GPU，一个进程让 GPU 复位会让同时在跑的进程一起失败。
  7. results.csv 的列：name,group,status,executed,failures,skipped,todo,todo_succeeded,bugs,exit,seconds,
     attempt,reason。续跑给同一个 -WorkDir：已有结果的用例跳过。第一次的行在重跑时搬到
     results-attempt1.csv，results.csv 每个用例只留最终的一行。
  8. 末行 VKD3D-RUN: done tests=<n> pass=<n> fail=<n> skip=<n> crash=<n> timeout=<n> rerun=<n> workdir=<目录>。
     退出码 0 = 跑完（用例失败不算脚本失败）；1 = 脚本或输入出错、适配器不符。
     用 -WhatIf 只打印选出的用例数与参数，不建目录、不跑程序。

  参考：
    tests/test-runner.sh（每条用例一个进程、VKD3D_TEST_MATCH、缺省跳过名字含 stress 的用例、并行）
    tests/d3d12_crosstest.h（--feature-level、--warp、--adapter、--list-tests、Adapter: 行）
    include/private/vkd3d_test.h（VKD3D_TEST_FILTER 与 VKD3D_TEST_MATCH 不能同给、末行与退出码）
    设备移除的用户态日志行与内核日志的复位行见 docs/d3d12/integration/device-removed/reference.md
    与 testing.md；内核日志的格式与轮转见 docs/kmd/diagnostics/kernel-log/reference.md。
#>
# 文档：D12-TEST-SUITE
#Requires -Version 7.0
[CmdletBinding(SupportsShouldProcess = $true, PositionalBinding = $false)]
param(
  # 产物目录，含 d3d12.exe、vkd3d-tests.txt、vkd3d-groups.csv。缺省是脚本所在目录
  [string]$PkgDir,
  # 只在单测里用：用这个程序代替 <PkgDir>\d3d12.exe。取值为 .ps1 时以 pwsh -NoProfile -File 启动，
  # 其余取值当作可执行文件直接启动。给出时不再要求 <PkgDir>\d3d12.exe 存在
  [string]$ExeOverride = '',
  # 组名，逗号分隔或数组；组名见 vkd3d-groups.csv 的 group 列
  [string[]]$Groups = @(),
  # 用例名，逗号分隔或数组；给出时只运行这些用例。dxvk_interop_device 组的用例只用 -Groups 点名运行
  [string[]]$Tests = @(),
  # 并行进程数。缺省 4，与 Vulkan CTS 的运行脚本 run-deqp-vk.ps1 相同；按 CPU 数会让单条用例的超时判不准
  [ValidateRange(1, 64)][int]$Jobs = 4,
  # 单条用例的超时秒数。超时后杀掉进程树，记 Timeout。缺省 120
  [ValidateRange(1, 86400)][int]$TestTimeoutSec = 120,
  # 工作目录，放 results.csv 与 logs\。缺省 <PkgDir>\run-<时间>；续跑时给同一个目录
  [string]$WorkDir,
  # 用 WARP（--warp，子进程不设 RK_D3D12）
  [switch]$Warp,
  # DXGI 适配器序号。缺省 auto：按 -caps 的 DXCore 列表选出本 GPU，见 .DESCRIPTION 第 1 条。
  # 给纯数字时直接用作序号，不找探针、不跑 -caps
  [string]$Adapter = 'auto',
  # 适配器的 LUID，写法同 -caps 的 D12P-ADAPTER 行（<高>:<低>）。给出时按它找 DXGI 序号
  [string]$AdapterLuid = '',
  # d3d12probe.exe 的路径，用于 -Adapter auto 与 -AdapterLuid。缺省依次找正在用的驱动包目录
  # C:\rock5t\drivers\rk3588gpu\<GPU 设备的 DriverVersion>\d3d12probe.exe（探针随包放在包根，安装时不复制到别处）、
  # <PkgDir>\d3d12probe.exe；见 Resolve-Probe 前的说明
  [string]$Probe = '',
  # Adapter: 行要匹配的正则（大小写不敏感）。缺省是本 GPU 的厂商号与设备号（不看设备名）；-Warp 时缺省 1414:008c
  [string]$ExpectAdapter = '',
  # --feature-level 的取值。缺省 11_0（测试程序的缺省）
  [ValidateSet('11_0', '11_1', '12_0', '12_1', '12_2')][string]$FeatureLevel = '11_0',
  # 连名字含 stress 的用例一起运行。缺省跳过：它们耗时数分钟到数十分钟
  [switch]$IncludeStress,
  # 内核日志的路径。缺省 C:\rock5t\gpu\logs\rk3588gpu-kernel.log
  [string]$KernelLog = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
  # 用户态日志的目录，日志名是 d3d12umd-<进程号>.log。缺省 C:\rock5t\tmp
  [string]$UmdLogDir = 'C:\rock5t\tmp'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$ProgressPreference = 'SilentlyContinue'
$utf8 = [Text.UTF8Encoding]::new($false)
$inv = [Globalization.CultureInfo]::InvariantCulture
$script:Header = 'name,group,status,executed,failures,skipped,todo,todo_succeeded,bugs,exit,seconds,attempt,reason'
# 内核日志的落盘线程每秒写一次，环里没落盘的内容到 128 KB 再写一次，因此文件最多落后一秒。
# 一条用例结束时读不到刚写的复位行，所以全部跑完等 15 秒再读（与 vid-regress.ps1 的 KlogWaitSec 相同）。
$script:KlogWaitSec = 15
# 重复的警告只打第一条，末尾给总数；免得几百条用例各写一行把日志刷满。
$script:WarnCounts = @{}
$script:WarnFirst = @{}
# 进度日志。开工时设成 <WorkDir>\run-vkd3d-tests.log，Write-Out 的每一行跟着追加进去。
$script:LogPath = ''
$script:LogFailed = $false

# 子进程不开控制台（CreateNoWindow），窄字符输出按系统 ANSI 代码页编码。不指定时 .NET 按父进程控制台的
# 代码页解码；经 ssh 或 UTF-8 控制台运行时两边对不上，日志里的非 ASCII 字符就丢了。系统代码页取自注册表（只读）。
function Get-ChildEncoding {
  try {
    $acp = [int](Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\Nls\CodePage' -Name ACP).ACP
    if ($acp -gt 0) { return [Text.Encoding]::GetEncoding($acp) }
  } catch {
  }
  return [Text.UTF8Encoding]::new($false)
}
$script:ChildEncoding = Get-ChildEncoding
# -ExeOverride 给的 .ps1 由同一个 pwsh 启动：取当前进程的可执行文件，PATH 里找不到 pwsh 时也能起来。
$script:PwshExe = [Environment]::ProcessPath
if (-not $script:PwshExe) { $script:PwshExe = 'pwsh' }

function Write-Out([string]$Text) {
  [Console]::WriteLine($Text)
  [Console]::Out.Flush()
  if (-not $script:LogPath -or $script:LogFailed) { return }
  # ssh 会话里用 *> 重定向时留不下 [Console]::WriteLine 的行；脚本自己写进文件，板上就有进度可看。
  try {
    [IO.File]::AppendAllText($script:LogPath, $Text + "`r`n", $utf8)
  } catch {
    $script:LogFailed = $true
    [Console]::WriteLine(("warn: cannot append to progress log {0}: {1}" -f $script:LogPath, (Get-RunErrorText $_)))
    [Console]::Out.Flush()
  }
}

# 同一类的警告只打第一条，之后只计数。Key 是类别，不是原文：地址与名字不同的同一种错误算一类。
function Write-WarnOnce([string]$Key, [string]$Text) {
  if ($script:WarnCounts.ContainsKey($Key)) {
    $script:WarnCounts[$Key] = [int]$script:WarnCounts[$Key] + 1
    return
  }
  $script:WarnCounts[$Key] = 1
  $script:WarnFirst[$Key] = $Text
  Write-Out ("warn: {0}" -f $Text)
}

function Show-WarnSummary {
  foreach ($k in @($script:WarnCounts.Keys | Sort-Object)) {
    if ([int]$script:WarnCounts[$k] -gt 1) {
      Write-Out ("warn: {0}: {1} in total (first: {2})" -f $k, $script:WarnCounts[$k], $script:WarnFirst[$k])
    }
  }
}

function ConvertTo-AsciiText([string]$Text) {
  if ($null -eq $Text) { return '' }
  return ($Text -replace '[^\x20-\x7E]', '?')
}

function Get-RunErrorText($Err) {
  return (ConvertTo-AsciiText $Err.Exception.Message)
}

# 沿 InnerException 取最里层的消息：文件被别的进程占用一类的原因在最里层。
function Get-ErrorReason($Err) {
  $e = $Err.Exception
  while ($e.InnerException) { $e = $e.InnerException }
  return (ConvertTo-AsciiText $e.Message)
}

# -Tests 与 -Groups 收数组，也收逗号分隔的一个字符串（调用方按名字拼接时是一个字符串）。
function Split-ArgList([string[]]$Values) {
  $out = [Collections.Generic.List[string]]::new()
  foreach ($v in @($Values)) {
    if ($null -eq $v) { continue }
    foreach ($x in ($v -split ',')) {
      $t = $x.Trim()
      if ($t) { $out.Add($t) }
    }
  }
  return , $out.ToArray()
}

# ---------------------------------------------------------------------------------------------
# 纯函数（单测用点源或 AST 取出逐个核对；不读脚本级变量、不碰文件）
# ---------------------------------------------------------------------------------------------

# 从 -caps 的输出行选 DXGI 适配器序号。
# 返回 Index（-1 表示失败）、Luid（未知时为空串）、Via（auto|luid|index）、Error（空串表示成功）、
# AdapterLines（这次读到的 D12P-ADAPTER 行，失败时由调用方写出来）。
# auto 的依据：DXCore 的 d3d12_graphics 列表只列有渲染能力的适配器，其中 software=1 的是 WARP；
# 剩下的那个 LUID 在 D12P-ADAPTER 行里的 a<k> 换成序号 k-1。不按名称、ID 或序号 0 认：
# 开发板上 DXGI 0 号与 a2 同名同 ID，0 号是虚拟显示器。
function Get-VkdAdapterIndex {
  param([string[]]$Lines, [string]$Adapter = 'auto', [string]$AdapterLuid = '')
  $table = [Collections.Generic.List[object]]::new()
  $adapterLines = [Collections.Generic.List[string]]::new()
  foreach ($l in @($Lines)) {
    if ($null -eq $l) { continue }
    $m = [regex]::Match($l, 'D12P-ADAPTER\s+a(?<idx>\d+)\s+luid=(?<luid>\S+).*?software=(?<sw>[01])')
    if ($m.Success) {
      $table.Add([pscustomobject]@{
          Index = [int]$m.Groups['idx'].Value - 1
          Luid = $m.Groups['luid'].Value
          Software = ($m.Groups['sw'].Value -eq '1')
        })
      $adapterLines.Add($l.TrimEnd())
    }
  }
  $fail = {
    param([string]$Msg)
    [pscustomobject]@{ Index = -1; Luid = ''; Via = ''; Error = $Msg; AdapterLines = $adapterLines.ToArray() }
  }
  if ($table.Count -eq 0) { return (& $fail 'the probe printed no D12P-ADAPTER line') }

  if ($AdapterLuid) {
    $hit = @($table | Where-Object { $_.Luid -eq $AdapterLuid })
    if ($hit.Count -ne 1) { return (& $fail ("no single D12P-ADAPTER line with luid={0}" -f $AdapterLuid)) }
    return [pscustomobject]@{ Index = $hit[0].Index; Luid = $hit[0].Luid; Via = 'luid'; Error = ''; AdapterLines = $adapterLines.ToArray() }
  }
  if ($Adapter -ne 'auto') {
    $n = 0
    if (-not [int]::TryParse($Adapter, [ref]$n) -or $n -lt 0) {
      return (& $fail ("-Adapter takes auto or a DXGI index, got '{0}'" -f $Adapter))
    }
    return [pscustomobject]@{ Index = $n; Luid = ''; Via = 'index'; Error = ''; AdapterLines = $adapterLines.ToArray() }
  }

  $luids = [Collections.Generic.List[string]]::new()
  foreach ($l in @($Lines)) {
    if ($null -eq $l) { continue }
    $m = [regex]::Match($l, 'D12P-DXCORE\s+attr=d3d12_graphics\b.*?luids=(?<list>\S*)')
    if (-not $m.Success) { continue }
    foreach ($x in ($m.Groups['list'].Value -split ',')) {
      $t = $x.Trim()
      if ($t) { $luids.Add($t) }
    }
  }
  if ($luids.Count -eq 0) {
    return (& $fail 'the probe printed no D12P-DXCORE attr=d3d12_graphics line with a luid')
  }
  $cands = @($table | Where-Object { (-not $_.Software) -and ($luids -contains $_.Luid) })
  if ($cands.Count -ne 1) {
    return (& $fail ("expected one hardware adapter in the DXCORE list, found {0} of {1} LUID(s)" -f `
          $cands.Count, $luids.Count))
  }
  return [pscustomobject]@{ Index = $cands[0].Index; Luid = $cands[0].Luid; Via = 'auto'; Error = ''; AdapterLines = $adapterLines.ToArray() }
}

# 判一条用例。输入是标准输出与标准错误的行、退出码、是否超时；返回 Status 与末行里的计数。
# 末行（d3d12_test.h 的 main）不带行首锚点找：标准输出与标准错误混在一行时行首是 stderr 的内容。
# 取最后一处匹配：正常时它也是全文最后一行，后面另跟标准错误时仍然找得到。
# 退出码的十六进制：负数按 32 位补码写成 0xC0000005。
function Get-VkdTestResult {
  param([string[]]$Lines, [int]$ExitCode = 0, [bool]$TimedOut = $false)
  if ($TimedOut) {
    return [pscustomobject]@{
      Status = 'Timeout'; Executed = $null; Failures = $null; Skipped = $null
      Todo = $null; TodoSucceeded = $null; Bugs = $null; Reason = 'timed out'
    }
  }
  $text = (@($Lines) | Where-Object { $null -ne $_ }) -join "`n"
  $ms = [regex]::Matches($text, '(?<name>[^\s:]+): (?<n>\d+) tests executed \((?<f>\d+) failures, (?<ts>\d+) successful todo, (?<sk>\d+) skipped, (?<td>\d+) todo, (?<b>\d+) bugs\)\.')
  $all = @($Lines)
  if ($ms.Count -eq 0) {
    $hex = '0x{0:X8}' -f ([uint32]([int64]$ExitCode -band 0xFFFFFFFFL))
    return [pscustomobject]@{
      Status = 'Crash'; Executed = $null; Failures = $null; Skipped = $null
      Todo = $null; TodoSucceeded = $null; Bugs = $null; Reason = ('exit {0}' -f $hex)
    }
  }
  $m = $ms[$ms.Count - 1]
  $executed = [int]$m.Groups['n'].Value
  $failures = [int]$m.Groups['f'].Value
  $skipped = [int]$m.Groups['sk'].Value
  $todo = [int]$m.Groups['td'].Value
  $todoOk = [int]$m.Groups['ts'].Value
  $bugs = [int]$m.Groups['b'].Value
  $reason = ''
  $status = 'Pass'
  if ($failures -gt 0) {
    $status = 'Fail'
    $line = @($all | Where-Object { $_ -match 'Test failed:' } | Select-Object -First 1)
    if ($line.Count -gt 0) {
      $reason = $line[0].Trim()
      if ($reason.Length -gt 200) { $reason = $reason.Substring(0, 200) }
    }
  } elseif ($executed -eq 0) {
    $status = 'Skip'
    $line = @($all | Where-Object { $_ -match 'Test skipped:' } | Select-Object -First 1)
    if ($line.Count -gt 0) {
      $reason = $line[0].Trim()
      if ($reason.Length -gt 200) { $reason = $reason.Substring(0, 200) }
    }
  } elseif ($todoOk -gt 0) {
    $reason = ('todo succeeded {0}' -f $todoOk)
  }
  return [pscustomobject]@{
    Status = $status; Executed = $executed; Failures = $failures; Skipped = $skipped
    Todo = $todo; TodoSucceeded = $todoOk; Bugs = $bugs; Reason = $reason
  }
}

# 设备移除的用户态日志行：第一次置位、提交入口的第一次丢弃、拆设备的汇总（见 device-removed/reference.md）。
function Test-VkdRemovedLine([string]$Line) {
  if (-not $Line) { return $false }
  return ($Line.Contains('removed: first seen at') -or $Line.Contains('is removed,') -or $Line.Contains('was removed (first at'))
}

# 内核日志里的复位与超时恢复行。行格式是 "[   33.999808] W 正文"；复位一类的消息前缀是
# tdr:（ResetFromTimeout、RestartFromTimeout、ResetEngine）、reset: 与 sched: pre-reset/post-reset。
function Test-KlogResetLine([string]$Line) {
  if (-not $Line) { return $false }
  return [regex]::IsMatch($Line, '\] [DEWI] (?:tdr: (?:ResetFromTimeout|RestartFromTimeout|ResetEngine)|reset: |sched: (?:pre|post)-reset)')
}

# 一个字段写成 CSV。含逗号、引号或换行时加引号，引号写两遍。
function ConvertTo-CsvField([string]$Value) {
  if ($null -eq $Value) { return '' }
  if ($Value -match '[",\r\n]') { return '"' + $Value.Replace('"', '""') + '"' }
  return $Value
}

# 一行 CSV 拆成字段，认引号（续跑与重跑搬行时用）。引号里的逗号与换行不分隔字段。
function ConvertFrom-CsvLine([string]$Line) {
  $fields = [Collections.Generic.List[string]]::new()
  $sb = [Text.StringBuilder]::new()
  $inQuote = $false
  for ($i = 0; $i -lt $Line.Length; $i++) {
    $c = $Line[$i]
    if ($inQuote) {
      if ($c -eq '"') {
        if (($i + 1) -lt $Line.Length -and $Line[$i + 1] -eq '"') { [void]$sb.Append('"'); $i++ } else { $inQuote = $false }
      } else {
        [void]$sb.Append($c)
      }
    } elseif ($c -eq '"') {
      $inQuote = $true
    } elseif ($c -eq ',') {
      $fields.Add($sb.ToString())
      [void]$sb.Clear()
    } else {
      [void]$sb.Append($c)
    }
  }
  $fields.Add($sb.ToString())
  return , $fields.ToArray()
}

# 选用例。Catalog 的每项是 { Name; Group }，次序即 vkd3d-tests.txt 的次序。
# 返回 Names（选中的用例名，按 Catalog 的次序）、UnknownTests、UnknownGroups（调用方据此报错）。
# stress 的用例缺省不选；dxvk_interop_device 组缺省不选。-Tests 点名该组的用例时照选，由调用方拒绝：
# 该组只在 -Groups 点名时运行。
function Select-VkdTests {
  param([object[]]$Catalog, [string[]]$Tests = @(), [string[]]$Groups = @(), [bool]$IncludeStress = $false)
  $allNames = @($Catalog | ForEach-Object { $_.Name })
  $allGroups = @($Catalog | ForEach-Object { $_.Group } | Sort-Object -Unique)
  $unknownTests = @($Tests | Where-Object { $allNames -notcontains $_ })
  $unknownGroups = @($Groups | Where-Object { $allGroups -notcontains $_ })

  $picked = [Collections.Generic.List[object]]::new()
  if ($Tests.Count -gt 0) {
    foreach ($it in $Catalog) { if ($Tests -contains $it.Name) { $picked.Add($it) } }
  } elseif ($Groups.Count -gt 0) {
    foreach ($it in $Catalog) { if ($Groups -contains $it.Group) { $picked.Add($it) } }
  } else {
    foreach ($it in $Catalog) {
      if ($it.Group -eq 'dxvk_interop_device') { continue }
      $picked.Add($it)
    }
  }
  $out = [Collections.Generic.List[string]]::new()
  foreach ($it in $picked) {
    if ((-not $IncludeStress) -and ($it.Name -match 'stress')) { continue }
    $out.Add($it.Name)
  }
  return [pscustomobject]@{ Names = $out.ToArray(); UnknownTests = $unknownTests; UnknownGroups = $unknownGroups }
}

# ---------------------------------------------------------------------------------------------
# 文件与日志的读写
# ---------------------------------------------------------------------------------------------

# 文件长度（字节），不在为 -1。驱动与测试程序正在写的文件按共享读写打开。
function Get-LogLength([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return -1L }
  $fs = $null
  try {
    $fs = [IO.FileStream]::new($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    return [long]$fs.Length
  } catch {
    return -1L
  } finally {
    if ($fs) { $fs.Dispose() }
  }
}

# 读 [From, To) 这一段字节并切成行。末尾不是整行时丢掉最后一段：写的一方按块落盘，末尾可能是半行。
function Read-LogBetween([string]$Path, [long]$From, [long]$To) {
  if ($To -le $From) { return @() }
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return @() }
  $fs = $null
  $text = ''
  try {
    $fs = [IO.FileStream]::new($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    if ($fs.Length -le $From) { return @() }
    $len = [int][Math]::Min([long]($To - $From), [long]($fs.Length - $From))
    [void]$fs.Seek($From, [IO.SeekOrigin]::Begin)
    $buf = [byte[]]::new($len)
    $read = $fs.Read($buf, 0, $len)
    $text = [Text.Encoding]::ASCII.GetString($buf, 0, $read)
  } catch {
    return @()
  } finally {
    if ($fs) { $fs.Dispose() }
  }
  if ($text.Length -and -not $text.EndsWith("`n")) {
    $cut = $text.LastIndexOf("`n")
    if ($cut -lt 0) { return @() }
    $text = $text.Substring(0, $cut + 1)
  }
  return @($text -split "`r?`n" | Where-Object { $_ -ne '' })
}

# 内核日志在某一刻的（当前文件、.1）长度。驱动到 64 MiB 时把当前文件改名为 .1、再新建一个从 0 写起。
function Get-KlogLengths([string]$Path) {
  return [pscustomobject]@{ Cur = (Get-LogLength $Path); Old = (Get-LogLength ($Path + '.1')) }
}

# 一条用例在读内核日志时用的结束位置：用例结束之后 1 秒的那个采样。
# 日志文件最多落后半秒到一秒（落盘线程每秒写一次），复位行常在用例退出之后才写进文件；
# 结束之后一秒的采样把这一段落差算进这条用例，不至于把复位推给之后启动的用例。
# Samples 按时刻先后排列；都早于目标时取最后一个（全部跑完之后的那次采样）。
function Get-KlogEndAfter($Samples, [datetime]$At) {
  $target = $At.AddSeconds(1)
  foreach ($s in $Samples) { if ($s.At -ge $target) { return $s.Lens } }
  if ($Samples.Count -gt 0) { return $Samples[$Samples.Count - 1].Lens }
  return $null
}

# 取一个用例运行期间内核日志新写的一段。开始与结束时各记一次长度，全部跑完、日志落盘之后再读。
# 结束不短于开始：当前文件从开始的长度读起。变短 = 期间轮转过：先读 .1 的 [开始, 结束时的 .1 长度)，
# 再读当前文件的 [0, 结束)；.1 也不够长时（轮转两次或被截断）读不到，Ok 为假。
function Read-KlogSegment($Start, $End, [string]$Path) {
  if ($End.Cur -lt 0) { return [pscustomobject]@{ Ok = $false; Lines = @(); Reason = 'kernel log not found' } }
  if ($Start.Cur -lt 0) {
    return [pscustomobject]@{ Ok = $true; Lines = @((Read-LogBetween $Path 0 $End.Cur)); Reason = 'kernel log appeared during the test' }
  }
  if ($End.Cur -ge $Start.Cur) {
    return [pscustomobject]@{ Ok = $true; Lines = @((Read-LogBetween $Path $Start.Cur $End.Cur)); Reason = '' }
  }
  if ($End.Old -ge $Start.Cur) {
    $a = @((Read-LogBetween ($Path + '.1') $Start.Cur $End.Old))
    $b = @((Read-LogBetween $Path 0 $End.Cur))
    return [pscustomobject]@{ Ok = $true; Lines = @($a + $b); Reason = 'rotated' }
  }
  return [pscustomobject]@{ Ok = $false; Lines = @(); Reason = 'rotated twice or truncated during the test' }
}

# 追加一行结果。文件被别的进程占用时按固定间隔重试（次数与总时长都有上限），仍失败时返回原因。
# 一行一次写入；写失败时把文件退回到追加之前的位置，不留半行。
function Add-ResultRow([string]$Path, [string]$Line) {
  $bytes = $utf8.GetBytes($Line + "`r`n")
  $tries = 0
  while ($true) {
    $tries++
    $fs = $null
    try {
      $fs = [IO.FileStream]::new($Path, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::Read)
      $begin = $fs.Length
      try {
        $fs.Write($bytes, 0, $bytes.Length)
        $fs.Flush()
      } catch {
        try { $fs.SetLength($begin) } catch {
        }
        throw
      }
      return ''
    } catch {
      if ($tries -ge 20) { return (Get-ErrorReason $_) }
      Start-Sleep -Milliseconds 1000
    } finally {
      if ($fs) { $fs.Dispose() }
    }
  }
}

# 一行结果对象的 CSV 文本。数值与秒数按不变文化写，与板上系统的区域设置无关。
function Format-VkdResultRow($Row) {
  $seconds = if ($null -eq $Row.Seconds) { '' } else { ([double]$Row.Seconds).ToString('0.000', $inv) }
  $fields = @($Row.Name, $Row.Group, $Row.Status, $Row.Executed, $Row.Failures, $Row.Skipped,
    $Row.Todo, $Row.TodoSucceeded, $Row.Bugs, $Row.Exit, $seconds, $Row.Attempt, $Row.Reason)
  $parts = foreach ($f in $fields) { ConvertTo-CsvField ([string]$f) }
  return ($parts -join ',')
}

# 结果表里每个用例只留最后一行（重跑之后调用）。先写临时文件再换上去，中途出错时原文件完好。
function Remove-OlderResultRows([string]$Path) {
  $lines = @([IO.File]::ReadLines($Path, $utf8))
  $first = @()
  $rows = [Collections.Generic.List[string]]::new()
  foreach ($raw in $lines) {
    $l = $raw.TrimEnd("`r")
    if (-not $l) { continue }
    if ($l.StartsWith('name,')) { $first = @($l); continue }
    $rows.Add($l)
  }
  $last = @{}
  for ($i = 0; $i -lt $rows.Count; $i++) {
    $f = ConvertFrom-CsvLine $rows[$i]
    $last[$f[0]] = $i
  }
  $sb = [Text.StringBuilder]::new()
  if ($first.Count) { [void]$sb.Append($first[0]).Append("`r`n") }
  for ($i = 0; $i -lt $rows.Count; $i++) {
    $f = ConvertFrom-CsvLine $rows[$i]
    if ([int]$last[$f[0]] -ne $i) { continue }
    [void]$sb.Append($rows[$i]).Append("`r`n")
  }
  $tmp = $Path + '.tmp'
  [IO.File]::WriteAllText($tmp, $sb.ToString(), $utf8)
  [IO.File]::Move($tmp, $Path, $true)
}

# 读产物目录里的用例清单与分组表，返回 { Name; Group } 的数组，次序同 vkd3d-tests.txt。
function Read-VkdCatalog([string]$TestsPath, [string]$GroupsPath) {
  $groupOf = @{}
  foreach ($row in (Import-Csv -LiteralPath $GroupsPath)) {
    $n = [string]$row.name
    if (-not $n) { continue }
    $groupOf[$n] = [string]$row.group
  }
  $catalog = [Collections.Generic.List[object]]::new()
  $missing = [Collections.Generic.List[string]]::new()
  foreach ($raw in [IO.File]::ReadLines($TestsPath, $utf8)) {
    $name = $raw.Trim()
    if (-not $name -or $name.StartsWith('#')) { continue }
    if (-not $groupOf.ContainsKey($name)) { $missing.Add($name); continue }
    $catalog.Add([pscustomobject]@{ Name = $name; Group = $groupOf[$name] })
  }
  if ($missing.Count -gt 0) {
    throw ("{0} test(s) have no row in {1}: {2}" -f $missing.Count, $GroupsPath, (@($missing | Select-Object -First 10) -join ', '))
  }
  if ($catalog.Count -eq 0) { throw "no test names in $TestsPath" }
  return , $catalog.ToArray()
}

# 探针的位置。板上布局：
#   - 驱动包放在 C:\rock5t\drivers\rk3588gpu\<版本>\（tools\deploy-gpu.ps1 按包的 DriverVer 建这个目录），
#     ARM64 的 d3d12probe.exe 在包根（tools\build.ps1 -WithD3d12）。tools\install-gpu.ps1 不把探针复制到
#     别处：它只把几个脚本复制到 C:\rock5t\gpu\tools\，探针留在包目录里。
#   - 正在用的包是 GPU 设备（ACPI\RKCP3005\0）的 DriverVersion 对应的那个目录：install-gpu.ps1 装完核对
#     DriverVersion 等于包版本。
#   - 测试程序与本脚本在 C:\rock5t\tests\vkd3d-proton\<arch>\（-PkgDir）；探针也可以手工放在这里。
# 候选次序：正在用的包目录，再是本脚本的产物目录。-Probe 给出时只用它。
$DriversRoot = 'C:\rock5t\drivers\rk3588gpu'
$GpuInstanceId = 'ACPI\RKCP3005\0'

# 候选路径（纯函数）。DriverVersion 为空时没有包目录一项，Why 写出取不到版本的原因，用于找不到时的说明。
function Get-ProbeCandidates([string]$PkgDir, [string]$DriverVersion, [string]$DriversRoot) {
  $cands = [Collections.Generic.List[string]]::new()
  if ($DriverVersion) { $cands.Add([IO.Path]::GetFullPath((Join-Path (Join-Path $DriversRoot $DriverVersion) 'd3d12probe.exe'))) }
  $cands.Add([IO.Path]::GetFullPath((Join-Path $PkgDir 'd3d12probe.exe')))
  return , $cands.ToArray()
}

# 按次序取第一个存在的候选；都不存在时抛出，列出全部候选与取不到包版本的原因。
function Find-FirstProbe([string[]]$Candidates, [string]$VersionNote) {
  foreach ($f in $Candidates) {
    if (Test-Path -LiteralPath $f -PathType Leaf) { return $f }
  }
  $note = if ($VersionNote) { "; installed package: $VersionNote" } else { '' }
  throw ("probe not found, tried: {0}{1} (give -Probe)" -f ($Candidates -join ', '), $note)
}

# 正在用的驱动版本，取 GPU 设备的 DEVPKEY_Device_DriverVersion。取不到时 Version 为空，Note 写原因。
function Get-InstalledDriverVersion {
  try {
    $p = Get-PnpDeviceProperty -InstanceId $GpuInstanceId -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction Stop
    if ($p -and $p.Data) { return [pscustomobject]@{ Version = [string]$p.Data; Note = '' } }
    return [pscustomobject]@{ Version = ''; Note = "$GpuInstanceId has no DEVPKEY_Device_DriverVersion" }
  } catch {
    return [pscustomobject]@{ Version = ''; Note = "DEVPKEY_Device_DriverVersion of $GpuInstanceId not readable ($($_.Exception.Message))" }
  }
}

function Resolve-Probe([string]$Given, [string]$PkgDir) {
  if ($Given) {
    if (Test-Path -LiteralPath $Given -PathType Leaf) { return [IO.Path]::GetFullPath($Given) }
    throw "probe not found: $Given (from -Probe)"
  }
  $ver = Get-InstalledDriverVersion
  $note = if ($ver.Version) { '' } else { $ver.Note }
  return Find-FirstProbe (Get-ProbeCandidates $PkgDir $ver.Version $DriversRoot) $note
}

# 跑一次探针 -caps（子进程设 RK_D3D12=1），输出存文件并按行返回。探针只读适配器信息，不建窗口。
function Invoke-ProbeCaps([string]$ProbePath, [string]$SaveTo, [int]$LimitSec = 120) {
  $psi = [Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = $ProbePath
  [void]$psi.ArgumentList.Add('-caps')
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $script:ChildEncoding
  $psi.StandardErrorEncoding = $script:ChildEncoding
  $psi.CreateNoWindow = $true
  $psi.Environment['RK_D3D12'] = '1'
  $proc = [Diagnostics.Process]::new()
  $proc.StartInfo = $psi
  if (-not $proc.Start()) { throw "failed to start $ProbePath -caps" }
  $outTask = $proc.StandardOutput.ReadToEndAsync()
  $errTask = $proc.StandardError.ReadToEndAsync()
  if (-not $proc.WaitForExit($LimitSec * 1000)) {
    try { $proc.Kill($true) } catch {
    }
    throw ("{0} -caps did not exit in {1} s" -f $ProbePath, $LimitSec)
  }
  $out = ''
  $err = ''
  try { $out = $outTask.GetAwaiter().GetResult() } catch {
  }
  try { $err = $errTask.GetAwaiter().GetResult() } catch {
  }
  [IO.File]::WriteAllText($SaveTo, ($out + $err), $utf8)
  return @($out -split "`r?`n") + @($err -split "`r?`n")
}

# ---------------------------------------------------------------------------------------------
# 运行部分
# ---------------------------------------------------------------------------------------------

# 起一条用例。--feature-level 总给；-Warp 加 --warp，否则加 --adapter <n>。
# 环境用当前环境加 VKD3D_TEST_MATCH、删 VKD3D_TEST_FILTER；不给 -Warp 时另设 RK_D3D12=1。
# -ExeOverride 给的 .ps1 由 pwsh 运行：进程是 pwsh，脚本路径与用例参数都进命令行。
function Start-VkdTest($Context, [string]$Name, [string]$Group, [int]$Attempt) {
  $logName = if ($Attempt -gt 1) { "$Name.attempt$Attempt.txt" } else { "$Name.txt" }
  $psi = [Diagnostics.ProcessStartInfo]::new()
  $psi.FileName = $Context.Exe
  if ($Context.ExeIsScript) {
    $psi.FileName = $Context.PwshExe
    foreach ($a in @('-NoProfile', '-File', $Context.Exe)) { [void]$psi.ArgumentList.Add($a) }
  }
  $psi.WorkingDirectory = $Context.PkgDir
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $script:ChildEncoding
  $psi.StandardErrorEncoding = $script:ChildEncoding
  $psi.CreateNoWindow = $true
  foreach ($a in @('--feature-level', $Context.FeatureLevel)) { [void]$psi.ArgumentList.Add($a) }
  if ($Context.Warp) {
    [void]$psi.ArgumentList.Add('--warp')
  } else {
    foreach ($a in @('--adapter', [string]$Context.AdapterIndex)) { [void]$psi.ArgumentList.Add($a) }
  }
  # 两个变量不能同给（测试程序报错退出）；VKD3D_TEST_MATCH 只运行名字完全相同的一条。
  [void]$psi.Environment.Remove('VKD3D_TEST_FILTER')
  $psi.Environment['VKD3D_TEST_MATCH'] = $Name
  if (-not $Context.Warp) { $psi.Environment['RK_D3D12'] = '1' }

  $proc = [Diagnostics.Process]::new()
  $proc.StartInfo = $psi
  if (-not $proc.Start()) { throw "failed to start $($Context.Exe)" }
  $umd = Join-Path $Context.UmdLogDir ('d3d12umd-{0}.log' -f $proc.Id)
  $now = Get-Date
  return [pscustomobject]@{
    Name = $Name; Group = $Group; Proc = $proc; Attempt = $Attempt
    OutTask = $proc.StandardOutput.ReadToEndAsync(); ErrTask = $proc.StandardError.ReadToEndAsync()
    LogPath = (Join-Path $Context.LogsDir $logName)
    StartAt = $now; EndAt = $now; KlogStart = (Get-KlogLengths $Context.KernelLog)
    UmdPath = $umd; UmdStart = (Get-LogLength $umd)
    TimedOut = $false; ExitCode = 0; Status = ''; Reason = ''
  }
}

# 收一条用例：写日志、判结果、追加一行结果、查用户态日志里的设备移除行、核对一次 Adapter: 行。
# 返回本次的结果对象（Status 等），由调用方写进用例的记录。
function Complete-VkdTest($Job, $Context) {
  if (-not $Job.Proc.HasExited) {
    try { $Job.Proc.Kill($true) } catch {
    }
    try { [void]$Job.Proc.WaitForExit(30000) } catch {
    }
  }
  $out = ''
  $err = ''
  try { $out = $Job.OutTask.GetAwaiter().GetResult() } catch {
  }
  try { $err = $Job.ErrTask.GetAwaiter().GetResult() } catch {
  }
  $Job.EndAt = Get-Date
  [IO.File]::WriteAllText($Job.LogPath, ($out + $err), $utf8)
  $exit = $null
  if (-not $Job.TimedOut) {
    try { $exit = $Job.Proc.ExitCode } catch {
    }
  }
  $lines = @($out -split "`r?`n") + @($err -split "`r?`n")
  $res = Get-VkdTestResult -Lines $lines -ExitCode ([int]$(if ($null -eq $exit) { 0 } else { $exit })) -TimedOut $Job.TimedOut

  # 用户态日志按进程号分开，只看本进程这一段（同一进程号的旧文件不重复计入）。
  $removed = $false
  if ($Job.UmdPath -and (Test-Path -LiteralPath $Job.UmdPath -PathType Leaf)) {
    $from = if ($Job.UmdStart -lt 0) { 0L } else { [long]$Job.UmdStart }
    foreach ($l in (Read-LogBetween $Job.UmdPath $from (Get-LogLength $Job.UmdPath))) {
      if (Test-VkdRemovedLine $l) { $removed = $true; break }
    }
  }

  # 每条用例（含重跑）用它自己的 Adapter: 行核对：读到不符即停止排新用例，停止行写出读到的那一行。
  # 一条都没读到时不在中途判定：首条超时、重跑才打出这一行时，中途停止会把这一轮误判为停止。
  # 全部跑完仍一条都没读到，由调用方以 cannot verify the adapter 退出 1。
  $al = @($lines | Where-Object { $_ -match 'Adapter: ' } | Select-Object -First 1)
  if ($al.Count -gt 0) {
    $Context.State.AdapterChecked = $true
    $Context.State.AdapterLine = $al[0].Trim()
    if (-not [regex]::IsMatch($Context.State.AdapterLine, $Context.ExpectAdapter, [Text.RegularExpressions.RegexOptions]::IgnoreCase)) {
      $Context.State.StopReason = ("adapter mismatch: want /{0}/, the test printed: {1}" -f $Context.ExpectAdapter, $Context.State.AdapterLine)
    }
  }

  $row = [pscustomobject]@{
    Name = $Job.Name; Group = $Job.Group; Status = $res.Status
    Executed = $res.Executed; Failures = $res.Failures; Skipped = $res.Skipped
    Todo = $res.Todo; TodoSucceeded = $res.TodoSucceeded; Bugs = $res.Bugs
    Exit = $exit; Seconds = ($Job.EndAt - $Job.StartAt).TotalSeconds; Attempt = $Job.Attempt
    Reason = $res.Reason
  }
  $text = Format-VkdResultRow $row
  $fail = Add-ResultRow $Context.ResultsPath $text
  if ($fail) { throw ("cannot append to {0}: {1}" -f $Context.ResultsPath, $fail) }
  return [pscustomobject]@{
    Status = $res.Status; Removed = $removed; Row = $text
    Seconds = ($Job.EndAt - $Job.StartAt).TotalSeconds; Exit = $exit; Reason = $res.Reason
  }
}

function Invoke-RunVkd3dTests {
  $script:WarnCounts = @{}
  $script:WarnFirst = @{}
  $script:LogPath = ''
  $script:LogFailed = $false

  if (-not $PkgDir) { $PkgDir = $PSScriptRoot }
  $PkgDir = [IO.Path]::GetFullPath($PkgDir)
  $exe = Join-Path $PkgDir 'd3d12.exe'
  if ($ExeOverride) { $exe = [IO.Path]::GetFullPath($ExeOverride) }
  $testsPath = Join-Path $PkgDir 'vkd3d-tests.txt'
  $groupsPath = Join-Path $PkgDir 'vkd3d-groups.csv'
  # -ExeOverride 给出时 d3d12.exe 由它代替，只要求它本身在。
  $required = @($exe, $testsPath, $groupsPath)
  foreach ($p in $required) {
    if (-not (Test-Path -LiteralPath $p -PathType Leaf)) {
      if ($ExeOverride -and $p -eq $exe) { throw "not found: $p (from -ExeOverride)" }
      throw "not found: $p (package incomplete)"
    }
  }
  $catalog = Read-VkdCatalog $testsPath $groupsPath
  $sel = Select-VkdTests -Catalog $catalog -Tests (Split-ArgList $Tests) -Groups (Split-ArgList $Groups) -IncludeStress $IncludeStress.IsPresent
  if ($sel.UnknownGroups.Count -gt 0) { throw ("unknown group(s): {0}" -f ($sel.UnknownGroups -join ', ')) }
  if ($sel.UnknownTests.Count -gt 0) { throw ("unknown test(s): {0}" -f ($sel.UnknownTests -join ', ')) }

  # dxvk_interop_device 组只在 -Groups 点名时运行：-Tests 不是点名组，点名该组的用例时停下并写出名字。
  if ((Split-ArgList $Tests).Count -gt 0) {
    $interopNamed = @($sel.Names | Where-Object {
        $n = $_
        @($catalog | Where-Object { $_.Name -eq $n })[0].Group -eq 'dxvk_interop_device'
      })
    if ($interopNamed.Count -gt 0) {
      Write-Out ("VKD3D-RUN: FAIL test {0} belongs to dxvk_interop_device; name the group with -Groups to run it" -f `
          ($interopNamed -join ', '))
      return 1
    }
  }

  $expect = if ($ExpectAdapter) { $ExpectAdapter } elseif ($Warp) { '1414:008c' } else { '50434b52:35303033' }
  if (-not $WorkDir) { $WorkDir = Join-Path $PkgDir ('run-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
  $WorkDir = [IO.Path]::GetFullPath($WorkDir)
  $logsDir = Join-Path $WorkDir 'logs'
  $resultsPath = Join-Path $WorkDir 'results.csv'
  $attempt1Path = Join-Path $WorkDir 'results-attempt1.csv'

  Write-Out ("VKD3D-RUN: pkg {0}" -f $PkgDir)
  if ($WhatIfPreference) {
    if ($Warp) {
      $plan = 'index=- luid=- via=warp'
    } elseif ($AdapterLuid) {
      $plan = ("luid={0} via=luid (the probe is not run)" -f $AdapterLuid)
    } elseif ($Adapter -eq 'auto') {
      $plan = 'via=auto (the probe is not run)'
    } else {
      $plan = ("index={0} via=index" -f $Adapter)
    }
    Write-Out ("VKD3D-RUN: adapter {0}" -f $plan)
    Write-Out ("VKD3D-RUN: cases {0} in {1}, {2} selected, jobs {3}, timeout {4} s, feature level {5}" -f `
        $catalog.Count, (Split-Path -Leaf $testsPath), $sel.Names.Count, $Jobs, $TestTimeoutSec, $FeatureLevel)
    Write-Out 'DRY-RUN: nothing executed'
    return 0
  }

  New-Item -ItemType Directory -Force $WorkDir, $logsDir | Out-Null
  $script:LogPath = Join-Path $WorkDir 'run-vkd3d-tests.log'
  $argText = "-PkgDir {0} -Jobs {1} -TestTimeoutSec {2} -FeatureLevel {3} -WorkDir {4}" -f `
    $PkgDir, $Jobs, $TestTimeoutSec, $FeatureLevel, $WorkDir
  if ($Tests.Count) { $argText += (' -Tests ' + ($Tests -join ',')) }
  if ($Groups.Count) { $argText += (' -Groups ' + ($Groups -join ',')) }
  if ($Warp) { $argText += ' -Warp' } else { $argText += " -Adapter $Adapter" }
  if ($AdapterLuid) { $argText += " -AdapterLuid $AdapterLuid" }
  if ($ExeOverride) { $argText += " -ExeOverride $exe" }
  if ($IncludeStress) { $argText += ' -IncludeStress' }
  # 续跑接着写同一个文件；这一行分出每一次运行，并留下参数。
  Write-Out ("==== {0} run-vkd3d-tests: {1}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $argText)

  # 适配器：-Warp 不用；-Adapter 给纯数字时直接用，不找探针；其余情形先跑一次 -caps 再按 DXCore 的列表选本 GPU。
  $adapterIndex = -1
  $adapterNumber = 0
  $adapterIsIndex = (-not $AdapterLuid) -and ($Adapter -ne 'auto') -and
    ([int]::TryParse($Adapter, [ref]$adapterNumber) -and $adapterNumber -ge 0)
  if ($Warp) {
    Write-Out 'VKD3D-RUN: adapter index=- luid=- via=warp'
  } elseif ($adapterIsIndex) {
    $adapterIndex = $adapterNumber
    Write-Out ("VKD3D-RUN: adapter index={0} luid=- via=index" -f $adapterIndex)
  } else {
    $probePath = Resolve-Probe $Probe $PkgDir
    $capsPath = Join-Path $WorkDir 'caps.txt'
    $capsLines = Invoke-ProbeCaps $probePath $capsPath
    $pick = Get-VkdAdapterIndex -Lines $capsLines -Adapter $Adapter -AdapterLuid $AdapterLuid
    if ($pick.Error) {
      $shown = @($pick.AdapterLines)
      if ($shown.Count -eq 0) { $shown = @('(no D12P-ADAPTER line)') }
      throw ("adapter: {0}; the probe printed: {1} (full output: {2})" -f $pick.Error, ($shown -join ' | '), $capsPath)
    }
    $adapterIndex = $pick.Index
    $luidText = if ($pick.Luid) { $pick.Luid } else { '-' }
    Write-Out ("VKD3D-RUN: adapter index={0} luid={1} via={2}" -f $pick.Index, $luidText, $pick.Via)
  }

  # 续跑：results.csv 里已有结果的用例跳过。表头只在新建时写一次。
  $done = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  if (Test-Path -LiteralPath $resultsPath) {
    $n = 0
    foreach ($raw in [IO.File]::ReadLines($resultsPath, $utf8)) {
      $n++
      $line = $raw.TrimEnd("`r")
      if (-not $line) { continue }
      if ($n -eq 1 -and $line.StartsWith('name,')) { continue }
      $f = ConvertFrom-CsvLine $line
      [void]$done.Add($f[0])
    }
  } else {
    [IO.File]::WriteAllText($resultsPath, $script:Header + "`r`n", $utf8)
  }
  $todo = [Collections.Generic.List[object]]::new()
  foreach ($name in $sel.Names) {
    if ($done.Contains($name)) { continue }
    $item = @($catalog | Where-Object { $_.Name -eq $name })[0]
    $todo.Add($item)
  }
  Write-Out ("VKD3D-RUN: cases {0} in {1}, {2} selected, {3} done in a previous run, {4} to run (jobs {5}, timeout {6} s, feature level {7})" -f `
      $catalog.Count, (Split-Path -Leaf $testsPath), $sel.Names.Count, ($sel.Names.Count - $todo.Count), $todo.Count, $Jobs, $TestTimeoutSec, $FeatureLevel)
  if ($todo.Count -eq 0) {
    Write-Out ("VKD3D-RUN: done tests=0 pass=0 fail=0 skip=0 crash=0 timeout=0 rerun=0 workdir={0}" -f $WorkDir)
    return 0
  }

  $ctx = [pscustomobject]@{
    Exe = $exe; PkgDir = $PkgDir; LogsDir = $logsDir; ResultsPath = $resultsPath
    ExeIsScript = ($exe -match '(?i)\.ps1$'); PwshExe = $script:PwshExe
    FeatureLevel = $FeatureLevel; Warp = $Warp.IsPresent; AdapterIndex = $adapterIndex
    UmdLogDir = $UmdLogDir; KernelLog = $KernelLog; ExpectAdapter = $expect
    State = [pscustomobject]@{ AdapterChecked = $false; AdapterLine = ''; StopReason = '' }
  }

  $queue = [Collections.Generic.Queue[object]]::new()
  foreach ($it in $todo) { $queue.Enqueue($it) }
  $active = [Collections.Generic.List[object]]::new()
  $finished = [Collections.Generic.List[object]]::new()
  $stopReason = ''
  # 内核日志的长度采样（时刻与当时的长度），用来给每条用例定它那一段的结束位置。
  $klogTrack = Test-Path -LiteralPath $KernelLog -PathType Leaf
  $klogSamples = [Collections.Generic.List[object]]::new()

  try {
    while ($queue.Count -gt 0 -or $active.Count -gt 0) {
      while (-not $stopReason -and $active.Count -lt $Jobs -and $queue.Count -gt 0) {
        $it = $queue.Dequeue()
        $job = Start-VkdTest $ctx $it.Name $it.Group 1
        $active.Add($job)
        Write-Out ("start {0} ({1})" -f $it.Name, $it.Group)
      }
      if ($active.Count -eq 0) { break }
      Start-Sleep -Milliseconds 200
      if ($klogTrack) { $klogSamples.Add([pscustomobject]@{ At = (Get-Date); Lens = (Get-KlogLengths $KernelLog) }) }
      for ($i = $active.Count - 1; $i -ge 0; $i--) {
        $job = $active[$i]
        if (-not $job.Proc.HasExited) {
          if (((Get-Date) - $job.StartAt).TotalSeconds -ge $TestTimeoutSec) {
            $job.TimedOut = $true
            try { $job.Proc.Kill($true) } catch {
            }
            Write-Out ("timeout {0}: killed after {1} s" -f $job.Name, $TestTimeoutSec)
          }
          continue
        }
        $active.RemoveAt($i)
        $res = Complete-VkdTest $job $ctx
        $rec = [pscustomobject]@{
          Name = $job.Name; Group = $job.Group; Status = $res.Status; Removed = $res.Removed; Reset = $false
          StartAt = $job.StartAt; EndAt = $job.EndAt; KlogStart = $job.KlogStart
          Row = $res.Row; Seconds = $res.Seconds; Reason = $res.Reason; Attempt = 1
        }
        $finished.Add($rec)
        Write-Out ("done {0}: {1} {2:N1} s{3}{4}" -f $job.Name, $res.Status, $res.Seconds,
          $(if ($res.Removed) { ', device removed' } else { '' }),
          $(if ($res.Reason) { ", $($res.Reason)" } else { '' }))
        if ($ctx.State.StopReason) { $stopReason = $ctx.State.StopReason; break }
      }
    }
  } finally {
    # 中途出错时不留下在跑的进程。
    foreach ($job in $active) {
      try { if (-not $job.Proc.HasExited) { $job.Proc.Kill($true) } } catch {
      }
    }
  }

  if ($queue.Count -gt 0) {
    Write-Out ("VKD3D-RUN: {0} test(s) left for the next run" -f $queue.Count)
  }

  # 内核日志：等落盘之后逐条用例读它那一段，找复位与超时恢复行。
  if ($finished.Count -gt 0) {
    if (-not $klogTrack) {
      Write-WarnOnce 'no kernel log' ("kernel log not found, the reset lines are not checked: {0}" -f $KernelLog)
    } else {
      Write-Out ("VKD3D-RUN: wait {0} s for the kernel log flush" -f $script:KlogWaitSec)
      Start-Sleep -Seconds $script:KlogWaitSec
      $klogSamples.Add([pscustomobject]@{ At = (Get-Date); Lens = (Get-KlogLengths $KernelLog) })
      foreach ($rec in $finished) {
        $endLens = Get-KlogEndAfter $klogSamples $rec.EndAt
        if ($null -eq $endLens) { continue }
        $seg = Read-KlogSegment $rec.KlogStart $endLens $KernelLog
        if (-not $seg.Ok) {
          Write-WarnOnce 'klog unreadable' ("kernel log segment not readable for {0}: {1}" -f $rec.Name, $seg.Reason)
          continue
        }
        foreach ($l in $seg.Lines) {
          if (-not (Test-KlogResetLine $l)) { continue }
          $rec.Reset = $true
          Write-Out ("warn: {0}: kernel reset line during the test: {1}" -f $rec.Name, $l.Trim())
          break
        }
      }
    }
  }

  # 重叠重跑：Crash、Timeout、设备移除、内核复位四条任一命中，就把它与运行时间有重叠的其它用例逐条再跑一次。
  # 命中条件的这条用例本身不重跑：它的第一次结果就是它的结果。
  $bad = @($finished | Where-Object { $_.Status -in @('Crash', 'Timeout') -or $_.Removed -or $_.Reset })
  $rerun = [Collections.Generic.List[object]]::new()
  if ($bad.Count -gt 0) {
    foreach ($rec in $finished) {
      foreach ($b in $bad) {
        if ([object]::ReferenceEquals($rec, $b)) { continue }
        if ($rec.StartAt -lt $b.EndAt -and $b.StartAt -lt $rec.EndAt) { $rerun.Add($rec); break }
      }
    }
  }
  $rerunCount = 0
  if ($rerun.Count -gt 0) {
    Write-Out ("VKD3D-RUN: rerun {0} test(s) alone: {1}" -f $rerun.Count, (@($rerun | ForEach-Object { $_.Name }) -join ', '))
    if (-not (Test-Path -LiteralPath $attempt1Path)) {
      [IO.File]::WriteAllText($attempt1Path, $script:Header + "`r`n", $utf8)
    }
    foreach ($rec in $rerun) {
      # 第一次的行搬到 results-attempt1.csv，再单独跑第二次，results.csv 里以第二次为准。
      if ($rec.Row) {
        $f1 = Add-ResultRow $attempt1Path $rec.Row
        if ($f1) { throw ("cannot append to {0}: {1}" -f $attempt1Path, $f1) }
      }
      $job = Start-VkdTest $ctx $rec.Name $rec.Group 2
      while (-not $job.Proc.HasExited) {
        if (((Get-Date) - $job.StartAt).TotalSeconds -ge $TestTimeoutSec) {
          $job.TimedOut = $true
          try { $job.Proc.Kill($true) } catch {
          }
          break
        }
        Start-Sleep -Milliseconds 200
      }
      $res = Complete-VkdTest $job $ctx
      $rec.Status = $res.Status
      $rec.Removed = $res.Removed
      $rec.Reason = $res.Reason
      $rec.Seconds = $res.Seconds
      $rec.Attempt = 2
      $rerunCount++
      Write-Out ("rerun done {0}: {1} {2:N1} s{3}" -f $rec.Name, $res.Status, $res.Seconds,
        $(if ($res.Reason) { ", $($res.Reason)" } else { '' }))
    }
    Remove-OlderResultRows $resultsPath
    Write-Out ("VKD3D-RUN: first-attempt rows of the rerun tests are in {0}" -f $attempt1Path)
  }

  # 重跑也跑完之后才判适配器：一条 Adapter: 行都没读到时无法确认测的是哪块适配器。
  if ($ctx.State.StopReason) { $stopReason = $ctx.State.StopReason }
  if (-not $ctx.State.AdapterChecked -and $finished.Count -gt 0 -and -not $stopReason) {
    $stopReason = 'no Adapter: line in any test output, cannot verify the adapter (cannot tell which one was used)'
  }

  $pass = @($finished | Where-Object { $_.Status -eq 'Pass' }).Count
  $fail = @($finished | Where-Object { $_.Status -eq 'Fail' }).Count
  $skip = @($finished | Where-Object { $_.Status -eq 'Skip' }).Count
  $crash = @($finished | Where-Object { $_.Status -eq 'Crash' }).Count
  $timeout = @($finished | Where-Object { $_.Status -eq 'Timeout' }).Count
  Show-WarnSummary
  Write-Out ("VKD3D-RUN: results {0} ({1} row(s) this run)" -f $resultsPath, $finished.Count)
  Write-Out ("VKD3D-RUN: logs {0}" -f $logsDir)
  if ($stopReason) { Write-Out ("VKD3D-RUN: stopped: {0}" -f $stopReason) }
  Write-Out ("VKD3D-RUN: done tests={0} pass={1} fail={2} skip={3} crash={4} timeout={5} rerun={6} workdir={7}" -f `
      $finished.Count, $pass, $fail, $skip, $crash, $timeout, $rerunCount, $WorkDir)
  if ($stopReason) { return 1 }
  return 0
}

# 被单测点源时只加载函数，不启动。
if ($MyInvocation.InvocationName -ne '.') {
  try {
    exit (Invoke-RunVkd3dTests)
  } catch {
    Write-Out ("VKD3D-RUN: FAIL ({0})" -f (Get-RunErrorText $_))
    exit 1
  }
}
