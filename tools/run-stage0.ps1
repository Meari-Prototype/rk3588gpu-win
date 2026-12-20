# run-stage0.ps1：板上一键跑第 0 段验收序列（05 第 6 节）：state → pmu → acpi PWST + state（确认写穿日志已打开）→ power on → 读特征寄存器 → reset → l2 on → irqtest → fw load → fw start → ping → fw stop → power off，再来一轮；任一步失败立即停。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  在板上（管理员 pwsh）用 gpudiag.ps1 依次推进第 0 段，逐步核对 05 第 6 节 / 04 第 9 节的期望值，全过打印 PASS 清单。

.DESCRIPTION
  顺序（每轮）：
    [只在首轮] state（资源 124/125/126、0xFB000000/0x200000、HwState）→ pmu（P0 快照：Windows 开机后 PD_GPU/门控的真实状态）
    → acpi PWST（只读 PMU 0x290 bit1，借它这个操作类 IOCTL 让驱动打开写穿日志）→ state（Flags 必须含 F_LIVELOG 0x2，
    否则按前置检查失败、退出码 2，不跑 power on）（收尾 C1-1，依据 08 第 3 节第 3 条、09 第 6 节第 4 条）
    步骤编号：state 1、pmu 2、acpi PWST 3、state 4、首轮 power on 5（加这两步之前 power on 是 3；早期报告里的
    "step 8 irqtest gpu"现在是 step 10）；开头要清场时（HwState 不是 OFF）再往后推 2。
    power on → read 0x0 7 + read 0x100 2（GPU_ID 0xA8670005、L2_FEATURES 0x07120306、MEM_FEATURES 0x301、MMU_FEATURES 0x2830、
    AS_PRESENT 0xFF、SHADER_PRESENT 0x50005）→ reset soft（≤ 100 ms）→ l2 on → irqtest gpu（必须）、job、mmu（缺省只记录）
    → fw load → fw start（version 0x01050000、group_num 8）→ mcu 0x04000000（控制区）→ mcu 0x04001000（CSG0 stream_num 8）
    → as0 0x04000000（TRANSCFG/MEMATTR/走表 = shared 段）→ ping ×N（每次 < 100 ms）→ fw stop → power off → state（HwState OFF）
  缺省跑 2 轮（05 第 6 节第 8 条："之后能再次 POWER_ON 到 PING（两轮）"）。
  按事件推进：每一步就是一次同步 IOCTL，等待都在驱动里（各自的超时见 04 第 1.3 节），脚本里没有固定的 sleep。
  任一步失败：立即停，打印失败的步、驱动返回的 Status/Step、最近 50 行驱动日志；**不自动下电**（保留现场，
  需要时手动 gpudiag.ps1 power off）。全部通过：打印 PASS 清单。
  本脚本自己的输出同时写到 <LogDir>\stage0-<yyyyMMdd-HHmmss>.txt；gpudiag 每一步的请求/返回/驱动日志增量在
  <LogDir>\gpudiag-<yyyyMMdd>.log。电脑上用 tools\fetch-logs.ps1 取回。

  板上访问约定（电脑 → 板子）：ssh <开发板>（用户 meari，默认 shell pwsh 7，已是管理员会话）。
  复杂命令不要塞进 ssh 的命令行：先 scp 到 C:/rock5t/tmp，再 ssh <开发板> "pwsh -NoProfile -File C:/rock5t/tmp/xxx.ps1"。
  本脚本由 install-gpu.ps1 拷到 C:\rock5t\gpu\tools\，所以通常是：
    ssh $env:RK3588GPU_BOARD_HOST "pwsh -NoProfile -File C:/rock5t/gpu/tools/run-stage0.ps1"
  同一时间只允许一个人/代理操作板子。

  退出码：0 全部通过；1 某个必须的步骤失败（已停）；2 前置检查失败：管理员/设备/固件哈希不过时没跑任何 IOCTL；
  写穿日志没打开（acpi PWST 之后 state 的 Flags 不含 0x2）时只跑过 state/pmu/acpi PWST 这类不改硬件状态的 IOCTL
  （开头要清场时另有清场那次 power off），没有 power on（收尾 C1-1）。

