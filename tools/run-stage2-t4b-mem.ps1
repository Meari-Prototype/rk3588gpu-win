# run-stage2-t4b-mem.ps1：板上一键跑显存回归的内存项：M1～M19 中能自动采的部分。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-CONF-VRF
<#
.SYNOPSIS
  在板上（管理员 pwsh 7）：基线 → 装包（install-gpu.ps1 -Variant <mcdm|wddm>）→ kmtprobe alloc 系列（主轮 / -Va low / -Va high /
  uncached / -Procs 3 -Kill 1）→ kmtprobe counters 差值 → 驱动日志摘录 → Verifier 轮（两段式 oneboot）→ 回退 → 汇总。
  每步 PASS/FAIL/INFO 写 <LogDir>\t4b-mem-<时间>.txt，退出码 = 失败步数。样板 = run-stage2-t4a.ps1。

.DESCRIPTION
  **需用户批准、本脚本只打印不执行的两件事**：
    * 开发期 TdrDelay=10：只读出当前值、导出 GraphicsDrivers 键备份（只读），打印 reg add / 恢复命令；不写注册表。
    * Verifier 重启：步骤 8 的 8a 设好 oneboot 后手动重启（C:\rock5t\tools\rock5t-boot.ps1 -Target windows），用户批准后再做。
  本脚本**不写注册表**。Display 类（-Variant wddm）要的 DisableAutoAcpiPostDeivce = 1由 install-gpu.ps1 写，这里只读出来记录。

  步骤（判据只落在能从输出算出来的项 M1/M2/M4/M6/M7/M8/M10/M12/M16/M17，其余 INFO 留人工判读）：
    前置：管理员；-Package 有 <variant 子目录>\*.inf 与 install-gpu.ps1；kmtprobe 找得到；设备 ACPI\RKCP3005\0 存在（PC 上误跑在
          任何改动之前就停；日志/目录在前置通过后才建）；-ResumeAfterVerifier 时找到上次的 t4b-mem-<时间>-base（含 verifier-8a.txt）。
    0. 基线：设备状态（状态/类/问题码/INF/版本）、驱动库里的 rk3588gpu 包、最近的 DxgKrnl-Admin 549、verifier /query →
       state-before.txt；kmtprobe counters（旧驱动的 0xE01，只存档）；驱动日志行数；GraphicsDrivers 键只读导出；TdrDelay 命令打印；
       定回退目标（缺省 = 装包前在跑的 MCDM 包 C:\rock5t\drivers\rk3588gpu\<版本>；-RollbackToKmdf = KMDF 留档包）。
    1. 装包：<Package>\install-gpu.ps1 -Variant <v> -PackageDir <Package> -GpuRoot <GpuRoot>（子进程 pwsh -File）；3010 即停；
       失败 → 跳过 2～8 直接回退。装后：设备 OK 且类 = ComputeAccelerator（mcdm）/ Display（wddm）；kmtprobe counters（之后差值的
       参照）；驱动日志偏移（步骤 7 从这里摘）。
    2. kmtprobe alloc -All（缺省尺寸 4 KiB/64 KiB/2 MiB/32 MiB、-Va default）：M1/M2/M6/M9/M10/M12；映射后自动走表（0xE02：
       M3/M11 每个分配、M4 预留区起点）与 ABI 3 计数（M12 对象计数、M17 resv_leaf_write、M19 halloc_*）。
    3. kmtprobe alloc -All -Va low，再 -Va high（M4：预留区所在的第 0 张 Level 1 表 vs ≥ 1 GiB）。
    4. kmtprobe alloc -All -Flags uncached -Prot uncached（M11：走表看叶描述符 AttrIdx 0 + 外部共享）。
    5. kmtprobe alloc -All -Procs 3 -Kill 1（M12：多进程并发、一个在 -Keep 期间被结束；进程 / 分配对象 / 叶表 / 内核对象 / 设备
       建毁平衡按 0xE01 对象计数判，DDI 调用次数只作观察：偏多 FAIL、偏少 WARN）。
    6. kmtprobe counters -All，与步骤 1 的快照比：M12（进程 / 叶表 / 分配对象 / 内核对象平衡）、M17（resv_leaf_write = 0）判；
       M4（resv_rewrite）/ M13（其余分页操作）/ M14（set_root）/ M15（未知 QAI）/ M16（空包、提交 DDI）/ M19（halloc_*）记录。
    7b. pnputil /restart-device 一次，解析重启前偏移之后第一块 StopDevice 计数（'main instance'，覆盖步骤 2～5 的实例）。
       7b 先于 7 执行——驱动日志文件不是实时的（见下面"驱动日志文件"），这次重启的 StopDevice 会把内存环里的内容落盘，
       步骤 7 在它之后读才读得全。
    7. 驱动日志摘录（步骤 1 之后，到主实例 StopDevice 计数块为止）：'pg upd#'（M3）、预留项改写行（M4）、'non-paging submission'（M16）、
       '] E '（M17 + M12）、'] W '；全文存 kernel-log-main.txt。关键字见 $LogKeys。M19 只数 'lvl 0' 的 upd 行
       ；步骤 2～5 走表行的 table_pa / out_pa 与 'pg upd#' 的 pt pa / pte pa 比对（全找到 = PASS，否则 INFO）。
       摘录不完整（等不到驱动落盘、或落盘前环被覆盖）时，"0 条 E 行 / 0 条 non-paging" 退 INFO，不判 PASS。
    8. Verifier（-SkipVerifier 跳过；两段式 oneboot，与 run-stage2-t4a.ps1 步骤 5 同法）：
       8a：verifier /standard /driver rk3588gpu.sys → verifier /bootmode oneboot → 在 -base 目录写 verifier-8a.txt（含回退目标）→
           INFO"需要重启" → 汇总结束（RESULT = PAUSED；8a 不算 FAIL；步骤 9 留给续跑）。
       —— 手动重启一次（rock5t-boot.ps1 -Target windows）——
       8b（-ResumeAfterVerifier，跳过 0～7）：verifier /query 要列出 rk3588gpu.sys（否则 FAIL 并停在这里）→ pnputil /restart-device →
           重跑步骤 2 与 5（记 [verifier]）→ finally：verifier /reset，随后打印 verifier /query（运行态）与 verifier /querysettings
           （持久设置），标记改名 verifier-8a.done.txt → 继续步骤 9。/reset 只清持久设置（下次启动起不核），运行态到下次重启前
           仍核 rk3588gpu.sys——步骤 9 回退装上的驱动也在 Verifier 下加载；t4a-state 的 "verifier:" 读的是运行态，重启前一直是 True。
           8b 的驱动日志摘录（Verifier 下 '] E ' 应为 0，M12）与 Verifier 轮汇总行挪到步骤 9 之后（回退的 StopDevice 把日志落盘；
           没回退 / 回退没停驱动时等驱动下一次落盘）；汇总行按持久设置判（Verified Drivers: None = 这一项 PASS），运行态另记一行 INFO。
    9. 回退：缺省装回步骤 0 记下的 MCDM 包（install-gpu.ps1 -Variant mcdm -PackageDir <它>）；-RollbackToKmdf 装 KMDF 留档包（不给
       -Variant）；回退目标与 -Package 同包同变体 / 定不出来 → INFO 不动。三次都用新包里的 install-gpu.ps1；3010 即停。
       回退把被测驱动停掉之后，按块解析它 StopDevice 打的计数行（'verifier instance' 或 7b 之后的 'restarted instance'；
       非 cont 的 'ddi counts' 行开块、取偏移后第一块、块内见过 'paging counts' 行则 RkgPgcNames 的键缺省 0、alloc counts 缺键 n/a、
       块内有 'log bytes overwritten' 标记则退 INFO）：M12 判 created == destroyed == freed、opened == closed、leaf_alloc == leaf_free、
       kobj_map == kobj_unmap；M17 判 resv_leaf_write == 0；M4（resv_rewrite）/ M19（halloc_*）记录。回退同包同变体时驱动不停，
       没有这一块（INFO）——主实例的数据由 7b 保证。回退目标若已被步骤 1 的 install-gpu 删出驱动库（步骤 g：新包确认在用后删同变体
       旧包），install-gpu 从包目录重新入库；回退成功后它又把被测包（同变体）删出库——跑完库里同变体只剩回退包。
   10. 汇总：表 + RESULT（FAIL / STOPPED / PAUSED / PASS）；退出码 = 失败步数；未预期终止 → ABORTED + 一条 FAIL。续跑时末尾再打一行
       Verifier 的运行态 / 持久设置。

  驱动日志文件：rk3588gpu-kernel.log 不是实时写穿。GpuLog 只写内存环（driver/log.c GpuLogWrite），文件只在
  GpuLogPersist / GpuLogPersistIfOpen 时追加（log.c GpuLogPersistWorker）：驱动装载、StartDevice / StopDevice 等风险点，以及调度
  线程每轮末尾（限速 ≥ 1 s，submit.c RkgSchedLogPersist）——没有作业时调度线程只在看门狗 ping（12 s，render.h RKG_WATCHDOG_MS）
  时醒。kmtprobe 走到的 DDI（CreateProcess/CreateDevice/CreateAllocation/OpenAllocation/Destroy*/QAI）不落盘，所以 kmtprobe 一跑完
  就读文件只能读到上一次落盘为止（第二次上板：main 66 行 / 实有 160 行，8b 0 行 / 实有 146 行）。脚本的读法（Get-LogWindow）：偏移
  之后已有一块完整的 StopDevice 计数 → 读到这块为止（StopDevice 先落盘）；否则等驱动下一次落盘（文件变长并稳定），最多 -LogWaitSec
  秒，等不到记"不完整"。偏移本身也可能早于它记下时驱动已打的行（那些行还在环里）：窗口开头会带上同一实例稍早的几行（QAI 等）。

  kmtprobe 一律带 -All（MCDM 不在 EnumAdapters2 缺省枚举里）；每次调用有超时（-KmtTimeoutSec，缺省 300 s）：
  到时间就结束它并记 FAIL"挂住"（18 M2"卡死本身是结果"：脚本不跟着挂）。kmtprobe 自己对分页 fence 等 10 s。

  -DryRun / -WhatIf：只做前置检查（不通过也只打印）并打印每一步要跑的命令，不装包、不跑 kmtprobe、不建目录、不写文件，退出码 0。

  板上访问约定（见 tools/README.md）：ssh <开发板>；在包目录里跑（第一次装新包之前 <GpuRoot>\tools 里还没有新工具）：
    pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b-mem.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本>
  同一时间只允许一个人/代理操作板子。

.PARAMETER Package
  驱动包目录（tools\build.ps1 的输出：wddm\、mcdm\ 两套变体 + install-gpu.ps1 + kmtprobe-arm64.exe）。
.PARAMETER Variant
  mcdm（缺省）或 wddm（Display 类；install-gpu.ps1 会先写 DisableAutoAcpiPostDeivce = 1）。
.PARAMETER SkipVerifier
  跳过步骤 8；一次跑完。不能与 -ResumeAfterVerifier 同用。
.PARAMETER ResumeAfterVerifier
  步骤 8 后半（8b）：8a 之后手动重启一次进 Windows 再用它续跑（跳过 0～7）。基线目录 = <LogDir> 下名字最新且含 verifier-8a.txt 的
  t4b-mem-<时间>-base。
.PARAMETER RollbackPackage
  步骤 9 的回退包目录；缺省 = 步骤 0 时在跑的 MCDM 包（C:\rock5t\drivers\rk3588gpu\<那时的驱动版本>）；-RollbackToKmdf 时缺省 =
  KMDF 留档包（缺省值见 param 段的 $KmdfArchive）。
.PARAMETER RollbackToKmdf
  回退到 KMDF 留档包（而不是 MCDM 包）。
.PARAMETER GpuRoot
  板上工作目录，缺省 C:\rock5t\gpu。
.PARAMETER Kmtprobe
  kmtprobe.exe 路径；缺省依次找 <Package>\kmtprobe-arm64.exe、<GpuRoot>\tools\kmtprobe.exe、<Package>\kmtprobe.exe。
.PARAMETER LogDir
  日志目录，缺省 <GpuRoot>\logs。
.PARAMETER KmtTimeoutSec
  每次 kmtprobe 调用的上限（秒），缺省 300。
.PARAMETER LogWaitSec
  读驱动日志摘录时，偏移之后还没有 StopDevice 计数块的话，等驱动下一次把日志落盘的上限（秒），缺省 20（看门狗 ping 12 s +
  调度线程限速 1 s + 余量）。0 = 不等（读到什么算什么，记"不完整"）。
.PARAMETER DryRun
  只打印步骤不执行（-WhatIf 同义）。

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<包>\run-stage2-t4b-mem.ps1 -Package C:\rock5t\drivers\rk3588gpu\<包>
.EXAMPLE
  （8a 之后重启进 Windows，再）
  pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<包>\run-stage2-t4b-mem.ps1 -Package C:\rock5t\drivers\rk3588gpu\<包> -ResumeAfterVerifier
