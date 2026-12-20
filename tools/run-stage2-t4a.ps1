# run-stage2-t4a.ps1：板上一键跑接口探针回归（13 个验收项里除第 9 项的 Linkr 截图与两步"需用户批准"的项外的全部自动化部分）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-CONF-VRF
<#
.SYNOPSIS
  在板上（管理员 pwsh）推进 WDDM 驱动的接口探针回归：装 WDDM 包 → kmtprobe 六个子命令 →
  桌面基线比对 → Verifier → 回退/切回 → MCDM 变体一轮 → 汇总。每步 PASS/FAIL/INFO 写 t4a-<时间>.log，退出码 = 失败步数。
  第 10 项（Verifier）必须重启才生效，所以分两次运行：第一次跑步骤 1～4 与 5a（设好只管下一次启动的
  oneboot Verifier）就汇总结束；手动重启一次进 Windows 后加 -ResumeAfterVerifier 再跑一次：5b 与步骤 6～8。
  -SkipVerifier 时一次跑完（不含第 10 项）。

.DESCRIPTION
  **需用户批准、本脚本只打印命令不执行的两步**：
    * 第 12 项，安全模式兜底预演（前置，先于第 1 项）：脚本把 bcdedit/重启/回退的命令打印出来，由人在得到用户批准后执行，
      结果由人在日志里补记。脚本里这一项永远是 INFO。
    * 开发期 TdrDelay=10：脚本只导出 GraphicsDrivers 键备份（只读）、读出当前 TdrDelay，把设置与恢复的 reg 命令
      打印出来；不写注册表。没设成 10 不算失败（INFO），第 10 项的 Verifier 轮与可能的 TDR 观察要人自己判断要不要先设。
    （可选的 CRU 硬复位位单测也需用户批准，不在本脚本里。）

  步骤（步骤 5 分两段）：
    0. 前置：管理员检查；-Package 存在（wddm\rk3588gpu.inf、install-gpu.ps1）；kmtprobe 找得到；板上 GPU 设备
       ACPI\RKCP3005\0 存在（这一条也保证本脚本在 PC 上误跑时在任何改动之前就停：<LogDir>、-base 目录、日志文件都在
       前置通过之后才建/写，前置失败只写控制台）；-ResumeAfterVerifier 时另要找到上次的 -base 目录（见 5b）；
       打印上面两步的命令（续跑时不再打印第 12 项）。
    1. 基线（第 9 项的前半）：Get-Process dwm -Module → 存；dxdiag /t → 存；pnputil 三列表
       （/enum-devices /connected、/class Display、/class System）→ 存；kmtprobe enum → 存。
       PC 侧的 Linkr 截图（基线帧）在本步骤前后另行手工拍摄（不在本脚本里）。
    2. 第 1、2 项：<Package>\install-gpu.ps1 -Variant wddm -PackageDir <Package> -GpuRoot <GpuRoot>
       → pnputil /enum-devices /class Display 出现 ACPI\RKCP3005 且 OK；注册表软件键（Class\{4d36e968-…}\000X）
       FeatureScore=0xD1、无 UserModeDriverName、sc qc：type=1 start=3 group=Video。
       **装失败（第 1 项 FAIL）就不往下跑步骤 3～7**（设备在、没给 -NoRollback 时 install-gpu.ps1 自己回退到 KMDF 留档包，
       含第 3c～3e 步抛异常的情况），直接汇总。
       install-gpu.ps1 退出码 3010 = reboot pending（驱动这一步要求重启，它没核对、没回退）：本脚本**即停**，
       该步记 INFO，提示重启后重跑；步骤 6、7 里的 install-gpu 调用同样处理。
    3. 第 3～8 项：kmtprobe enum / open / loopback 4096 65536 262144 1048576 / escctx / irqtest / counters。
       每项 PASS = kmtprobe 退出码 0 **且** 末行 RESULT 判为 PASS（计数写法 `RESULT pass=<n> fail=<n> skip=<n> exit=<e>`
       要 pass ≥ 1、fail = 0、exit = 0；pass = 0 是一项都没判，如没认出我们的适配器，记 FAIL；旧写法 `RESULT PASS` 照认）。
       第 7 项的判定：每路 = 该路 isr_claimed 增量 ≥ 1 且 IRQ_TEST 操作成功（驱动不因引擎在运行而拒绝，
       不屏蔽其它路）且 LatencyUs ≤ 50 ms；NotOurs 是适配器级计数，kmtprobe 单独报一行（增量 > 4 WARN，
       不判）。汇总行逐路列出 job/mmu/gpu 的结果、增量与延迟，NotOurs 单列，只通 job 一路时提示退路。
       管理级码（0x808 IRQ_TEST）要 elevated 运行，本脚本前置已要求管理员。
    4. 第 9 项：dwm 模块表、dxdiag、pnputil /enum-devices /connected 再采一遍，与基线比：按设备块比（ACPI\RKCP3005 自己的块
       从装前的 System 类变成 Display 类是预期，排除在外），其它任何设备块的新增/删除/变化都算 FAIL；
       BasicDisplay/BasicRender 仍 OK。
    5. 第 10 项（-SkipVerifier 跳过）：Verifier **必须重启生效**（只 restart-device 不够），分两段
       （用 oneboot：只需一次重启，手动做：C:\rock5t\tools\rock5t-boot.ps1 -Target windows）：
       5a（第一次运行，步骤 4 之后）：verifier /standard /driver rk3588gpu.sys → verifier /bootmode oneboot（只对下一次
          启动生效、之后自动恢复，不残留 Verifier 设置；15 §T3 / 17 的先例，板上实测两条退出码都是 2 = 需重启）→ 在本次的
          -base 目录写标记 verifier-5a.txt → 记 INFO"需要重启，重启后用 -ResumeAfterVerifier 继续"（附 Boot Mode 是否
          Oneboot）→ 跳到汇总结束（5a 不算 FAIL，退出码只含步骤 1～4 的失败；步骤 6、7 留给续跑）。
       5b（-ResumeAfterVerifier：跳过步骤 1～4）：基线目录 = <LogDir> 下名字最新（时间戳最大）且含 verifier-5a.txt 的
          t4a-<时间>-base（即 5a 那次运行的 -base 目录；步骤 1 的基线文件在那里，续跑的产物也写进去；找不到 = 前置失败）
          → verifier /query 的受验证列表里要有 MODULE: rk3588gpu.sys（不在 = FAIL 并停在这里；没重启过就重启后再续跑，
          重启过则 oneboot 已用掉，要重跑第一段）→ pnputil /restart-device → 重跑步骤 3 的六项（记 [verifier]）→
          verifier /reset 兜底（六项中途出异常也做；oneboot 下下次重启本来就清，不再另记"需再重启清除"；本次启动里
          Verifier 仍生效，步骤 6～8 在它下面跑）→ 标记改名 verifier-5a.done.txt（不会被下一次续跑再选中）→ 继续步骤 6～8。
    6. 第 11 项：<Package>\install-gpu.ps1 -PackageDir <RollbackPackage>（KMDF 留档包，install-gpu 按 INF 的 [*.Wdf] 段自动识别，
       不给 -Variant）→ 留档包里的 run-stage0.ps1 -Rounds 1（KMDF 兼容一轮：power on … ping … power off）→
       <Package>\install-gpu.ps1 -Variant wddm 切回。三次都用**新包里的** install-gpu.ps1（装 KMDF 包时 install-gpu 会把
       留档包里的旧 install-gpu.ps1 拷进 <GpuRoot>\tools，那个版本没有 -Variant）。
    7. 第 13 项：装 MCDM 变体（-Variant mcdm）→ dxdiag 的 "MCDM Devices" 段非空 → kmtprobe enum 缺省枚举不含我们
       （输出里没有 ours=1）→ 装回 Display 版。
    8. 汇总：每步 PASS/FAIL/INFO 表 + RESULT 行；退出码 = 失败步数。步骤中途未预期的终止错误打 ABORTED 并记一条 FAIL
       。RESULT：有失败 = FAIL；否则 5a 结束 = PAUSED、3010 即停 = STOPPED、跑完 = PASS。TdrDelay 与汇总两行的
       项号列是 '-'。不碰注册表，所以没有要恢复的值。

  依赖：install-gpu.ps1 的 -Variant wddm|mcdm / -PackageDir / -GpuRoot；包里
  wddm\、mcdm\ 两套变体与 kmtprobe-arm64.exe（Step 0 的 build.ps1）；驱动侧 Escape 0xE00/0xE01/0x808（路 2 escape.c）。
  仍依赖路 1：hw.c GpuOpIrqTest 在引擎运行时可用，否则第 7 项三路都是 step=STATE。

  板上访问约定（见 tools/README.md）：ssh <开发板>（用户 meari，pwsh 7，管理员）；复杂命令先 scp 再跑。
  通常直接在包目录里跑（第一次装 WDDM 包之前 <GpuRoot>\tools 里还没有新工具）：
    pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4a.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本>
  同一时间只允许一个人/代理操作板子。

