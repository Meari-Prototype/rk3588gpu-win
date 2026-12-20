# run-web-cts.ps1：在无窗口的 Edge 里运行 WebGL 或 WebGPU 一致性测试，按组运行、可续跑、可跑参照。
# 一个进程里做三件事：
#   1. 本地 HTTP 服务（HttpListener，前缀 http://+:80/Temporary_Listen_Addresses/<名>/，这个前缀系统缺省对所有用户开放，
#      不用管理员、不改系统设置）：静态文件取自套件根 -Kit；以 __ 开头的文件先找工作目录 -WorkDir（__plan-<版本>.json），
#      再找套件根（__list-<版本>.json）；驱动页 POST __start / __result / __info / __finish，__result 一条一行追加进
#      results-<版本>[-ref].jsonl；GET __done?version=V 回已有结果的条目（续跑时跳过）。
#   2. 看护 Edge：Edge 以 --headless=new 运行，屏幕上不画任何东西；Edge 退出、或 -StallSec 秒内驱动页没有任何请求
#      （页面崩溃、停止响应）时，杀掉这个配置目录下的 Edge，把正在跑的那一条记一行（status = browser-exit / stall；
#      当前条目的字段不全时缺的写空值、原因写进 msgs，仍然记一行），再起 Edge 从下一条接着跑。
#   3. 选组：组由清单算出（Get-WebGroupOfUrl），用 tools\lib\test-select.ps1 按 -Modules/-Changed/-Groups/-All 选出要跑的组，
#      写进 __plan-<版本>.json，驱动页只跑这些组。
# 每版跑完（驱动页 POST __finish）写 finished-<版本>[-ref].txt。上一轮的 finished、results 与 info 不参与这一轮：
#   缺省（= -Fresh）先按 __plan-stamp-<版本>[-ref].txt 认一下，把上一轮留下的 finished-<版本>[-ref].txt、
#     results-<版本>[-ref].jsonl 与 info.jsonl 挪进 <工作目录>\stale-<时刻>\，再真跑（写一行 FRESH moved …）。
#   理由：开发板上同一个 -WorkDir 被反复使用（C:\cts\webgl-104-five），旧的 finished 标记会让新一轮一页都不跑、
#   连 adapter: 行都不出现，判据却按上一轮的结果判（包 30.26.1214.2325）。
#   -Resume 才复用：上一轮没跑完时按 results 里已有的 url 接着跑（写一行 RESUME …）；跑完了则一页都不跑，
#   写一行 REUSED results of <时刻> … 并以退出码 3 结束（SKIP），不当成跑完。计划戳不同（换了 -Pages、-Limit
#   或选组）或有 finished 但没有计划戳时不算同一份计划，照缺省真跑（写一行 finished marker ignored …）。
# 适配器核对：读 info.jsonl 里第一条新记录（WebGL 的渲染器串或 WebGPU 的适配器信息），与 -ExpectRenderer 比；
# 不符时停下、退出码 1，停止行写出读到的串。理由：渲染器串与适配器信息只带名称与 ID，名称核对用来排除软件渲染。
# 退出码：0 = 跑完（页面失败不算脚本失败）；1 = 输入有错、服务起不来、适配器不符、在会话 0 运行；2 = 某一版重起 Edge 超过 400 次；
#   3 = SKIP：-Resume 遇到上一轮已跑完的结果，这一轮一页都没跑（同时在末行前写 REUSED results of <时刻> 与
#   WEB-CTS: skip reason=reused …）；4 = 真跑了但整轮没见到 info 行（渲染器未核对，写 adapter: not seen …）。
# 会话：Edge 要交互桌面，本脚本必须在会话 1 运行；发现自己在会话 0（ssh 落在这里）时不启动 Edge，写一行
#   WEB-CTS: stop reason=session0 并以 1 结束。从 ssh 经 tools\x8-run1.ps1 在会话 1 起本脚本，写法见
#   docs/testing/conformance/web-cts/testing.md 的运行条件一节。
# 用法：pwsh -NoProfile -File run-web-cts.ps1 -Suite webgl -Kit <套件> -Versions 1.0.4 -Groups conformance/textures
#       pwsh -NoProfile -File run-web-cts.ps1 -Suite webgl -Kit <套件> -Versions 1.0.4 -Pages <页面路径>,<页面路径>
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\webcts\run-web-cts.ps1 -Suite webgl [-Kit <套件>] [-Versions 1.0.4,2.0.1] [-Plan]

.DESCRIPTION
  1. 读组表（缺省 <套件>\<套件>-groups.psd1），按 -Modules、-Changed、-ChangedFile、-Groups 或 -All 选组；
     -Pages 改为按页面路径选（WebGL），只跑列出的那几页，不按组。
  2. 每个版本的选中组写进 <工作目录>\__plan-<版本>.json；驱动页只跑这些组里的页面（WebGL）或用例文件（WebGPU）。
     -Pages 时写进去的是页面路径，驱动页按同样的路径挑页。
  3. 起本地服务与 Edge（无窗口），一页（一条）一行结果；页面崩溃或卡住时记下当前项、重起 Edge 接着跑。
  4. 末行 WEB-CTS: done suite=<套件> versions=<…> results=<n> relaunches=<n> workdir=<目录> total=<n> reused=<n> adapters=<n>。
     其中 results= 是这一轮写下的行数，total= 是结果文件里的总行数。
  5. 每一轮都真跑：上一轮留下的 finished、results 与 info 先挪进 <工作目录>\stale-<时刻>\（写 FRESH moved …）；
     只有 -Resume 才复用上一轮（写 RESUME …，或写 REUSED results of <时刻> … 并以 3 退出）。