.EXAMPLE
  （电脑上看步骤）pwsh -NoProfile -File tools\run-stage2-t4b-mem.ps1 -Package out\<时间> -DryRun
#>
#Requires -Version 7.0
[CmdletBinding(SupportsShouldProcess = $true, PositionalBinding = $false)]
param(
  [Parameter(Mandatory)][string]$Package,
  [ValidateSet('mcdm', 'wddm')][string]$Variant = 'mcdm',
  [switch]$SkipVerifier,
  [switch]$ResumeAfterVerifier,
  [string]$RollbackPackage = '',
  [switch]$RollbackToKmdf,
  [string]$GpuRoot = 'C:\rock5t\gpu',
  [string]$Kmtprobe = '',
  [string]$LogDir = '',
  [ValidateRange(30, 3600)][int]$KmtTimeoutSec = 300,
  [ValidateRange(0, 300)][int]$LogWaitSec = 20,
  [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0
try { [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) } catch { }
$Utf8 = [Text.UTF8Encoding]::new($false)
$DryRun = [bool]$DryRun -or [bool]$WhatIfPreference
$InstanceId = 'ACPI\RKCP3005\0'
$PkgRoot = 'C:\rock5t\drivers\rk3588gpu'
$KmdfArchive = 'C:\rock5t\drivers\rk3588gpu\0.0.1008.1840'
$GdKey = 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
$GdKeyReg = 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
$PostSwitch = 'DisableAutoAcpiPostDeivce'                  # 拼写照 dxgkrnl 二进制
$VerifierMark = 'verifier-8a.txt'
$VariantInfo = @{
  mcdm = @{ Inf = 'mcdm\rk3588gpu-mcdm.inf'; Class = 'ComputeAccelerator' }
  wddm = @{ Inf = 'wddm\rk3588gpu.inf';      Class = 'Display' }
}
# 18 附录 A 的 M 项里由 kmtprobe 验收行直接判的（其余 M 行记 INFO）
$JudgedM = @('01', '02', '03', '04', '06', '08', '10', '11', '12', '17', '19')   # 走表（M3/M11）与 ABI 3 计数（M17/M19）起 kmtprobe 自己判
# 驱动日志关键字
$LogKeys = [ordered]@{
  upd      = 'pg upd#'                          # M3：前 32 次 UPDATE 的 'I' 日志；行尾 "alloc %p (ours|foreign|none …"（M19）
  e41      = 'pg resv:'                         # M4：level-1 更新与预留区重叠（识别）
  e41rw    = 'pg resv rewrite #'                # M4：④ 改写（前 32 次 'I'）
  e41ev    = 'pg resv evict:'                   # M5：⑤ 驱逐通知（'W'，level/va/start/n/pt）
  leaf     = 'falls into its KMD leaf-table reservation'   # M17：叶级 UPDATE 落进预留区（'E'）
  excl     = 'exclusive allocation'             # 独占分配被映进别的进程（'E'）
  setroot  = 'pg set_root'                      # M14
  nonpg    = 'non-paging submission'            # M16（ddi.c）
}
# 驱动 StopDevice 时的计数行（ddi.c RkgDiagLogCounters：这些计数只进日志）："diag: stop device: alloc counts: created=N …"
$ReStopCounts = 'diag: stop device: (alloc counts|paging counts)(?: \(cont\.\))?:(.*)$'
$ReE = '^\[\s*\d+\.\d+\] E '               # log.c 行格式 "[sssss.uuuuuu] L 消息"
$ReW = '^\[\s*\d+\.\d+\] W '
# kmtprobe 的几组 alloc 参数（计划打印与执行共用）
$AllocSets = @(
  @{ Step = '2'; Tag = 'main';     Sub = @('alloc');                                          What = 'default sizes, -Va default (M1/M2/M3/M6/M9/M10/M11/M12/M17/M19)' },
  @{ Step = '3'; Tag = 'va-low';   Sub = @('alloc', '-Va', 'low');                            What = 'VA in the first 1 GiB, the level-1 table holding the KMD leaf-table reservation (M4 main; walk of the reservation start)' },
  @{ Step = '3'; Tag = 'va-high';  Sub = @('alloc', '-Va', 'high');                           What = 'VA >= 1 GiB only (M4 control round)' },
  @{ Step = '4'; Tag = 'uncached'; Sub = @('alloc', '-Flags', 'uncached', '-Prot', 'uncached'); What = 'F_UNCACHED + RKG_PROT_UNCACHED (M11: walked leaf AttrIdx 0 + outer shareable)' },
  @{ Step = '5'; Tag = 'procs';    Sub = @('alloc', '-Procs', '3', '-Kill', '1');            What = '3 processes, #1 terminated during -Keep (M12)' }
)
if (-not $LogDir) { $LogDir = Join-Path $GpuRoot 'logs' }
$KernelLog = Join-Path $GpuRoot 'logs\rk3588gpu-kernel.log'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
# 日志文件与 -base 目录都等前置（设备守卫）通过之后才建；在那之前 Say 只写控制台并攒着
$summaryPath = $null
$baseDir = $null
$script:EarlyLines = [Collections.Generic.List[string]]::new()

function Say([string]$s = '') {
  [Console]::Out.WriteLine($s); [Console]::Out.Flush()
  if ($summaryPath) { try { [IO.File]::AppendAllText($summaryPath, $s + "`n", $Utf8) } catch { } }
  else { $script:EarlyLines.Add($s) }
}

# 一步的登记与判定：$Ok 为 $null → INFO；true/false → PASS/FAIL。$M = 18 附录 A 的两位编号，或 '-'
$script:Results = [Collections.Generic.List[object]]::new()
$script:StepNo = 0
$script:Fails = 0
function Record([string]$M, [string]$Name, $Ok, [string]$Note = '') {
  $script:StepNo++
  $v = if ($null -eq $Ok) { 'INFO' } elseif ($Ok) { 'PASS' } else { 'FAIL' }
  if ($Ok -eq $false) { $script:Fails++ }
  $tag = if ($M -eq '-') { '-' } else { "M$M" }
  $script:Results.Add([pscustomobject]@{ No = $script:StepNo; M = $tag; Name = $Name; Result = $v; Note = $Note })
  Say ("  [{0}] {1,-4} step {2}: {3} — {4}" -f $v, $tag, $script:StepNo, $Name, $Note)
}
function Show-Table {
  Say ''
  Say ('  {0,3}  {1,-4} {2,-44} {3,-5}  {4}' -f '#', 'M', 'step', 'res', 'notes')
  foreach ($x in $script:Results) {
    Say ('  {0,3}  {1,-4} {2,-44} {3,-5}  {4}' -f $x.No, $x.M, $x.Name, $x.Result, $x.Note)
  }
}
function Short([string]$s, [int]$n = 200) { if ($s.Length -le $n) { $s } else { $s.Substring(0, $n) + '…' } }

# 原生命令（pnputil/verifier/reg）：输出收进来同时落日志，返回退出码；输出另存 $script:NativeOut（-Quiet：只存不打）
function Invoke-Native([string]$Exe, [string[]]$ArgList, [string]$SaveTo = '', [switch]$Quiet) {
  $out = @(& $Exe @ArgList 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  if (-not $Quiet) { foreach ($l in $out) { Say "    | $l" } }
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, [string[]]$out, $Utf8) }
  $script:NativeOut = $out
  return $code
}

# 子进程输出粘行的脚本侧兜底。之前的 kmtprobe 经 CRT stdout 写行，正文为偶数的行会拆成两次系统写
# （UCRT _IONBF 的 _charbuf 大小 2，见 13 §10），多进程时另一进程的一整行可能插在两半之间（粘行），被截断的行后面多出一个
# 空行——按行计数因此少 1（第四/五次上板实测。这里把一行里第二个起出现的行首标记
# （T4B-Mnn 判定行 / RESULT 行 / kmtprobe 横幅）之前拆开，并丢掉空行：旧包/旧输出（含离线重放的第四、五次数据）也能数对。
# RESULT 行两种写法都算行首标记：旧写法 RESULT PASS|FAIL|INFO 与计数写法 RESULT pass=<n> fail=<n> skip=<n>。
# 起 kmtprobe 每行一次 WriteFile（2a），不再粘；本函数对正常行是空操作。
function Split-KmtLine([string]$l) {
  $m = [regex]::Matches($l, 'T4B-M\d\d (?:PASS|FAIL|INFO|WARN) |RESULT (?:PASS|FAIL|INFO)\b|RESULT pass=\d+ fail=\d+ skip=\d+|kmtprobe: user-mode probe')
  $cuts = @($m | Where-Object { $_.Index -gt 0 } | ForEach-Object { $_.Index })
  if (-not $cuts.Count) { return [string[]]@($l) }
  $segs = [Collections.Generic.List[string]]::new()
  $prev = 0
  foreach ($c in $cuts) { $segs.Add($l.Substring($prev, $c - $prev)); $prev = $c }
  $segs.Add($l.Substring($prev))
  return [string[]]($segs | Where-Object { $_ -ne '' })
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

# kmtprobe 子命令（一律带 -All）：逐行打屏 + 落日志 + 存档；有超时（挂住 = 结束它、TimedOut = true，18 M2）。
# 返回 { Code; Lines; Result（最后一行 RESULT 折成的 PASS/FAIL/INFO，见 Get-KmtResultVerdict，-Procs 时是父进程的；
# 没有这一行为空串）; TimedOut; TimeoutSec }
function Invoke-Kmtprobe([string[]]$Sub, [string]$SaveTo, [int]$TimeoutSec = $KmtTimeoutSec) {
  $psi = [Diagnostics.ProcessStartInfo]::new($KmtprobeExe)
  foreach ($a in (@($Sub) + @('-All'))) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.StandardOutputEncoding = $Utf8
  $out = [Collections.Generic.List[string]]::new()
  $p = [Diagnostics.Process]::Start($psi)
  $errTask = $p.StandardError.ReadToEndAsync()
  $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSec)
  $timedOut = $false
  $exitedAt = $null
  $pending = $p.StandardOutput.ReadLineAsync()
  while ($true) {
    if ($pending.Wait(500)) {
      $l = $pending.Result
      if ($null -eq $l) { break }                               # EOF：所有写端（含 -Procs 的子进程）都关了
      foreach ($seg in (Split-KmtLine $l)) { $out.Add($seg); Say "    | $seg" }   # 2b：拆粘行、丢空行
      $pending = $p.StandardOutput.ReadLineAsync()
      continue
    }
    if ($p.HasExited) {
      # 父进程退了但管道还被（挂住的）子进程占着：再等 5 s 就不等了
      if ($null -eq $exitedAt) { $exitedAt = [DateTime]::UtcNow } elseif (([DateTime]::UtcNow - $exitedAt).TotalSeconds -ge 5) { break }
    }
    if ([DateTime]::UtcNow -ge $deadline) { $timedOut = $true; break }
  }
  if ($timedOut) {
    Say "    ! kmtprobe $($Sub -join ' ') still running after $TimeoutSec s (hung in the kernel?): terminating it"
    try { $p.Kill($true) } catch { Say "    ! kill failed: $($_.Exception.Message)" }
  }
  [void]$p.WaitForExit(10000)
  $code = if ($p.HasExited) { $p.ExitCode } else { -1 }
  if ($errTask.Wait(1000) -and $errTask.Result) { foreach ($l in ($errTask.Result -split "`r?`n")) { if ($l) { $out.Add($l); Say "    ! $l" } } }
  if ($SaveTo) { [IO.File]::WriteAllLines($SaveTo, [string[]]$out, $Utf8) }
  $res = ''
  # 选行照旧：不分大小写取最后一行 RESULT PASS|FAIL|INFO，计数写法的 RESULT pass= 也在其中
  $last = @($out | Where-Object { $_ -match '^RESULT (PASS|FAIL|INFO)\b' } | Select-Object -Last 1)
  if ($last.Count) { $res = Get-KmtResultVerdict $last[0] }
  return [pscustomobject]@{ Code = $code; Lines = $out.ToArray(); Result = $res; TimedOut = $timedOut; TimeoutSec = $TimeoutSec }
}

# 一次 kmtprobe alloc 的登记：一行整体（退出码 0 且末行 RESULT 判为 PASS 且没挂住）+ 每个出现过的 M 一行
# （$JudgedM 里的按 FAIL / PASS 判，其余 INFO；注记 = 第一条 FAIL / WARN 行，否则该 M 的最后一行，多半是汇总行）
# 判 M12 之前先做"子进程归因"——新格式的 kmtprobe 已把这类行打成 INFO / WARN（不用处理）；旧格式
# （第四次及以前）里子进程因自己的别的 M 报 FAIL 以 1 退出，被父进程记成 M12 FAIL：
#   T4B-M12 FAIL step=reap proc=<i> … exit=0x1 … note=…
#   T4B-M12 FAIL step=kill proc=<i> … exit=1 note=the child exited before reaching -Keep（第二次上板的形态）
# 同一份输出里有 proc=<i> 的、别的 M 的 FAIL 行时，这两类行改按 INFO（reap）/ WARN（kill）计，不进 M12 的 FAIL 计数；
# M12 行的注记写明归因。真正的 spawn / kill / reap 异常（起不来、挂住、超时、崩溃码、无法解释的退出码）照旧 FAIL。
function Record-Alloc([string]$Label, $R) {
  $ok = ($R.Code -eq 0) -and ($R.Result -eq 'PASS') -and -not $R.TimedOut
  $note = "exit $($R.Code), RESULT $(if ($R.Result) { $R.Result } else { '(none)' })" + $(if ($R.TimedOut) { ", HUNG: killed after $($R.TimeoutSec) s" } else { '' })
  $procFailM = @{}
  foreach ($l in $R.Lines) {
    if ($l -match '^T4B-M(\d\d) FAIL proc=(\d+) ') {
      $fm = $Matches[1]; $fp = [int]$Matches[2]
      if ($fm -ne '12') {
        if (-not $procFailM.Contains($fp)) { $procFailM[$fp] = @{} }
        $procFailM[$fp][$fm] = $true
      }
    }
  }
  $attrByStep = [ordered]@{}
  $byM = [ordered]@{}
  foreach ($l in $R.Lines) {
    if ($l -notmatch '^T4B-M(\d\d) (PASS|FAIL|INFO|WARN) (.*)$') { continue }
    $m = $Matches[1]
    if ($m -eq '00') { continue }
    $v = $Matches[2]; $t = $Matches[3]
    if ($m -eq '12' -and $v -eq 'FAIL' -and $t -match '^step=(reap|kill) proc=(\d+) .*exit=(?:0x)?1\b') {
      $step = $Matches[1]; $p = [int]$Matches[2]
      $oldForm = ($step -eq 'reap' -and $t -match 'note=the child reported FAIL lines') -or
                 ($step -eq 'kill' -and $t -match 'note=the child exited before reaching -Keep')
      if ($oldForm -and $procFailM.Contains($p)) {
        $ms = @($procFailM[$p].Keys | Sort-Object)
        if (-not $attrByStep.Contains($step)) { $attrByStep[$step] = @{ Procs = @(); Ms = @{} } }
        $attrByStep[$step].Procs += $p
        foreach ($x in $ms) { $attrByStep[$step].Ms[$x] = $true }
        $msTxt = ($ms | ForEach-Object { "M$_" }) -join ','
        $v = if ($step -eq 'kill') { 'WARN' } else { 'INFO' }
        $t = "$t [child proc=$p reported its own FAIL in $msTxt (see $($msTxt -replace ',.*$', '')), counted $v, not an M12 FAIL]"
      }
    }
    if (-not $byM.Contains($m)) { $byM[$m] = [Collections.Generic.List[object]]::new() }
    $byM[$m].Add([pscustomobject]@{ V = $v; T = $t })
  }
  $attrNote = ''
  if ($attrByStep.Count) {
    $parts = foreach ($k in $attrByStep.Keys) {
      $ps = ($attrByStep[$k].Procs | Sort-Object -Unique) -join ','
      $ms = (@($attrByStep[$k].Ms.Keys) | Sort-Object | ForEach-Object { "M$_" }) -join ','
      "${k}: child proc=$ps reported FAIL in $ms (see $ms), not counted as M12"
    }
    $attrNote = '; ' + ($parts -join '; ')
    $note += "; child FAILs attributed out of M12 ($($parts -join '; '))"
  }
  Record '-' "kmtprobe $Label" $ok $note
  foreach ($m in $byM.Keys) {
    $rows = $byM[$m]
    $fail = @($rows | Where-Object V -eq 'FAIL'); $pass = @($rows | Where-Object V -eq 'PASS'); $warn = @($rows | Where-Object V -eq 'WARN')
    $v = if ($JudgedM -notcontains $m) { $null } elseif ($fail.Count) { $false } elseif ($pass.Count) { $true } else { $null }
    $pick = if ($fail.Count) { $fail[0] } elseif ($warn.Count) { $warn[0] } else { $rows[$rows.Count - 1] }
    $n = '{0} PASS / {1} FAIL{2}: {3}' -f $pass.Count, $fail.Count, $(if ($warn.Count) { " / $($warn.Count) WARN" } else { '' }), (Short $pick.T)
    if ($m -eq '12' -and $attrNote) { $n += $attrNote }
    Record $m "$Label M$m" $v $n
  }
}

# 调另一个 .ps1（install-gpu）：子进程 pwsh -File（t4a 首跑实测：点调用 + 数组展开会把 '-Variant' 当参数名绑）；true = 退出码 0
$script:ToolExit = 0
$script:NativeOut = @()
function Invoke-Tool([string]$Path, [string[]]$ArgList) {
  $global:LASTEXITCODE = 0
  $script:ToolExit = -1
  try {
    & pwsh -NoProfile -File $Path @ArgList 2>&1 | ForEach-Object { Say "    | $_" }
  } catch {
    Say ("    ! {0} threw: {1}" -f $Path, $_.Exception.Message)
    return $false
  }
  $script:ToolExit = $LASTEXITCODE
  return ($LASTEXITCODE -eq 0)
}

# install-gpu.ps1 退出码 3010 = reboot pending：该步 INFO，整个序列即停
$script:StopReason = $null
function Stop-IfRebootPending([string]$What) {
  if ($script:ToolExit -ne 3010) { return }
  $script:StopReason = "$What`: install-gpu.ps1 exit 3010 (reboot pending)"
  Record '-' "$What (reboot pending)" $null 'install-gpu.ps1 exit 3010: no post-install check, no rollback; reboot (C:\rock5t\tools\rock5t-boot.ps1 -Target windows), then run this script again'
  throw $script:StopReason
}

# 设备与驱动状态（t4a-state 式，只读）
# 同 c97a143 对 run-stage2-t4b.ps1 / uninstall-gpu.ps1 的修法——属性不存在（设备回无驱动态）时
# Get-PnpDeviceProperty 返回 Type=Empty 的对象（无 Data 成员），StrictMode 3 下直接 .Data 会抛
function Get-DevProp([string]$Key) { $x = Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName $Key -ErrorAction SilentlyContinue; if ($x -and $x.PSObject.Properties['Data']) { $x.Data } else { $null } }
function Get-DevState {
  $d = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
  [pscustomobject]@{
    Present = [bool]$d
    Status  = if ($d) { $d.Status } else { 'absent' }
    Class   = if ($d) { $d.Class } else { '-' }
    Problem = Get-DevProp 'DEVPKEY_Device_ProblemCode'
    Inf     = Get-DevProp 'DEVPKEY_Device_DriverInfPath'
    Version = Get-DevProp 'DEVPKEY_Device_DriverVersion'
  }
}
function Format-DevState($s) { "status $($s.Status), class $($s.Class), problem $($s.Problem), INF $($s.Inf), version $($s.Version)" }
function Save-State([string]$Path) {
  $s = Get-DevState
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add("device ${InstanceId}: $(Format-DevState $s)")
  $drv = @(& pnputil.exe /enum-drivers 2>&1 | ForEach-Object { "$_" })
  $blk = [Collections.Generic.List[string]]::new()
  foreach ($l in ($drv + '')) {
    if ($l -match '^\s*$') { if (($blk -join "`n") -match 'rk3588gpu') { $lines.Add('package: ' + (($blk | ForEach-Object { $_.Trim() }) -join ' | ')) }; $blk.Clear(); continue }
    $blk.Add($l)
  }
  try {
    foreach ($e in @(Get-WinEvent -LogName 'Microsoft-Windows-DxgKrnl-Admin' -MaxEvents 200 -ErrorAction Stop | Where-Object Id -eq 549 | Select-Object -First 2)) {
      $lines.Add(('dxgkrnl 549: {0:yyyy-MM-ddTHH:mm:ss} {1}' -f $e.TimeCreated, (Short (($e.Message -split "`r?`n") -join ' ') 160)))
    }
  } catch { $lines.Add("dxgkrnl 549: (event log not readable: $($_.Exception.Message))") }
  $vq = @(& verifier.exe /query 2>&1 | ForEach-Object { "$_" })
  $vs = Get-VerifierSettings @(& verifier.exe /querysettings 2>&1 | ForEach-Object { "$_" })
  $vRun = Get-VerifierRuntime $vq
  $script:VerifierRuntimeAtStart = $vRun
  $lines.Add("verifier active for rk3588gpu.sys (running kernel, verifier /query): $([bool]$vRun)$(if ($vRun) { " — $vRun" })")
  $lines.Add("verifier settings for the next boot (verifier /querysettings): Verified Drivers: $($vs.Text)")
  foreach ($l in $lines) { Say "    $l" }
  [IO.File]::WriteAllLines($Path, [string[]]$lines, $Utf8)
  return $s
}

# Verifier 有两种状态，脚本两种都打。verifier /query = 运行态（本次启动的内核正在核哪些驱动；verifier /reset 之后到
# 下次重启前都不变，期间装上的 rk3588gpu.sys 照样在 Verifier 下加载）；verifier /querysettings = 持久设置（下次启动起生效，/reset 立即
# 清成 "Verified Drivers: None"）。第二次上板 8b 之后：/query 仍列 "MODULE: rk3588gpu.sys (load: 3 / unload: 2)"，/querysettings 已是
# None（运行态与持久设置两种查询的输出）。输出按板上的英文原文解析。
$script:VerifierRuntimeAtStart = ''
function Get-VerifierRuntime([string[]]$Lines) {
  # 运行态里我们那一行（"MODULE: rk3588gpu.sys (load: n / unload: m)"）；没列 → ''
  $m = @($Lines | Where-Object { $_ -match 'MODULE:\s*rk3588gpu\.sys\b' })
  if ($m.Count) { return $m[0].Trim() }
  return ''
}
function Get-VerifierSettings([string[]]$Lines) {
  # 持久设置的 "Verified Drivers:" 段：标题后跳过空行，收缩进的条目，到空行 / 不缩进的行为止。None = 只有一条 "None"
  $seen = $false
  $items = [Collections.Generic.List[string]]::new()
  foreach ($l in $Lines) {
    if (-not $seen) { if ($l -match '^\s*Verified Drivers:\s*$') { $seen = $true }; continue }
    if ($l -match '^\s*$') { if ($items.Count) { break } else { continue } }
    if ($l -notmatch '^\s') { break }
    $items.Add($l.Trim())
  }
  $none = $seen -and $items.Count -eq 1 -and $items[0] -eq 'None'
  $text = if (-not $seen) { "(no 'Verified Drivers:' section in the output)" } elseif ($items.Count) { $items -join ', ' } else { '(empty)' }
  return [pscustomobject]@{ Found = $seen; None = $none; Text = $text; Lists = [bool](@($items | Where-Object { $_ -match 'rk3588gpu\.sys' }).Count) }
}

# 驱动日志文件：当前长度（字节）与行数；从某个偏移读到结尾（install-gpu 轮转过或文件变短 → 从 0 读，记一笔）。
# 这个文件只在驱动 GpuLogPersist 时追加（见 .DESCRIPTION"驱动日志文件"），且按 4 KiB 一块写（log.c GPU_LOG_CHUNK）——读到
# 正在写的那块时末行可能只有半行：Get-LogSince 只返回整行（Partial = 末尾有半行被丢掉）。
function Get-LogOffset {
  if (-not (Test-Path -LiteralPath $KernelLog)) { return [pscustomobject]@{ Bytes = 0L; Lines = 0 } }
  $fs = [IO.FileStream]::new($KernelLog, 'Open', 'Read', 'ReadWrite')
  try {
    $len = $fs.Length
    $sr = [IO.StreamReader]::new($fs, [Text.Encoding]::ASCII)
    $n = 0; while ($null -ne $sr.ReadLine()) { $n++ }
  } finally { $fs.Dispose() }
  return [pscustomobject]@{ Bytes = [long]$len; Lines = $n }
}
function Get-LogLength {
  if (-not (Test-Path -LiteralPath $KernelLog)) { return -1L }
  $fs = [IO.FileStream]::new($KernelLog, 'Open', 'Read', 'ReadWrite')
  try { return [long]$fs.Length } finally { $fs.Dispose() }
}
function Get-LogSince([long]$Offset) {
  if (-not (Test-Path -LiteralPath $KernelLog)) { return [pscustomobject]@{ Lines = @(); Note = "$KernelLog not found"; Partial = $false; Missing = $true } }
  $fs = [IO.FileStream]::new($KernelLog, 'Open', 'Read', 'ReadWrite')
  try {
    $note = ''
    if ($fs.Length -lt $Offset) { $note = "log shorter than the recorded offset $Offset (rotated / recreated): read from 0"; $Offset = 0 }
    [void]$fs.Seek($Offset, 'Begin')
    $txt = [IO.StreamReader]::new($fs, [Text.Encoding]::ASCII).ReadToEnd()
  } finally { $fs.Dispose() }
  $partial = $false
  if ($txt.Length -and -not $txt.EndsWith("`n")) { $partial = $true; $txt = $txt.Substring(0, $txt.LastIndexOf("`n") + 1) }   # 半行留给下次读
  return [pscustomobject]@{ Lines = @($txt -split "`r?`n" | Where-Object { $_ -ne '' }); Note = $note; Partial = $partial; Missing = $false }
}
# 第一块 StopDevice 计数（ddi.c RkgDiagLogCounters：'diag: stop device: ddi counts:' 起，组序 ddi → qai → qai unknown → paging op →
# paging → alloc，各组可带 '(cont.)' 续行）的末行下标。alloc 组之后的第一条别的行（或块头之后 8 行都不是计数行：没有 alloc 组的旧驱动）
# 才算这块写完；块是文件里最后的内容 → 可能还没落完 → -1。下一块的块头也算结束。
function Find-StopBlockEnd([string[]]$Lines) {
  $start = -1; $last = -1; $alloc = $false
  for ($i = 0; $i -lt $Lines.Count; $i++) {
    $l = $Lines[$i]
    if ($start -lt 0) { if ($l -match 'diag: stop device: ddi counts:') { $start = $i; $last = $i }; continue }
    if ($l -match 'diag: stop device: ddi counts:') { return $last }
    if ($l -match 'diag: stop device: ([a-z][a-z ]*?)(?: \(cont\.\))?:') { $last = $i; if ($Matches[1] -eq 'alloc counts') { $alloc = $true }; continue }
    if ($alloc -or ($i - $last) -gt 8) { return $last }
  }
  return -1
}
# 从 Offset 起取一段"已落盘完整"的驱动日志。返回 { Lines; Note; Complete; End = stop|flush|timeout|missing; Waited }：
#   ① 偏移之后已有一块写完的 StopDevice 计数 → StopDevice 路径（device.c GpuShutdownTeardown）已把环里到那时为止的内容落盘：
#      窗口 = Offset 到这块的末行（含；与"从偏移数到 stop device 计数行"同口径），完整（End = stop）；
#   ② 否则等驱动下一次落盘：文件比进来时变长，且 1 s 不再变（或变长后已过 5 s）——那次落盘把环写到了它当时的结尾，进来之前打的行
#      都在：窗口 = Offset 到文件末（整行），完整（End = flush）；
#   ③ 等 $WaitSec 秒文件没变长（调度线程不在跑、LiveLog = 0 …）→ 不完整（End = timeout）；文件不在 → 不完整（End = missing）。
#   窗口里有 log.c 的 'log bytes overwritten' 标记（落盘前环已被覆盖，丢了行）→ Complete = $false，注记写明。
function Get-LogWindow([long]$Offset, [int]$WaitSec = $LogWaitSec) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $len0 = Get-LogLength
  $lastLen = $len0; $lastChange = 0.0; $grownAt = $null
  $end = 'timeout'
  while ($true) {
    $now = $sw.Elapsed.TotalSeconds
    $len = Get-LogLength
    if ($len -ne $lastLen) { $lastLen = $len; $lastChange = $now; if ($null -eq $grownAt -and $len -gt $len0) { $grownAt = $now } }
    $lg = Get-LogSince $Offset
    if ($lg.Missing) { $end = 'missing'; break }
    $cut = Find-StopBlockEnd $lg.Lines
    if ($cut -ge 0) { $lg.Lines = @($lg.Lines[0..$cut]); $end = 'stop'; break }
    if ($null -ne $grownAt -and -not $lg.Partial -and ((($now - $lastChange) -ge 1.0) -or (($now - $grownAt) -ge 5.0))) { $end = 'flush'; break }
    if ($now -ge $WaitSec) { break }
    Start-Sleep -Milliseconds 250
  }
  $waited = $sw.Elapsed.TotalSeconds
  $notes = @()
  if ($lg.Note) { $notes += $lg.Note }
  $complete = $end -in 'stop', 'flush'
  if ($end -eq 'timeout') { $notes += ("INCOMPLETE: the driver did not write its log file within {0} s (it writes rk3588gpu-kernel.log only at GpuLogPersist points: load, start/stop device, the scheduler thread at most 1/s and its 12 s watchdog ping); the newest lines may be missing" -f $WaitSec) }
  if ($end -eq 'missing') { $notes += 'INCOMPLETE: no kernel log file' }
  $lost = @($lg.Lines | Where-Object { $_ -match 'log bytes overwritten' })
  if ($lost.Count) { $complete = $false; $notes += "INCOMPLETE: $($lost.Count) 'log bytes overwritten' marker(s) in the window (ring overwritten before it reached the file): $(Short $lost[0] 100)" }
  return [pscustomobject]@{ Lines = $lg.Lines; Note = ($notes -join '; '); Complete = $complete; End = $end; Waited = $waited }
}

