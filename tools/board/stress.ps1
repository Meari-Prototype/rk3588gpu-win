# 开发板 GPU 压力循环：在给定时长内轮流运行 kmtsmoke 与 Vulkan 测试程序，统计失败次数。
# 用法：pwsh -NoProfile -File stress.ps1 -Package <驱动包目录> [-Minutes 30] [-Log <输出文件>]
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param(
    [Parameter(Mandatory = $true)][string]$Package,
    [int]$Minutes = 30,
    [string]$Log = 'C:\rock5t\tmp\stress.txt'
)
$ErrorActionPreference = 'Continue'
$smoke = Join-Path $Package 'kmtsmoke-arm64.exe'
$vk = Join-Path $Package 'vulkan'
$steps = @(
    @{ Name = 'smoke-c8';   Exe = $smoke; Args = @('-Timeout', '5000', '-Contexts', '8', '-Submits', '16') },
    @{ Name = 'vkgfx-2048'; Exe = (Join-Path $vk 'vkgfx.exe'); Args = @('-s', '2048', '-t', '20000') },
    @{ Name = 'vkcompute';  Exe = (Join-Path $vk 'vkcompute.exe'); Args = @('-t', '10000') },
    @{ Name = 'smoke-long'; Exe = $smoke; Args = @('-LongMs', '3000') },
    @{ Name = 'smoke-busy'; Exe = $smoke; Args = @('-Contexts', '12', '-BusyMs', '200', '-Duration', '20') }
)
$end = (Get-Date).AddMinutes($Minutes)
$runs = 0; $fails = 0
"stress start $(Get-Date -Format s) minutes $Minutes package $Package" | Set-Content $Log
while ((Get-Date) -lt $end) {
    foreach ($s in $steps) {
        if ((Get-Date) -ge $end) { break }
        $out = & $s.Exe @($s.Args) 2>&1 | Out-String
        $code = $LASTEXITCODE
        $runs++
        $ok = ($code -eq 0) -and ($out -notmatch 'RESULT FAIL') -and ($out -notmatch 'fail=[1-9]')
        if (-not $ok) {
            $fails++
            $full = $Log -replace '\.txt$', "-fail$fails-$($s.Name).txt"
            "FAIL $(Get-Date -Format s) $($s.Name) exit $code -> $full" | Add-Content $Log
            ($out -split "`n" | Select-String 'FAIL|long_summary|long_counters' | ForEach-Object Line) | Add-Content $Log
            $out | Set-Content $full
        }
    }
}
"stress done $(Get-Date -Format s) runs $runs fails $fails" | Add-Content $Log
"RESULT runs=$runs fails=$fails"
