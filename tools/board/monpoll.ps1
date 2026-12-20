# 每 500 ms 查一次当前在场的显示器个数，个数变化时打印一行。
# 板上用法：pwsh -NoProfile -File C:\rock5t\tmp\monpoll.ps1 -Seconds 900
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param([int]$Seconds = 900)
$end = (Get-Date).AddSeconds($Seconds)
$last = -1
"monpoll start $(Get-Date -Format HH:mm:ss.fff), $Seconds s"
while ((Get-Date) -lt $end) {
    $mons = @(Get-PnpDevice -PresentOnly -Class Monitor -ErrorAction SilentlyContinue)
    if ($mons.Count -ne $last) {
        "$(Get-Date -Format HH:mm:ss.fff) monitor count $($mons.Count): $(($mons | ForEach-Object { $_.InstanceId -replace '^DISPLAY\\DEFAULT_MONITOR\\', '' }) -join ', ')"
        $last = $mons.Count
    }
    Start-Sleep -Milliseconds 500
}
"monpoll end $(Get-Date -Format HH:mm:ss.fff)"