# kmtprobe alloc 自动走表行（T4B-M03 step=walk）里的 table_pa / out_pa 与驱动 'pg upd#' 'I' 日志比对。
#   (a) table_pa[i]（i = 1..3，LPAE 级 i = WDDM Level 3−i）应是某条 'pg upd#… lvl <3−i> pt … (pa X)' 的 X（paging.c:553）；
#   (c) flags 带 mapped 时 out_pa 的页框应出现在某条 '  pte[…] … pa X' 里（driver/paging.c 的日志行；该列 = PageAddress << 12）。
#   驱动只把前 32 次 UPDATE 打成 'I'（之后 'D'，日志里没有），所以"找不到"不判 FAIL：全部找到 = PASS，否则 INFO 给出个数。
#   kmtprobe 自己判的是 R1 (b)（读不到 / 非表描述符）。
# aN/cN = 0 时区分"没跑"的几种情形（没走表行 / skip=foreign / 未提权 EACCES / 走了但 read_fail 停在根表），
#   不再一律说 "walk not run"；判定仍是 INFO（R1 (b) 由 kmtprobe 判）。
# (a)/(c) 只取分配起点那条（ctx=alloc<i>）；新增的逐叶表/末页走表点（ctx=alloc<i>.leaf<k> / alloc<i>.last）
#   的叶表/页框多半只在 'D' 级日志里，混进比对会把 R1 (a)/(c) 从 PASS 拉成 INFO，所以另记一行 INFO，不进比对。
function Record-WalkVsLog([string[]]$LogLines, [string[]]$WalkLines) {
  $pt = @{}
  $asb = @{}
  foreach ($l in $LogLines) {
    if ($l -match 'pg upd#\d+ \w+: proc \S+ lvl (\d+) pt \S+ \(pa ([0-9a-fA-F]+)\)') { $pt["$($Matches[1]):$([Convert]::ToUInt64($Matches[2], 16))"] = $true }
    elseif ($l -match ' pte\[\d+\] .* pa ([0-9a-fA-F]+)\s*$') { $asb[[Convert]::ToUInt64($Matches[1], 16)] = $true }
  }
  $startLines = @(); $extraLines = @()
  foreach ($w in $WalkLines) {
    if ($w -notmatch '^T4B-M03 \w+ (proc=\d+ )?step=walk ctx=(\S+)') { continue }
    if ($Matches[2] -match '^alloc\d+\.') { $extraLines += $w } else { $startLines += $w }
  }
  $aN = 0; $aHit = 0; $cN = 0; $cHit = 0
  foreach ($w in $startLines) {
    if ($w -match ' table_pa=(\S+)') {
      $tp = @($Matches[1] -split ',')
      for ($i = 1; $i -lt $tp.Count; $i++) {
        if ($tp[$i] -notmatch '^0x([0-9A-Fa-f]+)$') { continue }
        $aN++
        if ($pt.ContainsKey("$(3 - $i):$([Convert]::ToUInt64($Matches[1], 16))")) { $aHit++ }
      }
    }
    if ($w -match 'flags=0x[0-9A-Fa-f]+\([^)]*mapped[^)]*\)' -and $w -match ' out_pa=0x([0-9A-Fa-f]+)') {
      $v = [Convert]::ToUInt64($Matches[1], 16)
      $cN++
      if ($asb.ContainsKey($v - ($v % 4096))) { $cHit++ }
    }
  }
  # "没跑/没法比"的归因（问题 3）：走表行的形态决定注记
  $skipForeign = @($WalkLines | Where-Object { $_ -match '^T4B-M03 \w+ (proc=\d+ )?step=walk round=\d+ skip=foreign' }).Count
  $escFail = @($WalkLines | Where-Object { $_ -match '^T4B-M03 \w+ (proc=\d+ )?step=walk round=\d+ esc_status=' }).Count
  $walkRan = $startLines.Count + $extraLines.Count
  $readFail = @($startLines + $extraLines | Where-Object { $_ -match 'read_fail' }).Count
  $noRoot = @($startLines + $extraLines | Where-Object { $_ -match 'no root table PA' }).Count
  $ranWhy = ''
  if ($walkRan -gt 0) {
    $ranWhy = "walk ran $walkRan time(s)"
    if ($readFail) { $ranWhy += " but stopped early with read_fail x$readFail (stopped at the root or an upper table: its table PAs are not readable RAM; the descriptor checks are judged by kmtprobe's own M03 step=walk rows)" }
    elseif ($noRoot) { $ranWhy += " but no root table PA x$noRoot (no SetRootPageTable and no observed root-level UPDATE)" }
  }
  $logged = "logged at I: $($pt.Count) table PAs, $($asb.Count) pte pa values"
  if ($aN -eq 0) {
    $noteA = if ($walkRan -gt 0) { "${ranWhy}: no lower-level table PAs to compare; $logged" }
             elseif ($skipForeign) { "walk not run: kmtprobe reported skip=foreign (not our adapter, no 0xE02 to a foreign KMD); $logged" }
             elseif ($escFail) { "walk attempted but not judged: $escFail line(s) failed at the escape level (e.g. EACCES: run elevated); $logged" }
             else { "no walk lines in the kmtprobe output (walk not run: nothing mapped / the round failed before the walk); $logged" }
    Record '03' 'walk table_pa vs pg upd# pt pa' $null $noteA
  }
  elseif ($aHit -eq $aN) { Record '03' 'walk table_pa vs pg upd# pt pa' $true "$aHit of $aN found at the matching level; $logged" }
  else { Record '03' 'walk table_pa vs pg upd# pt pa' $null "$aHit of $aN found (only the first 32 UPDATEs are logged at I: a miss is not a failure); $logged" }
  if ($cN -eq 0) {
    $noteC = if ($walkRan -gt 0) { "${ranWhy}: no mapped leaf, no page frames to compare; $logged" }
             elseif ($skipForeign) { "walk not run: kmtprobe reported skip=foreign (not our adapter, no 0xE02 to a foreign KMD); $logged" }
             elseif ($escFail) { "walk attempted but not judged: $escFail line(s) failed at the escape level (e.g. EACCES: run elevated); $logged" }
             else { "no walk lines in the kmtprobe output (walk not run: nothing mapped / the round failed before the walk); $logged" }
    Record '03' 'walk out_pa vs pg upd# pte pa' $null $noteC
  }
  elseif ($cHit -eq $cN) { Record '03' 'walk out_pa vs pg upd# pte pa' $true "$cHit of $cN page frames found in the pte pa column (pa = PageAddress << 12)" }
  else { Record '03' 'walk out_pa vs pg upd# pte pa' $null "$cHit of $cN found (first 32 UPDATEs, first 3 PTEs each are logged)" }
  if ($extraLines.Count) {
    $ePass = @($extraLines | Where-Object { $_ -match '^T4B-M03 PASS ' }).Count
    $eFail = @($extraLines | Where-Object { $_ -match '^T4B-M03 FAIL ' }).Count
    $eRf = @($extraLines | Where-Object { $_ -match 'read_fail' }).Count
    Record '03' 'extra walk points (per-leaf / last page)' $null ("$($extraLines.Count) extra walk line(s) (ctx alloc<i>.leaf<k> / alloc<i>.last): PASS $ePass, FAIL $eFail, read_fail $eRf; not compared with the log here (the driver logs only the first 32 UPDATEs at I); the table_pa and out_pa rows above use only the allocation-start lines")
  }
}

