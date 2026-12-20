# test-vmon-identity.ps1：电脑上核对虚拟显示器的固定标识：每台的 ContainerId 与连接器号只取自驱动里的常量表，
#   不随开机、宿主进程或适配器变化；ccd-topo.ps1 按同一张表把 ContainerId 认成 connector-<n>。
#   "重启前后标识相同"不靠开发板整板重启来证明，由源码与开发板实测的读数核对：
#   1. idd\rk3588idd.cpp 的 kMonitorContainerIds 有 4 项，第 i 项末字节 0x50 + i，其余字节相同；
#   2. ccd-topo.ps1 的 $IddContainers 与上表逐项相同，第 i 项认作 connector-i；
#   3. CreateMonitor 把 ContainerId 取 kMonitorContainerIds[Slot]、ConnectorIndex 取 Slot，驱动代码里没有 CoCreateGuid
#      之类按次生成的标识（注释除外）；
#   4. 开发板实测的拓扑读数（整板重启前后、另一天的一次到达）：idd identity 行的 container 与 connector 都等于表的第 0 项，
#      而适配器 LUID 每次不同。
#   只读源码与写在本文件里的开发板读数，不碰注册表、设备与开发板。由 idd\test\run.ps1 调用。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VDP-DRV-MON-SLOT
<#
.EXAMPLE
  pwsh -NoProfile -File idd\test\test-vmon-identity.ps1
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$script:checks = 0
function Assert-Equal($Actual, $Expected, [string]$Name) {
  $script:checks++
  if ($Actual -cne $Expected) { throw "$Name`: expected [$Expected], got [$Actual]" }
}

# 去掉 // 注释与 /* */ 注释，只留代码（字符串里没有这两种记号，表与函数体足够用）。
function Get-CodeOnly([string]$Text) {
  $t = [regex]::Replace($Text, '/\*.*?\*/', '', [Text.RegularExpressions.RegexOptions]::Singleline)
  [regex]::Replace($t, '//[^\r\n]*', '')
}

$cpp = Get-CodeOnly ([IO.File]::ReadAllText((Join-Path $repo 'idd\rk3588idd.cpp')))
$topo = [IO.File]::ReadAllText((Join-Path $repo 'idd\ccd-topo.ps1'))

# 1. 驱动的常量表，按 GUID 的 D 格式写出。
$m = [regex]::Match($cpp, 'static const GUID kMonitorContainerIds\[rkidd::kSlotCount\] = \{(?<body>.*?)\};', 'Singleline')
Assert-Equal $m.Success $true 'kMonitorContainerIds table found'
$driver = @(foreach ($g in [regex]::Matches($m.Groups['body'].Value,
      '\{\s*0x(?<a>[0-9a-fA-F]{8}),\s*0x(?<b>[0-9a-fA-F]{4}),\s*0x(?<c>[0-9a-fA-F]{4}),\s*\{(?<d>[^}]*)\}\s*\}')) {
    $d = @($g.Groups['d'].Value -split ',' | ForEach-Object { $_.Trim() -replace '^0x', '' })
    if ($d.Count -ne 8) { throw "kMonitorContainerIds entry has $($d.Count) tail bytes, want 8: $($g.Value)" }
    ('{0}-{1}-{2}-{3}{4}-{5}{6}{7}{8}{9}{10}' -f $g.Groups['a'].Value, $g.Groups['b'].Value, $g.Groups['c'].Value,
      $d[0], $d[1], $d[2], $d[3], $d[4], $d[5], $d[6], $d[7]).ToLowerInvariant()
  })
Assert-Equal $driver.Count 4 'kMonitorContainerIds entries'
for ($i = 0; $i -lt 4; $i++) {
  Assert-Equal $driver[$i].Substring(34) ('{0:x2}' -f (0x50 + $i)) "slot $i ContainerId last byte"
  Assert-Equal $driver[$i].Substring(0, 34) $driver[0].Substring(0, 34) "slot $i ContainerId shares the other bytes"
}