.PARAMETER Package
  驱动包目录（out\<时间> 结构：wddm\、mcdm\ 子目录 + ACPITABL.DAT + 工具 + kmtprobe-arm64.exe）。
.PARAMETER SkipVerifier
  跳过步骤 5（第 10 项，Verifier 那轮）；一次跑完步骤 1～8。不能与 -ResumeAfterVerifier 同用。
.PARAMETER ResumeAfterVerifier
  第 10 项后半：第一次运行做完 5a（oneboot）、手动重启一次进 Windows 后用它续跑——跳过步骤 1～4，
  做 5b，再做步骤 6～8。基线目录取 <LogDir> 下名字最新且含 verifier-5a.txt 的 t4a-<时间>-base（5a 结束时打印的就是它）。
.PARAMETER RollbackPackage
  第 11 项用的 KMDF 留档包目录；缺省与 install-gpu.ps1 / uninstall-gpu.ps1 相同（见各自 param 段）。
.PARAMETER GpuRoot
  板上工作目录，缺省 C:\rock5t\gpu（与 install-gpu.ps1 -GpuRoot 相同）。
.PARAMETER Kmtprobe
  kmtprobe.exe 路径；缺省依次找 <Package>\kmtprobe-arm64.exe（与包里的驱动同一次构建）、<GpuRoot>\tools\kmtprobe.exe
  （install-gpu.ps1 拷过去的名字）、<Package>\kmtprobe.exe、<Package>\tools\kmtprobe.exe。
.PARAMETER LogDir
  日志目录，缺省 <GpuRoot>\logs。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<包>\run-stage2-t4a.ps1 -Package C:\rock5t\drivers\rk3588gpu\<包>
.EXAMPLE
  （5a 之后重启进 Windows，再）
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<包>\run-stage2-t4a.ps1 -Package C:\rock5t\drivers\rk3588gpu\<包> -ResumeAfterVerifier
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Mandatory)][string]$Package,
  [switch]$SkipVerifier,
  [switch]$ResumeAfterVerifier,     # 
  [string]$RollbackPackage = 'C:\rock5t\drivers\rk3588gpu\0.0.1008.1840',
  [string]$GpuRoot = 'C:\rock5t\gpu',
  [string]$Kmtprobe = '',
  [string]$LogDir = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$InstanceId = 'ACPI\RKCP3005\0'
$DisplayClassGuid = '{4d36e968-e325-11ce-bfc1-08002be10318}'
$GdKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
$GdKeyReg = 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
$OurDevicePattern = 'RKCP3005|RK3588|Mali|rk3588gpu'      # 我们自己的设备块（装前装后本来就该变）
$VerifierMark = 'verifier-5a.txt'                          # 5a 写在 -base 目录里的标记，5b 靠它找基线目录
if (-not $LogDir) { $LogDir = Join-Path $GpuRoot 'logs' }
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
#<LogDir>、-base 目录、日志文件都等前置（设备守卫）通过之后才建/写；在那之前 Say 只写控制台并攒着，通过后补进日志
$summaryPath = $null
$baseDir = $null
$script:EarlyLines = [Collections.Generic.List[string]]::new()

function Say([string]$s = '') {
  [Console]::Out.WriteLine($s); [Console]::Out.Flush()
  if ($summaryPath) { try { [IO.File]::AppendAllText($summaryPath, $s + "`n", $Utf8) } catch { } }
  else { $script:EarlyLines.Add($s) }
}

# 一步的登记与判定：$Ok 为 $null → INFO；true/false → PASS/FAIL
$script:Results = [Collections.Generic.List[object]]::new()
$script:StepNo = 0
$script:Fails = 0
function Record([string]$T4a, [string]$Name, $Ok, [string]$Note = '') {
  $script:StepNo++
  $v = if ($null -eq $Ok) { 'INFO' } elseif ($Ok) { 'PASS' } else { 'FAIL' }
  if ($Ok -eq $false) { $script:Fails++ }
  $script:Results.Add([pscustomobject]@{ No = $script:StepNo; T4a = $T4a; Name = $Name; Result = $v; Note = $Note })
  # 不属于任何验收项的行（TdrDelay、汇总、异常/即停）项号列记 '-'，不占第 0、8 项的号
  $tag = if ($T4a -eq '-') { '-' } else { "T4a-$T4a" }
  Say ("  [{0}] {1,-6} step {2}: {3} — {4}" -f $v, $tag, $script:StepNo, $Name, $Note)
}
function Show-Table {
  Say ''
  Say ('  {0,3}  {1,-6} {2,-36} {3,-5}  {4}' -f '#', 'T4a', 'step', 'res', 'notes')
  foreach ($x in $script:Results) {
    Say ('  {0,3}  {1,-6} {2,-36} {3,-5}  {4}' -f $x.No, $x.T4a, $x.Name, $x.Result, $x.Note)
  }
}

