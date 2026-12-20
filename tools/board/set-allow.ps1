# 改 DriverStore 里 D3D 用户态驱动旁的 rk_umd_deny.txt（拒绝名单）。缺省放行：-List 给的是要拦的进程
# （或 `*` 拦所有）。文件名沿用 set-allow.ps1 不改，避免板上已有的副本与文档里的命令失效。
# 做法照 resident-recover.ps1 的 Set-Deny：先备份到 C:\rock5t\gpu\backup\，takeown /A + icacls 给 Administrators
# 完全控制，ASCII 写入。
# 用法：set-allow.ps1 -List 'explorer.exe;SearchHost.exe'          （分号分隔，每项写一行）
#       set-allow.ps1 -List '*'                                     （拒绝所有进程 = 停用本驱动的 D3D 侧）
# 注：-List 取单个字符串再按分号拆；经 ssh 的 pwsh -File 传 [string[]] 会变成一整串
# 文档：D3D-LOAD-ALLOW
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param([Parameter(Mandatory)][string]$List)
$Entries = @($List.Split(';') | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$ErrorActionPreference = 'Stop'
$key = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}'
$umd = $null
foreach ($k in Get-ChildItem $key -ErrorAction SilentlyContinue) {
    $p = Get-ItemProperty $k.PSPath -ErrorAction SilentlyContinue
    if ("$($p.MatchingDeviceId)" -like '*rkcp3005*' -and $p.UserModeDriverName) { $umd = @($p.UserModeDriverName)[0]; break }
}
if (-not $umd) { throw 'UserModeDriverName of ACPI\RKCP3005 not found' }
$deny = Join-Path (Split-Path -Parent $umd) 'rk_umd_deny.txt'
"denylist file: $deny"
"before: '" + ((Get-Content -LiteralPath $deny) -join ' | ') + "'"
$ts = Get-Date -Format 'yyyyMMdd-HHmmss'
New-Item -ItemType Directory -Force 'C:\rock5t\gpu\backup' | Out-Null
$bk = "C:\rock5t\gpu\backup\umd-deny-$ts.txt"
Copy-Item -LiteralPath $deny $bk
"backup: $bk"
& takeown.exe /F $deny /A | Out-Null
& icacls.exe $deny /grant '*S-1-5-32-544:F' | Out-Null
$text = "# set-allow.ps1 $ts (S13-100 denylist)`r`n" + (($Entries | ForEach-Object { $_.Trim() }) -join "`r`n") + "`r`n"
[IO.File]::WriteAllText($deny, $text, [Text.Encoding]::ASCII)
"after: '" + ((Get-Content -LiteralPath $deny) -join ' | ') + "'"
"note: every process not listed is accepted by default (S13-100); UMD re-reads this file on every OpenAdapter"
