# 在会话 1 中运行 ccd-topo.ps1（经 x8-run1.ps1），然后打印它的日志。
#   -Mode query：只读，查询 CCD 显示拓扑。
#   -Mode idd：只保留虚拟显示器一条路径，并为当前这组显示器存入拓扑记录。
# 板上用法：pwsh -NoProfile -File C:\rock5t\tmp\topo-q.ps1 -Package C:\rock5t\drivers\rk3588gpu\0.0.1018.1305 -Name q0
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-SCRPT
param([Parameter(Mandatory)][string]$Package, [string]$Name = 'q', [ValidateSet('query', 'idd')][string]$Mode = 'query')
$logPath = "C:\rock5t\idd\logs\ccd-topo-$Name.log"
Remove-Item $logPath -ErrorAction SilentlyContinue
$topo = Join-Path $Package 'idd\ccd-topo.ps1'
# 在本进程内调用：经 "pwsh -File" 传参时，以 '-' 开头的参数值会被当成参数名绑定。
& C:\rock5t\tmp\x8\x8-run1.ps1 -Name "topo-$Name" -NoKmd `
    -Probe 'C:\Program Files\PowerShell\7\pwsh.exe' `
    -ProbeArgs "-NoProfile -ExecutionPolicy Bypass -File $topo -Mode $Mode -WaitSec $(if ($Mode -eq 'idd') { 30 } else { 0 }) -LogPath $logPath" `
    -HardTimeoutSec 120 -SettleSec 0 | Select-Object -Last 5
"--- $logPath ---"
Get-Content $logPath -ErrorAction SilentlyContinue