# 驱动日志摘录与判读（步骤 7 / 8b）：存全文，计数关键字，E 行（M17 + M12）判、其余 INFO；main 另做走表与日志的比对（R1 a/c）。
# 窗口由 Get-LogWindow 取（到第一块 StopDevice 计数为止，或等驱动下一次落盘）；不完整时"0 条"类判据退 INFO（有 E 行仍判 FAIL）
function Record-LogExcerpt([string]$Tag, [long]$Offset, [string[]]$WalkFiles = @()) {
  $lg = Get-LogWindow $Offset
  $save = Join-Path $baseDir "kernel-log-$Tag.txt"
  [IO.File]::WriteAllLines($save, [string[]]$lg.Lines, $Utf8)
  if ($lg.Note) { Say "    ! $($lg.Note)" }
  $e = @($lg.Lines | Where-Object { $_ -match $ReE }); $w = @($lg.Lines | Where-Object { $_ -match $ReW })
  $cnt = [ordered]@{}
  foreach ($k in $LogKeys.Keys) { $cnt[$k] = @($lg.Lines | Where-Object { $_ -match [regex]::Escape($LogKeys[$k]) }) }
  foreach ($l in @($e | Select-Object -First 20) + @($w | Select-Object -First 20)) { Say "    > $l" }
  foreach ($l in @($cnt['upd'] | Select-Object -First 3)) { Say "    upd> $l" }
  $how = switch ($lg.End) {
    'stop'  { 'up to and including the first stop-device counter block: StopDevice wrote the ring to the file' }
    'flush' { 'up to the driver''s next log write ({0:N1} s wait)' -f $lg.Waited }
    default { 'INCOMPLETE ({0:N1} s wait, see the note above)' -f $lg.Waited }
  }
  $inc = if ($lg.Complete) { '' } else { ' in an INCOMPLETE excerpt (not judged)' }
  Record '-' "kernel log [$Tag]" $null ("{0} lines since offset {1} ({2}) -> {3}; E {4}, W {5}; {6}" -f $lg.Lines.Count, $Offset, $how, $save, $e.Count, $w.Count, (($LogKeys.Keys | ForEach-Object { "'$($LogKeys[$_])' $($cnt[$_].Count)" }) -join ', '))
  if ($Tag -eq 'main') {
    # M19 只数 Level 0 的 UPDATE（只用叶级的 hAllocation；驱动 halloc_* 口径同）
    $lvl0 = @($cnt['upd'] | Where-Object { $_ -match ' lvl 0 pt ' })
    $ours = @($lvl0 | Where-Object { $_ -match ' alloc \S+ \(ours ' }).Count
    $foreign = @($lvl0 | Where-Object { $_ -match ' alloc \S+ \(foreign ' }).Count
    $none = @($lvl0 | Where-Object { $_ -match ' alloc \S+ \(none ' }).Count
    Record '03' 'PTE unit from pg upd# lines' $null ("{0} 'pg upd#' lines; per-PTE raw / pa columns vs the next level's pt pa (pa = raw << 12){1}" -f $cnt['upd'].Count, $(if ($cnt['upd'].Count) { ': ' + (Short $cnt['upd'][0] 120) } else { '' }))
    $walkLines = @(foreach ($wf in $WalkFiles) { if (Test-Path -LiteralPath $wf) { Get-Content -LiteralPath $wf } })
    Record-WalkVsLog $lg.Lines $walkLines
    Record '04' 'reservation identification / rewrite log lines' $null ("'pg resv:' {0}, 'pg resv rewrite #' {1}{2}" -f $cnt['e41'].Count, $cnt['e41rw'].Count, $(if ($cnt['e41rw'].Count) { ': ' + (Short $cnt['e41rw'][0] 120) } else { '' }))
    Record '05' 'reservation eviction notices' $null ("'pg resv evict:' {0}{1} (allocation Evict alone may not evict page tables)" -f $cnt['e41ev'].Count, $(if ($cnt['e41ev'].Count) { ': ' + (Short $cnt['e41ev'][0] 120) } else { '' }))
    if ($cnt['nonpg'].Count) { Record '16' 'non-paging submissions' $null ("{0} 'non-paging submission' W lines (recorded): {1}" -f $cnt['nonpg'].Count, (Short $cnt['nonpg'][0] 140)) }
    else { Record '16' 'non-paging submissions' $(if ($lg.Complete) { $true } else { $null }) "0 'non-paging submission' lines$inc" }
    Record '19' 'UPDATE_PAGE_TABLE.hAllocation form (level 0 lines)' $null ("in the logged level-0 'pg upd#' lines: ours {0}, foreign {1}, none {2} (only the first 32 updates are logged at I; totals in the 0xE01 / stop-device halloc_*)" -f $ours, $foreign, $none)
    if ($cnt['excl'].Count) { Record '-' 'exclusive-allocation conflicts' $null ("{0} 'exclusive allocation' E lines (expected only for -Flags exclusive runs)" -f $cnt['excl'].Count) }
  }
  $who = if ($Tag -eq 'main') { '17' } else { '12' }
  $vE = if ($e.Count) { $false } elseif ($lg.Complete) { $true } else { $null }
  Record $who "KMD 'E' lines [$Tag]" $vE $(if ($e.Count) { "$($e.Count) E lines ($($cnt['leaf'].Count) leaf-in-reservation), first: $(Short $e[0] 140)" } else { "0 E lines (no leaf-level write into the KMD leaf-table reservation, no other errors)$inc" })
}

