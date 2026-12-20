# fetch-logs.ps1：电脑上把开发板日志取回本机的 logs\board\<时间戳>\（开发板在 Windows：先在板上做快照再 scp；-FromArmbian：经 recover.sh pull-logs）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-DIAG
<#
.SYNOPSIS
  把板上 C:\rock5t\gpu\logs\ 及排查要用的系统日志取回本机，并核对 SHA256SUMS。

.DESCRIPTION
  板上访问约定：ssh <开发板>（用户 meari，默认 shell pwsh 7，已是管理员会话）；复杂命令不塞进 ssh 命令行，
  先 scp 到 C:/rock5t/tmp 再 ssh <开发板> "pwsh -NoProfile -File C:/rock5t/tmp/xxx.ps1"。同一时间只允许一个人或代理操作开发板。
  开发板的主机名不内置：Windows 一侧取 -WinHost（别名 -BoardHost）或环境变量 RK3588GPU_BOARD_HOST，Armbian 一侧取
  -ArmbianHost 或环境变量 RK3588GPU_BOARD_LINUX_HOST；这次要用的那一侧两者都没有时写一行原因，退出码 2。

  开发板在 Windows（缺省）：
    1. ssh <开发板> hostname 与预期的计算机名一致（由 -ExpectHostname 或环境变量 RK3588GPU_BOARD_HOSTNAME 给出，
       不设时跳过核对；开发板在 Armbian 时同一 IP 会报主机密钥不符 → 用 -FromArmbian）；
    2. 生成快照脚本，scp 到 C:/rock5t/tmp/gpu-snapshot-logs.ps1，ssh 跑它：在 C:\rock5t\tmp\gpu-logs-<时间戳>\ 里放
       - gpu-logs\：C:\rock5t\gpu\logs\ 的全部文件与子目录（相对路径保留：logs\ 下的 t4b-…-base\、vulkan-…\ 等
         子目录原样落在 gpu-logs\ 下，SHA256SUMS 覆盖到每个文件；驱动正开着的文件按 FileShare.ReadWrite 读出来
         拷，不会和驱动抢；实在拷不动的记进快照的 errors.txt，取回端核对完 SHA256SUMS 后把它打成 WARNING）
       - System-<N>h.evtx（wevtutil 导出最近 N 小时的 System 日志）、System-errors.txt（其中的错误/警告，文本）
       - setupapi.dev.log、Minidump\*（有的话）
       - board-state.txt：RKCP3005 设备状态与属性、所有非 OK 设备、驱动库里的 rk3588gpu 包、ACPITABL.DAT 的哈希与表头、
         SystemStartOptions；gpudiag-state.txt：gpudiag.ps1 state 的输出
       - SHA256SUMS
       （快照留在板上 C:\rock5t\tmp\，不自动删）
    3. scp -r 取回到 logs\board\<时间戳>\，逐个核对 SHA256SUMS，打印驱动日志（rk3588gpu；还有 rk3588disp，快照里没有就只记一行、不报错）最后 20 行和 stage0 的结论行。
  开发板在 Armbian（-FromArmbian，Windows 开不了机时）：
    ssh <Armbian 一侧> "sh /workspace/rock5t/gpu/tools/recover.sh pull-logs"（只读：/root/gpu-logs/<时间>/），
    scp -r 取回到 logs\board\<时间戳>\ 并核对 SHA256SUMS。

.PARAMETER WinHost
  Windows 侧 SSH 主机名或别名（别名参数 -BoardHost），缺省取环境变量 RK3588GPU_BOARD_HOST。
.PARAMETER ArmbianHost
  Armbian 侧 SSH 主机名或别名，缺省取环境变量 RK3588GPU_BOARD_LINUX_HOST；只有 -FromArmbian 用到。
.PARAMETER FromArmbian
  开发板在 Armbian 时用。
.PARAMETER Dest
  本机目标目录，缺省 <gpu-win>\logs\board\<yyyyMMdd-HHmmss>。
.PARAMETER EventHours
  导出多少小时内的 System 事件日志，缺省 48。
.PARAMETER ExpectHostname
  Windows 的计算机名，缺省取环境变量 RK3588GPU_BOARD_HOSTNAME；不设时跳过主机名核对。

.EXAMPLE
  pwsh -NoProfile -File <仓库根>\tools\fetch-logs.ps1