#>
# 文档：TST-CONF-WEB
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 测试套件：webgl（WebGL CTS）或 webgpu（WebGPU CTS）
  [ValidateSet('webgl', 'webgpu')][string]$Suite = 'webgl',
  # 套件根（同时是 HTTP 服务根）：含 sdk\tests、out\webgpu、__list-<版本>.json、驱动页与组表；缺省本脚本所在目录
  [string]$Kit = '',
  # 版本列表，逗号分隔；WebGL 缺省 1.0.4,2.0.1，WebGPU 只有一份（webgpu）
  [string]$Versions = '',
  # 工作目录：放 __plan、results、info、日志与 Edge 配置目录；缺省 <套件>\run
  [string]$WorkDir = '',
  # 选组：文档号（如 D3D-RES、KMD-MEM）
  [string[]]$Modules = @(),
  # 选组：改动的路径
  [string[]]$Changed = @(),
  # 选组：git diff --name-only 的输出文件，每行一个路径
  [string]$ChangedFile = '',
  # 选组：组名（与清单算出的组名比）。组名含逗号时（WebGPU 的 api,operation,adapter），带引号的一项与
  # 引号丢失后拆成的多项都认：选组库把相邻各项拼回成已知组名（tools\lib\test-select.ps1 的 Join-SelectGroupNames）
  [string[]]$Groups = @(),
  # 选组：全选
  [switch]$All,
  # 选页（WebGL）：只跑 __list-<版本>.json 里这几页，按路径精确比较（区分大小写）。不与 -Modules、-Changed、
  # -ChangedFile、-Groups、-All 同写：一页一页复跑时不按组选，跑多少页由这份清单决定
  [string[]]$Pages = @(),
  # 组表（.psd1）；缺省 <套件>\<套件>-groups.psd1，找不到时取本脚本所在目录的同名文件
  [string]$GroupTable = '',
  # 参照运行：WebGL 加 --use-angle=d3d11-warp，WebGPU 由驱动页设 forceFallbackAdapter；结果文件名加 -ref
  [switch]$Reference,
  # WebGPU 的后端（WebGL 不用）：d3d11 或 d3d12；d3d12 时给 Edge 进程设 RK_D3D12=1
  [ValidateSet('d3d11', 'd3d12')][string]$Backend = 'd3d11',
  # WebGPU 的兼容模式：驱动页设 globalTestConfig.compatibility
  [switch]$Compat,
  # 向 Edge 传按 LUID 选适配器的开关，写法为十六进制的 <高>:<低>（例如 0:97d3）；缺省不给
  [string]$AdapterLuid = '',
  # 适配器核对的正则；缺省 RK3588|Mali-G610，参照运行时 Microsoft Basic Render Driver|WARP|SwiftShader
  [string]$ExpectRenderer = '',
  # 每版只跑前 N 条（冒烟用，0 = 全部）
  [int]$Limit = 0,
  # 多少秒内驱动页没有任何请求就当作卡住
  [int]$StallSec = 420,
  # 起 Edge 之后等 info 行（渲染器串/适配器信息）的秒数；这一轮起的那个配置目录下一个 Edge 都不剩时提前放弃
  [int]$AdapterWaitSec = 60,
  # 这一轮从头跑：把上一轮留在 -WorkDir 的 finished-<版本>[-ref].txt、results-<版本>[-ref].jsonl 与 info.jsonl
  # 挪进 <WorkDir>\stale-<时刻>\ 再跑。缺省就是这个行为；调用处写明只是把意图写在明处。与 -Resume 互斥
  [switch]$Fresh,
  # 接着上一轮跑（只有这里才复用上一轮的产物）：同一份计划（计划戳相同）且上一轮跑完了时不启动 Edge，
  # 写一行 REUSED results of <时刻> … 并以退出码 3（SKIP）结束；上一轮没跑完时按 results 里已有的 url 接着跑
  [switch]$Resume,
  # Edge 的可执行文件
  [string]$Edge = 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe',
  # 只打印选组结果与各版的组数、条数，不启动服务与 Edge
  [switch]$Plan
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
$utf8 = [Text.UTF8Encoding]::new($false)

function Stop-Run([string]$Msg) { [Console]::WriteLine("WEB-CTS: FAIL ($Msg)"); exit 1 }

# -Pages 的匹配：清单里的页面路径与给的一项相同（Ordinal 比较，区分大小写）时选中。纯函数：不读脚本级变量。
# 不做前缀或通配：conformance/textures/misc/texture-size.html 与 texture-size-cube-maps.html 只差后缀，
# 按前缀匹配会把两页当成一页，而这两页在清单 A14.5 里是两个待复跑的页面。
function Test-WebPageSelected {
  param([Parameter(Mandatory)][AllowEmptyString()][string]$Url, [string[]]$Pages = @())
  $u = "$Url".Trim()
  if (-not $u) { return $false }
  foreach ($p in @($Pages)) {
    if ([string]::Equals("$p".Trim(), $u, [StringComparison]::Ordinal)) { return $true }
  }
  return $false
}