# 驱动 StopDevice 打的计数行（ddi.c RkgDiagLogCounters，device.c:605）：一次 StopDevice = 一块，组内顺序 ddi → qai → qai unknown →
# paging op → paging → alloc；'paging counts' 只打非零项（ddi.c:1071-1083），'alloc counts' 11 项全打，全零打 " (none)"，续行标
# " (cont.)"。解析法：非 cont 的 'stop device: ddi counts:' 行开新块；取偏移之后**第一块**（被测驱动最先停；回退包若
# 再 restart 会打第二块），块数 > 1 写进注记；块内见过 'paging counts' 行（含 "(none)"）→ RkgPgcNames 的键缺省 0 参与比较；
# 'alloc counts' 的键缺失仍 n/a；块内有 log.c 的 'log bytes overwritten' 标记（或块头丢了）→ 该块退 INFO；cont 行合并。
# 判据：M12 = alloc created == destroyed == freed、opened == closed、leaf_alloc == leaf_free、kobj_map == kobj_unmap；
# M17 = resv_leaf_write == 0；M4 / M19 记录。$Label 区分实例（main / verifier / restarted instance）。
$PgcNames = @('immediate', 'records', 'executed', 'insufficient', 'pte_written', 'bad', 'reserved_hits', 'evict_notify', 'process_created',
  'process_destroyed', 'resv_ok', 'resv_fail', 'set_root', 'dc_clean', 'resv_rewrite', 'resv_unlink', 'resv_leaf_write', 'leaf_alloc',
  'leaf_free', 'leaf_fail', 'excl_mismatch', 'halloc_ours', 'halloc_foreign', 'halloc_null', 'as_flush', 'as_flush_fail', 'root_as_update',
  'proc_gone', 'kobj_map', 'kobj_unmap', 'kobj_fail')                        # = driver/ddi.c RkgPgcNames（:978-1010），顺序同 RKG_PGC_*
function Get-StopBlocks([string[]]$Lines) {
  $blocks = [Collections.Generic.List[object]]::new()
  $cur = $null
  foreach ($l in $Lines) {
    if ($l -match 'diag: stop device: ddi counts:') {
      $cur = [pscustomobject]@{ Kv = @{}; Paging = $false; Alloc = $false; Lossy = $false; Why = '' }
      $blocks.Add($cur)
      continue
    }
    if ($l -match 'log bytes overwritten') {
      if ($cur) { $cur.Lossy = $true; $cur.Why = 'log bytes overwritten inside the block' }
      continue
    }
    if ($l -notmatch $ReStopCounts) { continue }
    $grp = $Matches[1]; $body = $Matches[2]
    if (-not $cur) {
      $cur = [pscustomobject]@{ Kv = @{}; Paging = $false; Alloc = $false; Lossy = $true; Why = "block start ('ddi counts') missing" }
      $blocks.Add($cur)
    }
    if ($grp -eq 'paging counts') { $cur.Paging = $true } else { $cur.Alloc = $true }
    foreach ($m in [regex]::Matches($body, '\s([a-z_]+)=(-?\d+)')) { $cur.Kv[$m.Groups[1].Value] = [long]$m.Groups[2].Value }
  }
  return , $blocks
}
function Record-StopCounters([long]$Offset, [string]$Label) {
  $lg = Get-LogSince $Offset
  $blocks = Get-StopBlocks $lg.Lines
  if (-not $blocks.Count) { Record '12' "stop-device counters [$Label]" $null "no 'diag: stop device: … counts:' lines after offset $Offset (driver not stopped, or log rotated)"; return }
  $b = $blocks[0]
  $where = "first of $($blocks.Count) block(s) after offset $Offset$(if ($blocks.Count -gt 1) { ' (later blocks = drivers stopped afterwards, not judged)' })"
  $g = { param($k) if ($b.Kv.ContainsKey($k)) { $b.Kv[$k] } elseif ($b.Paging -and ($PgcNames -contains $k)) { 0L } else { $null } }
  $show = { param($k) $v = & $g $k; if ($null -eq $v) { 'n/a' } else { $v } }   # 只用于显示：缺键打 n/a（判定仍用 $g）
  $pairs = @(@('created', 'destroyed'), @('created', 'freed'), @('opened', 'closed'), @('leaf_alloc', 'leaf_free'), @('kobj_map', 'kobj_unmap'))
  $bad = @(); $txt = @(); $have = 0
  foreach ($p in $pairs) {
    $x = & $g $p[0]; $y = & $g $p[1]
    if ($null -eq $x -or $null -eq $y) { $txt += "$($p[0])/$($p[1]) n/a"; continue }
    $have++
    $txt += "$($p[0])=$x $($p[1])=$y"
    if ($x -ne $y) { $bad += "$($p[0]) $x != $($p[1]) $y" }
  }
  $v12 = if ($b.Lossy -or $have -eq 0) { $null } else { $bad.Count -eq 0 }
  $tail = "; rejected=$(& $show 'rejected') bad_handle=$(& $show 'bad_handle') null_submits=$(& $show 'null_submits'); paging line seen $($b.Paging), alloc line seen $($b.Alloc); $where$(if ($b.Lossy) { "; NOT JUDGED: $($b.Why)" })"
  Record '12' "stop-device counters [$Label]: allocation / leaf-table / kernel-object balance" $v12 (($txt -join ', ') + $(if ($bad.Count) { '; UNBALANCED: ' + ($bad -join '; ') } else { '' }) + $tail)
  $lw = & $g 'resv_leaf_write'
  $v17 = if ($b.Lossy -or $null -eq $lw) { $null } else { $lw -eq 0 }
  Record '17' "stop-device counter resv_leaf_write [$Label]" $v17 ("resv_leaf_write=$(if ($null -eq $lw) { 'n/a (no paging counts line)' } else { $lw }) (VidMm writing into the KMD leaf-table range must stay 0)$(if ($b.Lossy) { "; NOT JUDGED: $($b.Why)" })")
  Record '04' "stop-device counters [$Label]: leaf-table reservation" $null ("reserved_hits=$(& $show 'reserved_hits') resv_rewrite=$(& $show 'resv_rewrite') resv_unlink=$(& $show 'resv_unlink') resv_ok=$(& $show 'resv_ok') resv_fail=$(& $show 'resv_fail') leaf_fail=$(& $show 'leaf_fail')")
  Record '19' "stop-device counters [$Label]: UPDATE hAllocation (level 0)" $null ("halloc_ours=$(& $show 'halloc_ours') halloc_foreign=$(& $show 'halloc_foreign') halloc_null=$(& $show 'halloc_null') excl_mismatch=$(& $show 'excl_mismatch') proc_gone=$(& $show 'proc_gone')")
}

# Verifier 轮汇总"怎么判"抽成纯函数（输入 [verifier] 行集合与持久设置是否 None，方便离线重放与单元检查）。
# 口径：M12 的 FAIL 只来自 18 附录 A M12 的那几类——平衡行（脚本侧的 stop-device 计数、0xE01 差值都记在 M12 下）、
# Verifier 下的 'E' 行（KMD 'E' lines [verifier] 也记在 M12 下）、真正的 spawn/kill/reap 异常、子进程自己的 M12 拆除行、
# DDI 次数偏多；M17（叶级越界）同属'写坏别人内存'类，一并判。别的 M 的 FAIL 行与 '-' 整体行不在这里判（它们在自己的
# 行里判），注记里按 M 列出。
function Get-VerifierRoundVerdict($VRows, [bool]$SettingsNone) {
  $fails = @($VRows | Where-Object Result -eq 'FAIL')
  $judged = @($fails | Where-Object { $_.M -eq 'M12' -or $_.M -eq 'M17' })
  $other = @($fails | Where-Object { $_.M -ne 'M12' -and $_.M -ne 'M17' })
  $otherTxt = if ($other.Count) { (@($other | Group-Object M | Sort-Object Name) | ForEach-Object { "$($_.Name) ×$($_.Count)" }) -join ', ' } else { '' }
  return [pscustomobject]@{
    Ok          = ($judged.Count -eq 0) -and $SettingsNone
    JudgedFails = $judged.Count
    TotalFails  = $fails.Count
    TotalRows   = $VRows.Count
    OtherTxt    = $otherTxt
  }
}