.EXAMPLE
  pwsh -NoProfile -File <仓库根>\tools\fetch-logs.ps1 -FromArmbian
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Alias('BoardHost')][string]$WinHost = $env:RK3588GPU_BOARD_HOST,
  [string]$ArmbianHost = $env:RK3588GPU_BOARD_LINUX_HOST,
  [switch]$FromArmbian,
  [string]$Dest,
  [ValidateRange(1, 720)][int]$EventHours = 48,
  [string]$ExpectHostname = $env:RK3588GPU_BOARD_HOSTNAME
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
# 本脚本不内置开发板的主机名：这次要连的那一侧没有给出时，在建任何目录之前停下。
if ($FromArmbian -and -not "$ArmbianHost".Trim()) {
  [Console]::Error.WriteLine('fetch-logs: no Armbian host; pass -ArmbianHost <host> or set RK3588GPU_BOARD_LINUX_HOST')
  exit 2
}
if (-not $FromArmbian -and -not "$WinHost".Trim()) {
  [Console]::Error.WriteLine('fetch-logs: no board host; pass -WinHost <host> or set RK3588GPU_BOARD_HOST')
  exit 2
}
$WinHost = "$WinHost".Trim()
$ArmbianHost = "$ArmbianHost".Trim()
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$boardDir = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\logs\board'))
if (-not $Dest) { $Dest = Join-Path $boardDir $stamp }
$Dest = [IO.Path]::GetFullPath($Dest)
if (Test-Path -LiteralPath $Dest) { throw "$Dest already exists" }
$parent = Split-Path $Dest -Parent
New-Item -ItemType Directory -Force $parent | Out-Null
$sshOpt = @('-o', 'BatchMode=yes', '-o', 'ConnectTimeout=15')