# 原生命令（pnputil/verifier/sc/reg/dxdiag）：输出收进来同时落日志，返回退出码；输出另存 $script:NativeOut（5b 判 verifier /query）
function Invoke-Native([string]$Exe, [string[]]$ArgList, [string]$SaveTo = '') {
  $out = @(& $Exe @ArgList 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  foreach ($l in $out) { Say "    | $l" }
  #给了 SaveTo 就一定写文件（输出为空也写空文件），后面不带 -ErrorAction 的 Get-Content 不会因文件不存在而抛
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, [string[]]$out, $Utf8) }
  $script:NativeOut = $out
  return $code
}

# kmtprobe 的一行 RESULT 折成 PASS / FAIL / INFO；两种写法都不是时返回空串。
#   计数写法 RESULT pass=<n> fail=<n> skip=<n>[ exit=<e>][ 说明…]（契约见 mesa/tests/common/probe_result.h）：
#     fail 或 exit 不为 0 是 FAIL；否则 pass 不少于 1 是 PASS，pass 为 0（只记录、跳过、干跑、没认到我们的适配器）是 INFO。
#     与上板判据 probe-result（tools/ci/lib/board-checks.ps1 的 Test-BoardProbeResult）同一口径：PASS 即不写
#     AllowZeroPass 也通过，INFO 即只在写了 AllowZeroPass 时通过。以 pass= 一类计数起头却不合契约（缺 skip 等）的行
#     判 FAIL，上板判据同样判它失败。
#   旧写法 RESULT PASS|FAIL|INFO …（旧版 kmtprobe）：照原样取这个词。
function Get-KmtResultVerdict([string]$Line) {
  $m = [regex]::Match($Line, '^RESULT pass=(?<pass>\d+) fail=(?<fail>\d+) skip=(?<skip>\d+)(?: exit=(?<exit>-?\d+))?(?=\s|$)')
  if ($m.Success) {
    # 计数按数字串判是否为 0，不转整数：超长的数字串不会让整轮抛异常
    if ($m.Groups['fail'].Value -match '[1-9]') { return 'FAIL' }
    if ($m.Groups['exit'].Success -and $m.Groups['exit'].Value -match '[1-9]') { return 'FAIL' }
    if ($m.Groups['pass'].Value -match '[1-9]') { return 'PASS' }
    return 'INFO'
  }
  if ($Line -match '^RESULT (?:pass|fail|info)=') { return 'FAIL' }
  if ($Line -match '^RESULT (PASS|FAIL|INFO)\b') { return $Matches[1].ToUpperInvariant() }
  return ''
}

# kmtprobe 子命令：输出打屏 + 落日志 + 存档；返回 { Code; Lines; Result（末行 RESULT 折成的 PASS/FAIL/INFO，
# 见 Get-KmtResultVerdict；没有这一行为空串） }
function Invoke-Kmtprobe([string[]]$Sub, [string]$SaveTo) {
  $out = @(& $KmtprobeExe @Sub 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  foreach ($l in $out) { Say "    | $l" }
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, $out, $Utf8) }
  $res = ''
  # 选行照旧：不分大小写取最后一行 RESULT PASS|FAIL|INFO，计数写法的 RESULT pass= 也在其中
  $last = @($out | Where-Object { $_ -match '^RESULT (PASS|FAIL|INFO)\b' } | Select-Object -Last 1)
  if ($last.Count) { $res = Get-KmtResultVerdict $last[0] }
  return [pscustomobject]@{ Code = $code; Lines = $out; Result = $res }
}

# 从 kmtprobe 输出里摘一句给汇总表看的说明（判定仍以 RESULT 行为准）
function Get-KmtNote([string]$T4a, [string[]]$Lines) {
  $n = @()
  switch ($T4a) {
    '5' {
      foreach ($l in $Lines) {
        if ($l -match '^T4A-05 (PASS|FAIL) size=(\d+)') { $n += "$($Matches[2]) $($Matches[1])" }
      }
    }
    '6' {
      foreach ($l in $Lines) {
        if ($l -match 'esc_ctx .*same_process=(\d).*irql=(\d+) esc_flags=(\S+)') { $n += "same_process=$($Matches[1]) irql=$($Matches[2]) flags=$($Matches[3])" }
        if ($l -match 'admin_bit=(\d) self_elevated=(\d)') { $n += "admin_bit=$($Matches[1]) elevated=$($Matches[2])" }
      }
    }
    '7' {
      # 逐路 = 该路 isr_claimed 增量 + 操作结果 + 延迟；NotOurs 是适配器级，单列一次
      $per = [ordered]@{}
      $notOurs = ''
      foreach ($l in $Lines) {
        if ($l -match '^T4A-07 (PASS|FAIL) line=(\w+)') {
          $v = $Matches[1]; $ln = $Matches[2]
          $d = if ($l -match 'd_isr_claimed=(\d+)') { $Matches[1] } else { '?' }
          $lat = if ($l -match 'latency_us=(\d+)') { $Matches[1] } else { '?' }
          $st = if ($l -match ' step=(\w+)') { $Matches[1] } else { '' }
          $per[$ln] = "$ln $v(d_isr_claimed=$d, latency_us=$lat$(if ($v -eq 'FAIL' -and $st) { ", step=$st" }))"
        }
        if ($l -match '^T4A-07 (INFO|WARN) adapter_notours d_notours=(\d+)') {
          $notOurs = "NotOurs (adapter, index 0) d=$($Matches[2])$(if ($Matches[1] -eq 'WARN') { ' WARN (> 4, not judged)' })"
        }
      }
      if ($per.Count) { $n += ($per.Values -join ', ') }
      if ($notOurs) { $n += $notOurs }
      if (($per.Keys -contains 'job') -and ($per['job'] -like '* PASS*') -and -not (@($per.Values | Where-Object { $_ -like '* PASS*' }).Count -gt 1)) {
        $n += 'only job works: fallback (SSDT job first; MMU/GPU by DPC/timer polling)'
      }
      $n += 'criterion: isr_claimed delta of that line + op status 0 + latency <= 50 ms'
    }
    '8' {
      foreach ($l in $Lines) {
        if ($l -match 'paging_called=(\d)') { $n += "paging_called=$($Matches[1])" }
        if ($l -match '^T4A-08 PASS must_ask') { $n += 'must-ask QAI all >=1' }
        if ($l -match '^T4A-08 FAIL must_ask_missing type=(\d+) (\w+)') { $n += "missing QAI $($Matches[2])" }
        if ($l -match 'unknown_qai total=(\d+)') { $n += "unknown QAI total $($Matches[1])" }
      }
    }
  }
  return ($n -join '; ')
}

