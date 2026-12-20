# lc-agent-run.ps1：看屏台常驻代理的启动与投递（板上跑）。判据执行器（crit-board.sh 的 s1）与判据运行器
#   （board-exec.ps1 的 Session = 'console' 步骤）都用它：先找代理，代理不在时才退回计划任务。代理由
#   lc-agent.ps1 提供，本脚本提供四个动作，每件一次调用：
#   -Action status   输出一行 LC-AGENT status age=<秒> hash=<哈希|none> pid=<进程号> session=<会话号> phase=<phase>
#   -Action ensure   代理在跑、进程存活且跑的是 <Root>\lc-agent.ps1 时输出 LC-AGENT alive <同上>；否则先放 stop
#                    并唤醒旧代理退出，再注册并启动计划任务（交互登录的用户、最高权限、12 小时时限），最多等
#                    -WaitSec 秒看它报活；起不来时输出一行 LC-AGENT down <原因>。
#   -Action run -Name <名> -Script <板上脚本路径> -Out <板上输出路径> [-TimeoutSec 120] [-StepTimeoutSec 0] [-Wrap]
#                    向代理投递单步请求并经操作系统事件通知（命名 EventWaitHandle，降级 FileSystemWatcher）等待完成，
#                    等待期间同时监控代理进程存活性（代理异常退出时 0.25 s 内返回 LC-RUN down，不挂死）：
#                    输出一行 LC-RUN ok ms=<毫秒> done=<DONE 行> 或 LC-RUN timeout <秒>s 或 LC-RUN down <原因>。
#                    -Wrap 时投递结构化 exec 请求（.req.json，带唯一 reqId 与独立完成事件）：由代理进程直接用
#                    System.Diagnostics.Process 启动目标脚本（去掉外层 Wrap pwsh 嵌套），按 -StepTimeoutSec
#                    （缺省 TimeoutSec - 30）执行超时并 Process.Kill($true) 杀整棵进程树、直写 <Out>（含 BG-START /
#                    BG-END 或 BG-TIMEOUT），本脚本绝不覆盖 <Out>。不加 -Wrap 时走 *.ps1 路径供 crit-board.sh s1 使用：
#                    <Out> 由步骤脚本自己写，投递前删旧文件，代理截获非空白时追加在后、空白时不动 <Out>。
#   -Action batch (-SpecHex <UTF8十六进制JSON> | -SpecFile <板上JSON路径>) [-TimeoutSec 180]
#                    一次往返投递整批会话 1 步骤（.req.json kind=batch，唯一 reqId 与独立完成事件）：代理顺序按步
#                    记录内核/UMD 日志偏移、直接起子进程运行并收齐每步输出与日志增量；本脚本以单行
#                    LC-BATCH-GZ <Base64> 回传压缩结果，末行 LC-BATCH ok ms=<毫秒> done=<DONE 行>（失败或代理退出时
#                    LC-BATCH down <原因> / LC-BATCH timeout <秒>s）。
# 退出码：0 成功；1 代理不在、崩溃或投递没跑完；2 参数不对。
# 只用英文输出：这些行经 ssh 传回电脑，中文会成乱码。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HLP-SCRPT
param(
  [ValidateSet('status', 'ensure', 'run', 'batch')] [string]$Action = 'status',
  [string]$Root = 'C:\rock5t\tmp\lc',
  [string]$Pwsh7 = 'C:\Program Files\PowerShell\7\pwsh.exe',
  [string]$TaskName = 'rock5t-lc-agent',
  [string]$Name = '',
  [string]$Script = '',
  [string]$Out = '',
  [int]$TimeoutSec = 120,
  [int]$StepTimeoutSec = 0,
  [int]$WaitSec = 20,
  [switch]$Wrap,
  [string]$SpecFile = '',
  [string]$SpecHex = ''
)
$ErrorActionPreference = 'Continue'
$agent = Join-Path $Root 'lc-agent.ps1'
$alive = Join-Path $Root 'alive.txt'
$stopFile = Join-Path $Root 'stop'
$inDir = Join-Path $Root 'in'
$outDir = Join-Path $Root 'out'