function Invoke-Ssh([string]$hostName, [string]$command) {
  Write-Host "> ssh $hostName $command"
  & ssh @sshOpt $hostName $command
  if ($LASTEXITCODE) { throw "ssh $hostName failed ($LASTEXITCODE)" }
}
function Get-Remote([string]$remote, [string]$localName) {
  Write-Host "> scp -r $remote $parent"
  & scp @sshOpt -r $remote $parent
  if ($LASTEXITCODE) { throw "scp failed ($LASTEXITCODE)" }
  $got = Join-Path $parent $localName
  if (-not (Test-Path -LiteralPath $got)) { throw "scp did not create $got" }
  if ($got -ne $Dest) { Move-Item -LiteralPath $got $Dest }
}
# SHA256SUMS：每行 "<哈希>  <相对路径>"（Windows 快照用 \ 或 /，recover.sh 用 ./xxx）
function Test-Sums([string]$dir) {
  $f = Join-Path $dir 'SHA256SUMS'
  if (-not (Test-Path -LiteralPath $f)) { Write-Host '  WARNING: no SHA256SUMS'; return }
  $bad = 0; $n = 0
  foreach ($line in Get-Content -LiteralPath $f) {
    if (-not $line.Trim()) { continue }
    $h, $rel = $line.Trim() -split '\s+', 2
    $rel = $rel.TrimStart('*') -replace '^\./', ''
    $p = Join-Path $dir ($rel -replace '/', '\')
    $n++
    if (-not (Test-Path -LiteralPath $p)) { Write-Host "  MISSING $rel"; $bad++; continue }
    if ((Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLower() -ne $h.ToLower()) { Write-Host "  MISMATCH $rel"; $bad++ }
  }
  if ($bad) { throw "$bad of $n files failed the SHA256SUMS check in $dir" }
  Write-Host "  SHA256SUMS: $n files ok"
}

if ($FromArmbian) {
  Write-Host "=== board in Armbian ($ArmbianHost): recover.sh pull-logs"
  Write-Host "> ssh $ArmbianHost sh /workspace/rock5t/gpu/tools/recover.sh pull-logs"
  $out = & ssh @sshOpt $ArmbianHost 'sh /workspace/rock5t/gpu/tools/recover.sh pull-logs'
  if ($LASTEXITCODE) { $out | ForEach-Object { Write-Host "  $_" }; throw "recover.sh pull-logs failed ($LASTEXITCODE)" }
  $out | ForEach-Object { Write-Host "  $_" }
  $remoteDir = ($out | Where-Object { $_ -match '^OUT=' } | Select-Object -Last 1) -replace '^OUT=', ''
  if (-not $remoteDir) { throw 'recover.sh did not print OUT=<dir>' }
  Get-Remote "${ArmbianHost}:$remoteDir" (Split-Path $remoteDir -Leaf)
} else {
  Write-Host "=== board in Windows ($WinHost)"
  Write-Host "> ssh $WinHost hostname"
  $hn = (& ssh @sshOpt $WinHost hostname | Select-Object -First 1)
  if (-not $ExpectHostname) {
    Write-Host "  hostname check skipped: set RK3588GPU_BOARD_HOSTNAME or -ExpectHostname to enable it"
  } elseif ($LASTEXITCODE -or "$hn".Trim() -ne $ExpectHostname) {
    throw "ssh $WinHost hostname gave '$hn' (exit $LASTEXITCODE), want ${ExpectHostname}: board not in Windows? (use -FromArmbian)"
  }
  # 板上快照脚本（scp 过去再 pwsh -File 跑）
  $snap = @'
# gpu-snapshot-logs.ps1：fetch-logs.ps1 生成的一次性脚本：把 gpu-win 的日志和排查用的系统信息快照到 -Out 目录（只读，不改系统）。
param([Parameter(Mandatory)][string]$Out, [int]$EventHours = 48)
$ErrorActionPreference = 'Continue'
New-Item -ItemType Directory -Force $Out | Out-Null
# 驱动可能正开着日志文件（写穿、FILE_SHARE_READ|WRITE）：按共享读的方式拷
function Copy-Shared([string]$src, [string]$dst) {
  New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
  $i = [IO.File]::Open($src, 'Open', 'Read', [IO.FileShare]'ReadWrite, Delete')
  try { $o = [IO.File]::Create($dst); try { $i.CopyTo($o) } finally { $o.Dispose() } } finally { $i.Dispose() }
}
$logs = 'C:\rock5t\gpu\logs'
if (Test-Path $logs) {
  Get-ChildItem $logs -File -Recurse -Force | ForEach-Object {
    $rel = $_.FullName.Substring($logs.Length).TrimStart('\')
    try { Copy-Shared $_.FullName (Join-Path $Out "gpu-logs\$rel") } catch { "copy $($_.Exception.Message)" | Out-File -Append (Join-Path $Out 'errors.txt') }
  }
  # 空子目录也按相对路径复现（上面的拷贝只随文件建目录；板上 logs\ 下的空目录否则会从快照里消失）
  Get-ChildItem $logs -Directory -Recurse -Force | ForEach-Object {
    $rel = $_.FullName.Substring($logs.Length).TrimStart('\')
    if ($rel) { New-Item -ItemType Directory -Force (Join-Path $Out "gpu-logs\$rel") | Out-Null }
  }
}
$ms = [int64]$EventHours * 3600000
wevtutil.exe epl System (Join-Path $Out "System-${EventHours}h.evtx") "/q:*[System[TimeCreated[timediff(@SystemTime) <= $ms]]]" /ow:true
Get-WinEvent -FilterHashtable @{ LogName = 'System'; StartTime = (Get-Date).AddHours(-$EventHours); Level = 1, 2, 3 } -ErrorAction SilentlyContinue |
  Format-List TimeCreated, Id, ProviderName, LevelDisplayName, Message | Out-File -Width 300 (Join-Path $Out 'System-errors.txt')
if (Test-Path 'C:\Windows\INF\setupapi.dev.log') { Copy-Shared 'C:\Windows\INF\setupapi.dev.log' (Join-Path $Out 'setupapi.dev.log') }
if (Test-Path 'C:\Windows\Minidump') { Get-ChildItem 'C:\Windows\Minidump' -File | ForEach-Object { Copy-Shared $_.FullName (Join-Path $Out "Minidump\$($_.Name)") } }
$st = Join-Path $Out 'board-state.txt'
& {
  "== $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz')  $env:COMPUTERNAME"
  "== ACPI\RKCP3005\0"
  $d = Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0' -ErrorAction SilentlyContinue
  if ($d) { $d | Format-List Status, Class, FriendlyName, InstanceId, Present; Get-PnpDeviceProperty -InstanceId 'ACPI\RKCP3005\0' -ErrorAction SilentlyContinue | Where-Object KeyName -in 'DEVPKEY_Device_ProblemCode', 'DEVPKEY_Device_DriverInfPath', 'DEVPKEY_Device_DriverVersion', 'DEVPKEY_Device_Service' | Format-Table KeyName, Data -AutoSize }
  else { 'not present' }
  "== devices with status other than OK"
  Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object Status -ne 'OK' | Format-Table Status, Class, FriendlyName, InstanceId -AutoSize
  "== rk3588gpu packages in the driver store"
  # wddm/mcdm 包有两份 INF（rk3588gpu.inf / rk3588gpu-mcdm.inf），与 install-gpu.ps1、uninstall-gpu.ps1 的过滤一致；带上 ClassName 区分变体
  Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -like '*\rk3588gpu*.inf' } | Format-Table Driver, Version, Date, ClassName, OriginalFileName -AutoSize
  "== System32\ACPITABL.DAT"
  $t = Join-Path $env:windir 'System32\ACPITABL.DAT'
  if (Test-Path $t) { $b = [IO.File]::ReadAllBytes($t); "{0} bytes sha256 {1} signature '{2}' OEM '{3}' table '{4}'" -f $b.Length, (Get-FileHash $t).Hash.ToLower(), [Text.Encoding]::ASCII.GetString($b, 0, 4), [Text.Encoding]::ASCII.GetString($b, 10, 6), [Text.Encoding]::ASCII.GetString($b, 16, 8) }
  else { 'not present' }
  "== SystemStartOptions"
  (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control' -ErrorAction SilentlyContinue).SystemStartOptions
  # WDDM / KMDF 包的服务名是 rk3588gpu，MCDM 变体是 rk3588gpuc（driver\rk3588gpu-mcdm.inf），两个都查
  "== services rk3588gpu / rk3588gpuc"
  Get-Service rk3588gpu, rk3588gpuc -ErrorAction SilentlyContinue | Format-List Name, Status, StartType
} *>&1 | Out-File -Width 300 $st
$gd = 'C:\rock5t\gpu\tools\gpudiag.ps1'
if (Test-Path $gd) { & (Get-Process -Id $PID).Path -NoProfile -File $gd state *>&1 | Out-File -Width 300 (Join-Path $Out 'gpudiag-state.txt') }
Get-ChildItem $Out -File -Recurse | Where-Object Name -ne 'SHA256SUMS' | ForEach-Object {
  '{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(), $_.FullName.Substring($Out.Length).TrimStart('\').Replace('\', '/')
} | Set-Content -Encoding utf8NoBOM (Join-Path $Out 'SHA256SUMS')
"SNAPSHOT=$Out"
'@
  $tmp = Join-Path ([IO.Path]::GetTempPath()) 'gpu-snapshot-logs.ps1'
  [IO.File]::WriteAllText($tmp, $snap, [Text.UTF8Encoding]::new($true))      # 带 BOM：板上即使被 Windows PowerShell 读也不乱码
  Invoke-Ssh $WinHost 'New-Item -ItemType Directory -Force C:\rock5t\tmp | Out-Null'
  Write-Host "> scp $tmp ${WinHost}:C:/rock5t/tmp/gpu-snapshot-logs.ps1"
  & scp @sshOpt $tmp "${WinHost}:C:/rock5t/tmp/gpu-snapshot-logs.ps1"
  if ($LASTEXITCODE) { throw "scp of the snapshot script failed ($LASTEXITCODE)" }
  $remote = "C:/rock5t/tmp/gpu-logs-$stamp"
  Invoke-Ssh $WinHost "pwsh -NoProfile -File C:/rock5t/tmp/gpu-snapshot-logs.ps1 -Out $remote -EventHours $EventHours"
  Get-Remote "${WinHost}:$remote" "gpu-logs-$stamp"
}

Write-Host "=== verify $Dest"
Test-Sums $Dest
$files = @(Get-ChildItem -LiteralPath $Dest -File -Recurse)
Write-Host ("  {0} files, {1:N0} bytes" -f $files.Count, ($files | Measure-Object Length -Sum).Sum)
# 快照脚本拷不动的文件只记在板上快照的 errors.txt 里（它们既不在 gpu-logs\ 也不在 SHA256SUMS）：
# 不把它打出来，"某个文件没被收"就只有静默丢这一种结局
$errTxt = Join-Path $Dest 'errors.txt'
if (Test-Path -LiteralPath $errTxt) {
  Write-Host '  WARNING: the board snapshot could not copy some files (not in gpu-logs\, not in SHA256SUMS) — errors.txt:'
  Get-Content -LiteralPath $errTxt | ForEach-Object { Write-Host "    $_" }
}
$kl = $files | Where-Object Name -eq 'rk3588gpu-kernel.log' | Select-Object -First 1
if ($kl) { Write-Host "--- $($kl.FullName) (last 20 lines)"; Get-Content -LiteralPath $kl.FullName -Tail 20 | ForEach-Object { Write-Host "  $_" } }
# disp 的 dlog（C:\rock5t\gpu\logs\ 的递归拷贝本来就收它；这里只多打印尾巴。没有就记一行，不报错）
$dl = $files | Where-Object Name -eq 'rk3588disp-kernel.log' | Select-Object -First 1
if ($dl) { Write-Host "--- $($dl.FullName) (last 20 lines)"; Get-Content -LiteralPath $dl.FullName -Tail 20 | ForEach-Object { Write-Host "  $_" } }
else { Write-Host '  (no rk3588disp-kernel.log in this snapshot: the disp variant was never installed, or its dlog never reached a flush point)' }
foreach ($s in $files | Where-Object Name -like 'stage0-*.txt' | Sort-Object Name) {
  $r = Select-String -LiteralPath $s.FullName -Pattern '^RESULT:' | Select-Object -Last 1
  if ($r) { Write-Host "  $($s.Name): $($r.Line)" }
}
Write-Host "logs: $Dest"