# 调另一个 .ps1（install-gpu / run-stage0）：true = 退出码 0。它进管道的输出逐行转进日志（不混进本函数的返回值）；
# 它抛出的终止错误只记一行、算失败，不中断回归序列。退出码另存 $script:ToolExit（抛错 = -1；判 3010 用）
$script:ToolExit = 0
$script:NativeOut = @()
function Invoke-Tool([string]$Path, [string[]]$ArgList) {
  $global:LASTEXITCODE = 0
  $script:ToolExit = -1
  try {
    # 开发板实测：`& <脚本> @ArgList` 的数组展开会把 '-Variant' 这样的元素当成参数名去绑定，
    # 报"找不到与参数名称 '-Variant' 匹配的参数"（install-gpu.ps1 明明有该参数）。改为子进程 `pwsh -File`：
    # 数组元素按原样作为命令行参数传入（板上 -File 方式已验证可用），退出码经 $LASTEXITCODE 返回，
    # 顺带隔离子脚本的 $ErrorActionPreference / StrictMode 等全局状态。
    & pwsh -NoProfile -File $Path @ArgList 2>&1 | ForEach-Object { Say "    | $_" }
  } catch {
    Say ("    ! {0} threw: {1}" -f $Path, $_.Exception.Message)
    return $false
  }
  $script:ToolExit = $LASTEXITCODE
  return ($LASTEXITCODE -eq 0)
}

#install-gpu.ps1 退出码 3010 = reboot pending（驱动这一步要求重启；install-gpu 没核对、没回退）：该步记 INFO，
# 整个序列即停（抛给主流程的 catch，按 StopReason 区分于未预期异常），汇总提示重启后重跑
$script:StopReason = $null
function Stop-IfRebootPending([string]$T4a, [string]$What) {
  if ($script:ToolExit -ne 3010) { return }
  $script:StopReason = "$What`: install-gpu.ps1 exit 3010 (reboot pending)"
  Record $T4a "$What (reboot pending)" $null ('install-gpu.ps1 exit 3010: it did no post-install check and no rollback; reboot ' +
    '(C:\rock5t\tools\rock5t-boot.ps1 -Target windows), then run this script again from the start')
  throw $script:StopReason
}

function Save-DwmModules([string]$Path) {
  $m = @(Get-Process dwm -ErrorAction SilentlyContinue | ForEach-Object { $_.Modules } | ForEach-Object { $_.FileName } |
    Sort-Object -Unique)
  [IO.File]::WriteAllLines($Path, $m, $Utf8)
  return $m.Count
}

function Save-Dxdiag([string]$Path) {
  # dxdiag /t 大约 30 s（25 §7）
  [void](Start-Process -FilePath 'dxdiag' -ArgumentList "/t $Path" -Wait -WindowStyle Hidden)
  return (Test-Path -LiteralPath $Path)
}

# pnputil /enum-devices 的输出按空行切成设备块（第一行是"实例 ID: xxx\yyy"，与界面语言无关地只认含反斜杠的第一行）
function Get-PnpBlocks([string[]]$Lines) {
  $blocks = [Collections.Generic.List[string]]::new()
  $cur = [Collections.Generic.List[string]]::new()
  foreach ($l in $Lines) {
    if ($l -match '^\s*$') {
      if ($cur.Count) { $blocks.Add(($cur -join "`n")); $cur.Clear() }
      continue
    }
    $cur.Add($l.TrimEnd())
  }
  if ($cur.Count) { $blocks.Add(($cur -join "`n")) }
  return @($blocks | Where-Object { ($_ -split "`n")[0] -match ':\s+\S+\\' })
}

# 步骤 3 的六项（步骤 5 里 Verifier 轮重跑同一组）
function Run-Kmtprobe-Set([string]$Tag) {
  $items = @(
    @{ T4a = '3'; Name = 'kmtprobe enum';     Sub = @('enum') },
    @{ T4a = '4'; Name = 'kmtprobe open';     Sub = @('open') },
    @{ T4a = '5'; Name = 'kmtprobe loopback'; Sub = @('loopback', '4096', '65536', '262144', '1048576') },
    @{ T4a = '6'; Name = 'kmtprobe escctx';   Sub = @('escctx') },
    @{ T4a = '7'; Name = 'kmtprobe irqtest';  Sub = @('irqtest') },
    @{ T4a = '8'; Name = 'kmtprobe counters'; Sub = @('counters') }
  )
  foreach ($it in $items) {
    $save = Join-Path $baseDir ("kmtprobe-{0}-{1}.txt" -f $it.T4a, $Tag)
    $r = Invoke-Kmtprobe $it.Sub $save
    $ok = ($r.Code -eq 0) -and ($r.Result -eq 'PASS')
    $note = "exit $($r.Code), RESULT $(if ($r.Result) { $r.Result } else { '(none)' })"
    if ($r.Result -eq 'INFO') { $note += ': nothing was judged (pass=0: our adapter was not recognised by QAI magic / description, or the subcommand skipped)' }
    $extra = Get-KmtNote $it.T4a $r.Lines
    if ($extra) { $note += "; $extra" }
    Record $it.T4a ("{0} [{1}]" -f $it.Name, $Tag) $ok $note
  }
}

