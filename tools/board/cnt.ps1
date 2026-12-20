# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param([string]$Path)
$t = Get-Content -LiteralPath $Path
"lines total     : " + $t.Count
"open flags 0x0  : " + ($t | Select-String -SimpleMatch 'flags 0x0, private' | Measure-Object).Count
"close           : " + ($t | Select-String -SimpleMatch '): close ' | Measure-Object).Count
"created         : " + ($t | Select-String -SimpleMatch '): created ' | Measure-Object).Count
"destroy         : " + ($t | Select-String -SimpleMatch '): destroy ' | Measure-Object).Count
"(resource)      : " + ($t | Select-String -SimpleMatch '(resource)' | Measure-Object).Count
"--- W lines (dedup by text after timestamp):"
$t | Where-Object { $_ -match '^\[\s*[\d.]+\] W ' } | ForEach-Object { ($_ -replace '^\[\s*[\d.]+\] ', '') -replace 'FFFF[0-9A-F]{12}', 'X' -replace 'pid [0-9A-F]+', 'pid P' } | Group-Object | ForEach-Object { "{0,4} x {1}" -f $_.Count, ($_.Name.Substring(0, [Math]::Min(200, $_.Name.Length))) }
"--- last 'alloc'/'counts' summary lines:"
$t | Select-String -Pattern 'alloc counts|counts:' | Select-Object -Last 3 | ForEach-Object { $_.Line.Substring(0, [Math]::Min(300, $_.Line.Length)) }