.PARAMETER Rounds
  轮数，缺省 2。
.PARAMETER PingCount
  每轮 PING 次数，缺省 3。
.PARAMETER Acpi
  power on/off 带 -Acpi（RK3588GPU_F_USE_ACPI，走 SSDT 的 CKDV/CLKE/PWON 与 PWOF/CLKD；后备、对照用）。
.PARAMETER Irq
  reset / fw start / ping 改为等中断（缺省轮询 RK3588GPU_F_POLL，05 第 3 节"第一遍 MCU 启动用轮询"）。
.PARAMETER StrictIrq
  irqtest job/mmu 不触发也算失败（缺省只要求 gpu 一路，05 第 6 节第 5 条）。
.PARAMETER ExplicitTeardown
  停机时依次 fw stop → fw unload → l2 off → power off（缺省 fw stop → power off，让 POWER_OFF 自己做卸载）。
.PARAMETER KeepRunning
  最后一轮 ping 之后不 fw stop / power off，留着固件在跑（之后手动 gpudiag.ps1 power off）。
.PARAMETER Firmware
  固件路径，缺省 C:\rock5t\firmware\mali_csffw.bin。
.PARAMETER Gpudiag
  gpudiag.ps1 路径，缺省与本脚本同目录。
.PARAMETER LogDir
  日志目录，缺省 C:\rock5t\gpu\logs。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\run-stage0.ps1
.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\gpu\tools\run-stage0.ps1 -Irq -PingCount 10
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [ValidateRange(1, 20)][int]$Rounds = 2,
  [ValidateRange(1, 1000)][int]$PingCount = 3,
  [switch]$Acpi,
  [switch]$Irq,
  [switch]$StrictIrq,
  [switch]$ExplicitTeardown,
  [switch]$KeepRunning,
  [string]$Firmware = 'C:\rock5t\firmware\mali_csffw.bin',
  [string]$Gpudiag = (Join-Path $PSScriptRoot 'gpudiag.ps1'),
  [string]$LogDir = 'C:\rock5t\gpu\logs'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$FirmwareSha256 = 'a27847ea11f8efb3136340c3ba8aab413ae25145eeb4a7f64ff5edd829a2405b'

# 模拟模式（电脑上测试）绝不写缺省的 C:\rock5t\gpu\logs：没显式给 -LogDir 就改到 %TEMP%
if ($env:RK3588GPU_MOCK -and -not $PSBoundParameters.ContainsKey('LogDir')) { $LogDir = Join-Path ([IO.Path]::GetTempPath()) 'rk3588gpu-mock-logs' }
New-Item -ItemType Directory -Force $LogDir | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$summaryPath = Join-Path $LogDir "stage0-$stamp.txt"
function Say([string]$s = '') {
  [Console]::Out.WriteLine($s); [Console]::Out.Flush()
  try { [IO.File]::AppendAllText($summaryPath, $s + "`n", $Utf8) } catch { }
}
$results = [Collections.Generic.List[object]]::new()
$script:StepNo = 0
$runSw = [Diagnostics.Stopwatch]::StartNew()

