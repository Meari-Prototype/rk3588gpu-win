# 列出显示相关的 PnP 设备和当前在场的显示器个数。
# 板上用法：pwsh -NoProfile -File C:\rock5t\tmp\devs.ps1
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
$all = Get-PnpDevice -PresentOnly
$all | Where-Object { $_.InstanceId -match 'RKCP300[56]|RK3588IDD' -or $_.Class -eq 'Monitor' } |
  Sort-Object Class, InstanceId |
  Format-Table -AutoSize Status, Class, FriendlyName, InstanceId | Out-String -Width 220
$mon = @($all | Where-Object { $_.Class -eq 'Monitor' })
"monitor count: $($mon.Count)"
