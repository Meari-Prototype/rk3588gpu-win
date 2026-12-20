# 热更新流程的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'INS-HU-PROC'
  Title   = 'In-place upgrade: one device restart, no basic display adapter left, DisableAutoAcpiPostDeivce at the value derived from GpuDisplay'
  Minutes = 3
  Visible = 'static'
  Screen  = 'hot-update-check.ps1 draws a 256x256 dark grey window at (64,64) for 3 seconds to read the dwm present count; nothing else is drawn'
  Paths   = @('tools/install-gpu.ps1', 'tools/install-resident.ps1', 'tools/board/hot-update-check.ps1')
  Slices  = @(
    # 原地升级的结论取最近一次升级留下的证据，不在切片里再装一次包（同版本再装 pnputil 多半回"已是最新"，
    # 测不到一次设备重启）：运行切片之前已经装过本包，装包那一次就是这次升级。
    #   state：取最近一份真正装过的 resident-*.log（install-resident 的日志，含装前状态、klog 标记与 hotupdate 行；
    #     末尾 RESULT 是 'OK (recorded only)'、'OK (read only)'、'FAILED (not recorded)' 或 'DRYRUN' 的那几份没有真正装包，
    #     跳过，只剩它们时才用最新一份并打印 RESNOTE），
    #     打印 kmd、hotupdate、POST device switch、klog mark 四类行；读当前的 DisableAutoAcpiPostDeivce 与
    #     Parameters\GpuDisplay，按 GpuDisplay 推出这个开关的目标值（显示配置 0、只渲染 1）并输出 SWITCH-WANT 与
    #     SWITCH-OK；再运行包里的 hot-update-check.ps1（给它这次升级的 resident 日志与包目录），
    #     它按装前标记读内核日志窗口、核交回与两处故意泄漏计数，末行 RESULT pass=<n> fail=<m>。
    #   instlog：打印最新 install-*.log 里的 POST device switch 行，并按 GpuDisplay 推出的目标值判安装日志里有没有
    #     写反的那一行（显示配置不得写 1，只渲染不得写 0），输出 INST-SWITCH-OK。
    #   topo：包里的 display-topo.ps1 -Mode query，看当前拓扑里有没有基本显示适配器。
    # 不写开关、不重启（诊断与注入除外）：本切片只读。hot-update-check 的 dwm 窗口是一次性静态画面，3 秒。
    @{
      Name    = 'upgrade-once'
      Minutes = 3
      Steps   = @(
        @{ Name = 'state'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 240
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$logs = 'C:\rock5t\gpu\logs'
# 同版本零变更装包写 'RESULT: OK (recorded only)'、只读写 'RESULT: OK (read only)'、未记录写 'RESULT: FAILED (not recorded)'、
# 空跑写 'RESULT: DRYRUN'：这几种都没有真正装 KMD，日志里没有 kmd / hotupdate / klog mark 行。
# 按写入时间从新到旧取第一份真正装过的；全部都是非真实安装日志时退回最新一份并打印一行说明。
$allRes = @(Get-ChildItem -LiteralPath $logs -Filter 'resident-*.log' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime, Name -Descending)
$res = $null
$skipped = @()
foreach ($f in $allRes) {
  $tail = @(Get-Content -LiteralPath $f.FullName -Tail 40 -ErrorAction SilentlyContinue)
  $lastResult = ''
  foreach ($l in $tail) { if ($l -match '^\s*RESULT:\s*(.+?)\s*$') { $lastResult = $Matches[1] } }
  if ($lastResult -match 'recorded only|read only|not recorded|DRYRUN') { $skipped += $f; continue }
  $res = $f
  break
}
if (-not $res -and ($allRes.Count)) {
  $res = $allRes[0]
  'RESNOTE only non-install resident logs under ' + $logs + ': the newest (' + $res.Name + ') did not install (RESULT: OK (recorded only) / OK (read only) / FAILED (not recorded) / DRYRUN); RES lines below may be missing'
} elseif ($res -and ($skipped.Count)) {
  'RESNOTE skipped ' + $skipped.Count + ' newer non-install log(s) (RESULT: OK (recorded only) / OK (read only) / FAILED (not recorded) / DRYRUN): ' + (($skipped | ForEach-Object { $_.Name }) -join ', ')
}
if ($res) {
  'RESLOG ' + $res.FullName
  $lines = @(Get-Content -LiteralPath $res.FullName)
  foreach ($p in '^\s*kmd\s+', '^\s*hotupdate\s', 'POST device switch', 'klog mark ') {
    foreach ($l in @($lines | Where-Object { $_ -match $p })) { 'RES ' + $l.TrimStart() }
  }
} else { 'RES-MISSING no resident-*.log in ' + $logs }
$gd = 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
$k = Get-Item -LiteralPath $gd -ErrorAction SilentlyContinue
$v = if ($k -and (@($k.GetValueNames()) -contains 'DisableAutoAcpiPostDeivce')) { $k.GetValue('DisableAutoAcpiPostDeivce') } else { $null }
$kd = if ($k -and (@($k.GetValueNames()) -contains 'DisableAutoAcpiPostDeivce')) { $k.GetValueKind('DisableAutoAcpiPostDeivce') } else { 'absent' }
'POSTSWITCH ' + $kd + ' ' + $v
$par = Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters' -ErrorAction SilentlyContinue
$gdv = if ($par -and $par.PSObject.Properties['GpuDisplay']) { [int]$par.GpuDisplay } else { 1 }
'GPUDISPLAY ' + $gdv + $(if ($par -and $par.PSObject.Properties['GpuDisplay']) { '' } else { ' (unset; driver default 1)' })
# 期望值由读到的 GpuDisplay 推出：显示配置（非 0）要 0，只渲染配置（0）要 1（install-gpu.ps1 的 Get-PostDeviceSwitchPlan）。
$want = if ($gdv -eq 0) { 1 } else { 0 }
'SWITCH-WANT ' + $want + ' for GpuDisplay ' + $gdv
'SWITCH-OK ' + [int]($kd -eq 'DWord' -and "$v" -eq "$want")
if ($res) {
  & 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File '{pkg}\hot-update-check.ps1' -InstallLog $res.FullName -Package '{pkg}' 2>&1 | ForEach-Object { 'HOTUPD ' + $_ }
}
'@) }
        @{ Name = 'instlog'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$f = Get-ChildItem -LiteralPath 'C:\rock5t\gpu\logs' -Filter 'install-*.log' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
if ($f) { 'INSTLOG ' + $f.FullName; foreach ($l in @(Get-Content -LiteralPath $f.FullName | Where-Object { $_ -match 'POST device switch' })) { 'INST ' + $l } }
else { 'INST-MISSING no install-*.log' }
# 期望值同样由 GpuDisplay 推出：显示配置的安装日志不得出现写 1；只渲染配置反过来不得出现写 0。
$par = Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters' -ErrorAction SilentlyContinue
$gdv = if ($par -and $par.PSObject.Properties['GpuDisplay']) { [int]$par.GpuDisplay } else { 1 }
$bad = if ($gdv -eq 0) { 'writing REG_DWORD 0' } else { 'writing REG_DWORD 1' }
$hit = @(if ($f) { Get-Content -LiteralPath $f.FullName | Where-Object { $_ -match ('POST device switch.*' + $bad) } })
'INST-SWITCH-OK ' + [int]($hit.Count -eq 0)
'@) }
        @{ Name = 'topo'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
           Args = @('-NoProfile', '-File', '{pkg}\display-topo.ps1', '-Mode', 'query') }
      )
      Checks  = @(
        # 最近一次升级装的是本包，且判了一次重启而不是两次（no extra restart 表示 add-driver 那一次之后不再重启）
        @{ Id = 'kmd'; From = 'state'; Kind = 'match'; Pattern = '^RES kmd\s+installed ' }
        @{ Id = 'one-restart'; From = 'state'; Kind = 'match'; Pattern = '^RES kmd\s+installed .*no extra restart' }
        # 不要求重启系统：装前的值即使不是 0，install-gpu 也在 add-driver 之前把它核到目标值，那一次设备启动就按它走
        @{ Id = 'no-reboot'; From = 'state'; Kind = 'match'; Pattern = '^RES hotupdate no-reboot' }
        @{ Id = 'no-reboot-pending'; From = 'state'; Kind = 'absent'; Pattern = 'REBOOT PENDING' }
        # 安装日志里没有与 GpuDisplay 推出的目标值相反的那一行（显示配置见不到写 1，只渲染见不到写 0）
        @{ Id = 'instlog-present'; From = 'instlog'; Kind = 'absent'; Pattern = '^INST-MISSING' }
        @{ Id = 'switch-log'; From = 'instlog'; Kind = 'match'; Pattern = '^INST-SWITCH-OK 1$' }
        # 当前值等于由读到的 GpuDisplay 推出的目标值（显示配置 0，只渲染 1），类型是 REG_DWORD
        @{ Id = 'switch-now'; From = 'state'; Kind = 'match'; Pattern = '^SWITCH-OK 1$' }
        @{ Id = 'switch-want'; From = 'state'; Kind = 'info'; Pattern = '^SWITCH-WANT [01] for GpuDisplay ' }
        @{ Id = 'gpu-display'; From = 'state'; Kind = 'info'; Pattern = '^GPUDISPLAY ' }
        # 升级之后拓扑里没有基本显示适配器（它由 dxgkrnl 的 MSBDD 回退留下）
        @{ Id = 'no-basic'; From = 'topo'; Kind = 'absent'; Pattern = 'ROOT[\\#]BASICDISPLAY' }
        # hot-update-check 的整份结论：交回、两处故意泄漏计数、内核日志窗口
        @{ Id = 'hot-update-check'; From = 'state'; Kind = 'match'; Pattern = '^HOTUPD RESULT pass=[0-9]+ fail=0$' }
        @{ Id = 'start-device'; From = 'state'; Kind = 'info'; Pattern = 'kernel\.start-device=' }
        @{ Id = 'handback'; From = 'state'; Kind = 'info'; Pattern = 'kernel\.handback=' }
      )
    }
  )
}