function Show-Table {
  Say ''
  Say ('  {0,3}  {1,-24} {2,-5} {3,12} {4,9}  {5}' -f '#', 'step', 'result', 'driver_us', 'wall_ms', 'notes')
  foreach ($x in $results) {
    Say ('  {0,3}  {1,-24} {2,-5} {3,12} {4,9:F0}  {5}' -f $x.No, $x.Name, $x.Result, $x.DriverUs, $x.WallMs, $x.Note)
  }
}
# 驱动的 RK3588GPU_RESULT（操作类）；查询类返回 $null
function Get-DriverResult($r) {
  if (-not $r -or -not $r.Data) { return $null }
  $d = $r.Data
  if ($d -is [array]) { if ($d.Count -eq 0) { return $null }; $d = $d[-1] }
  if ($d.PSObject.Properties['Result']) { return $d.Result }
  if ($d.PSObject.Properties['Out'] -and $d.Out.PSObject.Properties['Result']) { return $d.Out.Result }
  return $null
}
function Stop-Run([string]$name, $r, [string]$reason) {
  Say ''
  Say ("STOP at step {0} '{1}': {2}" -f $script:StepNo, $name, $reason)
  $res = Get-DriverResult $r
  if ($res) {
    $stepNames = @('DONE', 'STATE', 'ACPI', 'PRECHECK', 'FIRST_READ', 'RESET', 'L2', 'IRQ', 'FW_PARSE', 'FW_ALLOC', 'FW_MAP', 'AS_ENABLE', 'MCU_BOOT', 'GLB_IFACE', 'PING', 'MCU_HALT')
    $sn = if ([int]$res.Step -lt $stepNames.Count) { $stepNames[[int]$res.Step] } else { '?' }
    Say ("  driver result: status 0x{0:X8}  Step {1} ({2})  elapsed {3} us" -f [uint32]$res.Status, $res.Step, $sn, $res.ElapsedUs)
  }
  if ($r -and $r.Checks) { foreach ($c in $r.Checks | Where-Object { -not $_.Ok -and -not $_.Soft }) { Say ("  check failed: {0} = {1} (want {2})" -f $c.Name, $c.Actual, $c.Expected) } }
  # gpudiag 自己把日志尾打印到控制台；这里再把同一段文字只追加进汇总文件
  $saveTail = { param($t) if ($t -and $t.Data -and $t.Data.PSObject.Properties['Text']) { try { [IO.File]::AppendAllText($summaryPath, $t.Data.Text + "`n", $Utf8) } catch { } } }
  Say '--- last 50 lines of the driver log (gpudiag log -Tail 50)'
  $t = @(& $Gpudiag log -Tail 50 -LogDir $LogDir -PassThru) | Select-Object -Last 1
  if ($LASTEXITCODE) {
    Say '--- device not reachable; last 50 lines of the write-through file (gpudiag log -Kernel -Tail 50)'
    $t = @(& $Gpudiag log -Kernel -Tail 50 -LogDir $LogDir -PassThru) | Select-Object -Last 1
  }
  & $saveTail $t
  Show-Table
  Say ''
  Say ("RESULT: FAIL at step {0} '{1}' after {2:F1} s. GPU left as it is (no automatic power off); 'gpudiag.ps1 state' / 'power off' by hand." -f $script:StepNo, $name, $runSw.Elapsed.TotalSeconds)
  Say "summary: $summaryPath"
  exit 1
}
# 跑一步：gpudiag <位置参数> <命名参数> -PassThru；退出码非 0 或 $check 返回了原因 → 必须的步骤立即停，可选步骤记 WARN。
# 命名参数必须用哈希表展开（@named）：数组展开（@array）里的 '-PassThru' 只会被当成位置参数塞进 gpudiag 的 $Rest。
function Invoke-Step([string]$name, [string[]]$pos, [hashtable]$named = @{}, [scriptblock]$check = $null, [scriptblock]$note = $null, [switch]$Optional) {
  $script:StepNo++
  $nm = @{}; foreach ($k in $named.Keys) { $nm[$k] = $named[$k] }
  $nm['PassThru'] = $true; $nm['LogDir'] = $LogDir
  $shown = @($pos) + @(foreach ($k in $named.Keys | Sort-Object) { $v = $named[$k]; if ($v -is [bool]) { if ($v) { "-$k" } } else { "-$k $v" } })
  Say ''
  Say ("=== step {0}: {1}   (gpudiag {2})" -f $script:StepNo, $name, ($shown -join ' '))
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $out = & $Gpudiag @pos @nm
  $code = $LASTEXITCODE
  $sw.Stop()
  $r = @($out | Where-Object { $_ -and $_.PSObject.Properties['ExitCode'] }) | Select-Object -Last 1
  $reason = $null
  if (-not $r) { $reason = "gpudiag gave no result (exit $code)" }
  elseif ($code -ne 0) { $reason = "gpudiag exit $code" + $(switch ($code) { 1 { ' (operation failed)' } 2 { ' (request failed)' } 3 { ' (value check failed)' } default { '' } }) }
  elseif ($check) { $reason = & $check $r }
  $res = Get-DriverResult $r
  $noteText = ''
  if ($r -and $note) { try { $noteText = [string](& $note $r) } catch { $noteText = "(note: $($_.Exception.Message))" } }
  $status = if (-not $reason) { 'ok' } elseif ($Optional) { 'WARN' } else { 'FAIL' }
  if ($reason) { $noteText = ($noteText + ' ' + $reason).Trim() }
  $results.Add([pscustomobject]@{ No = $script:StepNo; Name = $name; Result = $status; DriverUs = $(if ($res) { $res.ElapsedUs } else { '-' }); WallMs = $sw.Elapsed.TotalMilliseconds; Note = $noteText })
  Say ("--> step {0} {1}: {2}{3}" -f $script:StepNo, $name, $status, $(if ($reason) { " ($reason)" } else { '' }))
  if ($reason -and -not $Optional) { Stop-Run $name $r $reason }
  return $r
}
function U32([byte[]]$b, [int]$o) { if ($null -eq $b -or $b.Length -lt $o + 4) { return $null }; return [BitConverter]::ToUInt32($b, $o) }
# $want：@{ 下标 = @(名字, 期望值) }；全对返回 $null，否则返回不符项的说明
function Test-Words([uint32[]]$vals, [hashtable]$want) {
  $bad = @()
  foreach ($i in $want.Keys | Sort-Object) {
    $got = if ($i -lt $vals.Count) { $vals[$i] } else { $null }
    if ($null -eq $got -or [uint64]$got -ne [uint64]$want[$i][1]) { $bad += ('{0} = {1} (want 0x{2:X8})' -f $want[$i][0], $(if ($null -eq $got) { 'missing' } else { '0x{0:X8}' -f $got }), [uint64]$want[$i][1]) }
  }
  if ($bad) { return ($bad -join '; ') }
  return $null
}