# 把一条 URL 或用例查询串归到组。纯函数：不读脚本级变量。
# WebGL：页面路径 sdk/tests/ 之后的前两段（conformance2/textures、deqp/functional）。
# WebGPU：用例文件路径的前三段，api、shader 开头的取三段（api,operation,rendering），其余取第一段（web_platform）。
function Get-WebGroupOfUrl {
  param([Parameter(Mandatory)][ValidateSet('webgl', 'webgpu')][string]$Suite,
    [Parameter(Mandatory)][AllowEmptyString()][string]$Url)
  if ($Suite -eq 'webgl') {
    $p = $Url.Replace('\', '/').TrimStart('/')
    $i = $p.IndexOf('sdk/tests/')
    if ($i -ge 0) { $p = $p.Substring($i + 'sdk/tests/'.Length) }
    $seg = @($p.Split('/') | Where-Object { $_ -ne '' })
    if ($seg.Count -ge 2) { return "$($seg[0])/$($seg[1])" }
    if ($seg.Count -eq 1) { return $seg[0] }
    return ''
  }
  $q = $Url
  if ($q.StartsWith('webgpu:')) { $q = $q.Substring('webgpu:'.Length) }
  $colon = $q.IndexOf(':')
  if ($colon -ge 0) { $q = $q.Substring(0, $colon) }
  $seg = @($q.Split(',') | Where-Object { $_ -ne '' })
  if ($seg.Count -eq 0) { return '' }
  if ($seg[0] -eq 'api' -or $seg[0] -eq 'shader') {
    $last = [Math]::Min(2, $seg.Count - 1)
    return (@($seg[0..$last]) -join ',')
  }
  return $seg[0]
}

# 返回 Edge 的参数数组。纯函数：不读脚本级变量。
# --headless=new 与后台节流开关用同一组参数：无窗口模式，且标签页不被当作后台页降频。
function Get-EdgeArgs {
  param([Parameter(Mandatory)][ValidateSet('webgl', 'webgpu')][string]$Suite,
    [switch]$Reference,
    [ValidateSet('d3d11', 'd3d12')][string]$Backend = 'd3d11',
    [string]$AdapterLuid = '',
    [string]$LogFile = '',
    [string[]]$Extra = @(),
    [string]$UserDataDir = '',
    [string]$Url = '')
  $a = [Collections.Generic.List[string]]::new()
  $a.Add('--headless=new')
  if ($UserDataDir) { $a.Add("--user-data-dir=$UserDataDir") }
  foreach ($s in @('--no-first-run', '--no-default-browser-check', '--disable-gpu-process-crash-limit',
      '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows',
      '--autoplay-policy=no-user-gesture-required', '--window-size=1280,1024', '--enable-logging', '--v=0')) { $a.Add($s) }
  if ($LogFile) { $a.Add("--log-file=$LogFile") }
  # 按 LUID 选适配器：Chromium 的开关名是 kUseAdapterLuid，字面量 use-adapter-luid 在 Edge 158 的 msedge.dll 中查得；
  # 值是「<高 32 位>,<低 32 位>」，十进制，取自 Chromium 的 gpu_data_manager_impl_private.cc 的 AppendGpuCommandLine。
  # 调用方给的十六进制写法在这里换算成十进制。
  if ($AdapterLuid) {
    $h = $AdapterLuid.Split(':')
    $a.Add(('--use-adapter-luid={0},{1}' -f [Convert]::ToUInt32($h[0], 16), [Convert]::ToUInt32($h[1], 16)))
  }
  if ($Suite -eq 'webgpu') {
    $a.Add('--enable-unsafe-webgpu')
    $a.Add("--use-webgpu-adapter=$Backend")
    $a.Add('--enable-webgpu-developer-features')
  }
  # WebGPU 的参照由驱动页设 forceFallbackAdapter，不给 Edge 加参数
  if ($Reference -and $Suite -eq 'webgl') { $a.Add('--use-angle=d3d11-warp') }
  if ($Extra) { $a.AddRange([string[]]$Extra) }
  if ($Url) { $a.Add($Url) }
  return $a.ToArray()
}

# 会话号为 0 时不启动 Edge 的原因行；其余会话返回空串。纯函数。
# 会话 0 没有交互桌面：开发板上本 GPU、WARP 参照与 D3D12 后端在会话 0 都取不到上下文（Edge 日志
# DCompositionCreateDevice3 failed ... 0x80070005，交换链 0x887A0022），WebGPU 的 requestAdapter 返回 null；
# 经 tools\x8-run1.ps1 在会话 1 起 Edge 时能取到适配器。这种失败要运行几十分钟才显现，因此开头就停下。
function Get-WebSessionStop {
  param([Parameter(Mandatory)][int]$SessionId)
  if ($SessionId -ne 0) { return '' }
  return 'WEB-CTS: stop reason=session0 (Edge needs the interactive desktop of session 1; run this script through x8-run1.ps1)'
}

# 渲染器串或适配器信息是否命中期望的正则（不分大小写）。纯函数。
function Test-WebRenderer {
  param([Parameter(Mandatory)][AllowEmptyString()][string]$Text,
    [Parameter(Mandatory)][string]$Pattern)
  return [regex]::IsMatch($Text, $Pattern, [Text.RegularExpressions.RegexOptions]::IgnoreCase)
}

# 这一轮的计划戳：把计划本身（套件、版本、参照、后端、兼容、-Limit 与逐条计划）算成 12 位十六进制，写进
# <WorkDir>\__plan-stamp-<版本>[-ref].txt。上一轮留下的 finished-<版本>[-ref].txt 只在计划戳相同时才算
# 「同一份计划的上一轮」（只在 -Resume 下才有意义）；换了 -Pages、-Limit 或选组时计划戳不同。
# 理由：-Limit 5 跑出来的 finished 标记若不分计划，全量跑会按「已完成」跳过。纯函数：不读脚本级变量。
function Get-WebPlanStamp {
  param([AllowEmptyString()][string[]]$Key = @(), [AllowEmptyString()][string[]]$Items = @())
  $text = ((@($Key) + @($Items)) -join "`n")
  $h = [Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($text))
  return [Convert]::ToHexString($h).Substring(0, 12).ToLowerInvariant()
}

# 这一轮怎么起。四种之外没有第五种：
#   fresh            缺省。上一轮留下的 finished、results 与 info 挪进 stale-<时刻>\，这一轮真跑。
#   resume-partial   -Resume 且上一轮没跑完（没有 finished）：按 results 里已有的 url 接着跑。
#   reuse            -Resume 且上一轮跑完了、计划戳相同：一页都不跑，写 REUSED results of <时刻> 并以 3 退出。
#   run-plan-changed 有 finished 但计划戳不同；run-plan-unknown 有 finished 但没有计划戳（旧工作目录或旧运行器）。
#                    两种都当作没跑过：照 fresh 挪开再跑，判据不会拿到上一轮的读数。
# 纯函数：只按入参决定，不读文件。
function Get-WebRoundAction {
  param([switch]$Resume, [AllowEmptyString()][string]$StoredStamp = '',
    [AllowEmptyString()][string]$NowStamp = '', [switch]$Finished)
  if (-not $Resume) { return 'fresh' }
  if (-not $Finished) { return 'resume-partial' }
  if (-not $StoredStamp) { return 'run-plan-unknown' }
  if ($StoredStamp -ne $NowStamp) { return 'run-plan-changed' }
  return 'reuse'
}

# 上一轮产物的去处：<工作目录>\stale-<yyyyMMdd-HHmmss>\，按名字排序即按时间排序。纯函数。
function Get-WebStaleName {
  param([Parameter(Mandatory)][datetime]$Time)
  return ('stale-' + $Time.ToString('yyyyMMdd-HHmmss'))
}

# REUSED 那一行的原文。-Resume 遇到上一轮已跑完的结果时写它：这一轮一页都没跑，所以它从不与 adapter: 行同时出现，
# 判据按 `^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d REUSED results of ` 配就能把「复用」与「真跑」分开。纯函数。
function Format-WebReusedLine {
  param([AllowEmptyString()][string]$When = '', [Parameter(Mandatory)][string]$Version,
    [int]$Results = 0, [AllowEmptyString()][string]$WorkDir = '')
  $w = if ($When) { $When } else { 'unknown' }
  return ("REUSED results of {0} version={1} results={2} workdir={3} (-Resume: this round ran nothing; drop -Resume or pass -Fresh to run it again)" -f
    $w, $Version, $Results, $WorkDir)
}

# 请求路径 → 文件：以 __ 开头先找工作目录、再找套件根（工作目录放 __plan，套件根放 __list），其余只找套件根；
# 越出这两个目录、是绝对路径、或不是文件时返回空。纯函数。
# 用 GetFullPath 做前缀核对，另加目录分隔符，避免 C:\kit2 被当成 C:\kit 之内。
function Resolve-KitPath {
  param([Parameter(Mandatory)][string]$Root,
    [Parameter(Mandatory)][string]$Work,
    [Parameter(Mandatory)][AllowEmptyString()][string]$RelPath)
  try { $rel = [Uri]::UnescapeDataString($RelPath) } catch { return '' }
  $rel = $rel.Replace('\', '/').TrimStart('/')
  if ($rel -eq '' -or $rel.StartsWith('//')) { return '' }
  $dirs = if ($rel.StartsWith('__')) { @($Work, $Root) } else { @($Root) }
  $child = $rel.Replace('/', [IO.Path]::DirectorySeparatorChar)
  if ([IO.Path]::IsPathRooted($child)) { return '' }
  foreach ($dir in $dirs) {
    $base = [IO.Path]::GetFullPath($dir).TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
    $full = [IO.Path]::GetFullPath((Join-Path $dir $child))
    if (-not $full.StartsWith($base, [StringComparison]::OrdinalIgnoreCase)) { continue }
    if (Test-Path -LiteralPath $full -PathType Leaf) { return $full }
  }
  return ''
}

# 组表里一条规则的通配；组表只定下键名 GroupRules，通配字段在下面几个写法里取第一个有的。
function Get-WebRuleMatch {
  param([Parameter(Mandatory)]$Rule)
  foreach ($k in @('Match', 'Group', 'Pattern', 'Name', 'Wildcard')) {
    if ($Rule.Contains($k)) { return [string]$Rule[$k] }
  }
  return ''
}

# 组表里一条规则对这套测试、这个后端给出的模块号：WebGPU 按 -Backend 取 ModulesD3D11 或 ModulesD3D12 一列。
function Get-WebRuleModules {
  param([Parameter(Mandatory)]$Rule, [Parameter(Mandatory)][string]$Suite, [Parameter(Mandatory)][string]$Backend)
  $keys = if ($Suite -eq 'webgpu') {
    if ($Backend -eq 'd3d12') { @('ModulesD3D12', 'Modules') } else { @('ModulesD3D11', 'Modules') }
  } else { @('Modules') }
  foreach ($k in $keys) { if ($Rule.Contains($k)) { return @($Rule[$k]) } }
  return @()
}

# 把组表补成 test-select.ps1 认的形态：组名由清单算出，每条组名按第一条命中的 GroupRules 定下模块。
# 表里已有 Groups 键时原样使用。返回新表，不改入参。
function New-WebSelectTable {
  param([Parameter(Mandatory)][hashtable]$Table, [Parameter(Mandatory)][string]$Suite,
    [Parameter(Mandatory)][string]$Backend, [Parameter(Mandatory)][string[]]$GroupNames)
  if ($Table.Contains('Groups')) { return @{ Table = $Table; Unmatched = 0 } }
  $rules = @($Table['GroupRules'])
  $groups = [Collections.Generic.List[hashtable]]::new()
  $unmatched = 0
  foreach ($g in $GroupNames) {
    $mods = @()
    $hit = $false
    foreach ($r in $rules) {
      $m = Get-WebRuleMatch $r
      if ($m -and $g -like $m) { $mods = @(Get-WebRuleModules $r $Suite $Backend); $hit = $true; break }
    }
    if (-not $hit) { $unmatched++ }
    $groups.Add(@{ Name = $g; Modules = @($mods); Needs = '' })
  }
  $out = @{
    Groups      = @($groups)
    ModulesAll  = @($Table['ModulesAll'])
    PathRules   = @($Table['PathRules'])
    PathDefault = $Table['PathDefault']
  }
  return @{ Table = $out; Unmatched = $unmatched }
}

if (-not $Kit) { $Kit = $PSScriptRoot }
$Kit = [IO.Path]::GetFullPath($Kit)
if (-not (Test-Path -LiteralPath $Kit -PathType Container)) { Stop-Run "kit not found: $Kit" }
if (-not $Versions) { $Versions = if ($Suite -eq 'webgl') { '1.0.4,2.0.1' } else { 'webgpu' } }
$VersionList = @($Versions -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
# 经 pwsh -File 调用时 -Pages a,b 进来是一个带逗号的字符串，不会拆成数组；页面路径里没有逗号，这里按逗号拆开。
$Pages = @(@($Pages) | ForEach-Object { "$_" -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
if ($VersionList.Count -eq 0) { Stop-Run 'versions is empty' }
if (-not $WorkDir) { $WorkDir = Join-Path $Kit 'run' }
$WorkDir = [IO.Path]::GetFullPath($WorkDir)
if ($Compat -and $Suite -ne 'webgpu') { Stop-Run '-Compat applies to webgpu only' }
if ($Backend -ne 'd3d11' -and $Suite -ne 'webgpu') { Stop-Run "-Backend $Backend applies to webgpu only" }
if ($AdapterLuid -and $AdapterLuid -notmatch '^[0-9a-fA-F]{1,8}:[0-9a-fA-F]{1,8}$') {
  Stop-Run "-AdapterLuid '$AdapterLuid' is not <hex high>:<hex low>, e.g. 0:97d3"
}
if (-not (Test-Path -LiteralPath $Edge -PathType Leaf)) { Stop-Run "edge not found: $Edge" }
if ($Fresh -and $Resume) { Stop-Run '-Fresh and -Resume pull opposite ways: -Fresh re-runs a round, -Resume reuses the last one' }
if ($AdapterWaitSec -lt 5) { Stop-Run "-AdapterWaitSec $AdapterWaitSec is too short to see an info line; give at least 5 s" }
if (-not $ExpectRenderer) {
  $ExpectRenderer = if ($Reference) { 'Microsoft Basic Render Driver|WARP|SwiftShader' } else { 'RK3588|Mali-G610' }
}

New-Item -ItemType Directory -Force $WorkDir | Out-Null
$log = Join-Path $WorkDir 'web-cts.log'
function Say([string]$m) {
  $l = '{0} {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $m
  [IO.File]::AppendAllText($log, $l + "`r`n", $utf8)
  [Console]::WriteLine($l)
}
Say (("WEB-CTS: start suite={0} versions={1} kit={2} workdir={3} modules={4} changed={5} changedfile={6} groups={7} all={8} grouptable={9} reference={10} backend={11} compat={12} expect={13} limit={14} stall={15} edge={16} plan={17} adapterluid={18} pages={19} round={20} adapterwait={21}") -f
  $Suite, ($VersionList -join ','), $Kit, $WorkDir, ($Modules -join ','), ($Changed -join ','), $ChangedFile,
  ($Groups -join '|'), $All, $GroupTable, $Reference, $Backend, $Compat, $ExpectRenderer, $Limit, $StallSec, $Edge, $Plan, $AdapterLuid,
  ($Pages -join '|'), $(if ($Resume) { 'resume' } else { 'fresh' }), $AdapterWaitSec)

# 选组公共库：套件里在 <套件>\lib\，仓库里在 tools\lib\
$selLib = Join-Path $PSScriptRoot 'lib\test-select.ps1'
if (-not (Test-Path -LiteralPath $selLib -PathType Leaf)) {
  $selLib = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\lib\test-select.ps1'))
}
if (-not (Test-Path -LiteralPath $selLib -PathType Leaf)) { Stop-Run 'test-select.ps1 not found in lib\ next to the runner nor in ..\lib\' }
. $selLib

# ---- 组表、清单与组 -------------------------------------------------------------------------------------------------------
if (-not $GroupTable) {
  foreach ($c in @((Join-Path $Kit "$Suite-groups.psd1"), (Join-Path $PSScriptRoot "$Suite-groups.psd1"))) {
    if (Test-Path -LiteralPath $c -PathType Leaf) { $GroupTable = $c; break }
  }
  if (-not $GroupTable) { Stop-Run "group table not found: tried $Suite-groups.psd1 in the kit and next to the runner" }
}
$GroupTable = [IO.Path]::GetFullPath($GroupTable)
if (-not (Test-Path -LiteralPath $GroupTable -PathType Leaf)) { Stop-Run "group table not found: $GroupTable" }
$table = Import-PowerShellDataFile -LiteralPath $GroupTable

# 每个版本的组（按清单次序）与组→条数；WebGL 一个页面算一条，WebGPU 一个用例文件算一条
$verGroups = @{}
$verHist = @{}
$verTotal = @{}
# -Pages 时选页要在清单里找：WebGL 存每版的页面路径，WebGPU 不认 -Pages（见下面的核对）
$verPages = @{}
foreach ($v in $VersionList) {
  if ($Suite -eq 'webgl') {
    $listPath = Join-Path $Kit "__list-$v.json"
    if (-not (Test-Path -LiteralPath $listPath -PathType Leaf)) { Stop-Run "page list not found: $listPath" }
    # 变量名用 $listPages：$Pages 是 -Pages 参数，PowerShell 的变量名不分大小写，与 $pages 同名的旧写法会冲掉它
    $listPages = @([IO.File]::ReadAllText($listPath) | ConvertFrom-Json)
    $verPages[$v] = $listPages
    $verTotal[$v] = $listPages.Count
    $hist = @{}
    $gs = [Collections.Generic.List[string]]::new()
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($p in $listPages) {
      $g = Get-WebGroupOfUrl 'webgl' $p
      if (-not $g) { continue }
      if ($seen.Add($g)) { $gs.Add($g) }
      $hist[$g] = 1 + $(if ($hist.ContainsKey($g)) { $hist[$g] } else { 0 })
    }
    $verGroups[$v] = @($gs)
    $verHist[$v] = $hist
  } else {
    $listingPath = Join-Path $Kit 'out\webgpu\listing.js'
    if (-not (Test-Path -LiteralPath $listingPath -PathType Leaf)) { Stop-Run "listing not found: $listingPath" }
    $text = [IO.File]::ReadAllText($listingPath)
    $s0 = $text.IndexOf('[')
    $s1 = $text.LastIndexOf(']')
    if ($s0 -lt 0 -or $s1 -le $s0) { Stop-Run "listing.js is not an array: $listingPath" }
    $entries = @($text.Substring($s0, $s1 - $s0 + 1) | ConvertFrom-Json)
    $hist = @{}
    $gs = [Collections.Generic.List[string]]::new()
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    $files = 0
    foreach ($e in $entries) {
      if ($e.PSObject.Properties['readme']) { continue }
      $file = @($e.file)
      if ($file.Count -eq 0) { continue }
      $files++
      $g = Get-WebGroupOfUrl 'webgpu' ('webgpu:' + ($file -join ',') + ':*')
      if (-not $g) { continue }
      if ($seen.Add($g)) { $gs.Add($g) }
      $hist[$g] = 1 + $(if ($hist.ContainsKey($g)) { $hist[$g] } else { 0 })
    }
    $verTotal[$v] = $files
    $verGroups[$v] = @($gs)
    $verHist[$v] = $hist
  }
  Say ("version {0}: {1} group(s), {2} {3}" -f $v, $verGroups[$v].Count, $verTotal[$v], $(if ($Suite -eq 'webgl') { 'page(s)' } else { 'case file(s)' }))
}

$allGroups = [Collections.Generic.List[string]]::new()
$seenAll = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
foreach ($v in $VersionList) { foreach ($g in $verGroups[$v]) { if ($seenAll.Add($g)) { $allGroups.Add($g) } } }
$tableBuild = New-WebSelectTable $table $Suite $Backend @($allGroups)
if ($tableBuild.Unmatched -gt 0) {
  Say ("warning: {0} group(s) match no GroupRule in {1}; they only run with -Groups or -All" -f $tableBuild.Unmatched, $GroupTable)
}

# ---- 选组 -----------------------------------------------------------------------------------------------------------------
$changedList = @($Changed)
if ($ChangedFile) {
  try { $changedList += @(Read-ChangedFile $ChangedFile) } catch { Stop-Run "$_" }
}
# 每一项再按逗号拆开：经 ssh 或 pwsh -File 传进来时，几页常被引号粘成一项。页面路径里没有逗号。
$pageSel = @($Pages | ForEach-Object { "$_".Split(',') } | ForEach-Object { "$_".Trim() } | Where-Object { $_ })
if ($pageSel.Count -gt 0 -and $Suite -ne 'webgl') {
  Stop-Run "-Pages applies to webgl only (name pages of __list-<version>.json, not webgpu case files)"
}
if ($pageSel.Count -gt 0 -and (@($Groups).Count -gt 0 -or @($Modules).Count -gt 0 -or @($Changed).Count -gt 0 -or $ChangedFile -or $All)) {
  Stop-Run '-Pages runs the listed pages only; do not combine it with -Groups, -Modules, -Changed, -ChangedFile or -All'
}

$planByVersion = @{}
$pagesByVersion = @{}
if ($pageSel.Count -gt 0) {
  # 选页：每版只留清单里与 -Pages 逐字相同的页；一项没在任何一版里出现时停下（页名写错不会静默跑 0 页）。
  $found = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
  foreach ($v in $VersionList) {
    $matched = [Collections.Generic.List[string]]::new()
    foreach ($p in @($verPages[$v])) {
      if (Test-WebPageSelected $p $pageSel) { $matched.Add($p); [void]$found.Add($p) }
    }
    $planByVersion[$v] = @($matched)
    $pagesByVersion[$v] = $matched.Count
  }
  $missing = @($pageSel | Where-Object { -not $found.Contains($_) })
  if ($missing.Count -gt 0) {
    Stop-Run ("page not in __list-<version>.json: " + (($missing | ForEach-Object { "'$_'" }) -join ', '))
  }
  Say ("WEB-CTS: pages selected={0} per version" -f $pageSel.Count)
} else {
  try { $select = Get-SelectPlan $tableBuild.Table -Groups $Groups -All:$All -Modules $Modules -Changed $changedList -Have @($Suite, $Backend) }
  catch { Stop-Run "selection failed: $_" }
  if ($select.Exit -ne 0) { Stop-Run $select.Error }
  foreach ($l in (Format-SelectPlan $select)) { Say $l }
  $selNames = @($select.Items | Where-Object { $_['Selected'] } | ForEach-Object { $_['Name'] })

  # 每个版本实际要跑的组（组名在清单里出现过的才算）
  foreach ($v in $VersionList) {
    $have = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($g in $verGroups[$v]) { [void]$have.Add($g) }
    $sel = [Collections.Generic.List[string]]::new()
    foreach ($g in $selNames) { if ($have.Contains($g)) { $sel.Add($g) } }
    $sorted = @($sel)
    [Array]::Sort($sorted, [StringComparer]::Ordinal)
    $planByVersion[$v] = $sorted
    $n = 0
    foreach ($g in $sorted) { $n += $verHist[$v][$g] }
    $pagesByVersion[$v] = $n
  }
}

if ($Plan) {
  foreach ($v in $VersionList) {
    if ($pageSel.Count -gt 0) {
      Say ("PLAN {0}: pages={1} of {2} (by page)" -f $v, $pagesByVersion[$v], $verTotal[$v])
    } else {
      Say ("PLAN {0}: groups={1} {2}={3} of {4}" -f $v, $planByVersion[$v].Count,
        $(if ($Suite -eq 'webgl') { 'pages' } else { 'case_files' }), $pagesByVersion[$v], $verTotal[$v])
    }
  }
  Say ("WEB-CTS: plan suite={0} versions={1} workdir={2}" -f $Suite, ($VersionList -join ','), $WorkDir)
  exit 0
}

# 会话 0 不启动 Edge，按输入错误的退出码结束（-Plan 不启动 Edge，放在它之后）。
$sessionStop = Get-WebSessionStop ([Diagnostics.Process]::GetCurrentProcess().SessionId)
if ($sessionStop) {
  Say $sessionStop
  exit 1
}

# ---- 本地服务 -------------------------------------------------------------------------------------------------------------
$name = "webcts-$Suite"
$prefix = "http://+:80/Temporary_Listen_Addresses/$name/"
$base = "http://localhost/Temporary_Listen_Addresses/$name/"
$suffix = if ($Reference) { '-ref' } else { '' }
$page = if ($Suite -eq 'webgl') { 'webgl-runner.html' } else { 'webgpu-runner.html' }
if (-not (Test-Path -LiteralPath (Join-Path $Kit $page) -PathType Leaf)) { Stop-Run "kit is incomplete: $(Join-Path $Kit $page) missing" }
$St = [hashtable]::Synchronized(@{ Last = [DateTime]::UtcNow; Current = @{}; Up = $false; Err = ''; Stop = $false; Req = 0 })

# 服务脚本不用 param 块：它要接在 Resolve-KitPath 的定义之后运行，而 param 块只能是脚本的第一条语句，
# 所以参数按位置从 $args 取（顺序见下面的 AddArgument）。
$server = {
  $Root, $Work, $Prefix, $Name, $Suffix, $St = $args
  $utf8 = [Text.UTF8Encoding]::new($false)
  $mime = @{ '.html' = 'text/html; charset=utf-8'; '.htm' = 'text/html; charset=utf-8'; '.js' = 'text/javascript; charset=utf-8'; '.mjs' = 'text/javascript; charset=utf-8';
    '.css' = 'text/css'; '.json' = 'application/json'; '.txt' = 'text/plain; charset=utf-8'; '.png' = 'image/png'; '.jpg' = 'image/jpeg'; '.jpeg' = 'image/jpeg';
    '.gif' = 'image/gif'; '.bmp' = 'image/bmp'; '.webp' = 'image/webp'; '.svg' = 'image/svg+xml'; '.ico' = 'image/x-icon'; '.mp4' = 'video/mp4'; '.m4v' = 'video/mp4';
    '.webm' = 'video/webm'; '.ogv' = 'video/ogg'; '.ogg' = 'audio/ogg'; '.mp3' = 'audio/mpeg'; '.wav' = 'audio/wav'; '.wasm' = 'application/wasm'; '.xml' = 'text/xml';
    '.vert' = 'text/plain'; '.frag' = 'text/plain'; '.glsl' = 'text/plain'; '.wgsl' = 'text/plain'; '.map' = 'application/json' }
  $l = [Net.HttpListener]::new()
  try { $l.Prefixes.Add($Prefix); $l.Start(); $St.Up = $true } catch { $St.Err = "$($_.Exception.GetType().Name): $($_.Exception.Message)"; return }
  $pre = "/Temporary_Listen_Addresses/$Name/"
  while (-not $St.Stop) {
    try { $ctx = $l.GetContext() } catch { break }
    $res = $ctx.Response
    try {
      $req = $ctx.Request
      $St.Req++
      $path = [Uri]::UnescapeDataString($req.Url.AbsolutePath)
      $rel = if ($path.StartsWith($pre)) { $path.Substring($pre.Length) } else { $path.TrimStart('/') }
      $res.Headers['Cache-Control'] = 'no-store'
      if ($req.HttpMethod -eq 'POST' -and $rel.StartsWith('__')) {
        $St.Last = [DateTime]::UtcNow
        $sr = [IO.StreamReader]::new($req.InputStream, $utf8); $body = $sr.ReadToEnd(); $sr.Close()
        $v = ''; try { $v = ($body | ConvertFrom-Json).version } catch {}
        $stamp = (Get-Date -Format 's')
        switch ($rel) {
          '__start' { $St.Current[$v] = $body }
          '__result' { [IO.File]::AppendAllText((Join-Path $Work "results-$v$Suffix.jsonl"), $body.Replace("`n", ' ') + "`n", $utf8); $St.Current[$v] = $null }
          '__info' { [IO.File]::AppendAllText((Join-Path $Work 'info.jsonl'), "{`"t`":`"$stamp`",`"body`":" + $body.Replace("`n", ' ') + "}`n", $utf8) }
          '__finish' { [IO.File]::WriteAllText((Join-Path $Work "finished-$v$Suffix.txt"), "$stamp $body`n", $utf8) }
        }
        $b = $utf8.GetBytes('ok'); $res.ContentType = 'text/plain'; $res.OutputStream.Write($b, 0, $b.Length)
      } elseif ($rel -eq '__done') {
        $St.Last = [DateTime]::UtcNow
        $v = $req.QueryString['version']
        $f = Join-Path $Work "results-$v$Suffix.jsonl"
        # 按正则取 "url" 字段（WebGPU 有几十万行，逐行 ConvertFrom-Json 太慢）；JSON 里只会出现 \" 与 \\ 两种转义
        $urls = [Collections.Generic.List[string]]::new()
        if (Test-Path -LiteralPath $f) {
          foreach ($line in [IO.File]::ReadAllLines($f)) {
            $m = [regex]::Match($line, '"url":"((?:[^"\\]|\\.)*)"')
            if ($m.Success) { $urls.Add($m.Groups[1].Value.Replace('\"', '"').Replace('\\', '\')) }
          }
        }
        $b = $utf8.GetBytes(($urls -join "`n")); $res.ContentType = 'text/plain'; $res.OutputStream.Write($b, 0, $b.Length)
      } else {
        $St.Last = [DateTime]::UtcNow
        $full = Resolve-KitPath -Root $Root -Work $Work -RelPath $rel
        if (-not $full) {
          $res.StatusCode = 404
        } else {
          $ext = [IO.Path]::GetExtension($full).ToLowerInvariant()
          $res.ContentType = if ($mime.ContainsKey($ext)) { $mime[$ext] } else { 'application/octet-stream' }
          $res.Headers['Accept-Ranges'] = 'bytes'
          $fs = [IO.File]::OpenRead($full)
          try {
            $len = $fs.Length; $start = 0; $end = $len - 1
            $rg = $req.Headers['Range']
            if ($rg -and $rg -match '^bytes=(\d*)-(\d*)$' -and $len -gt 0) {
              if ($Matches[1]) { $start = [int64]$Matches[1] }
              if ($Matches[2]) { $end = [Math]::Min([int64]$Matches[2], $len - 1) }
              if (-not $Matches[1] -and $Matches[2]) { $start = [Math]::Max(0, $len - [int64]$Matches[2]); $end = $len - 1 }
              $res.StatusCode = 206
              $res.Headers['Content-Range'] = "bytes $start-$end/$len"
            }
            $res.ContentLength64 = $end - $start + 1
            if ($req.HttpMethod -ne 'HEAD') {
              $fs.Position = $start
              $buf = [byte[]]::new(65536); $left = $end - $start + 1
              while ($left -gt 0) { $n = $fs.Read($buf, 0, [int][Math]::Min($buf.Length, $left)); if ($n -le 0) { break }; $res.OutputStream.Write($buf, 0, $n); $left -= $n }
            }
          } finally { $fs.Close() }
        }
      }
    } catch { try { $res.StatusCode = 500 } catch {} }
    finally { try { $res.Close() } catch {} }
  }
  try { $l.Stop(); $l.Close() } catch {}
}

# 服务在单独的 runspace 里跑：把 Resolve-KitPath 的定义拼在服务脚本前面，两处只有一份实现
$fnText = "function Resolve-KitPath {`n" + ${function:Resolve-KitPath}.ToString() + "`n}`n"
$rs = [runspacefactory]::CreateRunspace(); $rs.Open()
$ps = [powershell]::Create(); $ps.Runspace = $rs
[void]$ps.AddScript($fnText + $server).AddArgument($Kit).AddArgument($WorkDir).AddArgument($prefix).AddArgument($name).AddArgument($suffix).AddArgument($St)
$h = $ps.BeginInvoke()
for ($i = 0; $i -lt 50 -and -not $St.Up -and -not $St.Err; $i++) { Start-Sleep -Milliseconds 200 }
if (-not $St.Up) { Stop-Run "server failed on $prefix : $($St.Err)" }
Say "server up at $prefix kit $Kit work $WorkDir results suffix '$suffix'"

# 停服务：先置停止标记，再发一个请求把 GetContext 从阻塞里唤醒；不发请求时服务线程一直停在 GetContext 上，
# 进程退不掉，端口与这个前缀一直被占着（下一次运行报 prefix conflicts with an existing registration）。
function Stop-WebServer {
  $St.Stop = $true
  try { Invoke-WebRequest -Uri ($base + '__ping') -TimeoutSec 5 -UseBasicParsing | Out-Null } catch {}
}

# ---- Edge 看护 ------------------------------------------------------------------------------------------------------------
$prof = Join-Path $WorkDir 'edge-profile'
# 停掉这个配置目录下的 Edge，并等到进程真的退出（否则下一个 Edge 抢不到配置目录的锁，直接退出）
function Stop-OurEdge {
  Get-CimInstance Win32_Process -Filter "Name='msedge.exe'" | Where-Object { $_.CommandLine -and $_.CommandLine.Contains($prof) } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
  for ($i = 0; $i -lt 30; $i++) {
    $alive = @(Get-CimInstance Win32_Process -Filter "Name='msedge.exe'" | Where-Object { $_.CommandLine -and $_.CommandLine.Contains($prof) })
    if ($alive.Count -eq 0) { return }
    Start-Sleep -Seconds 1
  }
}

# info.jsonl 里第 $Skip 行起的新记录，取渲染器串（WebGL）、适配器信息（WebGPU）或驱动页写下的错误；
# 解析不了的行跳过。字段名放在前面，日志里能看出是哪一项。
function Get-InfoTexts {
  param([string]$File, [int]$Skip)
  if (-not (Test-Path -LiteralPath $File)) { return @() }
  $lines = [IO.File]::ReadAllLines($File)
  $out = [Collections.Generic.List[string]]::new()
  for ($i = $Skip; $i -lt $lines.Count; $i++) {
    if (-not $lines[$i].Trim()) { continue }
    try { $o = $lines[$i] | ConvertFrom-Json } catch { continue }
    $b = $o.body
    foreach ($k in @('renderer', 'adapter', 'error')) {
      if (-not $b.PSObject.Properties[$k]) { continue }
      $t = [string]$b.PSObject.Properties[$k].Value
      if ($t) { $out.Add("$k=$t"); break }
    }
  }
  return @($out)
}

if ($Backend -eq 'd3d12') { $env:RK_D3D12 = '1' } else { Remove-Item Env:RK_D3D12 -ErrorAction SilentlyContinue }

$infoFile = Join-Path $WorkDir 'info.jsonl'
$launchTotal = 0
$relaunches = 0
$rc = 0
$reused = 0
$adapters = 0
$resBase = @{}
$launchesByVersion = @{}
$adapterByVersion = @{}

# 上一轮的产物挪进 <工作目录>\stale-<时刻>\（取一次时刻与目录名，同一轮的所有版本共用一个目录）。
# 只挪成功、清空、校验、不覆盖：被挪走的文件是证据，不删。留最近 5 个 stale 目录，板上反复跑不至于把盘写满。
$staleDir = ''
function Move-StaleRound {
  param([Parameter(Mandatory)][string]$Version)
  $stale = @((Join-Path $WorkDir "finished-$Version$suffix.txt"),
    (Join-Path $WorkDir "results-$Version$suffix.jsonl"), $infoFile) |
    Where-Object { Test-Path -LiteralPath $_ -PathType Leaf }
  # 没有上一轮的产物时什么都不建：空工作目录第一次跑不会留下空目录。
  if (@($stale).Count -eq 0) { return @() }
  if (-not $script:staleDir) {
    $d = Join-Path $WorkDir (Get-WebStaleName (Get-Date))
    New-Item -ItemType Directory -Force $d | Out-Null
    $script:staleDir = $d
    $old = @(Get-ChildItem -LiteralPath $WorkDir -Directory -Filter 'stale-*' | Sort-Object Name)
    foreach ($x in @($old | Where-Object { $_.FullName -ne $d } | Select-Object -First ([Math]::Max(0, $old.Count - 5)))) {
      Remove-Item -LiteralPath $x.FullName -Recurse -Force -ErrorAction SilentlyContinue
    }
  }
  $moved = [Collections.Generic.List[string]]::new()
  foreach ($f in @($stale)) {
    try {
      Move-Item -LiteralPath $f -Destination (Join-Path $script:staleDir ([IO.Path]::GetFileName($f))) -Force
      $moved.Add([IO.Path]::GetFileName($f))
    } catch { Say "warning: could not move $f into $script:staleDir : $_" }
  }
  # 不写 `, @($moved)`：调用方用 @(Move-StaleRound $v) 收，逗号会把它变成一层比对的单元素数组。
  return $moved.ToArray()
}

foreach ($v in $VersionList) {
  $planFile = Join-Path $WorkDir "__plan-$v.json"
  $planJson = ConvertTo-Json -InputObject ([string[]]$planByVersion[$v]) -Compress
  [IO.File]::WriteAllText($planFile, $planJson + "`n", $utf8)
  $fin = Join-Path $WorkDir "finished-$v$suffix.txt"
  $resFile = Join-Path $WorkDir "results-$v$suffix.jsonl"
  # 计划戳把这一轮要跑的东西定下来：换 -Pages、-Limit、选组或参照之后，上一轮的 finished 不再算同一份计划。
  $stampFile = Join-Path $WorkDir "__plan-stamp-$v$suffix.txt"
  $planStamp = Get-WebPlanStamp -Key @("suite=$Suite", "version=$v", "ref=$($Reference.IsPresent)",
    "backend=$Backend", "compat=$($Compat.IsPresent)", "limit=$Limit", "stall=$StallSec",
    "by=$(if ($pageSel.Count -gt 0) { 'page' } else { 'group' })") -Items @([string[]]$planByVersion[$v])
  $storedStamp = ''
  if (Test-Path -LiteralPath $stampFile -PathType Leaf) {
    $first = @(([IO.File]::ReadAllText($stampFile)).Trim() -split '\s+' | Where-Object { $_ })
    if ($first.Count -gt 0) { $storedStamp = $first[0] }
  }
  $action = Get-WebRoundAction -Resume:$Resume -StoredStamp $storedStamp -NowStamp $planStamp -Finished:(Test-Path -LiteralPath $fin -PathType Leaf)
  $resBase[$v] = 0
  if ($action -eq 'reuse') {
    # 一页都不跑：把上一轮的时刻与行数写清楚，末行写 skip、以 3 退出（SKIP，不是跑完）。
    $when = ''
    $body = ''
    try {
      $t = @(([IO.File]::ReadAllText($fin)).Trim() -split '\s+' | Where-Object { $_ })
      if ($t.Count -gt 0) { $when = $t[0] }
      if ($t.Count -gt 1) { $body = (@($t | Select-Object -Skip 1) -join ' ') }
    } catch { }
    $n = if (Test-Path -LiteralPath $resFile -PathType Leaf) { ([IO.File]::ReadAllLines($resFile)).Count } else { 0 }
    $resBase[$v] = $n
    Say (Format-WebReusedLine -When $when -Version $v -Results $n -WorkDir $WorkDir)
    if ($body) { Say ("REUSED finished line: {0}" -f $body) }
    $reused++
    continue
  }
  if ($action -eq 'run-plan-changed' -or $action -eq 'run-plan-unknown') {
    $why = if ($action -eq 'run-plan-changed') { "plan changed: stored '$storedStamp', this round '$planStamp'" }
    else { "no plan stamp in $stampFile, so the finished marker proves nothing about this plan" }
    Say ("finished marker ignored ({0}); running version {1} again" -f $why, $v)
  }
  if ($action -in @('fresh', 'run-plan-changed', 'run-plan-unknown')) {
    $moved = @(Move-StaleRound $v)
    if ($moved.Count -gt 0) {
      Say ("FRESH moved {0} file(s) of a previous round to {1}: {2} (a fresh round never counts an earlier round as this one)" -f
        $moved.Count, $staleDir, ($moved -join ', '))
    }
  }
  if ($action -eq 'resume-partial') {
    $n = if (Test-Path -LiteralPath $resFile -PathType Leaf) { ([IO.File]::ReadAllLines($resFile)).Count } else { 0 }
    $resBase[$v] = $n
    Say ("RESUME version={0} results={1} from an earlier round in {2} (-Resume: the driver page skips the urls already recorded)" -f $v, $n, $WorkDir)
  }
  [IO.File]::WriteAllText($stampFile, ("{0} {1}`n" -f $planStamp, (Get-Date -Format 's')), $utf8)
  if ($pageSel.Count -gt 0) {
    Say ("version {0}: plan by page pages={1} of {2}" -f $v, $pagesByVersion[$v], $verTotal[$v])
  } else {
    Say ("version {0}: plan groups={1} {2}={3}" -f $v, $planByVersion[$v].Count,
      $(if ($Suite -eq 'webgl') { 'pages' } else { 'case_files' }), $pagesByVersion[$v])
  }
  $launch = 0
  $adapterDone = $false
  while (-not (Test-Path -LiteralPath $fin)) {
    $launch++
    $launchTotal++
    if ($launch -gt 1) { $relaunches++ }
    Stop-OurEdge
    $St.Last = [DateTime]::UtcNow
    $q = "?version=$v&ref=" + $(if ($Reference) { '1' } else { '0' }) + "&backend=$Backend&compat=" + $(if ($Compat) { '1' } else { '0' })
    if ($Limit) { $q += "&limit=$Limit" }
    $url = $base + $page + $q
    $elog = Join-Path $WorkDir ("edge-{0}{1}-{2:D3}.log" -f $v, $suffix, $launch)
    $a = Get-EdgeArgs -Suite $Suite -Reference:$Reference -Backend $Backend -AdapterLuid $AdapterLuid -LogFile $elog -UserDataDir $prof -Url $url
    $infoSkip = if (Test-Path -LiteralPath $infoFile) { ([IO.File]::ReadAllLines($infoFile)).Count } else { 0 }
    $resFile = Join-Path $WorkDir "results-$v$suffix.jsonl"
    $resSkip = if (Test-Path -LiteralPath $resFile) { ([IO.File]::ReadAllLines($resFile)).Count } else { 0 }
    $p = Start-Process -FilePath $Edge -ArgumentList $a -PassThru
    Say "launch $v #$launch pid $($p.Id) $url"
    if (-not $adapterDone) {
      # 只在「这一轮起的那个配置目录下一个 Edge 都不剩」时才放弃：起的 msedge.exe 把页交给同目录下的另一个
      # 进程后自己先退出（开发板上 3 s 就退了，包 30.26.1214.921），页却照常跑完、info 行照常上报。
      # 只看 $p.HasExited 会在这里白等，adapter: 行就永远不出现。
      $shown = ''
      $edgeLeft = 0
      for ($w = 0; $w -lt $AdapterWaitSec; $w++) {
        Start-Sleep -Seconds 1
        $texts = @(Get-InfoTexts $infoFile $infoSkip)
        if ($texts.Count -gt 0) { $shown = $texts[0]; break }
        if ($p.HasExited) {
          $edgeLeft = @(Get-CimInstance Win32_Process -Filter "Name='msedge.exe'" |
              Where-Object { $_.CommandLine -and $_.CommandLine.Contains($prof) }).Count
          if ($edgeLeft -eq 0) { break }
        }
      }
      if ($shown) {
        $adapterDone = $true
        $adapterByVersion[$v] = $shown
        $adapters++
        Say "adapter: $shown"
        if (-not (Test-WebRenderer $shown $ExpectRenderer)) {
          Stop-OurEdge
          Stop-WebServer
          # 适配器不符时把这次刚起的一轮留下的结果与 finished 标记撤掉，免得下次运行按错的适配器的结果跳过
          if (Test-Path -LiteralPath $fin) { Remove-Item -LiteralPath $fin -Force }
          if (Test-Path -LiteralPath $resFile) {
            if ($resSkip -le 0) { Remove-Item -LiteralPath $resFile -Force }
            else {
              $keep = [IO.File]::ReadAllLines($resFile)[0..($resSkip - 1)]
              [IO.File]::WriteAllText($resFile, (($keep -join "`n") + "`n"), $utf8)
            }
          }
          $why2 = if ($shown.StartsWith('error=')) { 'page-error' } else { 'adapter-mismatch' }
          Say ("WEB-CTS: stop reason={0} suite={1} version={2} got=""{3}"" expect=""{4}""" -f $why2, $Suite, $v, $shown, $ExpectRenderer)
          exit 1
        }
      } else {
        # 放弃时的读数写出来：等了多少秒、起的那个进程退了没有、这个配置目录下还有几个 Edge。
        # 重起一次再等（$adapterDone 仍为 false）；整轮一次都没等到时下面写 adapter: not seen 并以 4 退出。
        Say ("adapter: no info line within {0} s on launch #{1}; edge-exited={2} msedge-left={3}; check again on the next launch" -f
          $AdapterWaitSec, $launch, $p.HasExited, $edgeLeft)
      }
    }
    $why = ''
    while ($true) {
      Start-Sleep -Seconds 10
      if (Test-Path -LiteralPath $fin) { break }
      if ($p.HasExited) {
        $alive = @(Get-CimInstance Win32_Process -Filter "Name='msedge.exe'" | Where-Object { $_.CommandLine -and $_.CommandLine.Contains($prof) })
        if ($alive.Count -eq 0) { $why = 'browser-exit'; break }
      }
      if (([DateTime]::UtcNow - $St.Last).TotalSeconds -gt $StallSec) { $why = 'stall'; break }
    }
    Stop-OurEdge
    if (Test-Path -LiteralPath $fin) { Say "version $v finished after $launch launch(es); requests $($St.Req)"; break }
    # 当前条目必须记一行：驱动页写的 __start 字段可能不全，StrictMode 下直接取 $c.index 会抛异常，
    # 异常被吞掉就什么都不记，同一条用例会被反复重跑。缺的字段写空值，原因写进 msgs，仍然记一行。
    $cur = $St.Current[$v]
    if ($cur) {
      $c = $null
      try { $c = $cur | ConvertFrom-Json } catch { }
      $msgs = [Collections.Generic.List[string]]::new()
      $msgs.Add("supervisor: $why, Edge relaunched")
      $idx = ''
      $curl = ''
      if ($c -isnot [pscustomobject]) {
        $msgs.Add('supervisor: __start entry unreadable, index and url left empty')
      } else {
        $miss = [Collections.Generic.List[string]]::new()
        if ($c.PSObject.Properties['index']) { $idx = [string]$c.index } else { $miss.Add('index') }
        if ($c.PSObject.Properties['url']) { $curl = [string]$c.url } else { $miss.Add('url') }
        if ($miss.Count -gt 0) { $msgs.Add('supervisor: __start entry has no ' + ($miss -join ', ') + ', left empty') }
      }
      $line = ([ordered]@{ version = $v; index = $idx; url = $curl; status = $why; how = $why; pass = 0; fail = 0; skip = 0; ms = 0; msgs = @($msgs) } | ConvertTo-Json -Compress)
      [IO.File]::AppendAllText((Join-Path $WorkDir "results-$v$suffix.jsonl"), $line + "`n", $utf8)
      Say "$why during '$curl' (index '$idx'); recorded and relaunching"
      $St.Current[$v] = $null
    } else { Say "$why with no page in flight; relaunching" }
    if ($launch -ge 400) { Say "too many relaunches for $v, giving up this version"; $rc = 2; break }
    Start-Sleep -Seconds 5
  }
  $launchesByVersion[$v] = $launch
  if ($rc -ne 0) { break }
}
Stop-WebServer

# 一页都不跑的那种轮次（-Resume 遇到已跑完的结果）不以 done 收尾：写完 REUSED 就是 SKIP，退出码 3。
if ($reused -gt 0 -and $reused -eq $VersionList.Count) {
  Say ("WEB-CTS: skip reason=reused versions={0} workdir={1} (-Resume or a finished marker from an earlier round; nothing ran this round, so no adapter: line either)" -f
    ($VersionList -join ','), $WorkDir)
  exit 3
}

# 真跑了却整轮没见到 info 行：写出来并以 4 退出，免得判据把这个算成驱动的适配器不对。
foreach ($v in $VersionList) {
  $nv = if ($launchesByVersion.ContainsKey($v)) { [int]$launchesByVersion[$v] } else { 0 }
  if ($nv -gt 0 -and -not $adapterByVersion.ContainsKey($v)) {
    Say ("adapter: not seen in {0} launch(es) for version {1}; the renderer is unconfirmed by this round (page results above still stand)" -f $nv, $v)
    if ($rc -eq 0) { $rc = 4 }
  }
}

$results = 0
$total = 0
foreach ($v in $VersionList) {
  $f = Join-Path $WorkDir "results-$v$suffix.jsonl"
  if (Test-Path -LiteralPath $f -PathType Leaf) {
    $n = ([IO.File]::ReadAllLines($f)).Count
    $total += $n
    $base = if ($resBase.ContainsKey($v)) { [int]$resBase[$v] } else { 0 }
    $results += [Math]::Max(0, $n - $base)
  }
}
Say (("WEB-CTS: done suite={0} versions={1} results={2} relaunches={3} workdir={4} total={5} reused={6} adapters={7}") -f $Suite,
  ($VersionList -join ','), $results, $relaunches, $WorkDir, $total, $reused, $adapters)
exit $rc
