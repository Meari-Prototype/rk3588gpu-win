# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param([string]$Path, [string]$Pat, [int]$Max = 40, [int]$Width = 260)
# Pat：以 '|' 分隔的模式（简单匹配，不区分大小写）
$pats = $Pat -split '\|'
Get-ChildItem -Path $Path | ForEach-Object {
  $file = $_.Name
  Select-String -LiteralPath $_.FullName -SimpleMatch -Pattern $pats | Select-Object -First $Max | ForEach-Object {
    $l = "$file : " + $_.Line
    if ($l.Length -gt $Width) { $l = $l.Substring(0, $Width) }
    $l
  }
}