# 8b 的驱动日志摘录与 Verifier 轮汇总行。步骤 9 之后调（回退的 StopDevice 已把日志写进文件：窗口到 verifier instance 的
# StopDevice 计数块为止）；没回退 / 回退没停驱动 → 摘录等驱动下一次落盘；8b 之后被中止时由 finally 补调。
# 汇总行按持久设置判：verifier /reset 之后 verifier /querysettings 的 Verified Drivers = None 且与 M12 相关的 [verifier] 行
# （M12/M17）无 FAIL → PASS（收窄：别的 M 的 FAIL 与 '-' 行只列注记）；不是 None 时注 NOT CLEARED，判 FAIL。
# 运行态（verifier /query 仍列 rk3588gpu.sys）另记一行 INFO——到下次重启前一直在，回退装上的驱动也在 Verifier 下加载
# （第二次上板 load: 3 / unload: 2）。
function Complete-VerifierRound {
  $vr = $script:VerifierRound
  if (-not $vr -or $vr.Done) { return }
  $vr.Done = $true
  Say ''; Say '=== 8b. kernel log [verifier] (read after step 9: the rollback StopDevice wrote the driver log)'
  if ($null -ne $vr.Off) { Record-LogExcerpt 'verifier' $vr.Off }
  else { Record '12' "KMD 'E' lines [verifier]" $null 'no kernel log offset: 8b stopped before the restart-device' }
  $vrows = @($script:Results | Where-Object { $_.Name -match '\[verifier\]' })
  $setOk = ($null -ne $vr.Set) -and $vr.Set.None
  $vd = Get-VerifierRoundVerdict $vrows $setOk
  Record '12' 'verifier round (active, restart-device, alloc main + procs, no E lines, reset: next boot None)' $vd.Ok ("$($vr.Active); restart-device exit $($vr.Rc); [verifier] M12/M17 rows failed $($vd.JudgedFails) (of $($vd.TotalRows) rows); other rows failed (judged in their own rows, not M12): $(if ($vd.OtherTxt) { $vd.OtherTxt } else { 'none' }); verifier /reset exit $($vr.V2); next boot (verifier /querysettings): Verified Drivers: $(if ($vr.Set) { $vr.Set.Text } else { '(not queried)' })$(if (-not $setOk) { ' -> NOT CLEARED' }); running kernel: see the next row")
  [void](Invoke-Native 'verifier.exe' @('/query') (Join-Path $baseDir 'verifier-9-after-rollback-query.txt') -Quiet)
  $script:VerifierRuntimeAtEnd = Get-VerifierRuntime $script:NativeOut
  Record '-' 'Verifier in the running kernel (verifier /query; cleared only by the next reboot)' $null $(if ($script:VerifierRuntimeAtEnd) { "$($script:VerifierRuntimeAtEnd) still listed after the reset (load/unload include the rollback driver, loaded under Verifier too); t4a-state 'verifier:' reads this and stays True until the next reboot; a run that must not be under Verifier (e.g. -Variant wddm -SkipVerifier) needs that reboot first" } else { 'rk3588gpu.sys not listed any more' })
}

# 步骤 0 的基线 0xE01 注记。基线读的是**正在跑的旧驱动**：工具的 ABI 与它不同包时驱动回 STATUS_REVISION_MISMATCH
#（kmtprobe 打 "envelope abi differs (tool and driver from different packages)"，通道 nt=0xC0000059）——跨包基线读不到是预期的，
# 说明白，不再照抄 "counters exit 1 RESULT FAIL" 这种像失败的字样。差值用的是步骤 1（装包后）与步骤 6 的快照，基线不参与。
# 其它失败（同包也读不了、设备不在、超时等）原样显示退出码与 RESULT 并标 unexpected。抽成纯函数便于离线重放。
function Get-BaselineCountersNote($K0, [string]$RunningVersion) {
  if ($K0.Code -eq 0 -and $K0.Result -eq 'PASS') { return 'counters exit 0 RESULT PASS' }
  $abi = @($K0.Lines | Where-Object { $_ -match 'envelope abi differs|nt=0xC0000059' })
  if ($abi.Count) {
    return ("0xE01 of the running driver {0}: not readable by this package's kmtprobe (envelope ABI differs: cross-package baseline, expected; deltas use step 1 after install, not affected)" -f $(if ($RunningVersion) { $RunningVersion } else { '(version unknown)' }))
  }
  $fl = @($K0.Lines | Where-Object { $_ -match ' FAIL ' } | Select-Object -First 1)
  return ("counters exit {0} RESULT {1} (unexpected: not the cross-package ABI case){2}" -f $K0.Code, $(if ($K0.Result) { $K0.Result } else { '(none)' }), $(if ($fl) { '; first FAIL: ' + (Short $fl[0] 120) } else { '' }))
}

# kmtprobe counters 输出 → { Op[n]; Ddi[NAME]; P[字段]（paging + paging_ext）; A[字段]（alloc_counts）; UnknownTotal; Unknown[] }
function Parse-Counters([string[]]$Lines) {
  $c = @{ Op = @{}; Ddi = @{}; P = @{}; A = @{}; UnknownTotal = 0; Unknown = @() }
  foreach ($l in $Lines) {
    if ($l -match '^\s+paging\.op\[(\d+)\]=(\d+)') { $c.Op[[int]$Matches[1]] = [long]$Matches[2] }
    elseif ($l -match '^\s+ddi\[\d+\]=(\d+) (\S+)') { $c.Ddi[$Matches[2]] = [long]$Matches[1] }
    elseif ($l -match '^T4A-08 INFO paging_ext (.*)$') { foreach ($kv in ($Matches[1] -split ' ')) { if ($kv -match '^(\w+)=(\d+)$') { $c.P[$Matches[1]] = [long]$Matches[2] } } }
    elseif ($l -match '^T4A-08 INFO alloc_counts (.*)$') { foreach ($kv in ($Matches[1] -split ' ')) { if ($kv -match '^(\w+)=(\d+)$') { $c.A[$Matches[1]] = [long]$Matches[2] } } }
    elseif ($l -match '^T4A-08 INFO paging (.*)$') { foreach ($kv in ($Matches[1] -split ' ')) { if ($kv -match '^(\w+)=(\d+)$') { $c.P[$Matches[1]] = [long]$Matches[2] } } }
    elseif ($l -match '^T4A-08 INFO unknown_qai total=(\d+)') { $c.UnknownTotal = [long]$Matches[1] }
    elseif ($l -match '^\s+unknown_qai type=(\d+) count=(\d+)') { $c.Unknown += "$($Matches[1])x$($Matches[2])" }
  }
  return $c
}
function DOp($A, $B, [int]$i) { $(if ($A.Op.ContainsKey($i)) { $A.Op[$i] } else { 0 }) - $(if ($B.Op.ContainsKey($i)) { $B.Op[$i] } else { 0 }) }
function DDdi($A, $B, [string]$n) { $(if ($A.Ddi.ContainsKey($n)) { $A.Ddi[$n] } else { 0 }) - $(if ($B.Ddi.ContainsKey($n)) { $B.Ddi[$n] } else { 0 }) }
function DP($A, $B, [string]$n) { $(if ($A.P.ContainsKey($n)) { $A.P[$n] } else { 0 }) - $(if ($B.P.ContainsKey($n)) { $B.P[$n] } else { 0 }) }
function DA($A, $B, [string]$n) { $(if ($A.A.ContainsKey($n)) { $A.A[$n] } else { 0 }) - $(if ($B.A.ContainsKey($n)) { $B.A[$n] } else { 0 }) }
# 等设备回到 OK（restart-device 之后；最多 $Sec 秒）
function Wait-DevOk([int]$Sec = 60) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  do { $st = Get-DevState; if ($st.Status -eq 'OK') { return $st }; Start-Sleep -Milliseconds 500 } while ($sw.Elapsed.TotalSeconds -lt $Sec)
  return (Get-DevState)
}

# 计划（-DryRun 打印；正式运行开头也打印一遍）
function Show-Plan {
  $kp = if ($KmtprobeExe) { $KmtprobeExe } else { '<kmtprobe>' }
  $ig = Join-Path $Package 'install-gpu.ps1'
  Say ''
  Say "  plan ($(if ($ResumeAfterVerifier) { 'resume: 8b + 9' } else { 'steps 0-9' }); variant $Variant; kmtprobe timeout $KmtTimeoutSec s):"
  if (-not $ResumeAfterVerifier) {
    Say "    0  baseline: device state / packages / 549 / verifier /query -> state-before.txt; $kp counters -All (of the RUNNING driver: a cross-package envelope-ABI mismatch is expected and only archived); kernel log offset; reg export $GdKeyReg (read-only); TdrDelay commands printed; rollback target"
    Say "    1  pwsh -NoProfile -File $ig -Variant $Variant -PackageDir $Package -GpuRoot $GpuRoot   (3010 = stop; FAIL = skip to 9)"
    Say "       then: device OK + class $($VariantInfo[$Variant].Class); $kp counters -All (reference); kernel log offset"
    foreach ($s in $AllocSets) { Say ("    {0}  {1} {2} -All   ({3})" -f $s.Step, $kp, ($s.Sub -join ' '), $s.What) }
    Say "    6  $kp counters -All   (deltas vs step 1: M12/M17 judged; M4/M13/M14/M15/M16/M19 recorded)"
    Say "    7b pnputil /restart-device $InstanceId; stop-device counters of the main instance; runs before 7: its StopDevice writes the driver's in-memory log to the file"
    Say "    7  kernel log since step 1 up to the main instance's stop-device counters: E/W lines, $(($LogKeys.Values | ForEach-Object { "'$_'" }) -join ', ') -> kernel-log-main.txt (M3/M4/M5/M16/M17/M19; walk vs log R1 a/c)"
    if ($SkipVerifier) { Say '    8  skipped (-SkipVerifier)' }
    else { Say '    8a verifier /standard /driver rk3588gpu.sys; verifier /bootmode oneboot; write verifier-8a.txt; PAUSE (reboot needs user approval: rock5t-boot.ps1 -Target windows)' }
  } else {
    Say '    8b verifier /query (rk3588gpu.sys listed) -> pnputil /restart-device -> steps 2 and 5 again [verifier] -> (finally) verifier /reset, then verifier /query (running kernel: still verifying until the next reboot) and verifier /querysettings (next boot: None)'
  }
  Say ("    9  rollback: {0}" -f $(if ($RollbackPackage) { "install-gpu.ps1 $(if ($RollbackToKmdf) { '' } else { '-Variant mcdm ' })-PackageDir $RollbackPackage" } elseif ($RollbackToKmdf) { "KMDF archive $KmdfArchive" } else { "the MCDM package running at step 0 ($PkgRoot\<version>)" }) + '; then the stop-device counter lines of the tested driver (M12/M17/M4/M19)' + $(if ($ResumeAfterVerifier) { '; then the 8b kernel log [verifier] (E lines, M12) and the verifier-round row (read after the rollback StopDevice wrote the log)' } else { '' }))
  Say "   10  summary table + RESULT -> $LogDir\t4b-mem-<time>.txt; exit code = failed steps"
}

Say ("run-stage2-t4b-mem {0}  host {1}  pid {2}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz'), [Environment]::MachineName, $PID)
Say ("options: Package {0}, Variant {1}, SkipVerifier {2}, ResumeAfterVerifier {3}, RollbackPackage '{4}', RollbackToKmdf {5}, GpuRoot {6}, LogWaitSec {7}, DryRun {8}" -f $Package, $Variant, [bool]$SkipVerifier, [bool]$ResumeAfterVerifier, $RollbackPackage, [bool]$RollbackToKmdf, $GpuRoot, $LogWaitSec, $DryRun)

# ---- 前置（PC 上误跑时在这里就停：不建目录、不写日志文件；-DryRun 只报告） ----
$pre = @()
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { $pre += 'not running as administrator (install-gpu / verifier / pnputil need it)' }
if (-not (Test-Path -LiteralPath (Join-Path $Package $VariantInfo[$Variant].Inf))) { $pre += "package has no $($VariantInfo[$Variant].Inf): $Package" }
$InstallGpu = Join-Path $Package 'install-gpu.ps1'
if (-not (Test-Path -LiteralPath $InstallGpu)) { $pre += "package has no install-gpu.ps1: $Package" }
$KmtprobeExe = $Kmtprobe
if (-not $KmtprobeExe) {
  foreach ($c in @((Join-Path $Package 'kmtprobe-arm64.exe'), (Join-Path $GpuRoot 'tools\kmtprobe.exe'), (Join-Path $Package 'kmtprobe.exe'))) {
    if (Test-Path -LiteralPath $c) { $KmtprobeExe = $c; break }
  }
}
if (-not $KmtprobeExe -or -not (Test-Path -LiteralPath $KmtprobeExe)) { $pre += "kmtprobe not found (looked for $Package\kmtprobe-arm64.exe and $GpuRoot\tools\kmtprobe.exe)"; $KmtprobeExe = '' }
if (-not (Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue)) { $pre += "device $InstanceId not present: this is the board guard (a PC must not go past here)" }
if ($ResumeAfterVerifier -and $SkipVerifier) { $pre += '-ResumeAfterVerifier and -SkipVerifier exclude each other' }
$resumeBase = $null
if ($ResumeAfterVerifier) {
  $cands = @(Get-ChildItem -LiteralPath $LogDir -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -match '^t4b-mem-\d{8}-\d{6}-base$' -and (Test-Path -LiteralPath (Join-Path $_.FullName $VerifierMark)) } | Sort-Object Name -Descending)
  if ($cands.Count) { $resumeBase = $cands[0].FullName } else { $pre += "-ResumeAfterVerifier: no t4b-mem-<time>-base with $VerifierMark under $LogDir (did step 8a run?)" }
}
if ($DryRun) {
  foreach ($p in $pre) { Say "precheck (dry run, not stopping): $p" }
  if (-not $pre) { Say 'precheck (dry run): ok' }
  Show-Plan
  Say ''
  Say 'RESULT: DRYRUN (nothing was run, nothing was written)'
  exit 0
}
if ($pre) {
  foreach ($p in $pre) { Say "PRECHECK FAILED: $p" }
  Say 'RESULT: FAIL (precheck)'
  exit 1
}