# ---------------------------------------------------------------------------------------------------------------------
Say ("run-stage0 {0}  host {1}  pid {2}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz'), [Environment]::MachineName, $PID)
Say ("options: Rounds {0}, PingCount {1}, Acpi {2}, Irq {3}, StrictIrq {4}, ExplicitTeardown {5}, KeepRunning {6}" -f $Rounds, $PingCount, [bool]$Acpi, [bool]$Irq, [bool]$StrictIrq, [bool]$ExplicitTeardown, [bool]$KeepRunning)
Say "summary file: $summaryPath"

# ---- 前置检查（不发任何 IOCTL） ----
$pre = @()
$mock = [bool]$env:RK3588GPU_MOCK
if (-not (Test-Path -LiteralPath $Gpudiag)) { $pre += "gpudiag.ps1 not found: $Gpudiag" }
if (-not $mock) {
  $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
  if (-not $admin) { $pre += 'not running as administrator (\\.\rk3588gpu is administrators/SYSTEM only)' }
  $dev = Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0' -ErrorAction SilentlyContinue
  if (-not $dev) { $pre += 'device ACPI\RKCP3005\0 not present: is ACPITABL.DAT installed and Windows rebooted since? (install-gpu.ps1)' }
  elseif ($dev.Status -ne 'OK') {
    $pc = Get-PnpDeviceProperty -InstanceId 'ACPI\RKCP3005\0' -KeyName DEVPKEY_Device_ProblemCode -ErrorAction SilentlyContinue
    # 属性不存在时对象无 Data 成员，StrictMode 3 下 .Data 抛（c97a143 对 uninstall-gpu.ps1 的同款修法）
    $pre += "device ACPI\RKCP3005\0 status $($dev.Status) (problem code $(if ($pc -and $pc.PSObject.Properties['Data']) { $pc.Data } else { '?' }))"
  }
} else { Say 'MOCK mode (RK3588GPU_MOCK set): device and administrator checks skipped' }
if (-not (Test-Path -LiteralPath $Firmware)) { $pre += "firmware not found: $Firmware" }
elseif ((Get-FileHash -LiteralPath $Firmware -Algorithm SHA256).Hash.ToLower() -ne $FirmwareSha256) { $pre += "firmware $Firmware sha256 is not $FirmwareSha256" }
if ($pre) {
  foreach ($p in $pre) { Say "PRECHECK FAILED: $p" }
  Say 'RESULT: not started (exit 2)'
  exit 2
}
Say 'precheck: ok (gpudiag present, device OK, firmware sha256 ok)'

$acpiNamed = @{ Acpi = [bool]$Acpi }     # power on/off：-Acpi = RK3588GPU_F_USE_ACPI
$irqNamed = @{ Irq = [bool]$Irq }        # reset / fw start / ping：-Irq = 不带 RK3588GPU_F_POLL

# ---- 第 1 步：state（05 第 6 节第 1、2 条），必要时先清场 ----
$st = Invoke-Step 'state' @('state') -note { param($r) 'driver {0}, hw {1}, PD_GPU {2}' -f $r.Data.DriverVersion, $r.Data.HwState, $(if ($r.Data.PmuRepair -band 2) { 'on' } else { 'off' }) }
$hw = [int]$st.Data.HwState
if ($hw -eq 4) { Stop-Run 'state' $st 'HwState BROKEN: a teardown failed earlier; reboot the board (C:\rock5t\tools\rock5t-boot.ps1 -Target windows) first' }
if ($hw -ne 0) {
  Say "HwState is $hw, not OFF: powering off first (cleanup)"
  [void](Invoke-Step 'power off (cleanup)' @('power', 'off') $acpiNamed)
  [void](Invoke-Step 'state (after cleanup)' @('state') -check { param($r) if ([int]$r.Data.HwState -ne 0) { "HwState $($r.Data.HwState), want 0 (OFF)" } })
}
[void](Invoke-Step 'pmu (P0 snapshot)' @('pmu') -note { param($r) 'PD_GPU {0}, GATE_CON66 0x{1:X}, CLKSEL_CON158 0x{2:X}' -f $(if ($r.Data.PdGpuOn) { 'on' } else { 'off' }), $r.Data.Gate66, $r.Data.Clksel158 })

# ---- POWER_ON 之前确认写穿日志已打开（收尾 C1-1）----
# 依据：08 第 3 节第 3 条"POWER_ON 前必须先确认 F_LIVELOG"；09 第 6 节第 4 条：F_LIVELOG(0x2) 要等第一个操作类 IOCTL
# 才置上（driver/ioctl.c GpuOpBegin → GpuLogPersist 才会打开文件），GET_STATE、READ_PHYS 都不会打开。
# acpi PWST：SSDT 里只有 Return ((RPST >> 1) & 1)，只读 PMU 0x290，不改硬件状态（acpi/gpu0-ssdt.asl）；T1 手工就是这样打开的。
# PWST 求值本身失败只记 WARN：GpuOpBegin 在求值之前就已尝试打开文件，判据只看下一步 state 的 Flags。
[void](Invoke-Step 'acpi PWST (live log)' @('acpi', 'PWST') -Optional -note { param($r) 'PWST {0} (1 = PD_GPU on)' -f $r.Data.Value[0] })
# 用 -Optional 只是为了不走 Stop-Run（那是退出码 1）；不满足时下面按前置检查失败处理，退出码 2，不跑任何会动硬件的 IOCTL
[void](Invoke-Step 'state (live log)' @('state') -Optional -check {
    param($r) if (-not ([uint32]$r.Data.Flags -band 0x2)) { 'lacks F_LIVELOG (0x2)' }   # 表里与 note 拼成 "flags 0x… lacks …"
  } -note { param($r) 'flags 0x{0:X}' -f [uint32]$r.Data.Flags })
$liveRow = $results[$results.Count - 1]
if ($liveRow.Result -ne 'ok') {
  Say ''
  Say ("PRECHECK FAILED: the driver's live log file is not open before POWER_ON ({0})" -f $liveRow.Note)
  Say '  check: reg query HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v LiveLog   (0 = live log off)'
  Say '  check: the directory C:\rock5t\gpu\logs exists and is writable (the driver writes rk3588gpu-kernel.log there)'
  Say "  check: a line 'log: cannot open the live log file (status 0x...)' in the driver log (gpudiag.ps1 log -Tail 50):"
  Say '         0xC000003A = directory missing, 0xC0000022 = access denied, 0xC0000043 = sharing violation'
  Show-Table
  Say ''
  Say 'RESULT: not started (exit 2): live log not open; no POWER_ON or other hardware-changing IOCTL was sent'
  Say "summary: $summaryPath"
  exit 2
}

for ($round = 1; $round -le $Rounds; $round++) {
  Say ''
  Say ("##### round {0} of {1}" -f $round, $Rounds)
  $p = "r$round "
  [void](Invoke-Step "${p}power on" @('power', 'on') $acpiNamed -note { param($r) 'gpu_id 0x{0:X8}' -f $r.Data.GpuId })
  [void](Invoke-Step "${p}read ids" @('read', '0x0', '7') -check {
      param($r) Test-Words $r.Data.Values @{ 0 = @('GPU_ID', 0xA8670005L); 1 = @('L2_FEATURES', 0x07120306); 4 = @('MEM_FEATURES', 0x301); 5 = @('MMU_FEATURES', 0x2830); 6 = @('AS_PRESENT', 0xFF) }
    } -note { param($r) 'id 0x{0:X8} l2 0x{1:X8} mem 0x{2:X} mmu 0x{3:X} as 0x{4:X}' -f $r.Data.Values[0], $r.Data.Values[1], $r.Data.Values[4], $r.Data.Values[5], $r.Data.Values[6] })
  [void](Invoke-Step "${p}read shader_present" @('read', '0x100', '2') -check {
      param($r) Test-Words $r.Data.Values @{ 0 = @('SHADER_PRESENT_LO', 0x50005); 1 = @('SHADER_PRESENT_HI', 0) }
    } -note { param($r) 'shader 0x{0:X8}{1:X8}' -f $r.Data.Values[1], $r.Data.Values[0] })
  [void](Invoke-Step "${p}reset soft" @('reset', 'soft') $irqNamed -note { param($r) 'by_irq {0}' -f $r.Data.ByIrq })
  [void](Invoke-Step "${p}l2 on" @('l2', 'on') -note { param($r) 'l2_ready 0x{0:X}' -f $r.Data.L2Ready })
  [void](Invoke-Step "${p}irqtest gpu" @('irqtest', 'gpu') -note { param($r) 'latency {0} us' -f $r.Data[0].Out.LatencyUs })
  [void](Invoke-Step "${p}irqtest job" @('irqtest', 'job') -Optional:(-not $StrictIrq) -note { param($r) 'latency {0} us' -f $r.Data[0].Out.LatencyUs })
  [void](Invoke-Step "${p}irqtest mmu" @('irqtest', 'mmu') -Optional:(-not $StrictIrq) -note { param($r) 'latency {0} us' -f $r.Data[0].Out.LatencyUs })
  [void](Invoke-Step "${p}fw load" @('fw', 'load', $Firmware) -note { param($r) '{0} sections, pt_root 0x{1:X}' -f $r.Data.SectionCount, $r.Data.PtRootPhys })
  [void](Invoke-Step "${p}fw start" @('fw', 'start') $irqNamed -note { param($r) 'glb 0x{0:X8} groups {1} by_irq {2}' -f $r.Data.GlbVersion, $r.Data.GroupNum, $r.Data.ByIrq })
  [void](Invoke-Step "${p}mcu global control" @('mcu', '0x04000000', '0x20') -check {
      param($r) $b = $r.Data.Bytes; $bad = @()
      if ((U32 $b 0) -ne 0x01050000) { $bad += ('version = 0x{0:X8} (want 0x01050000)' -f (U32 $b 0)) }
      if ((U32 $b 0x10) -ne 8) { $bad += ('group_num = {0} (want 8)' -f (U32 $b 0x10)) }
      if ($bad) { $bad -join '; ' }
    } -note { param($r) 'version 0x{0:X8} group_num {1}' -f (U32 $r.Data.Bytes 0), (U32 $r.Data.Bytes 0x10) })
  [void](Invoke-Step "${p}mcu csg0 control" @('mcu', '0x04001000', '0x20') -check {
      param($r) if ((U32 $r.Data.Bytes 0x14) -ne 8) { 'stream_num = {0} (want 8)' -f (U32 $r.Data.Bytes 0x14) }
    } -note { param($r) 'stream_num {0} stream_stride 0x{1:X}' -f (U32 $r.Data.Bytes 0x14), (U32 $r.Data.Bytes 0x18) })
  [void](Invoke-Step "${p}as0 walk 0x04000000" @('as0', '0x04000000') -note { param($r) 'walk_phys 0x{0:X}' -f $r.Data.WalkPhys })
  [void](Invoke-Step "${p}ping x$PingCount" @('ping') (@{ Count = $PingCount } + $irqNamed) -check {
      param($r) $n = @($r.Data | Where-Object { [uint32]$_.Result.Status -eq 0 }).Count; if ($n -ne $PingCount) { "$n of $PingCount acked" }
    } -note { param($r) $t = @($r.Data | ForEach-Object { [double]$_.Result.ElapsedUs }); 'avg {0:F0} us max {1:F0} us' -f ($t | Measure-Object -Average).Average, ($t | Measure-Object -Maximum).Maximum })
  if ($round -eq $Rounds -and $KeepRunning) { Say 'KeepRunning: firmware left running after the last ping'; break }
  [void](Invoke-Step "${p}fw stop" @('fw', 'stop') -note { param($r) 'mcu_status {0}' -f $r.Data.McuStatus })
  if ($ExplicitTeardown) {
    [void](Invoke-Step "${p}fw unload" @('fw', 'unload'))
    [void](Invoke-Step "${p}l2 off" @('l2', 'off'))
  }
  [void](Invoke-Step "${p}power off" @('power', 'off') $acpiNamed -note { param($r) 'pmu_repair 0x{0:X8}' -f $r.Data.PmuRepairAfter })
  [void](Invoke-Step "${p}state" @('state') -check {
      param($r) $bad = @()
      if ([int]$r.Data.HwState -ne 0) { $bad += "HwState $($r.Data.HwState) (want 0 OFF)" }
      if ($r.Data.Flags -band 0x8) { $bad += 'STATE_F_LEAKED set' }
      if ($bad) { $bad -join '; ' }
    } -note { param($r) 'hw {0}, flags 0x{1:X}, isr job/mmu/gpu {2}/{3}/{4}' -f $r.Data.HwState, $r.Data.Flags, $r.Data.Irq[0].IsrCount, $r.Data.Irq[1].IsrCount, $r.Data.Irq[2].IsrCount })
}

Show-Table
$warn = @($results | Where-Object Result -eq 'WARN')
Say ''
Say ("RESULT: PASS  {0} steps, {1} warning(s), {2:F1} s" -f $results.Count, $warn.Count, $runSw.Elapsed.TotalSeconds)
Say 'PASS list:'
Say '  [x] 1 ACPI\RKCP3005\0 started; GET_STATE: GSIV 124/125/126, MMIO 0xFB000000/0x200000'
Say '  [x] 2 P0 snapshot of PMU/CRU after Windows boot recorded (pmu step)'
# 收尾 C1-1：不是 05 第 6 节的验收条目，所以不编号；依据 08 第 3 节第 3 条
Say '  [x] - live log file open before the first POWER_ON (acpi PWST, then GET_STATE.Flags has F_LIVELOG 0x2)'
Say '  [x] 3 POWER_ON: GPU_ID 0xA8670005, L2_FEATURES 0x07120306, MEM_FEATURES 0x301, AS_PRESENT 0xFF, SHADER_PRESENT 0x50005'
Say '  [x] 4 soft reset within 100 ms; L2 ready'
Say ('  [{0}] 5 IRQ_TEST: gpu fired{1}' -f 'x', $(if ($warn | Where-Object Name -like '*irqtest*') { ' (job/mmu: see WARN rows)' } else { ', job and mmu fired too' }))
Say '  [x] 6 FW_LOAD + FW_START: global version 0x01050000, group_num 8, stream_num 8'
Say "  [x] 7 PING acked within 100 ms ($PingCount per round)"
if ($KeepRunning) { Say "  [ ] 8 FW_STOP + POWER_OFF: last round left running (-KeepRunning); $($Rounds - 1) clean teardown(s) done" }
else { Say "  [x] 8 FW_STOP + POWER_OFF clean, then POWER_ON..PING again ($Rounds rounds)" }
Say '  [ ] 9 driver unload / reboot / System event log: not covered by this script (fetch-logs.ps1, then check by hand)'
Say "summary: $summaryPath"
exit 0