function Get-LcKey([string]$Text) {
  [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($Text))).Substring(0, 16).ToLowerInvariant()
}
$rootKey = Get-LcKey ([IO.Path]::GetFullPath($Root).TrimEnd('\', '/').ToLowerInvariant())

function New-LcNamedEvent([string]$BaseName, [string]$Mode = 'ManualReset') {
  $rm = [System.Threading.EventResetMode]$Mode
  foreach ($pref in 'Global\', 'Local\') {
    $evName = $pref + $BaseName
    try {
      $ev = [System.Threading.EventWaitHandle]::new($false, $rm, $evName)
      return [pscustomobject]@{ Handle = $ev; Name = $evName; Scope = $pref.TrimEnd('\') }
    } catch { }
  }
  $null
}

function Set-LcNamedEvent([string]$FullName = '', [string]$BaseName = '') {
  $cands = [Collections.Generic.List[string]]::new()
  if ($FullName) { $cands.Add($FullName) }
  if ($BaseName) {
    foreach ($pref in 'Global\', 'Local\') {
      $nm = $pref + $BaseName
      if (-not $cands.Contains($nm)) { $cands.Add($nm) }
    }
  }
  foreach ($nm in $cands) {
    $h = $null
    $opened = $false
    try { $opened = [System.Threading.EventWaitHandle]::TryOpenExisting($nm, [ref]$h) } catch { $opened = $false }
    if ($opened -and $null -ne $h) {
      try { [void]$h.Set() } catch { } finally { $h.Dispose() }
      return $true
    }
  }
  $false
}

function ConvertTo-LcGzBase64([byte[]]$Bytes) {
  $ms = [IO.MemoryStream]::new()
  try {
    $gz = [IO.Compression.GZipStream]::new($ms, [IO.Compression.CompressionLevel]::Fastest, $true)
    try { $gz.Write($Bytes, 0, $Bytes.Length) } finally { $gz.Dispose() }
    [Convert]::ToBase64String($ms.ToArray())
  } finally { $ms.Dispose() }
}

function ConvertFrom-LcHex([string]$Hex) {
  try { [Text.Encoding]::UTF8.GetString([Convert]::FromHexString($Hex.Trim())) } catch { $null }
}

function New-LcReqStem([string]$Label) {
  $safe = ($Label -replace '[^A-Za-z0-9._-]', '_')
  if (-not $safe) { $safe = 'req' }
  if ($safe.Length -gt 48) { $safe = $safe.Substring(0, 48) }
  '{0}-{1}-{2}-{3}' -f (Get-Date -Format 'yyyyMMddHHmmssfff'), $PID, ([Guid]::NewGuid().ToString('N').Substring(0, 8)), $safe
}

function Get-AgentFileHash {
  if (-not (Test-Path -LiteralPath $agent)) { return '' }
  try { return (Get-FileHash -LiteralPath $agent -Algorithm SHA256).Hash.ToUpperInvariant() } catch { return '' }
}
# 读 alive.txt：年龄、脚本哈希、进程号、会话号、phase。没有它时年龄写 9999。
function Get-AgentState {
  $s = [ordered]@{ age = 9999; hash = ''; pid = '0'; session = '0'; phase = 'none' }
  if (-not (Test-Path -LiteralPath $alive)) { return $s }
  try { $s.age = [int]((Get-Date) - (Get-Item -LiteralPath $alive).LastWriteTime).TotalSeconds } catch { return $s }
  try {
    $t = Get-Content -Raw -LiteralPath $alive
    $h = [regex]::Match($t, 'agent=([0-9A-Fa-f]+)').Groups[1].Value
    if ($h) { $s.hash = $h.ToUpperInvariant() }
    $p = [regex]::Match($t, 'pid (\d+)').Groups[1].Value
    if ($p) { $s.pid = $p }
    $q = [regex]::Match($t, 'session (\d+)').Groups[1].Value
    if ($q) { $s.session = $q }
    $ph = [regex]::Match($t, 'phase (\w+)').Groups[1].Value
    if ($ph) { $s.phase = $ph }
  } catch { }
  return $s
}
function Format-AgentState {
  param($s)
  'age=' + $s.age + ' hash=' + $(if ($s.hash) { $s.hash } else { 'none' }) + ' pid=' + $s.pid +
    ' session=' + $s.session + ' phase=' + $s.phase
}
function Test-AgentProcess {
  param([string]$ProcessId)
  if (-not $ProcessId -or $ProcessId -eq '0') { return $false }
  return [bool](Get-Process -Id ([int]$ProcessId) -ErrorAction SilentlyContinue)
}
# alive.txt 超过 5 秒没更新、phase 为 stop、或记录的进程号已退出均视为代理不在。
function Test-AgentAlive {
  param($s, [string]$Want)
  if (-not ($s.age -le 5 -and $s.hash -and $Want -and ($s.hash -eq $Want))) { return $false }
  if ($s.phase -eq 'stop') { return $false }
  if ($s.pid -and $s.pid -ne '0' -and -not (Test-AgentProcess $s.pid)) { return $false }
  return $true
}
# 起不来时的原因：任务状态、LastTaskResult 与 alive.txt 的读数写在同一行里
function Get-AgentDownReason {
  param([string]$Why, [int]$Waited)
  $task = Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue
  $info = $null
  try { $info = Get-ScheduledTaskInfo -TaskName $TaskName -ErrorAction SilentlyContinue } catch { }
  $last = if ($info) { '0x' + ('{0:x}' -f $info.LastTaskResult) } else { 'unknown' }
  $state = if ($task) { "$($task.State)" } else { 'missing' }
  $s = Get-AgentState
  $Why + ' (task ' + $state + ', last result ' + $last + ', waited ' + $Waited + ' s, ' + (Format-AgentState $s) + ')'
}

# 事件驱动等待请求完成（先查 .done 防丢信号，再等命名 EventWaitHandle 或 FileSystemWatcher，每次短醒核代理进程存活）。
function Wait-LcRequest {
  param(
    [string]$DonePath,
    [string]$ReqPath,
    [string]$Label,
    [int]$AgentPid,
    [int]$LimitSec,
    $DoneEvObj
  )
  $t0 = Get-Date
  $end = $t0.AddSeconds([Math]::Max(1, $LimitSec))
  $curPid = $AgentPid
  $agentProc = if ($curPid -gt 0) { try { [Diagnostics.Process]::GetProcessById($curPid) } catch { $null } } else { $null }
  $fsw = $null
  if ($null -eq $DoneEvObj) {
    try {
      $fsw = [IO.FileSystemWatcher]::new((Split-Path $DonePath -Parent), (Split-Path $DonePath -Leaf))
      $fsw.NotifyFilter = [IO.NotifyFilters]::FileName -bor [IO.NotifyFilters]::CreationTime -bor [IO.NotifyFilters]::LastWrite
    } catch { $fsw = $null }
  }
  try {
    while ($true) {
      if (Test-Path -LiteralPath $DonePath -PathType Leaf) {
        $ms = [int]((Get-Date) - $t0).TotalMilliseconds
        $line = @(Get-Content -LiteralPath $DonePath -ErrorAction SilentlyContinue | Select-Object -First 1) -join ' '
        return [pscustomobject]@{ Status = 'ok'; Ms = $ms; Done = $line; Reason = '' }
      }
      $agentDead = $false
      if ($null -ne $agentProc) {
        try { $agentDead = [bool]$agentProc.HasExited } catch { $agentDead = -not (Test-AgentProcess "$curPid") }
      } elseif ($curPid -gt 0) {
        $agentDead = -not (Test-AgentProcess "$curPid")
      }
      if ($agentDead) {
        # 代理可能刚写完 .done 随后收到 stop 退出：再查一次 .done 免误判。
        Start-Sleep -Milliseconds 30
        if (Test-Path -LiteralPath $DonePath -PathType Leaf) {
          $ms = [int]((Get-Date) - $t0).TotalMilliseconds
          $line = @(Get-Content -LiteralPath $DonePath -ErrorAction SilentlyContinue | Select-Object -First 1) -join ' '
          return [pscustomobject]@{ Status = 'ok'; Ms = $ms; Done = $line; Reason = '' }
        }
        $stNow = Get-AgentState
        if ($stNow.pid -and $stNow.pid -ne '0' -and [int]$stNow.pid -ne $curPid -and (Test-AgentProcess $stNow.pid) -and (Test-Path -LiteralPath $ReqPath -PathType Leaf)) {
          try { if ($null -ne $agentProc) { $agentProc.Dispose() } } catch { }
          $curPid = [int]$stNow.pid
          $agentProc = try { [Diagnostics.Process]::GetProcessById($curPid) } catch { $null }
          [void](Set-LcNamedEvent -BaseName ('rock5t-lc-in-' + $rootKey))
          continue
        }
        Remove-Item -LiteralPath $ReqPath -Force -ErrorAction SilentlyContinue
        $ms = [int]((Get-Date) - $t0).TotalMilliseconds
        return [pscustomobject]@{ Status = 'down'; Ms = $ms; Done = ''; Reason = "agent process $curPid exited unexpectedly while handling $Label (waited ${ms} ms)" }
      }
      $remMs = [int]($end - (Get-Date)).TotalMilliseconds
      if ($remMs -le 0) { break }
      $sliceMs = [Math]::Min($remMs, 250)
      if ($null -ne $DoneEvObj) {
        $signaled = $DoneEvObj.Handle.WaitOne($sliceMs)
        if ($signaled) { [void]$DoneEvObj.Handle.Reset() }
      } elseif ($null -ne $fsw) {
        $null = $fsw.WaitForChanged([IO.WatcherChangeTypes]::All, $sliceMs)
      } else {
        Start-Sleep -Milliseconds ([Math]::Min($sliceMs, 100))
      }
    }
    if (Test-Path -LiteralPath $DonePath -PathType Leaf) {
      $ms = [int]((Get-Date) - $t0).TotalMilliseconds
      $line = @(Get-Content -LiteralPath $DonePath -ErrorAction SilentlyContinue | Select-Object -First 1) -join ' '
      return [pscustomobject]@{ Status = 'ok'; Ms = $ms; Done = $line; Reason = '' }
    }
    $ms = [int]((Get-Date) - $t0).TotalMilliseconds
    return [pscustomobject]@{ Status = 'timeout'; Ms = $ms; Done = ''; Reason = '' }
  } finally {
    if ($null -ne $agentProc) { try { $agentProc.Dispose() } catch { } }
    if ($null -ne $fsw) { try { $fsw.Dispose() } catch { } }
  }
}

if ($Action -eq 'status') {
  'LC-AGENT status ' + (Format-AgentState (Get-AgentState))
  exit 0
}

if ($Action -eq 'ensure') {
  $want = Get-AgentFileHash
  if (-not $want) { 'LC-AGENT down the uploaded lc-agent.ps1 is not on the board (' + $agent + ')'; exit 1 }
  $s = Get-AgentState
  if (Test-AgentAlive $s $want) { 'LC-AGENT alive ' + (Format-AgentState $s); exit 0 }
  if ($s.age -le 5 -and (Test-AgentProcess $s.pid)) {
    # 板上跑的是另一份脚本（刚上传过新版）：放 stop 并触发输入事件让它立即退出，等进程结束再起新的
    try { New-Item -ItemType File -Force -Path $stopFile | Out-Null } catch { }
    [void](Set-LcNamedEvent -BaseName ('rock5t-lc-in-' + $rootKey))
    $end = (Get-Date).AddSeconds(10)
    while ((Get-Date) -lt $end -and (Test-AgentProcess $s.pid)) { Start-Sleep -Milliseconds 150 }
    if (Test-AgentProcess $s.pid) { try { Stop-Process -Id ([int]$s.pid) -Force } catch { } }
  }
  if (-not (Test-Path -LiteralPath $Pwsh7)) { 'LC-AGENT down pwsh 7 is not on the board (' + $Pwsh7 + ')'; exit 1 }
  $user = ''
  try { $user = (Get-CimInstance -ClassName Win32_ComputerSystem -OperationTimeoutSec 10).UserName } catch { }
  if (-not $user) { 'LC-AGENT down no user is logged on at the console'; exit 1 }
  Remove-Item -LiteralPath $stopFile -Force -ErrorAction SilentlyContinue
  Stop-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue
  Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false -ErrorAction SilentlyContinue
  $a = New-ScheduledTaskAction -Execute $Pwsh7 -Argument ('-NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File ' + $agent)
  $p = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest
  $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Hours 12)
  try { Register-ScheduledTask -TaskName $TaskName -Action $a -Principal $p -Settings $settings -Force | Out-Null } catch {
    'LC-AGENT down the task could not be registered: ' + ($_.Exception.Message -replace '\s+', ' '); exit 1
  }
  Start-ScheduledTask -TaskName $TaskName
  $end = (Get-Date).AddSeconds($WaitSec)
  while ((Get-Date) -lt $end) {
    Start-Sleep -Milliseconds 300
    $s = Get-AgentState
    if (Test-AgentAlive $s $want) { 'LC-AGENT alive ' + (Format-AgentState $s); exit 0 }
  }
  'LC-AGENT down ' + (Get-AgentDownReason 'no alive.txt update in time' $WaitSec)
  exit 1
}

if ($Action -eq 'batch') {
  $rawJson = ''
  if ($SpecHex) {
    $rawJson = ConvertFrom-LcHex $SpecHex
    if (-not $rawJson) { 'LC-BATCH bad-args -SpecHex cannot be decoded'; exit 2 }
  } elseif ($SpecFile) {
    if (-not (Test-Path -LiteralPath $SpecFile -PathType Leaf)) { 'LC-BATCH bad-args the batch spec file is not on the board: ' + $SpecFile; exit 2 }
    try { $rawJson = [IO.File]::ReadAllText($SpecFile, [Text.UTF8Encoding]::new($false)) } catch { 'LC-BATCH bad-args cannot read -SpecFile: ' + ($_.Exception.Message -replace '\s+', ' '); exit 2 }
  } else {
    'LC-BATCH bad-args -SpecHex or -SpecFile is required'; exit 2
  }
  $specObj = $null
  try { $specObj = $rawJson | ConvertFrom-Json -AsHashtable -ErrorAction Stop } catch { 'LC-BATCH bad-args invalid batch spec JSON: ' + ($_.Exception.Message -replace '\s+', ' '); exit 2 }
  if ($specObj -isnot [hashtable] -or -not $specObj.ContainsKey('steps') -or @($specObj['steps']).Count -eq 0) {
    'LC-BATCH bad-args batch spec requires a non-empty steps array'; exit 2
  }
  $want = Get-AgentFileHash
  $s = Get-AgentState
  if (-not (Test-AgentAlive $s $want)) { 'LC-BATCH down ' + (Get-AgentDownReason 'the resident agent is not running' 0); exit 1 }
  New-Item -ItemType Directory -Force -Path $inDir, $outDir | Out-Null
  $bLabel = if ($specObj.ContainsKey('name') -and "$($specObj['name'])") { "$($specObj['name'])" } elseif ($Name) { $Name } else { 'batch' }
  $reqStem = New-LcReqStem $bLabel
  $dst = Join-Path $inDir ($reqStem + '.req.json')
  $done = Join-Path $outDir ($reqStem + '.done')
  $resPath = Join-Path $outDir ($reqStem + '.res.json')
  Remove-Item -LiteralPath $dst, $done, $resPath -Force -ErrorAction SilentlyContinue
  foreach ($st in @($specObj['steps'])) {
    if ($st -is [hashtable] -and $st.ContainsKey('out') -and "$($st['out'])") {
      Remove-Item -LiteralPath "$($st['out'])" -Force -ErrorAction SilentlyContinue
    }
  }
  $doneEv = New-LcNamedEvent ('rock5t-lc-done-' + $rootKey + '-' + (Get-LcKey $reqStem)) 'ManualReset'
  try {
    if ($null -ne $doneEv) { [void]$doneEv.Handle.Reset() }
    $specObj['kind'] = 'batch'
    $specObj['reqId'] = $reqStem
    $specObj['name'] = $bLabel
    $specObj['doneEvent'] = if ($null -ne $doneEv) { $doneEv.Name } else { '' }
    if (-not $specObj.ContainsKey('pwsh')) { $specObj['pwsh'] = $Pwsh7 }
    [IO.File]::WriteAllText(($dst + '.tmp'), ($specObj | ConvertTo-Json -Depth 10 -Compress), [Text.UTF8Encoding]::new($false))
    Move-Item -LiteralPath ($dst + '.tmp') -Destination $dst -Force
    [void](Set-LcNamedEvent -BaseName ('rock5t-lc-in-' + $rootKey))
    $w = Wait-LcRequest -DonePath $done -ReqPath $dst -Label $bLabel -AgentPid ([int]$s.pid) -LimitSec $TimeoutSec -DoneEvObj $doneEv
  } finally {
    if ($null -ne $doneEv) { try { $doneEv.Handle.Dispose() } catch { } }
  }
  if ($w.Status -ceq 'down') { 'LC-BATCH down ' + $w.Reason; exit 1 }
  if ($w.Status -ceq 'timeout') { 'LC-BATCH timeout ' + $TimeoutSec + 's ms=' + $w.Ms; exit 1 }
  if (-not (Test-Path -LiteralPath $resPath -PathType Leaf)) {
    Remove-Item -LiteralPath $done -Force -ErrorAction SilentlyContinue
    'LC-BATCH down agent wrote done without result file (' + $w.Done + ')'
    exit 1
  }
  $resBytes = [IO.File]::ReadAllBytes($resPath)
  Remove-Item -LiteralPath $resPath, $done -Force -ErrorAction SilentlyContinue
  'LC-BATCH-GZ ' + (ConvertTo-LcGzBase64 $resBytes)
  'LC-BATCH ok ms=' + $w.Ms + ' done=' + $w.Done
  exit 0
}

# -Action run
if (-not $Name -or -not $Script -or -not $Out) { 'LC-RUN bad-args -Name, -Script and -Out are required'; exit 2 }
if (-not (Test-Path -LiteralPath $Script)) { 'LC-RUN bad-args the step script is not on the board: ' + $Script; exit 2 }
$want = Get-AgentFileHash
$s = Get-AgentState
if (-not (Test-AgentAlive $s $want)) { 'LC-RUN down ' + (Get-AgentDownReason 'the resident agent is not running' 0); exit 1 }
New-Item -ItemType Directory -Force -Path $inDir, $outDir | Out-Null

if ($Wrap) {
  # 去掉 Wrap 多一层 pwsh 嵌套：投递结构化 exec 请求（唯一 reqId 与独立完成事件），
  # 由代理进程直接用 System.Diagnostics.Process 运行目标脚本、管理进程树超时与直写 <Out>。
  $step = if ($StepTimeoutSec -gt 0) { $StepTimeoutSec } elseif ($TimeoutSec -gt 35) { $TimeoutSec - 30 } else { [Math]::Min(5, [Math]::Max(1, $TimeoutSec - 1)) }
  $reqStem = New-LcReqStem $Name
  $dst = Join-Path $inDir ($reqStem + '.req.json')
  $done = Join-Path $outDir ($reqStem + '.done')
  Remove-Item -LiteralPath $dst, $done, $Out -Force -ErrorAction SilentlyContinue
  $doneEv = New-LcNamedEvent ('rock5t-lc-done-' + $rootKey + '-' + (Get-LcKey $reqStem)) 'ManualReset'
  try {
    if ($null -ne $doneEv) { [void]$doneEv.Handle.Reset() }
    $reqObj = [ordered]@{
      kind          = 'exec'
      reqId         = $reqStem
      name          = $Name
      script        = $Script
      out           = $Out
      timeoutSec    = $step
      writeBg       = $true
      writeExitLine = $false
      pwsh          = $Pwsh7
      doneEvent     = $(if ($null -ne $doneEv) { $doneEv.Name } else { '' })
    }
    [IO.File]::WriteAllText(($dst + '.tmp'), ($reqObj | ConvertTo-Json -Depth 6 -Compress), [Text.UTF8Encoding]::new($false))
    Move-Item -LiteralPath ($dst + '.tmp') -Destination $dst -Force
    [void](Set-LcNamedEvent -BaseName ('rock5t-lc-in-' + $rootKey))
    $w = Wait-LcRequest -DonePath $done -ReqPath $dst -Label $Name -AgentPid ([int]$s.pid) -LimitSec $TimeoutSec -DoneEvObj $doneEv
  } finally {
    if ($null -ne $doneEv) { try { $doneEv.Handle.Dispose() } catch { } }
  }
  Remove-Item -LiteralPath $done -Force -ErrorAction SilentlyContinue
  if ($w.Status -ceq 'down') { 'LC-RUN down ' + $w.Reason; exit 1 }
  if ($w.Status -ceq 'timeout') { 'LC-RUN timeout ' + $TimeoutSec + 's ms=' + $w.Ms; exit 1 }
  'LC-RUN ok ms=' + $w.Ms + ' done=' + $w.Done
  exit 0
}

# 不带 -Wrap（crit-board.sh s1）：沿用 *.ps1 路径，保持 out\<Name>.txt 与 agent.log 契约，
# 并保留这项修复（投递前删旧 <Out>，代理截获非空白时追加、空白时不动 <Out>）。
$txt = Join-Path $outDir ($Name + '.txt')
$done = Join-Path $outDir ($Name + '.done')
$dst = Join-Path $inDir ($Name + '.ps1')
Remove-Item -LiteralPath $txt, $done, $dst -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $Out -Force -ErrorAction SilentlyContinue
$code = Get-Content -Raw -LiteralPath $Script
if (-not $code) { 'LC-RUN bad-args the step script is empty: ' + $Script; exit 2 }
$doneEv = New-LcNamedEvent ('rock5t-lc-done-' + $rootKey + '-' + (Get-LcKey $Name)) 'ManualReset'
try {
  if ($null -ne $doneEv) { [void]$doneEv.Handle.Reset() }
  Set-Content -LiteralPath ($dst + '.tmp') -Value $code -Encoding utf8NoBOM
  Move-Item -LiteralPath ($dst + '.tmp') -Destination $dst -Force
  [void](Set-LcNamedEvent -BaseName ('rock5t-lc-in-' + $rootKey))
  $w = Wait-LcRequest -DonePath $done -ReqPath $dst -Label $Name -AgentPid ([int]$s.pid) -LimitSec $TimeoutSec -DoneEvObj $doneEv
} finally {
  if ($null -ne $doneEv) { try { $doneEv.Handle.Dispose() } catch { } }
}
if ($w.Status -ceq 'down') { 'LC-RUN down ' + $w.Reason; exit 1 }
if ($w.Status -ceq 'timeout') { 'LC-RUN timeout ' + $TimeoutSec + 's ms=' + $w.Ms; exit 1 }
# 代理截获的是步骤脚本没有重定向的输出（含代理自己写的 LC-ERROR 行）：追加在步骤自己写进 <Out> 的内容之后，不覆盖它
$body = if (Test-Path -LiteralPath $txt) { Get-Content -Raw -LiteralPath $txt -ErrorAction SilentlyContinue } else { '' }
if ($null -eq $body) { $body = '' }
if ($body.Trim()) {
  $dir = Split-Path $Out -Parent
  if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
  Add-Content -LiteralPath $Out -Value $body.TrimEnd() -Encoding utf8NoBOM
}
'LC-RUN ok ms=' + $w.Ms + ' done=' + $w.Done
exit 0