New-Item -ItemType Directory -Force $LogDir | Out-Null
$summaryPath = Join-Path $LogDir "t4b-mem-$stamp.txt"
[IO.File]::WriteAllLines($summaryPath, [string[]]$script:EarlyLines, $Utf8)
if ($ResumeAfterVerifier) { $baseDir = $resumeBase } else { $baseDir = Join-Path $LogDir "t4b-mem-$stamp-base"; New-Item -ItemType Directory -Force $baseDir | Out-Null }
Say "summary file: $summaryPath"
Say "baseline directory: $baseDir"
Say "precheck: ok (admin, package $Variant, install-gpu $InstallGpu, kmtprobe $KmtprobeExe, device present)"
# 续跑：回退目标从 8a 的标记里取（命令行给了 -RollbackPackage 则以命令行为准）
if ($ResumeAfterVerifier -and -not $RollbackPackage -and -not $RollbackToKmdf) {
  foreach ($l in (Get-Content -LiteralPath (Join-Path $baseDir $VerifierMark))) { if ($l -match '^rollback-package=(.*)$') { $RollbackPackage = $Matches[1].Trim() } }
}
Show-Plan

# 只读：GraphicsDrivers 键备份、TdrDelay 与 DisableAutoAcpiPostDeivce 开关的当前值（本脚本不写注册表）
$gdBackup = Join-Path $baseDir "graphicsdrivers-backup-$stamp.reg"
[void](Invoke-Native 'reg.exe' @('export', $GdKeyReg, $gdBackup, '/y'))
$gdItem = Get-Item -LiteralPath $GdKey -ErrorAction SilentlyContinue
$tdNow = if ($gdItem -and ($gdItem.GetValueNames() -contains 'TdrDelay')) { $gdItem.GetValue('TdrDelay') } else { $null }
$postNow = if ($gdItem -and ($gdItem.GetValueNames() -contains $PostSwitch)) { $gdItem.GetValue($PostSwitch) } else { $null }
Say ''
Say '  TdrDelay=10 for development (NEEDS USER APPROVAL; printed only, this script does not write the registry):'
Say "    reg add $GdKeyReg /v TdrDelay /t REG_DWORD /d 10 /f"
Say ("    restore afterwards: {0}" -f $(if ($null -ne $tdNow) { "reg add $GdKeyReg /v TdrDelay /t REG_DWORD /d $tdNow /f" } else { "reg delete $GdKeyReg /v TdrDelay /f" }))
Say "    (takes effect after a reboot; backup of the key: $gdBackup)"
Record '-' 'TdrDelay=10 (needs user approval)' $null ("current TdrDelay = $(if ($null -ne $tdNow) { $tdNow } else { 'not set (default 2 s)' }); not set by this script")
Record '-' "$PostSwitch (1 for the Display-class variant, read only)" $null ("current value: $(if ($null -ne $postNow) { $postNow } else { 'absent' }); $(if ($Variant -eq 'wddm') { 'install-gpu.ps1 sets it to 1 before installing the Display-class variant' } else { 'MCDM does not need it' })")
if (-not $SkipVerifier -and -not $ResumeAfterVerifier) { Say '  NOTE: step 8a ends with a reboot request (Verifier oneboot): the reboot needs user approval.' }