Say ("run-stage2-t4a {0}  host {1}  pid {2}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz'), [Environment]::MachineName, $PID)
Say ("options: Package {0}, SkipVerifier {1}, ResumeAfterVerifier {2}, RollbackPackage '{3}', GpuRoot {4}" -f $Package, [bool]$SkipVerifier, [bool]$ResumeAfterVerifier, $RollbackPackage, $GpuRoot)

# ---- 步骤 0：前置（PC 上误跑时在这里就停，什么都不改、不建目录、不写日志文件） ----
$pre = @()
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { $pre += 'not running as administrator (kmtprobe irqtest is an admin-level escape)' }
if (-not (Test-Path -LiteralPath (Join-Path $Package 'wddm\rk3588gpu.inf'))) { $pre += "package has no wddm\rk3588gpu.inf: $Package" }
# install-gpu.ps1 一律用新包里的那份；<GpuRoot>\tools 里的可能是 KMDF 留档包的旧版）
$InstallGpu = Join-Path $Package 'install-gpu.ps1'
if (-not (Test-Path -LiteralPath $InstallGpu)) { $pre += "package has no install-gpu.ps1: $Package" }
$KmtprobeExe = $Kmtprobe
if (-not $KmtprobeExe) {
  foreach ($c in @((Join-Path $Package 'kmtprobe-arm64.exe'), (Join-Path $GpuRoot 'tools\kmtprobe.exe'), (Join-Path $Package 'kmtprobe.exe'),
                   (Join-Path $Package 'tools\kmtprobe.exe'))) {
    if (Test-Path -LiteralPath $c) { $KmtprobeExe = $c; break }
  }
}
if (-not $KmtprobeExe -or -not (Test-Path -LiteralPath $KmtprobeExe)) { $pre += "kmtprobe not found (looked for $Package\kmtprobe-arm64.exe and $GpuRoot\tools\kmtprobe.exe)" }
$dev = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
if (-not $dev) { $pre += "device $InstanceId not present: this is the board guard (PC must not go past step 0); is ACPITABL.DAT installed?" }
# 续跑（5b）的基线目录 = <LogDir> 下名字最新（时间戳最大）且含 5a 标记的 t4a-<时间>-base（只读查找）
$resumeBase = $null
if ($ResumeAfterVerifier) {
  if ($SkipVerifier) { $pre += '-ResumeAfterVerifier and -SkipVerifier exclude each other' }
  $cands = @(Get-ChildItem -LiteralPath $LogDir -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -match '^t4a-\d{8}-\d{6}-base$' -and (Test-Path -LiteralPath (Join-Path $_.FullName $VerifierMark)) } |
    Sort-Object Name -Descending)
  if ($cands.Count) { $resumeBase = $cands[0].FullName }
  else { $pre += "-ResumeAfterVerifier: no t4a-<time>-base directory with $VerifierMark under $LogDir (did step 5a run? it prints the directory)" }
}
if ($pre) {
  foreach ($p in $pre) { Say "PRECHECK FAILED: $p" }
  Say 'RESULT: FAIL (precheck)'
  exit 1
}

#前置通过之后才建 <LogDir> 与 -base 目录、开日志文件（前面攒下的控制台行补进去）
New-Item -ItemType Directory -Force $LogDir | Out-Null
$summaryPath = Join-Path $LogDir "t4a-$stamp.log"
[IO.File]::WriteAllLines($summaryPath, [string[]]$script:EarlyLines, $Utf8)
if ($ResumeAfterVerifier) {
  $baseDir = $resumeBase
} else {
  $baseDir = Join-Path $LogDir "t4a-$stamp-base"
  New-Item -ItemType Directory -Force $baseDir | Out-Null
}
Say "summary file: $summaryPath"
Say "baseline directory: $baseDir$(if ($ResumeAfterVerifier) { ' (resumed: the newest t4a-<time>-base with ' + $VerifierMark + '; step 1 baseline files are read from it, results go into it)' })"
Say ("precheck: ok (admin, package, install-gpu {0}, kmtprobe {1}, device present)" -f $InstallGpu, $KmtprobeExe)
if ($ResumeAfterVerifier) {
  foreach ($n in 'dwm-modules-before.txt', 'dxdiag-before.txt', 'pnputil-connected-before.txt', 'kmtprobe-enum-before.txt', $VerifierMark) {
    $f = Join-Path $baseDir $n
    Say ("    baseline {0}: {1}" -f $n, $(if (Test-Path -LiteralPath $f) { 'present' } else { 'MISSING' }))
  }
}

if (-not $ResumeAfterVerifier) {
  # 需用户批准，只打印
  Say ''
  Say '  T4a-12 safe-mode rehearsal (NEEDS USER APPROVAL; printed only, this script does not run it; do it BEFORE this script):'
  Say '    bcdedit /set {current} safeboot minimal'
  Say '    C:\rock5t\tools\rock5t-boot.ps1 -Target windows      (boot into safe mode; a plain restart boots Armbian)'
  Say '    ... take a Linkr shot of the safe-mode desktop, run: pnputil /enum-devices /class Display'
  Say '    bcdedit /deletevalue {current} safeboot'
  Say '    C:\rock5t\tools\rock5t-boot.ps1 -Target windows      (back to normal mode)'
  Record '12' 'safe-mode rehearsal (needs user approval)' $null 'human-run before this script; record the result by hand'
}

# TdrDelay=10：需用户批准，只打印；这里只做只读的键导出与当前值读取（续跑时键备份第一次已导出，不覆盖）
$gdBackup = Join-Path $baseDir 'graphicsdrivers-backup.reg'
if (-not $ResumeAfterVerifier) { [void](Invoke-Native 'reg.exe' @('export', $GdKeyReg, $gdBackup, '/y')) }
#StrictMode 3 下对 $null 取属性会抛——TdrDelay 不存在（缺省）时 Get-ItemProperty 回 $null，
# 原写法 (…).TdrDelay 在这里就崩。先判空，读不到 = 未设置（缺省 2 s），照常往下走、记 INFO
$tdProp = Get-ItemProperty -Path $GdKey -Name TdrDelay -ErrorAction SilentlyContinue
$tdNow = if ($tdProp -and $tdProp.PSObject.Properties['TdrDelay']) { $tdProp.TdrDelay } else { $null }
$tdText = if ($null -ne $tdNow) { "$tdNow" } else { 'not set (default 2 s) / TdrDelay 未设置（缺省）' }
Say ''
Say '  TdrDelay=10 for development (NEEDS USER APPROVAL; printed only, this script does not write the registry):'
Say "    reg add $GdKeyReg /v TdrDelay /t REG_DWORD /d 10 /f"
Say ("    restore afterwards: {0}" -f $(if ($null -ne $tdNow) { "reg add $GdKeyReg /v TdrDelay /t REG_DWORD /d $tdNow /f" } else { "reg delete $GdKeyReg /v TdrDelay /f" }))
Say "    (takes effect after a reboot; backup of the key: $gdBackup)"
# TdrDelay 不是验收项，项号列记 '-'
Record '-' 'TdrDelay=10 (needs user approval)' $null ("current TdrDelay = $tdText" + $(if ("$tdNow" -eq '10') { ', already 10' } else { '; not set by this script' }))

