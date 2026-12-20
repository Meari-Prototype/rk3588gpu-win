# 按板上 CTS 包的 vk-default\rasterization.txt 生成“应用直接画的线”的逐行字面用例清单。
# 用途：CTS 的 caselist 按行原样写进批次、通配不展开，所以要把用例名逐条展开成字面行再交给
# tools\cts\run-deqp-vk.ps1。清单同时是开发板切片 VK-RAST-FILL:app-lines 在本机上的对照：切片在板上按
# 同一套规则（用例名以 dEQP-VK.rasterization. 开头、名字里带 line，剔除组 culling.* 与深度偏移组 depth_bias.* 除外）
# 生成，两者逐字节相同。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（在电脑上，CTS 包可以是开发板上 C:\cts 下含 deqp-vk.exe 与 vk-default.txt 的那一份拷贝）：
#   pwsh -NoProfile -File make-line-caselist.ps1 -PkgDir <CTS 包目录> -Out <清单文件>
#   pwsh -NoProfile -File make-line-caselist.ps1 -PkgDir <CTS 包目录> -Out <清单文件> -Check
# -Check 只重新生成并与已有清单逐字节比较：相同写 CASELIST check identical 并以 0 退出，
# 不同写 CASELIST check differs 并以 1 退出，清单不存在写 CASELIST-MISSING 并以 3 退出。
# 写法与运行参数见同目录 testing.md 的“应用直接画的线”一节。
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$PkgDir,
  [Parameter(Mandatory = $true)][string]$Out,
  [switch]$Check
)
$ErrorActionPreference = 'Stop'
$src = Join-Path $PkgDir 'vk-default\rasterization.txt'
if (-not (Test-Path -LiteralPath $src -PathType Leaf)) { 'CASELIST-MISSING ' + $src; exit 3 }
# 规则：dEQP-VK.rasterization. 开头、名字里带 line 的用例。剔除组 culling.* 已由切片 strip-cull 判、结论在 Polygon mode
# 一侧；深度偏移组 depth_bias.* 里带 line 的用例画的是多边形模式的线，由 depth_bias 一组判；两组都排除。
# line 既出现在组名上（line_stipple、line_width 一类）也出现在用例名上，两种都收。
$re = [regex]'^dEQP-VK\.rasterization\.(?!culling\.|depth_bias\.)\S*line'
$seen = [Collections.Generic.HashSet[string]]::new()
$cases = [Collections.Generic.List[string]]::new()
foreach ($l in [IO.File]::ReadAllLines($src)) {
  $t = $l.Trim()
  if ($t.Length -gt 0 -and $re.IsMatch($t) -and $seen.Add($t)) { $cases.Add($t) }
}
if ($cases.Count -lt 1) {
  # 空清单说明过滤规则与这个 CTS 包对不上（组名改了，或者分组文件不是用例清单；vk-default.txt 本身只是索引），不写空文件。
  'CASELIST cases=0 note=no dEQP-VK.rasterization.*line* case in ' + $src
  exit 4
}
# 编码固定 ASCII、换行固定 CRLF、次序保持 rasterization.txt 的次序：同一个包重跑逐字节相同。
$bytes = [Text.Encoding]::ASCII.GetBytes((($cases -join "`r`n") + "`r`n"))
if ($Check) {
  if (-not (Test-Path -LiteralPath $Out -PathType Leaf)) { 'CASELIST-MISSING ' + $Out; exit 3 }
  $sha = [Security.Cryptography.SHA256]
  $a = [Convert]::ToHexString($sha::HashData([IO.File]::ReadAllBytes($Out)))
  $b = [Convert]::ToHexString($sha::HashData([byte[]]$bytes))
  if ($a -eq $b) { 'CASELIST check identical cases=' + $cases.Count + ' sha256=' + $b; exit 0 }
  'CASELIST check differs cases=' + $cases.Count + ' out_sha256=' + $a + ' new_sha256=' + $b
  exit 1
}
[IO.File]::WriteAllBytes($Out, $bytes)
'CASELIST cases=' + $cases.Count + ' out=' + $Out
foreach ($c in $cases) { 'CASE ' + $c }
exit 0