$installed = $false
$script:Paused = $null
$script:Halted = $null
$script:VerifierRound = $null                                    # 8b 记下的 Verifier 轮数据，步骤 9 之后由 Complete-VerifierRound 收尾
$script:VerifierRuntimeAtEnd = ''
$logOff = 0L
$stopLabel = 'tested instance'
try {
  if (-not $ResumeAfterVerifier) {
    # ---- 0. 基线 ----
    Say ''; Say '=== 0. baseline'
    $st0 = Save-State (Join-Path $baseDir 'state-before.txt')
    $k0 = Invoke-Kmtprobe @('counters') (Join-Path $baseDir 'kmtprobe-counters-0-before.txt')
    $lo0 = Get-LogOffset
    if (-not $RollbackPackage) {
      if ($RollbackToKmdf) { $RollbackPackage = $KmdfArchive }
      elseif ($st0.Version -and (Test-Path -LiteralPath (Join-Path (Join-Path $PkgRoot $st0.Version) 'mcdm\rk3588gpu-mcdm.inf'))) { $RollbackPackage = Join-Path $PkgRoot $st0.Version }
    }
    Record '-' 'baseline (state, 0xE01 of the running driver, kernel log, rollback target)' $null ("{0}; {1}; kernel log {2} lines / {3} B; rollback target '{4}'" -f (Format-DevState $st0), (Get-BaselineCountersNote $k0 $st0.Version), $lo0.Lines, $lo0.Bytes, $RollbackPackage)
    if ($script:VerifierRuntimeAtStart) {
      # 上一次 8b 的 verifier /reset 只清了持久设置，本次启动的内核仍在核 rk3588gpu.sys → 这次装的驱动也在 Verifier 下跑
      Record '-' 'Verifier still active in the running kernel (verifier /query)' $null "$($script:VerifierRuntimeAtStart): this run's driver loads under Verifier (special pool etc.); a verifier /reset clears it only after a reboot"
    }

    # ---- 1. 装包 ----
    Say ''; Say "=== 1. install ($Variant)"
    $instOk = Invoke-Tool $InstallGpu @('-Variant', $Variant, '-PackageDir', $Package, '-GpuRoot', $GpuRoot)
    Stop-IfRebootPending "install $Variant"
    $st1 = Get-DevState
    $installed = $instOk -and $st1.Present -and $st1.Status -eq 'OK' -and $st1.Class -eq $VariantInfo[$Variant].Class
    Record '-' "install $Variant variant (device OK, class $($VariantInfo[$Variant].Class))" $installed ("install-gpu exit $script:ToolExit; $(Format-DevState $st1)")
    if (-not $installed) {
      Say '    ! install failed: steps 2..8 are skipped (install-gpu rolls back to the KMDF archive by itself when the device is present); step 9 restores the rollback target'
    } else {
      $k1 = Invoke-Kmtprobe @('counters') (Join-Path $baseDir 'kmtprobe-counters-1-after-install.txt')
      $c1 = Parse-Counters $k1.Lines
      $logOff = (Get-LogOffset).Bytes
      Record '-' 'counters after install (reference for step 6)' ($k1.Code -eq 0 -and $k1.Result -eq 'PASS') ("exit $($k1.Code), RESULT $($k1.Result); kernel log offset $logOff B")

      # ---- 2～5. kmtprobe alloc 系列 ----
      foreach ($s in $AllocSets) {
        Say ''; Say ("=== {0}. kmtprobe {1} ({2})" -f $s.Step, ($s.Sub -join ' '), $s.What)
        $r = Invoke-Kmtprobe $s.Sub (Join-Path $baseDir "kmtprobe-alloc-$($s.Tag).txt")
        Record-Alloc "alloc $($s.Tag)" $r
      }

      # ---- 6. counters 差值 ----
      Say ''; Say '=== 6. kmtprobe counters (deltas vs step 1)'
      $k6 = Invoke-Kmtprobe @('counters') (Join-Path $baseDir 'kmtprobe-counters-6.txt')
      $c6 = Parse-Counters $k6.Lines
      Record '-' 'kmtprobe counters (must-ask QAI etc.)' ($k6.Code -eq 0 -and $k6.Result -eq 'PASS') ("exit $($k6.Code), RESULT $($k6.Result)")
      Record '13' 'other paging operations' $null ("d_op: map_aperture {0}, unmap_aperture {1}, init_context_resource {2}, update_context_allocation {3}, notify_residency {4}, signal_monitored_fence {5}, copy_pte {6}, fill {7}, transfer {8}; residency on {9} / off {10} / foreign {11} (recorded only)" -f (DOp $c6 $c1 5), (DOp $c6 $c1 6), (DOp $c6 $c1 10), (DOp $c6 $c1 13), (DOp $c6 $c1 15), (DOp $c6 $c1 16), (DOp $c6 $c1 14), (DOp $c6 $c1 9), (DOp $c6 $c1 8), (DA $c6 $c1 'resident_on'), (DA $c6 $c1 'resident_off'), (DA $c6 $c1 'residency_foreign'))
      Record '14' 'SetRootPageTable / GetRootPageTableSize' $null ("d_set_root {0}, ddi SETROOTPAGETABLE {1}, GETROOTPAGETABLESIZE {2} (NumEntries in 'pg set_root' log; 512 expected)" -f (DP $c6 $c1 'set_root'), (DDdi $c6 $c1 'SETROOTPAGETABLE'), (DDdi $c6 $c1 'GETROOTPAGETABLESIZE'))
      Record '15' 'unknown QAI types' $null ("unknown_qai total {0} -> {1} (d {2}); types {3}" -f $c1.UnknownTotal, $c6.UnknownTotal, ($c6.UnknownTotal - $c1.UnknownTotal), $(if ($c6.Unknown.Count) { $c6.Unknown -join ' ' } else { '-' }))
      Record '16' 'submissions since install (0xE01)' $null ("d null_submits {0} (null packets, expected), ddi SUBMITCOMMANDVIRTUAL {1}, BUILDPAGINGBUFFER {2}" -f (DA $c6 $c1 'null_submits'), (DDdi $c6 $c1 'SUBMITCOMMANDVIRTUAL'), (DDdi $c6 $c1 'BUILDPAGINGBUFFER'))
      # ABI 3：步骤 1 与 6 两次快照都是 kmtprobe counters 自己的进程（各占 32 张叶表、无分配），中间的进程都已退出 → 进程 / 叶表 /
      # 分配对象 / 内核对象的差值应各自平衡（c1 那个进程的毁与 c6 这个进程的建互相抵消）
      $p12 = @(@('process_created', 'process_destroyed', 'P'), @('leaf_alloc', 'leaf_free', 'P'), @('kobj_map', 'kobj_unmap', 'P'), @('created', 'destroyed', 'A'), @('created', 'freed', 'A'), @('opened', 'closed', 'A'))
      $t12 = @(); $b12 = @()
      foreach ($p in $p12) { $x = if ($p[2] -eq 'P') { DP $c6 $c1 $p[0] } else { DA $c6 $c1 $p[0] }; $y = if ($p[2] -eq 'P') { DP $c6 $c1 $p[1] } else { DA $c6 $c1 $p[1] }; $t12 += "d $($p[0]) $x / $($p[1]) $y"; if ($x -ne $y) { $b12 += "$($p[0]) != $($p[1])" } }
      $have12 = $c6.A.Count -gt 0
      Record '12' 'processes / leaf tables / allocation objects since install (0xE01)' $(if ($have12) { $b12.Count -eq 0 } else { $null }) (($t12 -join ', ') + $(if (-not $have12) { '; no alloc_counts line (ABI 2 kmtprobe/driver?)' } elseif ($b12.Count) { '; UNBALANCED: ' + ($b12 -join '; ') } else { '' }))
      Record '17' 'resv_leaf_write since install (0xE01)' $(if ($c6.P.ContainsKey('resv_leaf_write')) { (DP $c6 $c1 'resv_leaf_write') -eq 0 } else { $null }) ("d resv_leaf_write {0} (VidMm writing into the KMD leaf-table range must stay 0)" -f (DP $c6 $c1 'resv_leaf_write'))
      Record '04' 'leaf-table reservation since install (0xE01)' $null ("d reserved_hits {0}, resv_rewrite {1}, resv_unlink {2}, leaf_fail {3}" -f (DP $c6 $c1 'reserved_hits'), (DP $c6 $c1 'resv_rewrite'), (DP $c6 $c1 'resv_unlink'), (DP $c6 $c1 'leaf_fail'))
      Record '19' 'UPDATE hAllocation since install (0xE01, level 0)' $null ("d halloc_ours {0}, halloc_foreign {1}, halloc_null {2}, excl_mismatch {3}" -f (DP $c6 $c1 'halloc_ours'), (DP $c6 $c1 'halloc_foreign'), (DP $c6 $c1 'halloc_null'), (DP $c6 $c1 'excl_mismatch'))
      Record '-' 'paging totals since install' $null ("d update_page_table {0}, immediate {1}, records {2}, executed {3}, insufficient {4}, reserved_hits {5}, evict_notify {6}, process created/destroyed {7}/{8}, resv_ok/fail {9}/{10}" -f (DP $c6 $c1 'update_page_table'), (DP $c6 $c1 'immediate'), (DP $c6 $c1 'records'), (DP $c6 $c1 'executed'), (DP $c6 $c1 'insufficient'), (DP $c6 $c1 'reserved_hits'), (DP $c6 $c1 'evict_notify'), (DP $c6 $c1 'process_created'), (DP $c6 $c1 'process_destroyed'), (DP $c6 $c1 'resv_ok'), (DP $c6 $c1 'resv_fail'))

      # ---- 7b. 重启设备一次，取主实例（步骤 2～5）的 StopDevice 计数（缺省流程 8a 之后的重启走 D3 关机，不打计数行） ----
      # 7b 挪到 7 之前——驱动日志文件只在 GpuLogPersist 时追加，kmtprobe 走到的 DDI 都不落盘；这次重启的 StopDevice 把内存环
      # 写进文件，步骤 7 之后再读（第二次上板先读后重启：main 摘录 66 行，实有 160 行）
      Say ''; Say '=== 7b. restart-device: stop-device counters of the main instance; its StopDevice also writes the driver log for step 7'
      $preOff = (Get-LogOffset).Bytes
      $rcm = Invoke-Native 'pnputil.exe' @('/restart-device', $InstanceId)
      $stR = Wait-DevOk 60
      Record '-' 'restart-device after step 6' ($rcm -eq 0 -and $stR.Status -eq 'OK') ("pnputil exit $rcm (3010 = reboot needed, the driver did not stop); $(Format-DevState $stR)")
      Record-StopCounters $preOff 'main instance'
      $offRestarted = (Get-LogOffset).Bytes                     # 步骤 9 的 stop-device 计数从这次重启之后往后找

      # ---- 7. 驱动日志摘录（步骤 1 之后到主实例的 StopDevice 计数块；7b 没停掉驱动时等驱动下一次落盘，最多 -LogWaitSec） ----
      Say ''; Say '=== 7. kernel log since step 1 (read after 7b: up to the main instance''s stop-device counters)'
      Record-LogExcerpt 'main' $logOff @(Get-ChildItem -LiteralPath $baseDir -Filter 'kmtprobe-alloc-*.txt' | Where-Object { $_.Name -notmatch 'verifier' } | ForEach-Object { $_.FullName })
      $logOff = $offRestarted
      $stopLabel = 'restarted instance'

      # ---- 8a. Verifier 前半 ----
      if ($SkipVerifier) {
        Record '12' 'verifier round' $null 'skipped (-SkipVerifier)'
      } else {
        Say ''; Say '=== 8a. Verifier (part 1 of 2, oneboot)'
        $v1 = Invoke-Native 'verifier.exe' @('/standard', '/driver', 'rk3588gpu.sys') (Join-Path $baseDir 'verifier-8a-standard.txt')
        $vb = Invoke-Native 'verifier.exe' @('/bootmode', 'oneboot') (Join-Path $baseDir 'verifier-8a-bootmode.txt')
        $oneboot = [bool](@($script:NativeOut | Where-Object { $_ -match '^\s*Oneboot\s*$' }).Count)
        $resumeCmd = "pwsh -NoProfile -File $PSCommandPath -Package $Package -Variant $Variant -ResumeAfterVerifier" +
          $(if ($PSBoundParameters.ContainsKey('GpuRoot')) { " -GpuRoot $GpuRoot" } else { '' }) +
          $(if ($PSBoundParameters.ContainsKey('Kmtprobe')) { " -Kmtprobe $Kmtprobe" } else { '' }) +
          $(if ($PSBoundParameters.ContainsKey('LogDir')) { " -LogDir $LogDir" } else { '' }) +
          $(if ($RollbackToKmdf) { ' -RollbackToKmdf' } else { '' })
        [IO.File]::WriteAllLines((Join-Path $baseDir $VerifierMark), [string[]]@(
          "T4b-mem step 8a done $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz')",
          "verifier /standard /driver rk3588gpu.sys exit $v1, verifier /bootmode oneboot exit $vb (2 = reboot required); boot mode Oneboot: $oneboot",
          "package=$Package", "variant=$Variant", "rollback-package=$RollbackPackage", "summary-part1=$summaryPath",
          "resume after the reboot: $resumeCmd"), $Utf8)
        Record '12' 'verifier /standard /driver rk3588gpu.sys + /bootmode oneboot (part 1 of 2)' $null ("exit $v1/$vb (2 = reboot required, expected); Oneboot: $(if ($oneboot) { 'yes' } else { 'NOT CONFIRMED, see verifier-8a-bootmode.txt' }); reboot once (needs user approval): C:\rock5t\tools\rock5t-boot.ps1 -Target windows, then -ResumeAfterVerifier")
        Say ''
        Say '  step 8a done: Verifier is set for rk3588gpu.sys for the next boot only (oneboot). Next (after user approval):'
        Say '    C:\rock5t\tools\rock5t-boot.ps1 -Target windows      (a plain restart boots Armbian)'
        Say "    $resumeCmd"
        $script:Paused = 'step 8a done: reboot, then rerun with -ResumeAfterVerifier (steps 8b and 9)'
      }
    }
  } else {
    # ---- 8b. Verifier 后半（续跑） ----
    Say ''; Say '=== 8b. Verifier (part 2 of 2)'
    $installed = $true
    $qc = Invoke-Native 'verifier.exe' @('/query') (Join-Path $baseDir 'verifier-8b-query.txt')
    $active = @($script:NativeOut | Where-Object { $_ -match 'MODULE:\s*rk3588gpu\.sys\b' })
    if (-not $active.Count) {
      [void](Invoke-Native 'verifier.exe' @('/querysettings') (Join-Path $baseDir 'verifier-8b-querysettings.txt'))
      Record '12' 'verifier active after the reboot' $false ("verifier /query exit $qc does not list MODULE: rk3588gpu.sys; not rebooted yet? reboot and resume again; rebooted already? oneboot was used by that boot: rerun part 1. Stopped here (step 9 not run)")
      $script:Halted = 'Verifier is not active for rk3588gpu.sys'
    } else {
      Say "    verifier active: $($active[0].Trim())"
      $v2 = $null; $rc = $null; $vOff = $null
      try {
        $rc = Invoke-Native 'pnputil.exe' @('/restart-device', $InstanceId)
        Start-Sleep -Seconds 3
        $vOff = (Get-LogOffset).Bytes
        $logOff = $vOff                                          # 步骤 9 的 stop-device 计数从这里往后找
        $stopLabel = 'verifier instance'
        foreach ($s in @($AllocSets | Where-Object { $_.Tag -in 'main', 'procs' })) {
          Say ''; Say ("=== 8b. kmtprobe {0} [verifier]" -f ($s.Sub -join ' '))
          $r = Invoke-Kmtprobe $s.Sub (Join-Path $baseDir "kmtprobe-alloc-$($s.Tag)-verifier.txt")
          Record-Alloc "alloc $($s.Tag) [verifier]" $r
        }
      } finally {
        $v2 = Invoke-Native 'verifier.exe' @('/reset') (Join-Path $baseDir 'verifier-8b-reset.txt')
        # /reset 只改持久设置（下次启动起生效）；运行态到下次重启前不变。两种都打出来、存档
        Say '    after verifier /reset: running kernel (verifier /query):'
        [void](Invoke-Native 'verifier.exe' @('/query') (Join-Path $baseDir 'verifier-8b-after-reset-query.txt'))
        $vRun = Get-VerifierRuntime $script:NativeOut
        Say '    after verifier /reset: next boot (verifier /querysettings):'
        [void](Invoke-Native 'verifier.exe' @('/querysettings') (Join-Path $baseDir 'verifier-8b-after-reset-querysettings.txt'))
        $vSet = Get-VerifierSettings $script:NativeOut
        Say ("    verifier after /reset: next boot (verifier /querysettings) Verified Drivers: {0}; running kernel (verifier /query): {1}" -f $vSet.Text, $(if ($vRun) { "$vRun — still verified until the next reboot (the step 9 rollback driver loads under Verifier too)" } else { 'rk3588gpu.sys not listed' }))
        $script:VerifierRound = [pscustomobject]@{ Active = $active[0].Trim(); Rc = $rc; V2 = $v2; Off = $vOff; Set = $vSet; Run = $vRun; Done = $false }
        try { Rename-Item -LiteralPath (Join-Path $baseDir $VerifierMark) ($VerifierMark -replace '\.txt$', '.done.txt') -Force } catch { Say "    ! could not rename $VerifierMark`: $($_.Exception.Message)" }
      }
      Say '    kernel log [verifier] and the verifier-round row follow step 9 (the rollback StopDevice writes the driver log file)'
    }
  }

  # ---- 9. 回退 ----
  if (-not $script:Paused -and -not $script:Halted) {
    Say ''; Say '=== 9. rollback'
    if (-not $RollbackPackage) {
      Record '-' 'rollback' $null 'no rollback target (the device did not run an MCDM package from C:\rock5t\drivers\rk3588gpu\<version> at step 0, and no -RollbackPackage / -RollbackToKmdf): left as is'
    } elseif (([IO.Path]::GetFullPath($RollbackPackage) -eq [IO.Path]::GetFullPath($Package)) -and $Variant -eq 'mcdm' -and -not $RollbackToKmdf) {
      Record '-' 'rollback' $null "rollback target is the tested package and variant ($RollbackPackage, mcdm): nothing to do"
    } else {
      $isKmdf = (Test-Path -LiteralPath (Join-Path $RollbackPackage 'rk3588gpu.inf')) -and -not (Test-Path -LiteralPath (Join-Path $RollbackPackage 'mcdm\rk3588gpu-mcdm.inf'))
      $rbArgs = @(if ($isKmdf) { @('-PackageDir', $RollbackPackage, '-GpuRoot', $GpuRoot) } else { @('-Variant', 'mcdm', '-PackageDir', $RollbackPackage, '-GpuRoot', $GpuRoot) })   # lint：if 赋值产出数组套 @()（两个分支都是非空多元素，语义不变）
      $rb = Invoke-Tool $InstallGpu $rbArgs
      Stop-IfRebootPending 'rollback install'
      $st9 = Get-DevState
      Record '-' "rollback to $(if ($isKmdf) { 'KMDF archive' } else { 'MCDM' }) $RollbackPackage" ($rb -and $st9.Status -eq 'OK') ("install-gpu exit $script:ToolExit; $(Format-DevState $st9)$(if ($script:VerifierRound -and $script:VerifierRound.Run) { '; loaded under the runtime Verifier, which stays until the next reboot' })")
      if ($installed) { Record-StopCounters $logOff $stopLabel }    # 被测驱动这时已被停掉：读它 StopDevice 的计数行（R8 按块）
    }
  }
  # ---- 8b 的驱动日志摘录 + Verifier 轮汇总（放在回退之后，回退的 StopDevice 已把日志写进文件） ----
  Complete-VerifierRound
} catch {
  if ($script:StopReason) {
    Say ("STOPPED at step {0}: {1}" -f $script:StepNo, $script:StopReason)
  } else {
    Say ("ABORTED at step {0}: {1}" -f $script:StepNo, $_.Exception.Message)
    Record '-' 'script aborted' $false (($_.ScriptStackTrace -split '\r?\n') -join ' <- ')
  }
} finally {
  # 8b 之后被 STOPPED / ABORTED（如回退 3010）：8b 的摘录与 Verifier 轮汇总在这里补（摘录等驱动落盘，最多 -LogWaitSec）
  if ($script:VerifierRound -and -not $script:VerifierRound.Done) {
    try { Complete-VerifierRound } catch { Say "    ! 8b kernel log / verifier round not completed: $($_.Exception.Message)" }
  }
  # ---- 10. 汇总（本脚本不写注册表，没有要恢复的值） ----
  Record '-' 'summary' $null ("files in $baseDir")
  Show-Table
  Say ''
  $verdict = if ($script:Fails -gt 0) { 'FAIL' } elseif ($script:StopReason) { 'STOPPED' } elseif ($script:Paused) { 'PAUSED' } else { 'PASS' }
  Say ("RESULT: {0} ({1} failed step(s))" -f $verdict, $script:Fails)
  if ($script:StopReason) { Say "  stopped: $($script:StopReason)" }
  if ($script:Paused) { Say "  paused: $($script:Paused) (8a is not counted as a failure)" }
  if ($script:Halted) { Say "  halted: $($script:Halted)" }
  if ($script:VerifierRound) {
    $vrS = $script:VerifierRound.Set
    Say ("  verifier: next boot (verifier /querysettings) Verified Drivers: {0}; running kernel (verifier /query): {1}" -f $(if ($vrS) { $vrS.Text } else { '(not queried)' }), $(if ($script:VerifierRuntimeAtEnd) { "$($script:VerifierRuntimeAtEnd) — cleared only by the next reboot (t4a-state 'verifier:' shows True until then)" } else { 'rk3588gpu.sys not listed' }))
  }
  Say "summary: $summaryPath"
  exit $script:Fails
}