$installed = $false
$script:Paused = $null      # 5a 设好 Verifier 后跳到汇总（等重启后 -ResumeAfterVerifier）
$script:Halted = $null      # 5b 确认不到 Verifier 生效 → FAIL 并停（不做步骤 6、7）
try {
  if (-not $ResumeAfterVerifier) {
    # ---- 步骤 1：基线 ----
    $dwmN = Save-DwmModules (Join-Path $baseDir 'dwm-modules-before.txt')
    $dxOk = Save-Dxdiag (Join-Path $baseDir 'dxdiag-before.txt')
    [void](Invoke-Native 'pnputil.exe' @('/enum-devices', '/connected') (Join-Path $baseDir 'pnputil-connected-before.txt'))
    [void](Invoke-Native 'pnputil.exe' @('/enum-devices', '/class', 'Display') (Join-Path $baseDir 'pnputil-display-before.txt'))
    [void](Invoke-Native 'pnputil.exe' @('/enum-devices', '/class', 'System') (Join-Path $baseDir 'pnputil-system-before.txt'))
    $kb = Invoke-Kmtprobe @('enum') (Join-Path $baseDir 'kmtprobe-enum-before.txt')
    Record '9' 'baseline (dwm modules, dxdiag, pnputil x3, kmtprobe enum)' ($dwmN -gt 0 -and $dxOk) ("dwm modules $dwmN, dxdiag $(if ($dxOk) { 'ok' } else { 'FAILED' }), kmtprobe exit $($kb.Code) RESULT $($kb.Result); Linkr baseline shot is taken by the PC side")
    $before = @{
      Dwm    = @(Get-Content (Join-Path $baseDir 'dwm-modules-before.txt'))
      Conn   = @(Get-Content (Join-Path $baseDir 'pnputil-connected-before.txt'))
    }

    # ---- 步骤 2：第 1、2 项，装 WDDM 包并核对形态 ----
    $instOk = Invoke-Tool $InstallGpu @('-Variant', 'wddm', '-PackageDir', $Package, '-GpuRoot', $GpuRoot)
    Stop-IfRebootPending '1' 'install wddm variant'
    $disp = @(& pnputil.exe /enum-devices /class Display 2>&1 | ForEach-Object { "$_" })
    foreach ($l in $disp) { Say "    | $l" }
    $dev2 = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
    if ($dev2) { Say ("    device {0}: Status {1}, Class {2}" -f $InstanceId, $dev2.Status, $dev2.Class) }
    $t4a1 = (($disp -join "`n") -match 'RKCP3005') -and $dev2 -and ($dev2.Status -eq 'OK')
    $installed = $instOk -and $t4a1
    #install-gpu 失败时只在设备在、没给 -NoRollback 时才自己回退（结果在它的 install-*.log 里）
    Record '1' 'install wddm variant, Display class enumerates the device' $installed $(if (-not $instOk) { "install-gpu.ps1 failed (exit $script:ToolExit; it rolls back to the KMDF archive by itself when the device is present, see install-*.log)" } elseif (-not $t4a1) { 'device not OK in Display class' } else { '' })

    if (-not $installed) {
      Say '    ! T4a-1 failed: steps 2..7 are skipped (nothing to probe); see install-*.log under the logs directory'
    } else {
      $t4a2 = $true; $t4a2Note = @()
      $swKey = $null
      $noMdi = @()
      foreach ($k in (Get-ChildItem "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$DisplayClassGuid" -ErrorAction SilentlyContinue)) {
        #Properties/Configuration 等子键没有 MatchingDeviceId（或读不了），原写法
        # (…).MatchingDeviceId 在 StrictMode 3 下对 $null 取属性就崩；先判空，没有就跳过该项、最后记一条 INFO
        $mdp = Get-ItemProperty -Path $k.PSPath -Name MatchingDeviceId -ErrorAction SilentlyContinue
        if (-not $mdp -or -not $mdp.PSObject.Properties['MatchingDeviceId']) { $noMdi += $k.PSChildName; continue }
        $md = $mdp.MatchingDeviceId
        if ($md -and $md -like '*RKCP3005*') { $swKey = $k.PSPath; break }
      }
      if ($noMdi.Count) { Record '2' 'Display class subkeys without MatchingDeviceId skipped' $null ($noMdi -join ', ') }
      if (-not $swKey) { $t4a2 = $false; $t4a2Note += 'no Display software key matches RKCP3005' }
      else {
        $p = Get-ItemProperty -Path $swKey
        $fs = if ($p.PSObject.Properties['FeatureScore']) { $p.FeatureScore } else { $null }
        $umdName = if ($p.PSObject.Properties['UserModeDriverName']) { $p.UserModeDriverName } else { $null }
        Say ("    software key {0}: FeatureScore {1}, UserModeDriverName {2}" -f $swKey, $fs, $(if ($umdName) { 'PRESENT' } else { 'absent' }))
        if ("$fs" -ne '209') { $t4a2 = $false; $t4a2Note += "FeatureScore $fs, want 209 (0xD1)" }
        if ($umdName) { $t4a2 = $false; $t4a2Note += 'UserModeDriverName present, want absent (MCDM)' }
      }
      $qc = @(& sc.exe 'query' 'rk3588gpu' 2>&1 | ForEach-Object { "$_" })
      $qt = @(& sc.exe 'qc' 'rk3588gpu' 2>&1 | ForEach-Object { "$_" })
      foreach ($l in ($qc + $qt)) { Say "    | $l" }
      if (-not (($qt -join "`n") -match 'TYPE\s+:?\s*1\b')) { $t4a2 = $false; $t4a2Note += 'service type != 1' }
      if (-not (($qt -join "`n") -match 'START_TYPE\s+:?\s*3\b')) { $t4a2 = $false; $t4a2Note += 'start type != 3' }
      if (-not (($qt -join "`n") -match 'GROUP\s+:?\s*Video\b')) { $t4a2 = $false; $t4a2Note += 'load order group != Video' }
      Record '2' 'registry/service shape (FeatureScore 0xD1, no UMD name, svc 1/3/Video)' $t4a2 ($t4a2Note -join '; ')

      # ---- 步骤 3：第 3～8 项，kmtprobe 各子命令 ----
      Run-Kmtprobe-Set 'main'

      # ---- 步骤 4：第 9 项，桌面比对 ----
      $dwmN2 = Save-DwmModules (Join-Path $baseDir 'dwm-modules-after.txt')
      $dwmAfter = @(Get-Content (Join-Path $baseDir 'dwm-modules-after.txt'))
      $dwmSame = (-not (Compare-Object $before.Dwm $dwmAfter))
      $dxOk2 = Save-Dxdiag (Join-Path $baseDir 'dxdiag-after.txt')
      [void](Invoke-Native 'pnputil.exe' @('/enum-devices', '/connected') (Join-Path $baseDir 'pnputil-connected-after.txt'))
      $connAfter = @(Get-Content (Join-Path $baseDir 'pnputil-connected-after.txt'))
      # 按设备块比：我们自己的块（System 类 → Display 类）排除，其它块必须原样
      $bBefore = @(Get-PnpBlocks $before.Conn | Where-Object { $_ -notmatch $OurDevicePattern })
      $bAfter = @(Get-PnpBlocks $connAfter | Where-Object { $_ -notmatch $OurDevicePattern })
      $diff = @(Compare-Object $bBefore $bAfter)
      $added = @($diff | Where-Object SideIndicator -eq '=>' | ForEach-Object { ($_.InputObject -split "`n")[0] })
      $removed = @($diff | Where-Object SideIndicator -eq '<=' | ForEach-Object { ($_.InputObject -split "`n")[0] })
      $bd = Get-PnpDevice -InstanceId 'ROOT\BASICDISPLAY\0000' -ErrorAction SilentlyContinue
      $br = Get-PnpDevice -InstanceId 'ROOT\BASICRENDER\0000' -ErrorAction SilentlyContinue
      foreach ($a in $added) { Say "    + (new or changed) $a" }
      foreach ($r in $removed) { Say "    - (gone or changed) $r" }
      Say ("    device blocks compared: {0} before / {1} after (our own block excluded); dwm modules {2} ({3} modules); BasicDisplay {4}, BasicRender {5}; dxdiag {6}" -f
        $bBefore.Count, $bAfter.Count, $(if ($dwmSame) { 'unchanged' } else { 'CHANGED' }), $dwmN2,
        $(if ($bd) { $bd.Status } else { 'MISSING' }), $(if ($br) { $br.Status } else { 'MISSING' }), $(if ($dxOk2) { 'ok' } else { 'FAILED' }))
      $t4a9 = $dwmSame -and $bBefore.Count -gt 0 -and $diff.Count -eq 0 -and $bd -and $bd.Status -eq 'OK' -and $br -and $br.Status -eq 'OK' -and $dxOk2
      Record '9' 'desktop unaffected (dwm modules same, other devices unchanged, basics OK)' $t4a9 $(if (-not $t4a9) { 'see +/- lines above' } else { 'Linkr compare shot is taken by the PC side' })

      # ---- 步骤 5：第 10 项，Verifier（必须重启生效，分 5a / 5b 两次运行） ----
      if ($SkipVerifier) {
        Record '10' 'verifier round' $null 'skipped (-SkipVerifier)'
      } else {
        # 设好 Verifier 并设为 oneboot（只对下一次启动生效、之后自动恢复，第 10 项只需一次重启、不残留设置；
        # 顺序照 17 T3 板上实测：先 /standard /driver，再 /bootmode oneboot，两条都回 2 = 需重启），写标记，到汇总结束；
        # 5a 不算 FAIL
        $v1 = Invoke-Native 'verifier.exe' @('/standard', '/driver', 'rk3588gpu.sys') (Join-Path $baseDir 'verifier-5a-standard.txt')
        $vb = Invoke-Native 'verifier.exe' @('/bootmode', 'oneboot') (Join-Path $baseDir 'verifier-5a-bootmode.txt')
        $oneboot = [bool](@($script:NativeOut | Where-Object { $_ -match '^\s*Oneboot\s*$' }).Count)
        $resumeCmd = "pwsh -NoProfile -File $PSCommandPath -Package $Package -ResumeAfterVerifier" +
          $(if ($PSBoundParameters.ContainsKey('RollbackPackage')) { " -RollbackPackage $RollbackPackage" } else { '' }) +
          $(if ($PSBoundParameters.ContainsKey('GpuRoot')) { " -GpuRoot $GpuRoot" } else { '' }) +
          $(if ($PSBoundParameters.ContainsKey('Kmtprobe')) { " -Kmtprobe $Kmtprobe" } else { '' }) +
          $(if ($PSBoundParameters.ContainsKey('LogDir')) { " -LogDir $LogDir" } else { '' })
        [IO.File]::WriteAllLines((Join-Path $baseDir $VerifierMark), [string[]]@(
          "T4a-10 step 5a done $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz') (Verifier oneboot, part 1 of 2)",
          "verifier /standard /driver rk3588gpu.sys exit $v1, verifier /bootmode oneboot exit $vb (2 = reboot required); boot mode Oneboot: $oneboot",
          "package $Package",
          "summary of part 1: $summaryPath",
          "resume after the reboot: $resumeCmd"), $Utf8)
        Record '10' 'verifier /standard /driver rk3588gpu.sys + /bootmode oneboot (part 1 of 2)' $null ("exit $v1/$vb (2 = reboot required, expected); boot mode Oneboot: $(if ($oneboot) { 'yes' } else { 'NOT CONFIRMED, see verifier-5a-bootmode.txt' }); takes effect for the next boot only: reboot once (C:\rock5t\tools\rock5t-boot.ps1 -Target windows), then continue with -ResumeAfterVerifier (baseline directory $baseDir)")
        Say ''
        Say '  T4a-10 part 1 done: Verifier is set for rk3588gpu.sys for the next boot only (oneboot). Next:'
        Say '    C:\rock5t\tools\rock5t-boot.ps1 -Target windows      (a plain restart boots Armbian)'
        Say "    $resumeCmd"
        $script:Paused = 'T4a-10 part 1 (5a) done: reboot, then rerun with -ResumeAfterVerifier'
      }
    }
  } else {
    # ---- 步骤 5b：第 10 项 Verifier 后半（-ResumeAfterVerifier）。步骤 1～4 在 5a 那次已跑过 ----
    $installed = $true
    $qc5 = Invoke-Native 'verifier.exe' @('/query') (Join-Path $baseDir 'verifier-5b-query.txt')
    $active = @($script:NativeOut | Where-Object { $_ -match 'MODULE:\s*rk3588gpu\.sys\b' })
    if (-not $active.Count) {
      [void](Invoke-Native 'verifier.exe' @('/querysettings') (Join-Path $baseDir 'verifier-5b-querysettings.txt'))
      Record '10' 'verifier active after the reboot (verifier /query lists rk3588gpu.sys)' $false ("verifier /query exit $qc5 does not list MODULE: rk3588gpu.sys (settings printed above); not rebooted since part 1? reboot and resume again; rebooted already? the oneboot setting was used by that boot: rerun part 1. Stopped here: steps 6/7 not run")
      $script:Halted = 'Verifier is not active for rk3588gpu.sys'
    } else {
      Say "    verifier active: $($active[0].Trim())"
      $rc5 = $null; $v2 = $null
      try {
        $rc5 = Invoke-Native 'pnputil.exe' @('/restart-device', $InstanceId)
        Start-Sleep -Seconds 3
        Run-Kmtprobe-Set 'verifier'
      } finally {
        # 兜底清 Verifier 设置（六项中途出异常也做）。oneboot 下下次重启本来就清，这里不再另记"需再重启清除"
        $v2 = Invoke-Native 'verifier.exe' @('/reset') (Join-Path $baseDir 'verifier-5b-reset.txt')
        try { Rename-Item -LiteralPath (Join-Path $baseDir $VerifierMark) ($VerifierMark -replace '\.txt$', '.done.txt') -Force } catch { Say "    ! could not rename $VerifierMark`: $($_.Exception.Message)" }
      }
      $vround = @($script:Results | Where-Object { $_.Name -match '\[verifier\]' })
      $vfail = @($vround | Where-Object Result -eq 'FAIL').Count
      $vok = ($vfail -eq 0) -and ($v2 -in 0, 2)
      Record '10' 'verifier /standard round (part 2 of 2: active, restart-device, six kmtprobe, reset)' $vok ("$($active[0].Trim()); restart-device exit $rc5; [verifier] rows failed $vfail of $($vround.Count); verifier /reset (fallback) exit $v2 (0/2 ok); oneboot: Verifier stays on for the rest of this boot (steps 6-8 run under it) and is gone after the next reboot")
    }
  }

  if ($installed -and -not $script:Paused -and -not $script:Halted) {
    # ---- 步骤 6：第 11 项，回退与切回（三次都用新包里的 install-gpu.ps1） ----
    if (-not $RollbackPackage) {
      Record '11' 'rollback to KMDF archive + back' $false '-RollbackPackage is empty'
    } elseif (-not (Test-Path -LiteralPath (Join-Path $RollbackPackage 'rk3588gpu.inf'))) {
      Record '11' 'rollback to KMDF archive + back' $false "no rk3588gpu.inf in $RollbackPackage"
    } else {
      $rb1 = Invoke-Tool $InstallGpu @('-PackageDir', $RollbackPackage, '-GpuRoot', $GpuRoot)
      Stop-IfRebootPending '11' 'rollback install (KMDF archive)'
      # KMDF 兼容轮：用留档包自带的 run-stage0.ps1 / gpudiag.ps1（与 KMDF 驱动同一版本）；run-stage0 没有 -Quick，-Rounds 1 = 一轮
      $stage0 = Join-Path $RollbackPackage 'run-stage0.ps1'
      if (-not (Test-Path -LiteralPath $stage0)) { $stage0 = Join-Path $GpuRoot 'tools\run-stage0.ps1' }
      $gd0 = Join-Path (Split-Path $stage0 -Parent) 'gpudiag.ps1'
      $rb2 = $false
      if ($rb1 -and (Test-Path -LiteralPath $stage0)) {
        $rb2 = Invoke-Tool $stage0 @('-Rounds', '1', '-Gpudiag', $gd0, '-LogDir', $LogDir)
        if (-not $rb2) { Say '    ! run-stage0 -Rounds 1 failed (see stage0-*.txt in the logs directory)' }
      } elseif (-not $rb1) {
        Say '    ! rollback install failed: run-stage0 skipped'
      } else {
        Say "    ! run-stage0.ps1 not found ($stage0)"
      }
      $rb3 = Invoke-Tool $InstallGpu @('-Variant', 'wddm', '-PackageDir', $Package, '-GpuRoot', $GpuRoot)
      Stop-IfRebootPending '11' 'switch back to WDDM'
      Record '11' 'rollback to KMDF archive + run-stage0 -Rounds 1 + back to WDDM' ($rb1 -and $rb2 -and $rb3) ("install archive $rb1, stage0 $rb2, back $rb3")
    }

    # ---- 步骤 7：第 13 项，MCDM 变体 ----
    $mcdmInf = Join-Path $Package 'mcdm\rk3588gpu-mcdm.inf'
    if (-not (Test-Path -LiteralPath $mcdmInf)) {
      Record '13' 'MCDM variant round' $false "package has no mcdm\rk3588gpu-mcdm.inf (the package build did not add the MCDM variant)"
    } else {
      $m1 = Invoke-Tool $InstallGpu @('-Variant', 'mcdm', '-PackageDir', $Package, '-GpuRoot', $GpuRoot)
      Stop-IfRebootPending '13' 'install MCDM variant'
      $dxM = Join-Path $baseDir 'dxdiag-mcdm.txt'
      [void](Save-Dxdiag $dxM)
      $mcdmSection = $false
      if (Test-Path -LiteralPath $dxM) {
        $txt = Get-Content $dxM -Raw
        $mcdmSection = ($txt -match 'MCDM Devices' -and $txt -match 'RK3588|Mali|rk3588gpuc')
      }
      $ke = Invoke-Kmtprobe @('enum') (Join-Path $baseDir 'kmtprobe-enum-mcdm.txt')
      # 缺省枚举（EnumAdapters2）不该含 compute-only 的我们：没有任何 "ours=1" 行（其它适配器的 ours=0 行不算数）
      $notInDefault = ($ke.Code -eq 0) -and -not (@($ke.Lines | Where-Object { $_ -match '\bours=1\b' }).Count)
      $m4 = Invoke-Tool $InstallGpu @('-Variant', 'wddm', '-PackageDir', $Package, '-GpuRoot', $GpuRoot)
      Stop-IfRebootPending '13' 'switch back to WDDM'
      Record '13' 'MCDM: dxdiag section present, default enum excludes us, back to Display' ($m1 -and $mcdmSection -and $notInDefault -and $m4) ("install $m1, dxdiag $mcdmSection, excluded $notInDefault, back $m4")
    }
  }
} catch {
  if ($script:StopReason) {
    #install-gpu 3010 即停（该步已记 INFO），不是异常
    Say ("STOPPED at step {0}: {1}" -f $script:StepNo, $script:StopReason)
  } else {
    #未预期的终止错误（EAP Stop）不再被 finally 里的 exit 吞掉：打 ABORTED、记一条 FAIL（Fails +1）
    Say ("ABORTED at step {0}: {1}" -f $script:StepNo, $_.Exception.Message)
    Record '-' 'script aborted' $false (($_.ScriptStackTrace -split '\r?\n') -join ' <- ')
  }
} finally {
  # ---- 步骤 8：汇总（本脚本不写注册表，没有要恢复的值；TdrDelay 若人已改过，恢复命令见步骤 0 的打印） ----
  # 汇总行不是验收项，项号列记 '-'（记 '8' 会与第 8 项 kmtprobe counters 撞号）
  Record '-' 'summary' $null ("baseline files in $baseDir; TdrDelay at start = $tdText")
  Show-Table
  Say ''
  $verdict = if ($script:Fails -gt 0) { 'FAIL' } elseif ($script:StopReason) { 'STOPPED' } elseif ($script:Paused) { 'PAUSED' } else { 'PASS' }
  Say ("RESULT: {0} ({1} failed step(s))" -f $verdict, $script:Fails)
  if ($script:StopReason) { Say "  stopped: $($script:StopReason); reboot (C:\rock5t\tools\rock5t-boot.ps1 -Target windows), then run this script again from the start" }
  if ($script:Paused) { Say "  paused: $($script:Paused) (step 5a is not counted as a failure; steps 6-8 run in the resumed part)" }
  if ($script:Halted) { Say "  halted: $($script:Halted)" }
  Say "summary: $summaryPath"
  exit $script:Fails
}