# 2. ccd-topo.ps1 的表与驱动逐项相同。
$t = [regex]::Match($topo, '\$IddContainers = @\{(?<body>.*?)\}', 'Singleline')
Assert-Equal $t.Success $true 'ccd-topo IddContainers table found'
$map = @{}
foreach ($e in [regex]::Matches($t.Groups['body'].Value, "'(?<g>[0-9a-f-]{36})' = 'connector-(?<n>\d)'")) { $map[$e.Groups['g'].Value] = [int]$e.Groups['n'].Value }
Assert-Equal $map.Count 4 'ccd-topo IddContainers entries'
for ($i = 0; $i -lt 4; $i++) {
  Assert-Equal $map.ContainsKey($driver[$i]) $true "ccd-topo knows slot $i ContainerId $($driver[$i])"
  Assert-Equal $map[$driver[$i]] $i "ccd-topo reads slot $i ContainerId as connector-$i"
}

# 3. 建台时按台号取表、连接器号就是台号；没有按次生成的 GUID。
$c = [regex]::Match($cpp, 'void IndirectDeviceContext::CreateMonitor\(uint32_t Slot\)\s*\{(?<body>.*?)IddCxMonitorCreate\(', 'Singleline')
Assert-Equal $c.Success $true 'CreateMonitor found'
$body = $c.Groups['body'].Value
Assert-Equal ([regex]::Matches($body, 'MonitorInfo\.MonitorContainerId\s*=\s*kMonitorContainerIds\[Slot\];').Count) 1 'ContainerId comes from the table by slot'
Assert-Equal ([regex]::Matches($body, 'MonitorInfo\.ConnectorIndex\s*=\s*Slot;').Count) 1 'connector index is the slot'
Assert-Equal ([regex]::Matches($cpp, 'MonitorContainerId\s*=').Count) 1 'ContainerId is assigned in one place'
Assert-Equal ([regex]::Matches($cpp, '\b(CoCreateGuid|UuidCreate|UuidCreateSequential)\s*\(').Count) 0 'no per-boot generated GUID'

# 4. 开发板实测（ccd-topo -Mode query 的 idd identity 行，原样）：整板重启前后与另一天的一次到达，标识都是表的
#    第 0 项、connector-0；适配器 LUID 三次都不同（每次开机或宿主重建都是新适配器）。
$board = @(
  '[2026-12-05 16:58:36.018] idd identity[1] adapter=00000000:02DCA372 source=0 target=256 position=(1920,0) monitorPath=\\?\DISPLAY#RKT0E04#4&c4d6c53&0&UID256#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7} container=b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a50 connector=connector-0'
  '[2026-12-05 17:01:38.717] idd identity[1] adapter=00000000:000156EE source=0 target=256 position=(1920,0) monitorPath=\\?\DISPLAY#RKT0E04#4&c4d6c53&0&UID256#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7} container=b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a50 connector=connector-0'
  '[2026-12-06 03:12:00.986] idd identity[1] adapter=00000000:031A0D1D source=0 target=256 position=(1920,0) monitorPath=\\?\DISPLAY#RKT0E04#4&c4d6c53&0&UID256#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7} container=b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a50 connector=connector-0'
)
$luids = @()
foreach ($l in $board) {
  if ($l -cnotmatch ' adapter=(?<luid>\S+) .* container=(?<c>\S+) connector=(?<n>\S+)$') { throw "board identity line does not parse: $l" }
  Assert-Equal $Matches['c'] $driver[0] 'board ContainerId is table entry 0'
  Assert-Equal $Matches['n'] 'connector-0' 'board connector is connector-0'
  $luids += $Matches['luid']
}
Assert-Equal (@($luids | Sort-Object -Unique).Count) 3 'board adapter LUIDs differ while the identity stays'

Write-Host "PASS vmon-identity: $script:checks checks"
